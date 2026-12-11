#pragma once
// Nintendo 3DS NDSP audio output backend fed by RealTimeAudioMixer.
//
// Runs a dedicated feeder thread (Core 2 when available, else Core 0) that
// drains finalized 44.1 kHz stereo S16 chunks into linear-RAM wave buffers
// on NDSP channel 0. Never fakes dspfirm.cdc in code; relies on the console's
// or emulator's sdmc:/3ds/dspfirm.cdc (or hb:ndsp).
#include "p3p3ds/realtime_audio_mixer.hpp"

#include <3ds.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace p3p3ds::n3ds {

struct NdspAudioStats {
    bool enabled{false};
    Result init_result{0};
    int core{-1};
    std::uint64_t submitted_buffers{0};
    std::uint64_t nonzero_buffers{0};
    std::uint64_t late_frames{0};
    std::uint64_t dropped_frames{0};
    std::uint64_t clipped{0};
    std::uint64_t knee{0};
    std::uint64_t fade_outs{0};
    std::uint64_t underruns{0};
    // Underruns whose last submitted chunk had a non-zero sample: the queue ran
    // dry while something was audible. Boot-time starvation of silence is not counted.
    std::uint64_t audible_underruns{0};
    std::uint32_t peak{0};
    std::uint32_t ndsp_dropped_frames{0};
    float current_rate_hz{static_cast<float>(RealTimeAudioMixer::kSampleRate)};
};

class NdspAudioOutput {
public:
    static constexpr int kChannel = 0;
    static constexpr std::size_t kNumBufs = 12;
    static constexpr std::size_t kChunkFrames = 512;
    static constexpr std::size_t kChunkBytes = kChunkFrames * 2u * sizeof(std::int16_t);
    static constexpr std::size_t kPrebufferChunks = 6; // ~70 ms prebuffer cushion
    static constexpr std::size_t kPrebufferFrames = kChunkFrames * kPrebufferChunks;

    NdspAudioOutput() = default;
    ~NdspAudioOutput() { stop(); }

    NdspAudioOutput(const NdspAudioOutput &) = delete;
    NdspAudioOutput &operator=(const NdspAudioOutput &) = delete;

    // Configure before init(), which starts the feeder thread.
    bool init(bool use_core2) {
        if (enabled_) return true;
        stopped_ = false;
        final_stats_ = NdspAudioStats{};

        init_result_ = ndspInit();
        if (R_FAILED(init_result_)) {
            final_stats_.init_result = init_result_;
            return false;
        }

        linear_buf_ = static_cast<std::int16_t *>(linearAlloc(kNumBufs * kChunkBytes));
        if (linear_buf_ == nullptr) {
            init_result_ = -1;
            final_stats_.init_result = init_result_;
            ndspExit();
            return false;
        }
        std::memset(linear_buf_, 0, kNumBufs * kChunkBytes);

        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        ndspSetClippingMode(NDSP_CLIP_SOFT);
        ndspChnReset(kChannel);
        ndspChnSetInterp(kChannel, NDSP_INTERP_LINEAR);
        // Keep the source pitch stable as the queue drains and refills during loading.
        ndspChnSetRate(kChannel, static_cast<float>(RealTimeAudioMixer::kSampleRate));
        ndspChnSetFormat(kChannel, NDSP_FORMAT_STEREO_PCM16);
        float mix[12] = {};
        mix[0] = 1.0f;
        mix[1] = 1.0f;
        ndspChnSetMix(kChannel, mix);

        std::memset(wave_bufs_.data(), 0, sizeof(wave_bufs_));
        for (std::size_t i = 0; i < kNumBufs; ++i) {
            wave_bufs_[i].data_pcm16 = linear_buf_ + i * (kChunkFrames * 2u);
            wave_bufs_[i].nsamples = kChunkFrames;
            wave_bufs_[i].status = NDSP_WBUF_FREE;
        }

        LightLock_Init(&lock_);
        LightEvent_Init(&wake_, RESET_ONESHOT);
        quit_.store(false, std::memory_order_relaxed);
        playing_.store(false, std::memory_order_relaxed);
        underruns_.store(0, std::memory_order_relaxed);
        audible_underruns_.store(0, std::memory_order_relaxed);
        last_chunk_nonzero_ = false;
        next_slot_ = 0;
        was_playing_ = false;
        need_fade_in_ = false;

        ndspSetCallback(ndsp_callback, this);

        s32 main_prio = 0x30;
        svcGetThreadPriority(&main_prio, CUR_THREAD_HANDLE);
        const s32 prio = std::clamp<s32>(main_prio - 1, 0x19, 0x3F);
        int core = use_core2 ? 2 : 0;
        thread_ = threadCreate(thread_entry, this, 16u << 10, prio, core, false);
        if (thread_ == nullptr && core != 0) {
            core = 0;
            thread_ = threadCreate(thread_entry, this, 16u << 10, prio, core, false);
        }
        if (thread_ == nullptr) {
            ndspSetCallback(nullptr, nullptr);
            ndspChnReset(kChannel);
            ndspExit();
            linearFree(linear_buf_);
            linear_buf_ = nullptr;
            init_result_ = -2;
            final_stats_.init_result = init_result_;
            return false;
        }

        core_ = core;
        enabled_ = true;
        return true;
    }

    void set_lag_frames(std::uint64_t frames) {
        LightLock_Lock(&lock_);
        mixer_.set_lag_frames(frames);
        LightLock_Unlock(&lock_);
    }

    void push(std::uint64_t start_us, const std::vector<std::int16_t> &stereo, std::uint64_t now_us) {
        if (!enabled_) return;
        const std::size_t need = playing_.load(std::memory_order_relaxed) ? kChunkFrames : kPrebufferFrames;
        bool signal = false;
        LightLock_Lock(&lock_);
        mixer_.add(start_us, stereo, now_us);
        signal = mixer_.ready_frames() >= need;
        LightLock_Unlock(&lock_);
        if (signal) LightEvent_Signal(&wake_);
    }

    void advance(std::uint64_t now_us) {
        if (!enabled_) return;
        const std::size_t need = playing_.load(std::memory_order_relaxed) ? kChunkFrames : kPrebufferFrames;
        bool signal = false;
        LightLock_Lock(&lock_);
        mixer_.advance(now_us);
        signal = mixer_.ready_frames() >= need;
        LightLock_Unlock(&lock_);
        if (signal) LightEvent_Signal(&wake_);
    }

    void stop() {
        if (stopped_) return;
        stopped_ = true;
        if (!enabled_) return;

        quit_.store(true, std::memory_order_release);
        ndspSetCallback(nullptr, nullptr);
        LightEvent_Signal(&wake_);
        if (thread_ != nullptr) {
            threadJoin(thread_, U64_MAX);
            threadFree(thread_);
            thread_ = nullptr;
        }

        final_stats_ = collect_stats_unlocked();

        ndspChnWaveBufClear(kChannel);
        ndspChnReset(kChannel);
        ndspExit();
        if (linear_buf_ != nullptr) {
            linearFree(linear_buf_);
            linear_buf_ = nullptr;
        }
        enabled_ = false;
    }

    [[nodiscard]] NdspAudioStats stats() const {
        if (!enabled_) return final_stats_;
        LightLock_Lock(&lock_);
        const NdspAudioStats s = collect_stats_unlocked();
        LightLock_Unlock(&lock_);
        return s;
    }

    // Lock-free reads for once-per-vblank profiling.
    [[nodiscard]] std::uint64_t underrun_count() const noexcept { return underruns_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::uint64_t audible_underrun_count() const noexcept {
        return audible_underruns_.load(std::memory_order_relaxed);
    }

private:
    static void ndsp_callback(void *arg) {
        auto *self = static_cast<NdspAudioOutput *>(arg);
        if (self != nullptr && !self->quit_.load(std::memory_order_relaxed)) {
            LightEvent_Signal(&self->wake_);
        }
    }

    static void thread_entry(void *arg) {
        static_cast<NdspAudioOutput *>(arg)->thread_loop();
    }

    void thread_loop() {
        while (!quit_.load(std::memory_order_acquire)) {
            if (was_playing_) {
                bool any_active = false;
                for (std::size_t i = 0; i < kNumBufs; ++i) {
                    const u8 st = wave_bufs_[i].status;
                    if (st == NDSP_WBUF_QUEUED || st == NDSP_WBUF_PLAYING) {
                        any_active = true;
                        break;
                    }
                }
                if (!any_active) {
                    underruns_.fetch_add(1u, std::memory_order_relaxed);
                    if (last_chunk_nonzero_) audible_underruns_.fetch_add(1u, std::memory_order_relaxed);
                    was_playing_ = false;
                    need_fade_in_ = true;
                    playing_.store(false, std::memory_order_relaxed);
                }
            }

            if (!was_playing_) {
                bool ready = false;
                LightLock_Lock(&lock_);
                ready = mixer_.ready_frames() >= kPrebufferFrames;
                LightLock_Unlock(&lock_);
                if (!ready) {
                    if (quit_.load(std::memory_order_acquire)) break;
                    LightEvent_Wait(&wake_);
                    continue;
                }
            }

            while (!quit_.load(std::memory_order_acquire)) {
                ndspWaveBuf &wb = wave_bufs_[next_slot_];
                if (wb.status != NDSP_WBUF_FREE && wb.status != NDSP_WBUF_DONE) break;

                LightLock_Lock(&lock_);
                const std::uint64_t nonzero_before = mixer_.stats().nonzero_chunks;
                const bool got = mixer_.pop_chunk(wb.data_pcm16, kChunkFrames);
                const bool chunk_nonzero = got && mixer_.stats().nonzero_chunks != nonzero_before;
                LightLock_Unlock(&lock_);
                if (!got) break;
                last_chunk_nonzero_ = chunk_nonzero;
                if (faded_out_) { // the stream continues after a fade-out: start again from silence
                    need_fade_in_ = true;
                    faded_out_ = false;
                }

                if (need_fade_in_) {
                    constexpr std::size_t kFadeFrames = 32u;
                    for (std::size_t i = 0; i < kFadeFrames; ++i) {
                        const auto num = static_cast<std::int32_t>(i);
                        wb.data_pcm16[i * 2u] = static_cast<std::int16_t>(
                            (static_cast<std::int32_t>(wb.data_pcm16[i * 2u]) * num) / static_cast<std::int32_t>(kFadeFrames));
                        wb.data_pcm16[i * 2u + 1u] = static_cast<std::int16_t>(
                            (static_cast<std::int32_t>(wb.data_pcm16[i * 2u + 1u]) * num) / static_cast<std::int32_t>(kFadeFrames));
                    }
                    need_fade_in_ = false;
                }

                last_left_ = wb.data_pcm16[(kChunkFrames - 1u) * 2u];
                last_right_ = wb.data_pcm16[(kChunkFrames - 1u) * 2u + 1u];
                DSP_FlushDataCache(wb.data_pcm16, kChunkBytes);
                wb.nsamples = kChunkFrames;
                ndspChnWaveBufAdd(kChannel, &wb);
                was_playing_ = true;
                playing_.store(true, std::memory_order_relaxed);
                next_slot_ = (next_slot_ + 1u) % kNumBufs;
            }

            // About to run dry with sound still playing: queue a short ramp from the last
            // sample to silence, so the stop is a fade rather than a click.
            if (was_playing_ && !faded_out_ && last_chunk_nonzero_) {
                std::size_t active = 0;
                for (const auto &b : wave_bufs_) active += b.status == NDSP_WBUF_QUEUED || b.status == NDSP_WBUF_PLAYING;
                ndspWaveBuf &wb = wave_bufs_[next_slot_];
                if (active <= 1u && (wb.status == NDSP_WBUF_FREE || wb.status == NDSP_WBUF_DONE)) {
                    for (std::size_t i = 0; i < kFadeOutFrames; ++i) {
                        const auto left = static_cast<std::int32_t>(kFadeOutFrames - 1u - i);
                        wb.data_pcm16[i * 2u] = static_cast<std::int16_t>(last_left_ * left / static_cast<std::int32_t>(kFadeOutFrames));
                        wb.data_pcm16[i * 2u + 1u] = static_cast<std::int16_t>(last_right_ * left / static_cast<std::int32_t>(kFadeOutFrames));
                    }
                    DSP_FlushDataCache(wb.data_pcm16, kFadeOutFrames * 4u);
                    wb.nsamples = kFadeOutFrames;
                    ndspChnWaveBufAdd(kChannel, &wb);
                    next_slot_ = (next_slot_ + 1u) % kNumBufs;
                    faded_out_ = true;
                    last_chunk_nonzero_ = false;
                    fade_outs_.fetch_add(1u, std::memory_order_relaxed);
                }
            }

            if (quit_.load(std::memory_order_acquire)) break;
            LightEvent_Wait(&wake_);
        }
    }

    NdspAudioStats collect_stats_unlocked() const {
        const auto &ms = mixer_.stats();
        NdspAudioStats s;
        s.enabled = true;
        s.init_result = init_result_;
        s.core = core_;
        s.submitted_buffers = ms.chunks_out;
        s.nonzero_buffers = ms.nonzero_chunks;
        s.late_frames = ms.late_frames;
        s.dropped_frames = ms.dropped_frames;
        s.clipped = ms.clipped;
        s.knee = ms.knee;
        s.fade_outs = fade_outs_.load(std::memory_order_relaxed);
        s.underruns = underruns_.load(std::memory_order_relaxed);
        s.audible_underruns = audible_underruns_.load(std::memory_order_relaxed);
        s.peak = ms.peak;
        s.ndsp_dropped_frames = ndspGetDroppedFrames();
        return s;
    }

    RealTimeAudioMixer mixer_;
    mutable LightLock lock_{};
    LightEvent wake_{};
    Thread thread_{nullptr};
    std::int16_t *linear_buf_{nullptr};
    std::array<ndspWaveBuf, kNumBufs> wave_bufs_{};
    std::size_t next_slot_{0};
    bool was_playing_{false};
    bool need_fade_in_{false};
    bool faded_out_{false};                       // a fade-out ramp was queued (feeder thread only)
    std::int32_t last_left_{0}, last_right_{0};   // last submitted sample
    static constexpr std::size_t kFadeOutFrames = 64; // ~1.5 ms
    std::atomic<std::uint64_t> fade_outs_{0};
    std::atomic<bool> quit_{false};
    std::atomic<bool> playing_{false};
    std::atomic<std::uint64_t> underruns_{0};
    std::atomic<std::uint64_t> audible_underruns_{0};
    bool last_chunk_nonzero_{false}; // feeder thread only
    bool enabled_{false};
    bool stopped_{false};
    Result init_result_{0};
    int core_{-1};
    NdspAudioStats final_stats_{};
};

} // namespace p3p3ds::n3ds

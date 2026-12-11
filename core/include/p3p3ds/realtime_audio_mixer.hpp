#pragma once
// Real-time virtual-clock stereo PCM mixer for AudioState::PcmSink.
//
// Mixes all sceAudio channels at their virtual timestamps (44.1 kHz stereo S16)
// inside a fixed-capacity ring buffer with zero per-buffer heap allocations.
// Frames strictly before ThreadManager::now() are finalized because
// AudioState::output() schedules every buffer at max(now, ch.play_end) >= now.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace p3p3ds {

struct RealTimeAudioStats {
    std::uint64_t buffers_in{};
    std::uint64_t chunks_out{};
    std::uint64_t nonzero_chunks{};
    std::uint64_t frames_out{};
    std::uint64_t late_frames{};
    std::uint64_t dropped_frames{};
    std::uint64_t clipped{};
    std::uint64_t knee{}; // output samples the soft limiter changed (|mix| above kSoftClipKnee)
    std::uint32_t peak{};
};

class RealTimeAudioMixer {
public:
    static constexpr std::uint32_t kSampleRate = 44100u;
    static constexpr std::size_t kRingFrames = 32768u; // ~743 ms at 44.1 kHz
    static constexpr std::size_t kRingMask = kRingFrames - 1u;
    static constexpr std::uint64_t kMaxBufferedFrames = 8192u; // ~185.8 ms cap
    static constexpr std::uint64_t kTargetLeadFrames = 3072u;  // ~69.7 ms target after drop
    static constexpr std::int32_t kSoftClipKnee = 24576;
    static constexpr std::int32_t kSoftClipHeadroom = 32767 - kSoftClipKnee; // 8191

    RealTimeAudioMixer() : ring_(kRingFrames * 2u, 0) {}

    static std::int16_t soft_limit(std::int32_t v) noexcept {
        if (v >= -kSoftClipKnee && v <= kSoftClipKnee) return static_cast<std::int16_t>(v);
        const std::int32_t sign = v < 0 ? -1 : 1;
        const std::uint32_t abs_v = static_cast<std::uint32_t>(v < 0 ? -v : v);
        const std::uint32_t excess = abs_v - static_cast<std::uint32_t>(kSoftClipKnee);
        const std::uint32_t headroom = static_cast<std::uint32_t>(kSoftClipHeadroom);
        const std::uint32_t compressed = excess <= 500000u
            ? (excess * headroom) / (excess + headroom)
            : static_cast<std::uint32_t>((static_cast<std::uint64_t>(excess) * headroom) / (excess + headroom));
        const std::int32_t out = sign * (kSoftClipKnee + static_cast<std::int32_t>(compressed));
        return static_cast<std::int16_t>(std::clamp<std::int32_t>(out, -32768, 32767));
    }

    static constexpr std::uint64_t us_to_frame(std::uint64_t us) noexcept {
        return us * kSampleRate / 1000000u;
    }

    void add(std::uint64_t start_us, const std::vector<std::int16_t> &stereo, std::uint64_t now_us) {
        const std::uint64_t frames = stereo.size() / 2u;
        const std::uint64_t now_frame = us_to_frame(now_us);
        if (frames == 0u) {
            advance_internal(now_frame);
            return;
        }

        const std::uint64_t start_frame = us_to_frame(start_us);
        if (!timeline_started_) {
            timeline_started_ = true;
            read_frame_ = start_frame;
            final_frame_ = start_frame;
        }

        std::uint64_t end_frame = start_frame + frames;
        if (end_frame <= read_frame_) {
            stats_.late_frames += frames;
            advance_internal(now_frame);
            return;
        }

        if (start_frame < read_frame_) {
            stats_.late_frames += read_frame_ - start_frame;
        }

        if (end_frame > read_frame_ + kRingFrames) {
            drop_to(end_frame - kRingFrames);
        }

        const std::uint64_t first_frame = std::max(start_frame, read_frame_);
        for (std::uint64_t f = first_frame; f < end_frame; ++f) {
            const std::size_t ring_idx = static_cast<std::size_t>(f & kRingMask) * 2u;
            const std::size_t src_idx = static_cast<std::size_t>(f - start_frame) * 2u;
            ring_[ring_idx] += stereo[src_idx];
            ring_[ring_idx + 1u] += stereo[src_idx + 1u];
        }

        ++stats_.buffers_in;
        advance_internal(now_frame);
    }

    // Output lag: the reader stops this many frames short of the game clock, so a sound
    // block that arrives late but continues its stream (AudioState::set_catch_up) is still
    // ahead of the reader. 0: read up to the game clock (no extra delay).
    void set_lag_frames(std::uint64_t frames) noexcept { lag_frames_ = frames; }

    void advance(std::uint64_t now_us) {
        advance_internal(us_to_frame(now_us));
    }

    bool pop_chunk(std::int16_t *dst, std::size_t frames) {
        if (!timeline_started_ || frames == 0u || frames > kRingFrames) return false;
        if (final_frame_ <= read_frame_ || (final_frame_ - read_frame_) < frames) return false;

        bool nonzero = false;
        for (std::size_t i = 0; i < frames; ++i) {
            const std::size_t idx = static_cast<std::size_t>((read_frame_ + i) & kRingMask) * 2u;
            for (std::size_t c = 0; c < 2u; ++c) {
                const std::int32_t v = ring_[idx + c];
                ring_[idx + c] = 0;
                if (v < -32768 || v > 32767) ++stats_.clipped;
                if (v < -kSoftClipKnee || v > kSoftClipKnee) ++stats_.knee;
                const auto s = soft_limit(v);
                dst[i * 2u + c] = s;
                const auto mag = static_cast<std::uint32_t>(s < 0 ? -static_cast<std::int32_t>(s) : static_cast<std::int32_t>(s));
                if (mag > stats_.peak) stats_.peak = mag;
                if (s != 0) nonzero = true;
            }
        }

        read_frame_ += frames;
        ++stats_.chunks_out;
        if (nonzero) ++stats_.nonzero_chunks;
        stats_.frames_out += frames;
        return true;
    }

    [[nodiscard]] std::uint64_t ready_frames() const noexcept {
        return (timeline_started_ && final_frame_ > read_frame_) ? (final_frame_ - read_frame_) : 0u;
    }

    [[nodiscard]] const RealTimeAudioStats &stats() const noexcept { return stats_; }

private:
    void advance_internal(std::uint64_t now_frame) {
        if (!timeline_started_) return;
        now_frame = now_frame > lag_frames_ ? now_frame - lag_frames_ : 0u;
        if (now_frame > final_frame_) final_frame_ = now_frame;
        if (final_frame_ > read_frame_ + kMaxBufferedFrames) {
            drop_to(final_frame_ - kTargetLeadFrames);
        }
    }

    void drop_to(std::uint64_t new_read) {
        if (new_read <= read_frame_) return;
        const std::uint64_t count = new_read - read_frame_;
        if (count >= kRingFrames) {
            std::fill(ring_.begin(), ring_.end(), 0);
        } else {
            for (std::uint64_t f = read_frame_; f < new_read; ++f) {
                const std::size_t idx = static_cast<std::size_t>(f & kRingMask) * 2u;
                ring_[idx] = 0;
                ring_[idx + 1u] = 0;
            }
        }
        stats_.dropped_frames += count;
        read_frame_ = new_read;
        if (final_frame_ < read_frame_) final_frame_ = read_frame_;
    }

    std::vector<std::int32_t> ring_;
    std::uint64_t read_frame_{0};
    std::uint64_t final_frame_{0};
    bool timeline_started_{false};
    std::uint64_t lag_frames_{0};
    RealTimeAudioStats stats_{};
};

} // namespace p3p3ds

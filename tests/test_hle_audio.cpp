#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/hle/audio.hpp"
#include "p3p3ds/realtime_audio_mixer.hpp"
#include "psprecomp/runtime.hpp"
#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

static int failures;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << '\n'; ++failures; } } while(0)

int main() {
    psprecomp::Runtime runtime;
    runtime.frontier_diagnostics=true;
    p3p3ds::KernelState kernel;
    p3p3ds::hle::register_audio_module(runtime,kernel);
    auto &cpu=runtime.cpu();
    auto reserve=[&](std::int32_t requested,std::int32_t samples,std::int32_t format) {
        cpu.gpr[4]=static_cast<std::uint32_t>(requested);
        cpu.gpr[5]=static_cast<std::uint32_t>(samples);
        cpu.gpr[6]=static_cast<std::uint32_t>(format);
        cpu.gpr[31]=0x08B6426Cu;
        runtime.invoke_import("sceAudio",0x5EC81C55u,cpu);
        return cpu.gpr[2];
    };
    // ULUS-10512 first executed reserve: automatic channel, 448 stereo samples.
    CHECK(reserve(-1,448,0)==7u);
    CHECK(kernel.audio().channel(7).reserved);
    CHECK(kernel.audio().channel(7).sample_count==448u);
    CHECK(kernel.audio().channel(7).format==0u);
    CHECK(!runtime.events.empty() && runtime.events.back().type=="audio_ch_reserve");
    if(!runtime.events.empty()) {
        const auto &f=runtime.events.back().fields;
        CHECK(f.at("channel")==0xFFFFFFFFu);
        CHECK(f.at("samplecount")==448u);
        CHECK(f.at("format")==0u);
        CHECK(f.at("result")==7u);
        CHECK(f.at("caller")==0x08B64264u);
        CHECK(f.at("return_pc")==0x08B6426Cu);
    }
    CHECK(reserve(-1,256,0)==6u); // Second call in the same P3P function.
    CHECK(kernel.audio().channel(6).reserved);
    CHECK(reserve(7,448,0)==0x80260003u); // Hardware fixture: already reserved.
    CHECK(reserve(8,448,0)==0x80260003u);
    CHECK(reserve(0,0,0)==0x80260006u);
    CHECK(reserve(0,96,0)==0x80260006u);
    CHECK(reserve(0,65504,0)==0x80260006u);
    CHECK(reserve(0,448,1)==0x80260007u);
    CHECK(!kernel.audio().channel(0).reserved);
    CHECK(reserve(0,64,0x10)==0u); // Hardware fixture: mono format is valid.
    CHECK(kernel.audio().channel(0).format==0x10u);
    for(int i=1;i<=5;++i) CHECK(reserve(i,1024,0)==static_cast<std::uint32_t>(i));
    CHECK(reserve(-1,448,0)==0x80260005u); // No channels left.
    CHECK(!runtime.stopped());
    psprecomp::Runtime other_runtime;
    p3p3ds::KernelState other_kernel;
    p3p3ds::hle::register_audio_module(other_runtime,other_kernel);
    auto &other=other_runtime.cpu();
    other.gpr[4]=0xFFFFFFFFu;other.gpr[5]=448u;other.gpr[6]=0u;
    other_runtime.invoke_import("sceAudio",0x5EC81C55u,other);
    CHECK(other.gpr[2]==7u);
    other.gpr[4]=static_cast<std::uint32_t>(-9);other.gpr[5]=448u;other.gpr[6]=0u;
    other_runtime.invoke_import("sceAudio",0x5EC81C55u,other);
    CHECK(other.gpr[2]==6u); // The hardware fixture accepts negative values other than -1.
    CHECK(other_kernel.audio().channel(7).reserved);
    CHECK(kernel.audio().channel(7).reserved);

    // RealTimeAudioMixer tests.
    {
        p3p3ds::RealTimeAudioMixer mixer;
        std::array<std::int16_t, 512 * 2> out{};
        // Advance before any audio arrives: should not generate backlog.
        mixer.advance(1000000ull);
        CHECK(mixer.ready_frames() == 0u);
        CHECK(!mixer.pop_chunk(out.data(), 512u));

        // 1) Overlapping two-channel mix + saturation clamping + virtual clock gating.
        const std::uint64_t t0 = 1000000ull; // frame 44100
        std::vector<std::int16_t> buf1(512 * 2, 20000);
        std::vector<std::int16_t> buf2(256 * 2, 20000);
        for (std::size_t i = 0; i < 256; ++i) {
            buf2[i * 2u + 1u] = -20000;
        }
        // buf1 at t0, buf2 starts 256 frames later (~5805 us).
        const std::uint64_t t_mid = (44100ull + 256ull) * 1000000ull / 44100ull + 1ull;
        mixer.add(t0, buf1, t0);
        mixer.add(t_mid, buf2, t0);
        CHECK(mixer.ready_frames() == 0u);
        CHECK(!mixer.pop_chunk(out.data(), 512u));

        // Advance just shy of 512 frames: still cannot pop 512.
        const std::uint64_t t_almost = (44100ull + 511ull) * 1000000ull / 44100ull + 1ull;
        mixer.advance(t_almost);
        CHECK(mixer.ready_frames() == 511u);
        CHECK(!mixer.pop_chunk(out.data(), 512u));

        // Advance past 512 frames: pop succeeds with exact below-knee values and soft limiting above knee.
        const std::uint64_t t_512 = (44100ull + 512ull) * 1000000ull / 44100ull + 1ull;
        mixer.advance(t_512);
        CHECK(mixer.ready_frames() == 512u);
        CHECK(mixer.pop_chunk(out.data(), 512u));
        const std::int16_t expected_soft_40k = p3p3ds::RealTimeAudioMixer::soft_limit(40000);
        CHECK(expected_soft_40k > p3p3ds::RealTimeAudioMixer::kSoftClipKnee);
        CHECK(expected_soft_40k < 32767);
        CHECK(p3p3ds::RealTimeAudioMixer::soft_limit(24576) == 24576);
        CHECK(p3p3ds::RealTimeAudioMixer::soft_limit(-24576) == -24576);
        CHECK(p3p3ds::RealTimeAudioMixer::soft_limit(60000) > expected_soft_40k);
        CHECK(p3p3ds::RealTimeAudioMixer::soft_limit(60000) <= 32767);
        CHECK(p3p3ds::RealTimeAudioMixer::soft_limit(-60000) >= -32767);
        for (std::size_t i = 0; i < 256; ++i) {
            CHECK(out[i * 2u] == 20000);
            CHECK(out[i * 2u + 1u] == 20000);
        }
        for (std::size_t i = 256; i < 512; ++i) {
            CHECK(out[i * 2u] == expected_soft_40k); // 20000 + 20000 soft-limited cleanly
            CHECK(out[i * 2u + 1u] == 0); // 20000 + (-20000)
        }
        CHECK(mixer.stats().clipped == 256u);
        CHECK(mixer.stats().peak == static_cast<std::uint32_t>(expected_soft_40k));
        CHECK(mixer.stats().nonzero_chunks == 1u);
        CHECK(mixer.stats().chunks_out == 1u);
        CHECK(mixer.stats().frames_out == 512u);

        // 2) Late frames: buffer partially before read_frame_ (44612).
        const std::uint64_t t_late = (44100ull + 400ull) * 1000000ull / 44100ull + 1ull;
        std::vector<std::int16_t> late_buf(200 * 2, 1234);
        mixer.add(t_late, late_buf, t_512);
        CHECK(mixer.stats().late_frames == 112u);
        const std::uint64_t t_600 = (44100ull + 600ull) * 1000000ull / 44100ull + 1ull;
        mixer.advance(t_600);
        std::array<std::int16_t, 88 * 2> tail{};
        CHECK(mixer.pop_chunk(tail.data(), 88u));
        for (std::size_t i = 0; i < 88 * 2; ++i) CHECK(tail[i] == 1234);
    }

    {
        // 3) Backlog cap / drop_to and ring wrap-around.
        p3p3ds::RealTimeAudioMixer mixer;
        std::vector<std::int16_t> tone(1024 * 2, 100);
        mixer.add(0ull, tone, 0ull);
        // Jump ahead past kMaxBufferedFrames (8192) -> drops to kTargetLeadFrames (3072).
        const std::uint64_t big_us = 10000ull * 1000000ull / 44100ull + 1ull;
        mixer.advance(big_us);
        CHECK(mixer.ready_frames() == p3p3ds::RealTimeAudioMixer::kTargetLeadFrames);
        CHECK(mixer.stats().dropped_frames == 10000u - p3p3ds::RealTimeAudioMixer::kTargetLeadFrames);

        // Pop > 40,000 frames across ring wrap-around, verifying zero stale residue.
        std::array<std::int16_t, 1024 * 2> chunk{};
        std::uint64_t cur_frame = 10000u;
        for (int iter = 0; iter < 45; ++iter) {
            std::vector<std::int16_t> b(1024 * 2, static_cast<std::int16_t>((iter % 7) + 1));
            const std::uint64_t b_us = cur_frame * 1000000ull / 44100ull + 1ull;
            const std::uint64_t next_us = (cur_frame + 1024u) * 1000000ull / 44100ull + 1ull;
            mixer.add(b_us, b, b_us);
            mixer.advance(next_us);
            while (mixer.pop_chunk(chunk.data(), 1024u)) {}
            cur_frame += 1024u;
        }
        // Next quiet frames must be exact zero (no ring residue).
        mixer.advance((cur_frame + 1024u) * 1000000ull / 44100ull + 1ull);
        CHECK(mixer.pop_chunk(chunk.data(), 1024u));
        for (std::size_t i = 0; i < chunk.size(); ++i) CHECK(chunk[i] == 0);
    }

    {
        // 4) Integration with AudioState::output() via PcmSink.
        psprecomp::Runtime rt;
        p3p3ds::KernelState k;
        p3p3ds::RealTimeAudioMixer mixer;
        k.audio().set_sink([&](unsigned, std::uint64_t start_us, const std::vector<std::int16_t> &stereo) {
            mixer.add(start_us, stereo, k.threads().now());
        });
        CHECK(k.audio().reserve(0, 512, 0) == 0u);
        CHECK(k.audio().reserve(1, 512, 0) == 1u);
        const std::uint32_t addr0 = 0x08800000u, addr1 = 0x08802000u;
        for (std::uint32_t i = 0; i < 512; ++i) {
            rt.memory().store16(addr0 + i * 4u, 1000);
            rt.memory().store16(addr0 + i * 4u + 2u, 2000);
            rt.memory().store16(addr1 + i * 4u, 3000);
            rt.memory().store16(addr1 + i * 4u + 2u, 4000);
        }
        CHECK(k.audio().output(0, 0x8000, 0x8000, addr0, 0ull, &rt.memory()) == 512u);
        CHECK(k.audio().output(1, 0x8000, 0x8000, addr1, 0ull, &rt.memory()) == 512u);
        mixer.advance(512ull * 1000000ull / 44100ull + 100ull);
        std::array<std::int16_t, 512 * 2> out{};
        CHECK(mixer.pop_chunk(out.data(), 512u));
        for (std::size_t i = 0; i < 512; ++i) {
            CHECK(out[i * 2u] == 4000);
            CHECK(out[i * 2u + 1u] == 6000);
        }

        // Zero-volume path and scaled path (AudioState::output fast paths).
        const std::uint64_t t1 = (512ull * 1000000ull + 44099ull) / 44100ull;
        CHECK(k.audio().output(0, 0, 0, addr0, t1, &rt.memory()) == 512u);
        CHECK(k.audio().output(1, 0x4000, 0x4000, addr1, t1, &rt.memory()) == 512u);
        mixer.advance(t1 * 2ull + 100ull);
        CHECK(mixer.pop_chunk(out.data(), 512u));
        for (std::size_t i = 0; i < 512; ++i) {
            CHECK(out[i * 2u] == 1500);
            CHECK(out[i * 2u + 1u] == 2000);
        }
    }

    {
        // 5) AudioState::set_catch_up + RealTimeAudioMixer::set_lag_frames:
        // a buffer arriving 30 ms late joins the previous stream without silence.
        psprecomp::Runtime rt;
        p3p3ds::KernelState k;
        p3p3ds::RealTimeAudioMixer mixer;
        constexpr std::uint64_t kLagUs = 80000ull;
        const std::uint64_t lag_frames = kLagUs * p3p3ds::RealTimeAudioMixer::kSampleRate / 1000000ull;
        k.audio().set_catch_up(kLagUs);
        mixer.set_lag_frames(lag_frames);
        k.audio().set_sink([&](unsigned, std::uint64_t start_us, const std::vector<std::int16_t> &stereo) {
            mixer.add(start_us, stereo, k.threads().now());
        });
        CHECK(k.audio().reserve(0, 512, 0) == 0u);
        const std::uint32_t addr0 = 0x08800000u, addr1 = 0x08802000u;
        for (std::uint32_t i = 0; i < 512; ++i) {
            rt.memory().store16(addr0 + i * 4u, 1111);
            rt.memory().store16(addr0 + i * 4u + 2u, 2222);
            rt.memory().store16(addr1 + i * 4u, 3333);
            rt.memory().store16(addr1 + i * 4u + 2u, 4444);
        }
        CHECK(k.audio().output(0, 0x8000, 0x8000, addr0, 0ull, &rt.memory()) == 512u);
        const std::uint64_t first_end = k.audio().channel(0).play_end;
        const std::uint64_t late_now = first_end + 30000ull;
        CHECK(k.audio().output(0, 0x8000, 0x8000, addr1, late_now, &rt.memory()) == 512u);
        CHECK(k.audio().gap_stats().joined == 1u);
        CHECK(k.audio().gap_stats().gaps == 0u);
        CHECK(mixer.stats().late_frames == 0u);

        mixer.advance(k.audio().channel(0).play_end + kLagUs + 100ull);
        std::array<std::int16_t, 512 * 2> chunk0{}, chunk1{};
        CHECK(mixer.pop_chunk(chunk0.data(), 512u));
        CHECK(mixer.pop_chunk(chunk1.data(), 512u));
        for (std::size_t i = 0; i < 512; ++i) {
            CHECK(chunk0[i * 2u] == 1111);
            CHECK(chunk0[i * 2u + 1u] == 2222);
            CHECK(chunk1[i * 2u] == 3333);
            CHECK(chunk1[i * 2u + 1u] == 4444);
        }
    }

    std::cout<<"audio reservation failures="<<failures<<'\n';
    return failures?1:0;
}

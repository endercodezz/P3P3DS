// p3p_mvd_probe.3dsx (#198): measures the New 3DS hardware H.264 decoder
// (mvd:STD, libctru services/mvd.h) on the opening movie, before the movie
// decoder path is chosen (docs/NEXT_STEPS.md, #19).
//
// Input: sdmc:/p3p3ds/mvd_probe/video.h264, the user's own dump
// (python tools/movie_reference.py <movie.pmsf> writes it to
// .tmp/movie-reference/<movie>/video.h264). Nothing from the game is built in.
//
// Every NAL unit goes to mvdstdProcessVideoFrame as in 3ds-examples/mvd
// (3-byte start code included); after each slice that is not answered with
// PARAMSET or INCOMPLETEPROCESSING the picture is rendered as YUYV422. Output,
// next to the input:
//   result.csv   frame,nal,nal_type,process_status,render_status,process_us,render_us,
//                luma_even,luma_odd: adler32 seeded with 0 (FFmpeg framecrc) of the
//                bytes 0,2,4,... and 1,3,5,... of the picture: one of them is Y
//   nal_status.csv  nal_type,status,count for every NAL unit
//   summary.txt  init result, counts, decode times
//   frame_NNNN.yuyv  a few raw pictures (480x272 YUYV422), for a look on the PC
// tools/mvd_probe_check.py compares result.csv with luma.framecrc.
#include <3ds.h>

#include "annexb.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace {

constexpr const char *kDir = "sdmc:/p3p3ds/mvd_probe/";
constexpr u32 kWidth = 480, kHeight = 272; // [VERIFIED] both movies (#196)
constexpr u32 kOutSize = kWidth * kHeight * 2;
constexpr std::size_t kMaxNal = 0x100000;
constexpr int kSavedFrames[] = {0, 100, 1000, 2000};

u64 ticks_to_us(u64 ticks) { return ticks * 1000000ull / SYSCLOCK_ARM11; }

void wait_for_start() {
    std::printf("\nPress START to exit.\n");
    while (aptMainLoop()) {
        gspWaitForVBlank();
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
    }
}

std::FILE *open_out(const char *name, const char *mode = "w") {
    char path[96];
    std::snprintf(path, sizeof path, "%s%s", kDir, name);
    return std::fopen(path, mode);
}

int run() {
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    if (!is_new) { std::printf("This probe needs a New 3DS (mvd:STD).\n"); return 1; }
    osSetSpeedupEnable(true);

    char path[96];
    std::snprintf(path, sizeof path, "%svideo.h264", kDir);
    std::FILE *in = std::fopen(path, "rb");
    if (!in) {
        std::printf("No %s.\nCopy video.h264 from\n.tmp/movie-reference/P3OPMV_P3P/\n(tools/movie_reference.py) there.\n", path);
        return 1;
    }
    std::FILE *summary = open_out("summary.txt"), *csv = open_out("result.csv");
    if (!summary || !csv) { std::printf("Cannot write to %s\n", kDir); return 1; }
    std::fprintf(csv, "frame,nal,nal_type,process_status,render_status,process_us,render_us,luma_even,luma_odd\n");

    auto *inbuf = static_cast<u8 *>(linearMemAlign(kMaxNal, 0x40));
    auto *outbuf = static_cast<u8 *>(linearMemAlign(kOutSize, 0x40));
    if (!inbuf || !outbuf) { std::printf("Out of linear memory.\n"); return 1; }

    const Result init = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_YUYV422, MVD_DEFAULT_WORKBUF_SIZE, nullptr);
    std::printf("mvdstdInit: 0x%08lX\n", static_cast<unsigned long>(init));
    std::fprintf(summary, "mvdstdInit 0x%08lX\n", static_cast<unsigned long>(init));
    if (R_FAILED(init)) {
        std::printf("mvd:STD is not available to this process.\n");
        std::fclose(summary); std::fclose(csv);
        return 1;
    }
    MVDSTD_Config config;
    mvdstdGenerateDefaultConfig(&config, kWidth, kHeight, kWidth, kHeight, nullptr, reinterpret_cast<u32 *>(outbuf),
                                reinterpret_cast<u32 *>(outbuf));

    p3p3ds::annexb::NalReader reader(in);
    std::vector<u8> nal;
    std::map<std::pair<int, u32>, u32> statuses;
    u64 nals = 0, frames = 0, process_total = 0, render_total = 0, worst_frame = 0, worst_at = 0, frame_process = 0;
    unsigned skipped_large = 0;
    Result stop = 0;
    const u64 started = svcGetSystemTick();
    while (aptMainLoop() && reader.next(nal)) {
        hidScanInput();
        if (hidKeysDown() & KEY_B) { std::printf("Stopped with B.\n"); break; }
        const int type = nal.size() > 3 ? nal[3] & 0x1F : -1;
        if (nal.size() > kMaxNal) { ++skipped_large; continue; }
        std::memcpy(inbuf, nal.data(), nal.size());
        GSPGPU_FlushDataCache(inbuf, nal.size());
        MVDSTD_ProcessNALUnitOut out{};
        const u64 t0 = svcGetSystemTick();
        const Result r = mvdstdProcessVideoFrame(inbuf, nal.size(), 0, &out);
        const u64 t1 = svcGetSystemTick();
        ++nals;
        ++statuses[{type, static_cast<u32>(r)}];
        process_total += t1 - t0;
        frame_process += t1 - t0; // parameter sets, SEI and the slices of one picture
        if (!MVD_CHECKNALUPROC_SUCCESS(r)) {
            std::printf("NAL %llu (type %d, %u bytes): 0x%08lX\n", static_cast<unsigned long long>(nals - 1), type,
                        static_cast<unsigned>(nal.size()), static_cast<unsigned long>(r));
            stop = r;
            break;
        }
        const bool slice = type == 1 || type == 5;
        if (!slice || r == MVD_STATUS_PARAMSET || r == MVD_STATUS_INCOMPLETEPROCESSING) continue;

        const u64 t2 = svcGetSystemTick();
        const Result rr = mvdstdRenderVideoFrame(&config, true);
        const u64 t3 = svcGetSystemTick();
        render_total += t3 - t2;
        GSPGPU_InvalidateDataCache(outbuf, kOutSize);
        const u64 whole = frame_process + (t3 - t2);
        if (whole > worst_frame) { worst_frame = whole; worst_at = frames; }
        std::fprintf(csv, "%llu,%llu,%d,0x%08lX,0x%08lX,%llu,%llu,0x%08lx,0x%08lx\n", static_cast<unsigned long long>(frames),
                     static_cast<unsigned long long>(nals - 1), type, static_cast<unsigned long>(r), static_cast<unsigned long>(rr),
                     static_cast<unsigned long long>(ticks_to_us(frame_process)), static_cast<unsigned long long>(ticks_to_us(t3 - t2)),
                     static_cast<unsigned long>(p3p3ds::annexb::adler32_every_other(outbuf, kOutSize, 0)),
                     static_cast<unsigned long>(p3p3ds::annexb::adler32_every_other(outbuf, kOutSize, 1)));
        if (std::find(std::begin(kSavedFrames), std::end(kSavedFrames), static_cast<int>(frames)) != std::end(kSavedFrames)) {
            char name[32];
            std::snprintf(name, sizeof name, "frame_%04d.yuyv", static_cast<int>(frames));
            if (std::FILE *f = open_out(name, "wb")) { std::fwrite(outbuf, 1, kOutSize, f); std::fclose(f); }
        }
        frame_process = 0;
        ++frames;
        if (frames % 100 == 0) std::printf("\x1b[20;0Hframes %llu\n", static_cast<unsigned long long>(frames));
        if (rr != MVD_STATUS_OK) { std::printf("render 0x%08lX at frame %llu\n", static_cast<unsigned long>(rr), static_cast<unsigned long long>(frames - 1)); stop = rr; break; }
    }
    const u64 wall = svcGetSystemTick() - started;
    mvdstdExit();
    std::fclose(in);
    std::fclose(csv);

    const double avg_ms = frames ? (ticks_to_us(process_total + render_total) / 1000.0) / static_cast<double>(frames) : 0;
    std::fprintf(summary, "nal_units %llu\nframes %llu\nstopped_on 0x%08lX\nnal_units_over_1MiB %u\n", static_cast<unsigned long long>(nals),
                 static_cast<unsigned long long>(frames), static_cast<unsigned long>(stop), skipped_large);
    std::fprintf(summary, "process_us_total %llu\nrender_us_total %llu\nwall_us %llu\naverage_ms_per_frame %.3f\nworst_frame %llu %.3f ms\n",
                 static_cast<unsigned long long>(ticks_to_us(process_total)), static_cast<unsigned long long>(ticks_to_us(render_total)),
                 static_cast<unsigned long long>(ticks_to_us(wall)), avg_ms, static_cast<unsigned long long>(worst_at),
                 ticks_to_us(worst_frame) / 1000.0);
    std::fclose(summary);
    if (std::FILE *f = open_out("nal_status.csv")) {
        std::fprintf(f, "nal_type,status,count\n");
        for (const auto &[key, count] : statuses) std::fprintf(f, "%d,0x%08lX,%lu\n", key.first, static_cast<unsigned long>(key.second), static_cast<unsigned long>(count));
        std::fclose(f);
    }
    linearFree(inbuf);
    linearFree(outbuf);
    std::printf("\x1b[20;0HNAL units %llu, frames %llu\naverage %.2f ms per frame (decode + render)\nworst %.2f ms (frame %llu)\nResults in %s\n",
                static_cast<unsigned long long>(nals), static_cast<unsigned long long>(frames), avg_ms, ticks_to_us(worst_frame) / 1000.0,
                static_cast<unsigned long long>(worst_at), kDir);
    return stop ? 1 : 0;
}

} // namespace

int main() {
    gfxInitDefault();
    consoleInit(GFX_TOP, nullptr);
    std::printf("P3P3DS mvd:STD probe (#198)\nB stops early.\n\n");
    run();
    wait_for_start();
    gfxExit();
    return 0;
}

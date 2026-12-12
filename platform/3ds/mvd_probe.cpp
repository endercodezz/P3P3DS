// p3p_mvd_probe.3dsx (#198): measures the New 3DS hardware H.264 decoder
// (mvd:STD, libctru services/mvd.h) on the opening movie, before the movie
// decoder path is chosen (docs/NEXT_STEPS.md, #19).
//
// One file to copy: the probe reads the movie from the user's ISO, which
// P3P3DS already keeps at sdmc:/p3p3ds/*.iso (profile::kOpeningMovie), and
// splits it with the runtime's PSMF demultiplexer (core/src/hle/mpeg.cpp).
// Every NAL unit goes to mvdstdProcessVideoFrame as in 3ds-examples/mvd
// (3-byte start code included); after each slice that is not answered with
// PARAMSET or INCOMPLETEPROCESSING the picture is rendered as YUYV422.
//
// The result is on the screen: decode times against 33.4 ms per picture and,
// when the FFmpeg reference is present, how many pictures have the same luma.
// The reference (luma.framecrc from tools/movie_reference.py) is built into
// romfs by a local build that has it (P3P_MVD_REFERENCE) or read from
// sdmc:/p3p3ds/mvd_probe/luma.framecrc. Details go to sdmc:/p3p3ds/mvd_probe/:
//   result.csv   frame,nal,nal_type,process_status,render_status,process_us,render_us,
//                luma_even,luma_odd: adler32 seeded with 0 (FFmpeg framecrc) of the
//                bytes 0,2,4,... and 1,3,5,... of the picture: one of them is Y
//   nal_status.csv, summary.txt, frame_NNNN.yuyv (480x272 YUYV422)
// tools/mvd_probe_check.py reads the same files on the PC.
#include <3ds.h>

#include "annexb.hpp"
#include "movie.hpp"
#include "p3p3ds/hle/mpeg.hpp"
#include "p3p3ds/vfs.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace {

constexpr const char *kBase = "sdmc:/p3p3ds/";
constexpr const char *kDir = "sdmc:/p3p3ds/mvd_probe/";
constexpr u32 kWidth = 480, kHeight = 272; // [VERIFIED] both movies (#196)
constexpr u32 kOutSize = kWidth * kHeight * 2;
constexpr std::size_t kMaxNal = 0x100000;
constexpr double kBudgetMs = 1001.0 / 30.0; // 29.97 fps
constexpr unsigned kSavedFrames[] = {0, 100, 1000, 2000};

u64 ticks_to_us(u64 ticks) { return ticks * 1000000ull / SYSCLOCK_ARM11; }

std::string find_iso() {
    std::error_code ec;
    for (const auto &e : std::filesystem::directory_iterator(kBase, ec)) {
        auto ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (e.is_regular_file(ec) && ext == ".iso") return e.path().string();
    }
    return {};
}

std::FILE *open_out(const char *name, const char *mode = "w") {
    char path[96];
    std::snprintf(path, sizeof path, "%s%s", kDir, name);
    return std::fopen(path, mode);
}

// luma.framecrc: the last field of each line is the picture's adler32.
std::vector<u32> load_reference(const char *path) {
    std::vector<u32> sums;
    std::FILE *f = std::fopen(path, "r");
    if (!f) return sums;
    char line[160];
    while (std::fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        if (const char *comma = std::strrchr(line, ',')) sums.push_back(static_cast<u32>(std::strtoul(comma + 1, nullptr, 16)));
    }
    std::fclose(f);
    return sums;
}

struct Decoder {
    u8 *inbuf{}, *outbuf{};
    MVDSTD_Config config{};
    std::FILE *csv{};
    std::map<std::pair<int, u32>, u32> statuses;
    std::vector<u32> even, odd;
    std::vector<double> ms;
    u64 nals = 0, process_total = 0, render_total = 0, frame_process = 0;
    unsigned too_large = 0;
    Result stop = 0;

    // false: stop (MVD error, B or the system asks to close).
    bool feed(const u8 *nal, std::size_t size) {
        if (size > kMaxNal) { ++too_large; return true; }
        const int type = size > 3 ? nal[3] & 0x1F : -1;
        std::memcpy(inbuf, nal, size);
        GSPGPU_FlushDataCache(inbuf, size);
        MVDSTD_ProcessNALUnitOut out{};
        const u64 t0 = svcGetSystemTick();
        const Result r = mvdstdProcessVideoFrame(inbuf, size, 0, &out);
        const u64 t1 = svcGetSystemTick();
        ++nals;
        ++statuses[{type, static_cast<u32>(r)}];
        process_total += t1 - t0;
        frame_process += t1 - t0; // parameter sets, SEI and the slices of one picture
        if (!MVD_CHECKNALUPROC_SUCCESS(r)) {
            std::printf("NAL %llu (type %d, %u bytes): 0x%08lX\n", static_cast<unsigned long long>(nals - 1), type,
                        static_cast<unsigned>(size), static_cast<unsigned long>(r));
            stop = r;
            return false;
        }
        const bool slice = type == 1 || type == 5;
        if (!slice || r == MVD_STATUS_PARAMSET || r == MVD_STATUS_INCOMPLETEPROCESSING) return true;

        const u64 t2 = svcGetSystemTick();
        const Result rr = mvdstdRenderVideoFrame(&config, true);
        const u64 t3 = svcGetSystemTick();
        render_total += t3 - t2;
        GSPGPU_InvalidateDataCache(outbuf, kOutSize);
        const auto frame = static_cast<unsigned>(even.size());
        even.push_back(p3p3ds::annexb::adler32_every_other(outbuf, kOutSize, 0));
        odd.push_back(p3p3ds::annexb::adler32_every_other(outbuf, kOutSize, 1));
        ms.push_back(static_cast<double>(ticks_to_us(frame_process) + ticks_to_us(t3 - t2)) / 1000.0);
        std::fprintf(csv, "%u,%llu,%d,0x%08lX,0x%08lX,%llu,%llu,0x%08lx,0x%08lx\n", frame, static_cast<unsigned long long>(nals - 1), type,
                     static_cast<unsigned long>(r), static_cast<unsigned long>(rr), static_cast<unsigned long long>(ticks_to_us(frame_process)),
                     static_cast<unsigned long long>(ticks_to_us(t3 - t2)), static_cast<unsigned long>(even.back()),
                     static_cast<unsigned long>(odd.back()));
        if (std::find(std::begin(kSavedFrames), std::end(kSavedFrames), frame) != std::end(kSavedFrames)) {
            char name[32];
            std::snprintf(name, sizeof name, "frame_%04u.yuyv", frame);
            if (std::FILE *f = open_out(name, "wb")) { std::fwrite(outbuf, 1, kOutSize, f); std::fclose(f); }
        }
        frame_process = 0;
        if (even.size() % 100 == 0) std::printf("\x1b[12;0Hpictures %u\n", static_cast<unsigned>(even.size()));
        if (rr != MVD_STATUS_OK) {
            std::printf("render 0x%08lX at picture %u\n", static_cast<unsigned long>(rr), frame);
            stop = rr;
            return false;
        }
        hidScanInput();
        if (hidKeysDown() & KEY_B) { std::printf("Stopped with B.\n"); return false; }
        return aptMainLoop();
    }
};

// Pictures equal to the reference, MVD's picture i against reference i - lag.
unsigned matching(const std::vector<u32> &ours, const std::vector<u32> &ref, unsigned lag) {
    unsigned n = 0;
    for (std::size_t i = lag; i < ours.size(); ++i)
        if (i - lag < ref.size() && ours[i] == ref[i - lag]) ++n;
    return n;
}

int run() {
    bool is_new = false;
    APT_CheckNew3DS(&is_new);
    if (!is_new) { std::printf("This probe needs a New 3DS (mvd:STD).\n"); return 1; }
    osSetSpeedupEnable(true);
    mkdir("sdmc:/p3p3ds/mvd_probe", 0777);

    const auto iso_path = find_iso();
    if (iso_path.empty()) { std::printf("No .iso in %s.\nPut your ULUS-10512 image there,\nas for P3P3DS itself.\n", kBase); return 1; }
    p3p3ds::vfs::IsoFileSystem iso(iso_path);
    const auto movie = iso.open(p3p3ds::profile::kOpeningMovie);
    std::vector<u8> header(2048);
    if (!movie || movie->read(0, header.data(), header.size()) != header.size() || std::memcmp(header.data(), "PSMF", 4) != 0) {
        std::printf("%s\nhas no opening movie\n(%s).\n", iso_path.c_str(), p3p3ds::profile::kOpeningMovie);
        return 1;
    }
    auto be32 = [&](std::size_t i) { return (u64{header[i]} << 24) | (u64{header[i + 1]} << 16) | (u64{header[i + 2]} << 8) | header[i + 3]; };
    const u64 stream_at = be32(8), stream_end = std::min<u64>(movie->size(), stream_at + be32(12));

    auto reference = load_reference("romfs:/luma.framecrc");
    const char *reference_from = "built in";
    if (reference.empty()) { reference = load_reference("sdmc:/p3p3ds/mvd_probe/luma.framecrc"); reference_from = "from the SD card"; }
    if (reference.empty()) reference_from = "none: timing only";
    std::printf("ISO: %s\nReference: %s (%u pictures)\n", iso_path.c_str(), reference_from, static_cast<unsigned>(reference.size()));

    std::FILE *summary = open_out("summary.txt");
    Decoder d;
    d.csv = open_out("result.csv");
    if (!summary || !d.csv) { std::printf("Cannot write to %s\n", kDir); return 1; }
    std::fprintf(d.csv, "frame,nal,nal_type,process_status,render_status,process_us,render_us,luma_even,luma_odd\n");
    d.inbuf = static_cast<u8 *>(linearMemAlign(kMaxNal, 0x40));
    d.outbuf = static_cast<u8 *>(linearMemAlign(kOutSize, 0x40));
    if (!d.inbuf || !d.outbuf) { std::printf("Out of linear memory.\n"); return 1; }

    const Result init = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264, MVD_OUTPUT_YUYV422, MVD_DEFAULT_WORKBUF_SIZE, nullptr);
    std::printf("mvdstdInit: 0x%08lX\n", static_cast<unsigned long>(init));
    std::fprintf(summary, "mvdstdInit 0x%08lX\n", static_cast<unsigned long>(init));
    if (R_FAILED(init)) {
        std::printf("mvd:STD is not available to this process.\nTake a photo of this screen.\n");
        std::fclose(summary);
        std::fclose(d.csv);
        return 1;
    }
    mvdstdGenerateDefaultConfig(&d.config, kWidth, kHeight, kWidth, kHeight, nullptr, reinterpret_cast<u32 *>(d.outbuf),
                                reinterpret_cast<u32 *>(d.outbuf));

    // The movie pack by pack through the runtime's demultiplexer; audio is dropped.
    p3p3ds::hle::PsDemuxer demux;
    demux.configure(0, 0);
    std::vector<u8> packet(p3p3ds::hle::mpeg::kPacketSize);
    bool going = true;
    auto drain = [&](bool end_of_stream) {
        while (going) {
            auto au = demux.next_video_au(end_of_stream);
            if (!au) break;
            p3p3ds::annexb::for_each_nal(au->data.data(), au->data.size(), [&](const u8 *nal, std::size_t size) {
                if (going) going = d.feed(nal, size);
            });
        }
        while (demux.next_audio_au(end_of_stream)) {}
        demux.release_packets(true, true);
    };
    const u64 started = svcGetSystemTick();
    for (u64 at = stream_at; going && at < stream_end; at += packet.size()) {
        const auto got = movie->read(at, packet.data(), static_cast<std::size_t>(std::min<u64>(packet.size(), stream_end - at)));
        if (got == 0) break;
        demux.push_packet(std::span<const u8>(packet.data(), got));
        drain(false);
    }
    drain(true);
    const u64 wall = svcGetSystemTick() - started;
    mvdstdExit();
    std::fclose(d.csv);

    // Verdict.
    const auto pictures = static_cast<unsigned>(d.ms.size());
    auto sorted = d.ms;
    std::sort(sorted.begin(), sorted.end());
    double mean = 0;
    for (double t : d.ms) mean += t;
    mean = pictures ? mean / pictures : 0;
    const double p95 = pictures ? sorted[std::min<std::size_t>(pictures - 1, pictures * 95u / 100u)] : 0;
    const double worst = pictures ? sorted.back() : 0;
    const auto over = static_cast<unsigned>(std::count_if(d.ms.begin(), d.ms.end(), [](double t) { return t > kBudgetMs; }));
    unsigned best = 0, best_lag = 0;
    const char *best_lane = "-";
    for (unsigned lag = 0; lag < 4 && !reference.empty(); ++lag) {
        if (const auto m = matching(d.even, reference, lag); m > best) { best = m; best_lag = lag; best_lane = "even"; }
        if (const auto m = matching(d.odd, reference, lag); m > best) { best = m; best_lag = lag; best_lane = "odd"; }
    }
    const bool exact = !reference.empty() && best == reference.size() && best == pictures && best_lag == 0;

    std::fprintf(summary, "iso %s\nreference %s %u\nnal_units %llu\npictures %u\nstopped_on 0x%08lX\nnal_units_over_1MiB %u\n", iso_path.c_str(),
                 reference_from, static_cast<unsigned>(reference.size()), static_cast<unsigned long long>(d.nals), pictures,
                 static_cast<unsigned long>(d.stop), d.too_large);
    std::fprintf(summary, "process_us_total %llu\nrender_us_total %llu\nwall_us %llu\nms_mean %.3f\nms_p95 %.3f\nms_max %.3f\nover_33.4ms %u\n",
                 static_cast<unsigned long long>(ticks_to_us(d.process_total)), static_cast<unsigned long long>(ticks_to_us(d.render_total)),
                 static_cast<unsigned long long>(ticks_to_us(wall)), mean, p95, worst, over);
    std::fprintf(summary, "luma_matching %u lane %s lag %u bit_exact %d\n", best, best_lane, best_lag, exact ? 1 : 0);
    std::fclose(summary);
    if (std::FILE *f = open_out("nal_status.csv")) {
        std::fprintf(f, "nal_type,status,count\n");
        for (const auto &[key, count] : d.statuses)
            std::fprintf(f, "%d,0x%08lX,%lu\n", key.first, static_cast<unsigned long>(key.second), static_cast<unsigned long>(count));
        std::fclose(f);
    }
    linearFree(d.inbuf);
    linearFree(d.outbuf);

    std::printf("\x1b[12;0H\x1b[0J");
    std::printf("Pictures decoded: %u\n", pictures);
    std::printf("Time per picture (decode + render):\n  mean %.2f ms, 95%% %.2f ms, max %.2f ms\n  over 33.4 ms: %u\n", mean, p95, worst, over);
    if (reference.empty())
        std::printf("Picture check: no reference\n");
    else
        std::printf("Same luma as FFmpeg: %u of %u\n  (lane %s, %u late)%s\n", best, static_cast<unsigned>(reference.size()), best_lane,
                    best_lag, exact ? "\n  => BIT-EXACT" : "");
    std::printf("\nDetails: %s\nTake a photo of this screen.\n", kDir);
    return d.stop ? 1 : 0;
}

} // namespace

int main() {
    gfxInitDefault();
    consoleInit(GFX_TOP, nullptr);
    romfsInit();
    std::printf("P3P3DS mvd:STD probe (#198)\nB stops early.\n\n");
    run();
    std::printf("\nPress START to exit.\n");
    while (aptMainLoop()) {
        gspWaitForVBlank();
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
    }
    romfsExit();
    gfxExit();
    return 0;
}

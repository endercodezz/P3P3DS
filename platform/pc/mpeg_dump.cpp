// p3p_mpeg_dump <movie.pmsf> <out dir>: the streams of a PSMF movie as our
// demultiplexer (core/src/hle/mpeg.cpp PsDemuxer) splits them, for checking a
// decoder against a reference decode (tools/movie_reference.py, #196):
//   video.h264    the AVC access units in order (Annex B, as stored)
//   audio.wav     the ATRAC3plus frames in a RIFF WAVE_FORMAT_EXTENSIBLE file
//                 (ATRAC3plus subformat), which FFmpeg decodes
//   aus.csv       stream,index,offset,size,pts,dts of every access unit; the
//                 offset is into video.h264 or into the frames of audio.wav
//   decoded.wav   our ATRAC3plus decode (Atrac3plusAuDecoder, the decoder
//                 sceMpegAtracDecode uses): 16-bit stereo PCM, 2048 samples per AU
// The files hold game data: keep them in .tmp/, never in the repository.
#include "p3p3ds/hle/mpeg.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace {

void put16(Bytes &b, std::uint32_t v) { b.push_back(v & 0xFF); b.push_back((v >> 8) & 0xFF); }
void put32(Bytes &b, std::uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((v >> (8 * i)) & 0xFF); }
void put(Bytes &b, const char *tag) { b.insert(b.end(), tag, tag + 4); }

bool write(const fs::path &path, const Bytes &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

// PSMF ATRAC3plus AU: 8-byte header (0F D0, then byte 2 = 0x24 for mono [INFERRED, PPSSPP
// MediaEngine::getAudioSamples]), then one frame. Every frame of a stream has the same size.
constexpr std::size_t kAuHeader = 8;

// RIFF WAVE_FORMAT_EXTENSIBLE with the ATRAC3plus subformat GUID
// (E923AABF-CB58-4471-A119-FFFA01E4CE62, as Sony .at3 files and FFmpeg's riff.c use).
Bytes atrac3plus_wav(const std::vector<p3p3ds::hle::MpegAccessUnit> &aus, std::uint32_t channels, std::uint32_t frame) {
    static constexpr std::uint8_t kGuid[16] = {0xBF, 0xAA, 0x23, 0xE9, 0x58, 0xCB, 0x71, 0x44,
                                               0xA1, 0x19, 0xFF, 0xFA, 0x01, 0xE4, 0xCE, 0x62};
    constexpr std::uint32_t kRate = 44100, kSamplesPerFrame = 2048;
    Bytes data;
    for (const auto &au : aus)
        if (au.data.size() == frame + kAuHeader) data.insert(data.end(), au.data.begin() + kAuHeader, au.data.end());
    Bytes fmt;
    put16(fmt, 0xFFFE);
    put16(fmt, channels);
    put32(fmt, kRate);
    put32(fmt, frame * kRate / kSamplesPerFrame); // bytes per second
    put16(fmt, frame);                            // block align: one frame
    put16(fmt, 0);                                // bits per sample: compressed
    put16(fmt, 22);                               // extension size
    put16(fmt, kSamplesPerFrame);                 // samples per block
    put32(fmt, channels == 1 ? 0x4 : 0x3);        // channel mask: centre / front left + right
    fmt.insert(fmt.end(), std::begin(kGuid), std::end(kGuid));
    Bytes out;
    put(out, "RIFF");
    put32(out, static_cast<std::uint32_t>(4 + 8 + fmt.size() + 8 + data.size()));
    put(out, "WAVE");
    put(out, "fmt ");
    put32(out, static_cast<std::uint32_t>(fmt.size()));
    out.insert(out.end(), fmt.begin(), fmt.end());
    put(out, "data");
    put32(out, static_cast<std::uint32_t>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// 16-bit stereo PCM at 44.1 kHz.
Bytes pcm_wav(const std::vector<std::int16_t> &samples) {
    constexpr std::uint32_t kRate = 44100, kChannels = 2;
    Bytes out;
    put(out, "RIFF");
    put32(out, static_cast<std::uint32_t>(36 + samples.size() * 2));
    put(out, "WAVE");
    put(out, "fmt ");
    put32(out, 16);
    put16(out, 1);
    put16(out, kChannels);
    put32(out, kRate);
    put32(out, kRate * kChannels * 2);
    put16(out, kChannels * 2);
    put16(out, 16);
    put(out, "data");
    put32(out, static_cast<std::uint32_t>(samples.size() * 2));
    for (const auto s : samples) put16(out, static_cast<std::uint16_t>(s));
    return out;
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <movie.pmsf> <out dir>\n", argv[0]);
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    const Bytes file((std::istreambuf_iterator<char>(in)), {});
    const auto streams = p3p3ds::hle::demux_psmf(file);
    if (!streams) {
        std::fprintf(stderr, "%s: not a PSMF file\n", argv[1]);
        return 1;
    }
    const fs::path out = argv[2];
    std::error_code ec;
    fs::create_directories(out, ec);

    Bytes video;
    std::string csv = "stream,index,offset,size,pts,dts\n";
    auto row = [&](const char *stream, std::size_t i, std::size_t offset, const p3p3ds::hle::MpegAccessUnit &au) {
        csv += std::string(stream) + "," + std::to_string(i) + "," + std::to_string(offset) + "," + std::to_string(au.data.size()) + "," +
               std::to_string(au.pts) + "," + std::to_string(au.dts) + "\n";
    };
    for (std::size_t i = 0; i < streams->video.size(); ++i) {
        row("video", i, video.size(), streams->video[i]);
        video.insert(video.end(), streams->video[i].data.begin(), streams->video[i].data.end());
    }

    std::uint32_t channels = 2, frame = 0;
    if (!streams->audio.empty() && streams->audio[0].data.size() > kAuHeader) {
        const auto &first = streams->audio[0].data;
        channels = first[2] == 0x24 ? 1 : 2;
        frame = static_cast<std::uint32_t>(first.size() - kAuHeader);
    }
    std::size_t skipped = 0, audio_offset = 0;
    for (std::size_t i = 0; i < streams->audio.size(); ++i) {
        row("audio", i, audio_offset, streams->audio[i]);
        if (streams->audio[i].data.size() == frame + kAuHeader) audio_offset += frame;
        else ++skipped;
    }

    bool ok = write(out / "video.h264", video) && write(out / "aus.csv", Bytes(csv.begin(), csv.end()));
    std::size_t undecoded = 0;
    if (frame) {
        p3p3ds::hle::Atrac3plusAuDecoder decoder;
        std::vector<std::int16_t> pcm;
        std::int16_t block[p3p3ds::hle::Atrac3plusAuDecoder::kSamples * 2];
        for (const auto &au : streams->audio) {
            if (!decoder.decode(au.data, block)) ++undecoded;
            pcm.insert(pcm.end(), std::begin(block), std::end(block));
        }
        ok = ok && write(out / "audio.wav", atrac3plus_wav(streams->audio, channels, frame)) &&
             write(out / "decoded.wav", pcm_wav(pcm));
    }
    if (!ok) {
        std::fprintf(stderr, "cannot write to %s\n", out.string().c_str());
        return 1;
    }
    std::printf("video: %zu access units, %zu bytes\n", streams->video.size(), video.size());
    std::printf("audio: %zu access units, %u channel(s), %u-byte frames", streams->audio.size(), channels, frame);
    if (skipped) std::printf(", %zu of another size left out of audio.wav", skipped);
    std::printf("\n");
    if (frame) std::printf("decoded.wav: %zu access units, %zu did not decode (silence)\n", streams->audio.size(), undecoded);
    return 0;
}

// ATRAC3plus decoder module (third_party/atrac3plus, #200) without game data.
// 1. The module's inverse MDCT (src/imdct.cpp): Imdct::half against the same
//    pre/post rotations around a direct DFT, for the two sizes the decoder
//    uses (32: IPQF, 256: subbands), and Imdct::calc against the closed form
//    for 256.
// 2. p3p3ds::atrac3plus::Decoder: rejected parameters, a frame with the start
//    bit set (error, output untouched), a frame holding only the terminator.
// 3. Atrac3plusAuDecoder (core/src/hle/mpeg.cpp): the PSMF AU header.
// The decode of real frames is checked against FFmpeg on the movie by
// tools/movie_reference.py (decoded.wav vs reference.wav).
#include "p3p3ds/hle/mpeg.hpp"
#include "p3p3ds/atrac3plus.hpp"
#include "src/imdct.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

constexpr double kPi = 3.14159265358979323846;

// ff_imdct_half_c (FFmpeg mdct_template.c) with a direct DFT in place of the FFT.
std::vector<double> imdct_half_reference(int nbits, double scale, const std::vector<float> &input) {
    const int n = 1 << nbits, n2 = n / 2, n4 = n / 4, n8 = n / 8;
    const double theta = 1.0 / 8.0 + (scale < 0 ? n4 : 0), s = std::sqrt(std::fabs(scale));
    std::vector<double> tc(n4), ts(n4), zr(n4), zi(n4), out(n2);
    for (int i = 0; i < n4; ++i) {
        const double a = 2 * kPi * (i + theta) / n;
        tc[i] = -std::cos(a) * s;
        ts[i] = -std::sin(a) * s;
    }
    for (int k = 0; k < n4; ++k) {
        const double a = input[n2 - 1 - 2 * k], b = input[2 * k];
        zr[k] = a * tc[k] - b * ts[k];
        zi[k] = a * ts[k] + b * tc[k];
    }
    std::vector<double> fr(n4), fi(n4);
    for (int k = 0; k < n4; ++k)
        for (int j = 0; j < n4; ++j) {
            const double w = 2 * kPi * j * k / n4; // exp(+i w): FFmpeg's FFT with inverse = 1
            fr[k] += zr[j] * std::cos(w) - zi[j] * std::sin(w);
            fi[k] += zr[j] * std::sin(w) + zi[j] * std::cos(w);
        }
    for (int k = 0; k < n8; ++k) {
        const int a = n8 - k - 1, b = n8 + k;
        out[2 * a] = fi[a] * ts[a] - fr[a] * tc[a];
        out[2 * b + 1] = fi[a] * tc[a] + fr[a] * ts[a];
        out[2 * b] = fi[b] * ts[b] - fr[b] * tc[b];
        out[2 * a + 1] = fi[b] * tc[b] + fr[b] * ts[b];
    }
    return out;
}

std::vector<float> test_input(int count) {
    std::vector<float> v(count);
    for (int k = 0; k < count; ++k) v[k] = std::sin(k * 1.7f) + 0.3f * k / count;
    return v;
}

void check_imdct() {
    for (const auto [nbits, scale] : {std::pair{5, 32.0 / 32768.0}, std::pair{8, -1.0}}) {
        const p3p3ds::atrac3plus::Imdct s(nbits, scale);
        const int n = 1 << nbits;
        const auto in = test_input(n / 2);
        std::vector<float> half(n / 2);
        s.half(half.data(), in.data());
        const auto ref = imdct_half_reference(nbits, scale, in);
        double err = 0, peak = 0;
        for (int i = 0; i < n / 2; ++i) {
            err = std::max(err, std::fabs(ref[i] - half[i]));
            peak = std::max(peak, std::fabs(ref[i]));
        }
        CHECK(peak > 0);
        CHECK(err <= peak * 1e-5);
        if (nbits == 8) {
            // out[i] = sum_k in[k] cos(2 pi / N (i + 1/2 + N/4)(k + 1/2)) for scale -1.
            std::vector<float> full(n);
            s.calc(full.data(), in.data());
            double ferr = 0;
            for (int i = 0; i < n; ++i) {
                double acc = 0;
                for (int k = 0; k < n / 2; ++k) acc += in[k] * std::cos(2 * kPi / n * (i + 0.5 + n / 4.0) * (k + 0.5));
                ferr = std::max(ferr, std::fabs(acc - full[i]));
            }
            CHECK(ferr <= peak * 1e-5);
        }
    }
    bool threw = false;
    try { const p3p3ds::atrac3plus::Imdct bad(3, 1.0); } catch (const std::invalid_argument &) { threw = true; }
    CHECK(threw);
}

void check_decoder() {
    using p3p3ds::atrac3plus::Decoder;
    using p3p3ds::atrac3plus::kFrameSamples;
    CHECK(Decoder::create(0, 744) == nullptr);
    CHECK(Decoder::create(2, 0) == nullptr);
    CHECK(Decoder::create(5, 744) == nullptr); // FFmpeg has no 5-channel layout
    CHECK(Decoder::create(9, 744) == nullptr);
    const auto d = Decoder::create(2, 744);
    CHECK(d != nullptr);
    if (d == nullptr) return;
    CHECK(d->channels() == 2);
    std::vector<std::uint8_t> frame(744, 0);
    std::vector<std::int16_t> pcm(kFrameSamples * 2, 0x1234);
    frame[0] = 0x80; // start bit must be 0
    CHECK(d->decode(frame, pcm) < 0);
    CHECK(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t v) { return v == 0x1234; }));
    CHECK(d->decode(frame, std::span(pcm).first(kFrameSamples)) < 0); // output too small
    frame[0] = 0x60; // start bit 0, channel unit id 3: terminator, nothing coded
    CHECK(d->decode(frame, pcm) == 744);
    CHECK(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t v) { return v == 0; }));
    CHECK(d->decode({}, pcm) < 0);
}

void check_au_decoder() {
    using p3p3ds::hle::Atrac3plusAuDecoder;
    Atrac3plusAuDecoder dec;
    std::vector<std::int16_t> pcm(Atrac3plusAuDecoder::kSamples * 2, 7);
    auto run = [&](const std::vector<std::uint8_t> &au) {
        std::fill(pcm.begin(), pcm.end(), std::int16_t{7});
        return dec.decode(au, std::span<std::int16_t, Atrac3plusAuDecoder::kSamples * 2>(pcm.data(), pcm.size()));
    };
    auto silent = [&] { return std::all_of(pcm.begin(), pcm.end(), [](std::int16_t v) { return v == 0; }); };
    // 0F D0 28 5C: channel id 2 (stereo), (0x05C * 8) + 8 = 744-byte frame.
    std::vector<std::uint8_t> au = {0x0F, 0xD0, 0x28, 0x5C, 0, 0, 0, 0};
    au.resize(8 + 744, 0);
    au[8] = 0x60;
    CHECK(run(au) && silent());
    auto bad = au;
    bad[1] = 0xD1;
    CHECK(!run(bad) && silent());
    bad = au;
    bad[2] = 0x00; // channel id 0
    CHECK(!run(bad) && silent());
    bad = au;
    bad.resize(8 + 743); // shorter than the frame size in the header
    CHECK(!run(bad) && silent());
    bad = au;
    bad[8] = 0x80;
    CHECK(!run(bad) && silent());
    CHECK(!run({0x0F, 0xD0}) && silent());
    // Mono (channel id 1) reopens the decoder; both output sides are written.
    auto mono = au;
    mono[2] = 0x24;
    CHECK(run(mono) && silent());
    dec.reset();
    CHECK(run(au) && silent());
}
} // namespace

int main() {
    check_imdct();
    check_decoder();
    check_au_decoder();
    std::cout << (failures ? "FAILED" : "PASS") << " (" << failures << " failures)\n";
    return failures ? 1 : 0;
}

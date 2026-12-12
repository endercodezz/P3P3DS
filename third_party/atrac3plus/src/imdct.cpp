// P3P3DS: part of the ATRAC3plus decoder module (third_party/atrac3plus),
// LGPL-2.1-or-later like the rest of this module: see ../README.md
// and ../COPYING.LGPLv2.1. Written for P3P3DS.

#include "imdct.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace p3p3ds::atrac3plus {

namespace {
// (dre, dim) = (are + i aim) * (bre + i bim), FFmpeg's CMUL.
inline void cmul(float &dre, float &dim, float are, float aim, float bre, float bim) {
    dre = are * bre - aim * bim;
    dim = are * bim + aim * bre;
}
} // namespace

Imdct::Imdct(int bits, double scale) : bits_(bits) {
    if (bits < 4 || bits > 16) throw std::invalid_argument("Imdct: bits out of range");
    const int n = 1 << bits, n4 = n >> 2, fft_bits = bits - 2;
    tcos_.resize(n4);
    tsin_.resize(n4);
    roots_.resize(n4);
    revtab_.resize(n4);
    const double theta = 1.0 / 8.0 + (scale < 0 ? n4 : 0);
    scale = std::sqrt(std::fabs(scale));
    for (int i = 0; i < n4; ++i) {
        const double alpha = 2 * std::numbers::pi * (i + theta) / n;
        tcos_[i] = static_cast<float>(-std::cos(alpha) * scale);
        tsin_[i] = static_cast<float>(-std::sin(alpha) * scale);
    }
    for (int i = 0; i < n4; ++i) {
        const double a = 2 * std::numbers::pi * i / n4;
        roots_[i] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
        unsigned r = 0;
        for (int b = 0; b < fft_bits; ++b) r |= ((static_cast<unsigned>(i) >> b) & 1u) << (fft_bits - 1 - b);
        revtab_[i] = static_cast<unsigned short>(r);
    }
}

// In place, input in bit-reversed order: X[k] = sum_j x[j] exp(+2 pi i j k / n),
// the direction of FFmpeg's FFT initialised with inverse = 1.
void Imdct::fft(std::complex<float> *z) const {
    const int n = 1 << (bits_ - 2);
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len >> 1, step = n / len;
        for (int start = 0; start < n; start += len) {
            for (int k = 0; k < half; ++k) {
                const std::complex<float> w = roots_[k * step];
                std::complex<float> &a = z[start + k], &b = z[start + k + half];
                float tre, tim;
                cmul(tre, tim, b.real(), b.imag(), w.real(), w.imag());
                b = {a.real() - tre, a.imag() - tim};
                a = {a.real() + tre, a.imag() + tim};
            }
        }
    }
}

void Imdct::half(float *output, const float *input) const {
    const int n = 1 << bits_, n2 = n >> 1, n4 = n >> 2, n8 = n >> 3;
    // output holds n4 complex values (re, im interleaved), as in FFmpeg.
    auto *z = reinterpret_cast<std::complex<float> *>(output);
    const float *in1 = input, *in2 = input + n2 - 1;

    // pre rotation
    for (int k = 0; k < n4; ++k) {
        float re, im;
        cmul(re, im, *in2, *in1, tcos_[k], tsin_[k]);
        z[revtab_[k]] = {re, im};
        in1 += 2;
        in2 -= 2;
    }
    fft(z);

    // post rotation + reordering
    for (int k = 0; k < n8; ++k) {
        const int a = n8 - k - 1, b = n8 + k;
        float r0, i0, r1, i1;
        cmul(r0, i1, z[a].imag(), z[a].real(), tsin_[a], tcos_[a]);
        cmul(r1, i0, z[b].imag(), z[b].real(), tsin_[b], tcos_[b]);
        z[a] = {r0, i0};
        z[b] = {r1, i1};
    }
}

void Imdct::calc(float *output, const float *input) const {
    const int n = 1 << bits_, n2 = n >> 1, n4 = n >> 2;
    half(output + n4, input);
    for (int k = 0; k < n4; ++k) {
        output[k] = -output[n2 - k - 1];
        output[n - k - 1] = output[n2 + k];
    }
}

} // namespace p3p3ds::atrac3plus

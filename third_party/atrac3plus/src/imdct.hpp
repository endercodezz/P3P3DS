// P3P3DS: part of the ATRAC3plus decoder module (third_party/atrac3plus),
// LGPL-2.1-or-later like the rest of this module: see ../README.md
// and ../COPYING.LGPLv2.1. Written for P3P3DS.
//
// Inverse MDCT of N = 1 << bits outputs from N/2 inputs, FFmpeg's ff_mdct_init
// with inverse = 1 and ff_imdct_calc / ff_imdct_half (libavcodec/
// mdct_template.c, n5.1.6, LGPL-2.1-or-later, Copyright (c) 2002 Fabrice
// Bellard): the same pre and post rotations around an N/4-point complex FFT,
// which here is a plain radix-2 one instead of FFmpeg's split-radix FFT.
#pragma once

#include <complex>
#include <vector>

namespace p3p3ds::atrac3plus {

class Imdct {
public:
    // bits 4..16; a negative scale moves the rotation phase as in FFmpeg.
    Imdct(int bits, double scale);
    // N outputs.
    void calc(float *output, const float *input) const;
    // The middle N/2 outputs.
    void half(float *output, const float *input) const;

private:
    void fft(std::complex<float> *z) const;
    int bits_;
    std::vector<float> tcos_, tsin_;
    std::vector<std::complex<float>> roots_;
    std::vector<unsigned short> revtab_;
};

} // namespace p3p3ds::atrac3plus

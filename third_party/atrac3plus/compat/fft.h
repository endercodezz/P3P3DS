/*
 * P3P3DS: stand-in for FFmpeg's libavcodec/fft.h: only the inverse MDCT the
 * ATRAC3plus decoder uses (ff_mdct_init with inverse = 1, imdct_calc,
 * imdct_half). Implemented in ../p3p_compat.c (LGPL-2.1-or-later module).
 */
#ifndef P3P_AT3P_FFT_H
#define P3P_AT3P_FFT_H

typedef float FFTSample;

typedef struct FFTComplex {
    FFTSample re, im;
} FFTComplex;

typedef struct FFTContext FFTContext;
struct FFTContext {
    int mdct_bits;      /* the MDCT has N = 1 << mdct_bits outputs */
    FFTSample *tcos;    /* N/4 pre/post rotation cosines */
    FFTSample *tsin;    /* N/4 pre/post rotation sines */
    FFTComplex *roots;  /* N/4 roots of unity of the N/4-point complex FFT */
    unsigned short *revtab; /* bit-reversal permutation of N/4 points */
    void (*imdct_calc)(FFTContext *s, FFTSample *output, const FFTSample *input);
    void (*imdct_half)(FFTContext *s, FFTSample *output, const FFTSample *input);
};

int ff_mdct_init(FFTContext *s, int nbits, int inverse, double scale);
void ff_mdct_end(FFTContext *s);

#endif

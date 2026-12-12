/*
 * P3P3DS: implementations behind the stand-in headers in compat/: logging and
 * memory, the plain C float DSP functions, the sine windows, single-level VLC
 * tables and the inverse MDCT. Part of this LGPL-2.1-or-later module (see
 * README.md). The MDCT pre/post rotation follows FFmpeg's
 * libavcodec/mdct_template.c (n5.1.6, LGPL-2.1-or-later, Copyright (c) 2002
 * Fabrice Bellard); the complex FFT under it is a plain radix-2 one written
 * for P3P3DS instead of FFmpeg's split-radix FFT.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat/fft.h"
#include "compat/get_bits.h"
#include "compat/internal.h"
#include "compat/libavutil/common.h"
#include "compat/libavutil/float_dsp.h"
#include "compat/sinewin.h"

/* ---- logging and memory ---------------------------------------------------- */

void av_log(void *avcl, int level, const char *fmt, ...)
{
    (void)avcl;
    (void)level;
    (void)fmt;
}

void avpriv_report_missing_feature(void *avc, const char *msg, ...)
{
    (void)avc;
    (void)msg;
}

/* 64-byte aligned like FFmpeg's av_malloc: contexts hold DECLARE_ALIGNED(32)
 * arrays. The pointer malloc returned is kept just before the block. */
#define P3P_AT3P_ALIGN 64

void *av_malloc(size_t size)
{
    unsigned char *raw, *p;
    if (size > SIZE_MAX - P3P_AT3P_ALIGN - sizeof(void *))
        return NULL;
    raw = malloc(size + P3P_AT3P_ALIGN + sizeof(void *));
    if (!raw)
        return NULL;
    p = raw + sizeof(void *);
    p += (P3P_AT3P_ALIGN - (uintptr_t)p % P3P_AT3P_ALIGN) % P3P_AT3P_ALIGN;
    memcpy(p - sizeof(void *), &raw, sizeof(void *));
    return p;
}

void *av_mallocz(size_t size)
{
    void *p = av_malloc(size);
    if (p)
        memset(p, 0, size);
    return p;
}

void *av_calloc(size_t nmemb, size_t size)
{
    if (size && nmemb > SIZE_MAX / size)
        return NULL;
    return av_mallocz(nmemb * size);
}

void *av_malloc_array(size_t nmemb, size_t size)
{
    if (size && nmemb > SIZE_MAX / size)
        return NULL;
    return av_malloc(nmemb * size);
}

void av_free(void *ptr)
{
    void *raw;
    if (!ptr)
        return;
    memcpy(&raw, (unsigned char *)ptr - sizeof(void *), sizeof(void *));
    free(raw);
}

void av_freep(void *ptr)
{
    void **p = (void **)ptr;
    av_free(*p);
    *p = NULL;
}

int ff_get_buffer(AVCodecContext *avctx, AVFrame *frame, int flags)
{
    (void)avctx;
    (void)flags;
    return frame->extended_data ? 0 : AVERROR(EINVAL);
}

/* ---- float DSP (libavutil/float_dsp.c, C versions) ------------------------- */

static void vector_fmul_c(float *dst, const float *src0, const float *src1, int len)
{
    for (int i = 0; i < len; i++)
        dst[i] = src0[i] * src1[i];
}

static void vector_fmac_scalar_c(float *dst, const float *src, float mul, int len)
{
    for (int i = 0; i < len; i++)
        dst[i] += src[i] * mul;
}

static void vector_fmul_scalar_c(float *dst, const float *src, float mul, int len)
{
    for (int i = 0; i < len; i++)
        dst[i] = src[i] * mul;
}

static void vector_fmul_reverse_c(float *dst, const float *src0, const float *src1, int len)
{
    src1 += len - 1;
    for (int i = 0; i < len; i++)
        dst[i] = src0[i] * src1[-i];
}

AVFloatDSPContext *avpriv_float_dsp_alloc(int strict)
{
    AVFloatDSPContext *f = av_mallocz(sizeof(*f));
    (void)strict;
    if (!f)
        return NULL;
    f->vector_fmul         = vector_fmul_c;
    f->vector_fmac_scalar  = vector_fmac_scalar_c;
    f->vector_fmul_scalar  = vector_fmul_scalar_c;
    f->vector_fmul_reverse = vector_fmul_reverse_c;
    return f;
}

/* ---- sine windows (libavcodec/sinewin_tablegen.h) -------------------------- */

DECLARE_ALIGNED(32, float, ff_sine_64)[64];
DECLARE_ALIGNED(32, float, ff_sine_128)[128];

static void sine_window_init(float *window, int n)
{
    for (int i = 0; i < n; i++)
        window[i] = sinf((i + 0.5) * (M_PI / (2.0 * n)));
}

void ff_init_ff_sine_windows(int index)
{
    if (index == 6)
        sine_window_init(ff_sine_64, 64);
    else if (index == 7)
        sine_window_init(ff_sine_128, 128);
}

/* ---- VLC tables ------------------------------------------------------------- */

int ff_init_vlc_from_lengths(VLC *vlc, int nb_bits, int nb_codes,
                             const int8_t *lens, int lens_wrap,
                             const void *symbols, int symbols_wrap, int symbols_size,
                             int offset, int flags, void *logctx)
{
    const int size = 1 << nb_bits;
    uint64_t code = 0;
    (void)logctx;

    if (nb_bits <= 0 || nb_bits > 25)
        return AVERROR(EINVAL);
    if (flags & INIT_VLC_USE_NEW_STATIC) {
        if (!vlc->table || vlc->table_allocated < size)
            return AVERROR(EINVAL);
    } else {
        vlc->table = av_malloc_array(size, sizeof(*vlc->table));
        if (!vlc->table)
            return AVERROR(ENOMEM);
        vlc->table_allocated = size;
    }
    vlc->bits = nb_bits;
    vlc->table_size = size;
    for (int i = 0; i < size; i++) {
        vlc->table[i].sym = -1;
        vlc->table[i].len = 0;
    }

    for (int i = 0; i < nb_codes; i++) {
        const int len = lens[i * lens_wrap];
        int sym = i;
        if (len == 0)
            continue;
        if (len < 0 || len > nb_bits || code + (UINT64_C(1) << (32 - len)) > (UINT64_C(1) << 32))
            return AVERROR_INVALIDDATA;
        if (symbols) {
            const uint8_t *p = (const uint8_t *)symbols + i * symbols_wrap;
            if (symbols_size == 1)
                sym = *p;
            else if (symbols_size == 2)
                sym = *(const uint16_t *)p;
            else
                sym = (int)*(const uint32_t *)p;
        }
        sym += offset;
        {
            const uint32_t first = (uint32_t)(code >> (32 - nb_bits));
            const uint32_t count = 1u << (nb_bits - len);
            for (uint32_t j = 0; j < count; j++) {
                vlc->table[first + j].sym = (VLCBaseType)sym;
                vlc->table[first + j].len = (VLCBaseType)len;
            }
        }
        code += UINT64_C(1) << (32 - len);
    }
    return 0;
}

/* ---- inverse MDCT ----------------------------------------------------------- */

#define CMUL(dre, dim, are, aim, bre, bim) do {  \
        (dre) = (are) * (bre) - (aim) * (bim);   \
        (dim) = (are) * (bim) + (aim) * (bre);   \
    } while (0)

/* In-place radix-2 FFT of n points, input already in bit-reversed order:
 * X[k] = sum_j x[j] * exp(+2*pi*i*j*k/n), the direction FFmpeg's FFT uses
 * when it is initialised with inverse = 1. */
static void fft_inverse(const FFTContext *s, FFTComplex *z, int n)
{
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len >> 1, step = n / len;
        for (int start = 0; start < n; start += len) {
            for (int k = 0; k < half; k++) {
                const FFTComplex w = s->roots[k * step];
                FFTComplex *a = &z[start + k], *b = &z[start + k + half];
                FFTSample tre, tim;
                CMUL(tre, tim, b->re, b->im, w.re, w.im);
                b->re = a->re - tre;
                b->im = a->im - tim;
                a->re += tre;
                a->im += tim;
            }
        }
    }
}

/* Middle half of the inverse MDCT: N/2 outputs from N/2 inputs
 * (mdct_template.c, ff_imdct_half_c). */
static void imdct_half(FFTContext *s, FFTSample *output, const FFTSample *input)
{
    const int n = 1 << s->mdct_bits, n2 = n >> 1, n4 = n >> 2, n8 = n >> 3;
    const FFTSample *tcos = s->tcos, *tsin = s->tsin;
    const FFTSample *in1 = input, *in2 = input + n2 - 1;
    FFTComplex *z = (FFTComplex *)output;

    /* pre rotation */
    for (int k = 0; k < n4; k++) {
        const int j = s->revtab[k];
        CMUL(z[j].re, z[j].im, *in2, *in1, tcos[k], tsin[k]);
        in1 += 2;
        in2 -= 2;
    }
    fft_inverse(s, z, n4);

    /* post rotation + reordering */
    for (int k = 0; k < n8; k++) {
        FFTSample r0, i0, r1, i1;
        CMUL(r0, i1, z[n8 - k - 1].im, z[n8 - k - 1].re, tsin[n8 - k - 1], tcos[n8 - k - 1]);
        CMUL(r1, i0, z[n8 + k].im, z[n8 + k].re, tsin[n8 + k], tcos[n8 + k]);
        z[n8 - k - 1].re = r0;
        z[n8 - k - 1].im = i0;
        z[n8 + k].re = r1;
        z[n8 + k].im = i1;
    }
}

/* Full inverse MDCT: N outputs from N/2 inputs (ff_imdct_calc_c). */
static void imdct_calc(FFTContext *s, FFTSample *output, const FFTSample *input)
{
    const int n = 1 << s->mdct_bits, n2 = n >> 1, n4 = n >> 2;

    imdct_half(s, output + n4, input);
    for (int k = 0; k < n4; k++) {
        output[k] = -output[n2 - k - 1];
        output[n - k - 1] = output[n2 + k];
    }
}

void ff_mdct_end(FFTContext *s)
{
    av_freep(&s->tcos);
    av_freep(&s->roots);
    av_freep(&s->revtab);
    s->tsin = NULL;
}

int ff_mdct_init(FFTContext *s, int nbits, int inverse, double scale)
{
    const int n = 1 << nbits, n4 = n >> 2;
    int fft_bits = nbits - 2;
    double theta;

    memset(s, 0, sizeof(*s));
    if (!inverse || nbits < 4 || nbits > 16)
        return -1;
    s->mdct_bits = nbits;
    s->tcos   = av_malloc_array(n / 2, sizeof(FFTSample));
    s->roots  = av_malloc_array(n4, sizeof(FFTComplex));
    s->revtab = av_malloc_array(n4, sizeof(unsigned short));
    if (!s->tcos || !s->roots || !s->revtab) {
        ff_mdct_end(s);
        return -1;
    }
    s->tsin = s->tcos + n4;

    theta = 1.0 / 8.0 + (scale < 0 ? n4 : 0);
    scale = sqrt(fabs(scale));
    for (int i = 0; i < n4; i++) {
        const double alpha = 2 * M_PI * (i + theta) / n;
        s->tcos[i] = (FFTSample)(-cos(alpha) * scale);
        s->tsin[i] = (FFTSample)(-sin(alpha) * scale);
    }
    for (int i = 0; i < n4; i++) {
        const double a = 2 * M_PI * i / n4;
        unsigned r = 0;
        s->roots[i].re = (FFTSample)cos(a);
        s->roots[i].im = (FFTSample)sin(a);
        for (int b = 0; b < fft_bits; b++)
            r |= ((i >> b) & 1u) << (fft_bits - 1 - b);
        s->revtab[i] = (unsigned short)r;
    }
    s->imdct_calc = imdct_calc;
    s->imdct_half = imdct_half;
    return 0;
}

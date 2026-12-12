/*
 * P3P3DS: the parts of FFmpeg's libavutil (common.h, error.h, log.h, mem.h)
 * that the ATRAC3plus decoder in ../ffmpeg uses. Written for P3P3DS; part of
 * this LGPL-2.1-or-later module (see ../../README.md).
 */
#ifndef P3P_AT3P_COMMON_H
#define P3P_AT3P_COMMON_H

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FFMIN(a, b) ((a) > (b) ? (b) : (a))
#define FFMAX(a, b) ((a) > (b) ? (a) : (b))
#define FFABS(a) ((a) >= 0 ? (a) : (-(a)))
#define FFSWAP(type, a, b) do { type SWAP_tmp = b; b = a; a = SWAP_tmp; } while (0)
#define FF_ARRAY_ELEMS(a) (sizeof(a) / sizeof((a)[0]))

#define MKTAG(a, b, c, d) ((a) | ((b) << 8) | ((c) << 16) | ((unsigned)(d) << 24))
#define FFERRTAG(a, b, c, d) (-(int)MKTAG(a, b, c, d))
#define AVERROR(e) (-(e))
#define AVERROR_INVALIDDATA FFERRTAG('I', 'N', 'D', 'A')
#define AVERROR_PATCHWELCOME FFERRTAG('P', 'A', 'W', 'E')

#define AV_LOG_ERROR 16
#define AV_LOG_WARNING 24
#define AV_LOG_DEBUG 48

/* Decoder messages are dropped: the caller sees the error code. */
void av_log(void *avcl, int level, const char *fmt, ...);
void avpriv_report_missing_feature(void *avc, const char *msg, ...);

void *av_malloc(size_t size);
void *av_mallocz(size_t size);
void *av_calloc(size_t nmemb, size_t size);
void *av_malloc_array(size_t nmemb, size_t size);
void av_free(void *ptr);
void av_freep(void *ptr);

static inline int av_clip(int a, int amin, int amax)
{
    return a < amin ? amin : a > amax ? amax : a;
}

/* a modulo 2^p (libavutil/common.h). */
static inline unsigned av_mod_uintp2(unsigned a, unsigned p)
{
    return a & ((1U << p) - 1);
}

/* floor(log2(v)), 0 for v = 0 (libavutil/intmath.h). */
static inline int av_log2(unsigned v)
{
    int n = 0;
    while (v >>= 1)
        n++;
    return n;
}

/* The low `bits` bits of val as a signed number (libavcodec/mathops.h). */
static inline int sign_extend(int val, unsigned bits)
{
    const unsigned shift = 32 - bits;
    union { unsigned u; int s; } v;
    v.u = (unsigned)val << shift;
    return v.s >> shift;
}

#endif

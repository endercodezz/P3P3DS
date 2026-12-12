/*
 * P3P3DS: stand-in for FFmpeg's libavcodec/get_bits.h and vlc.h, written for
 * P3P3DS (LGPL-2.1-or-later module).
 *
 * Big-endian (MSB first) bit reader with FFmpeg's safe-reader behaviour: the
 * position never moves past 8 bits beyond the end, and the caller's buffer
 * carries P3P_AT3P_PADDING zero bytes so reads there return zeros.
 *
 * VLCs: single-level lookup tables only. ATRAC3plus builds every table with
 * nb_bits equal to its longest code (atrac3plus.c, build_canonical_huff) and
 * reads it with max_depth 1, so no subtables are needed.
 */
#ifndef P3P_AT3P_GET_BITS_H
#define P3P_AT3P_GET_BITS_H

#include <stdint.h>

#include "libavutil/common.h"

#define P3P_AT3P_PADDING 64

typedef struct GetBitContext {
    const uint8_t *buffer;
    int index;
    int size_in_bits;
    int size_in_bits_plus8;
} GetBitContext;

static inline int init_get_bits8(GetBitContext *s, const uint8_t *buffer, int byte_size)
{
    if (byte_size < 0 || byte_size > (INT32_MAX >> 3) - 8 || !buffer) {
        s->buffer = NULL;
        s->index = s->size_in_bits = s->size_in_bits_plus8 = 0;
        return AVERROR_INVALIDDATA;
    }
    s->buffer = buffer;
    s->index = 0;
    s->size_in_bits = byte_size * 8;
    s->size_in_bits_plus8 = byte_size * 8 + 8;
    return 0;
}

/* Up to 25 bits, MSB first, without consuming them. */
static inline unsigned int show_bits(const GetBitContext *s, int n)
{
    const uint8_t *p = s->buffer + (s->index >> 3);
    uint32_t v = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    return (v << (s->index & 7)) >> (32 - n);
}

static inline void skip_bits(GetBitContext *s, int n)
{
    s->index += av_clip(n, -s->index, s->size_in_bits_plus8 - s->index);
}

static inline unsigned int get_bits(GetBitContext *s, int n)
{
    unsigned int v = show_bits(s, n);
    skip_bits(s, n);
    return v;
}

static inline unsigned int get_bitsz(GetBitContext *s, int n)
{
    return n ? get_bits(s, n) : 0;
}

static inline unsigned int get_bits1(GetBitContext *s)
{
    return get_bits(s, 1);
}

static inline int get_bits_left(const GetBitContext *s)
{
    return s->size_in_bits - s->index;
}

typedef int16_t VLCBaseType;

typedef struct VLCElem {
    VLCBaseType sym, len;
} VLCElem;

typedef struct VLC {
    int bits;
    VLCElem *table;
    int table_size, table_allocated;
} VLC;

#define INIT_VLC_USE_NEW_STATIC 4

/*
 * Codes are assigned in list order: each one is the previous code plus one
 * at the previous code's length (FFmpeg's ff_init_vlc_from_lengths). Lengths
 * of 0 are skipped; negative lengths are not supported (ATRAC3plus has none).
 */
int ff_init_vlc_from_lengths(VLC *vlc, int nb_bits, int nb_codes,
                             const int8_t *lens, int lens_wrap,
                             const void *symbols, int symbols_wrap, int symbols_size,
                             int offset, int flags, void *logctx);

/* Unused table entries hold sym -1, len 0: an invalid code consumes no bits. */
static inline int get_vlc2(GetBitContext *s, const VLCElem *table, int bits, int max_depth)
{
    const VLCElem *e = &table[show_bits(s, bits)];
    (void)max_depth;
    skip_bits(s, e->len);
    return e->sym;
}

#endif

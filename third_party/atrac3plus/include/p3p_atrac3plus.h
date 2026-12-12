/*
 * P3P3DS: C interface of the ATRAC3plus decoder module (third_party/atrac3plus,
 * LGPL-2.1-or-later; see README.md). The decoder itself is FFmpeg's, by Maxim
 * Poliakovski, unchanged in ffmpeg/.
 */
#ifndef P3P_ATRAC3PLUS_H
#define P3P_ATRAC3PLUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P3P_ATRAC3PLUS_FRAME_SAMPLES 2048

typedef struct P3pAtrac3plus P3pAtrac3plus;

/* channels 1-4, 6-8; block_align is the frame size in bytes. NULL on error.
 * Not thread-safe the first time (static tables): serialise the calls. */
P3pAtrac3plus *p3p_atrac3plus_open(int channels, int block_align);
void p3p_atrac3plus_close(P3pAtrac3plus *dec);

/* Decodes one frame of `size` bytes into P3P_ATRAC3PLUS_FRAME_SAMPLES
 * interleaved S16 samples per channel at `out` (float to S16 as FFmpeg's
 * swresample does: lrintf(x * 32768), clipped). Returns the bytes used, or a
 * negative FFmpeg error code; `out` is then left unchanged. */
int p3p_atrac3plus_decode(P3pAtrac3plus *dec, const uint8_t *data, int size, int16_t *out);

#ifdef __cplusplus
}
#endif

#endif

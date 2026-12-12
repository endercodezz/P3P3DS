/* P3P3DS: stand-in for FFmpeg's libavcodec/sinewin.h, the two windows ATRAC3plus uses (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_SINEWIN_H
#define P3P_AT3P_SINEWIN_H

#include "libavutil/mem_internal.h"

extern DECLARE_ALIGNED(32, float, ff_sine_64)[64];
extern DECLARE_ALIGNED(32, float, ff_sine_128)[128];

/* Fills ff_sine_64 (index 6) or ff_sine_128 (index 7). */
void ff_init_ff_sine_windows(int index);

#endif

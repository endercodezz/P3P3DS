/* P3P3DS: stand-in for FFmpeg's libavutil/avassert.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_AVASSERT_H
#define P3P_AT3P_AVASSERT_H

#include <stdlib.h>

#define av_assert0(cond) do { if (!(cond)) abort(); } while (0)

#endif

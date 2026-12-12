/* P3P3DS: stand-in for FFmpeg's libavcodec/internal.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_INTERNAL_H
#define P3P_AT3P_INTERNAL_H

#include "avcodec.h"

/* The caller supplies the planes; fails when it did not. */
int ff_get_buffer(AVCodecContext *avctx, AVFrame *frame, int flags);

#endif

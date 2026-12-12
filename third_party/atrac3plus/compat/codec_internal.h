/* P3P3DS: stand-in for FFmpeg's libavcodec/codec_internal.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_CODEC_INTERNAL_H
#define P3P_AT3P_CODEC_INTERNAL_H

#include "avcodec.h"

#define FF_CODEC_CAP_INIT_THREADSAFE (1 << 0)
#define FF_CODEC_CAP_INIT_CLEANUP    (1 << 1)
#define NULL_IF_CONFIG_SMALL(x) x

typedef struct FFCodec {
    AVCodec p;
    int caps_internal;
    int priv_data_size;
    int (*init)(AVCodecContext *);
    int (*close)(AVCodecContext *);
    int (*decode)(AVCodecContext *, AVFrame *, int *got_frame_ptr, AVPacket *);
} FFCodec;

#define FF_CODEC_DECODE_CB(func) .decode = (func)

#endif

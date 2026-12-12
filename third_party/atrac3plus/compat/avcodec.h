/*
 * P3P3DS: the parts of FFmpeg's libavcodec/avcodec.h, codec.h and frame.h that
 * the ATRAC3plus decoder in ../ffmpeg uses (LGPL-2.1-or-later module).
 */
#ifndef P3P_AT3P_AVCODEC_H
#define P3P_AT3P_AVCODEC_H

#include <stdint.h>

#include "libavutil/attributes.h"
#include "libavutil/channel_layout.h"
#include "libavutil/common.h"

enum AVSampleFormat { AV_SAMPLE_FMT_NONE = -1, AV_SAMPLE_FMT_FLTP = 8 };
enum AVCodecID { AV_CODEC_ID_NONE, AV_CODEC_ID_ATRAC3P, AV_CODEC_ID_ATRAC3PAL };
enum AVMediaType { AVMEDIA_TYPE_UNKNOWN = -1, AVMEDIA_TYPE_AUDIO = 1 };

#define AV_CODEC_CAP_DR1 (1 << 1)
#define AV_CODEC_FLAG_BITEXACT (1 << 23)

typedef struct AVCodecContext {
    void *priv_data;
    enum AVCodecID codec_id;
    AVChannelLayout ch_layout;
    int block_align;
    int flags;
    int frame_number; /* only in log messages */
    enum AVSampleFormat sample_fmt;
} AVCodecContext;

/* extended_data points at one float plane per channel, owned by the caller. */
typedef struct AVFrame {
    uint8_t **extended_data;
    int nb_samples;
} AVFrame;

typedef struct AVPacket {
    uint8_t *data;
    int size;
} AVPacket;

typedef struct AVCodec {
    const char *name;
    const char *long_name;
    enum AVMediaType type;
    enum AVCodecID id;
    int capabilities;
} AVCodec;

#endif

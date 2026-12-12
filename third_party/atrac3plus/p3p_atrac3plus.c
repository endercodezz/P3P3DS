/*
 * P3P3DS: glue between the C interface in include/p3p_atrac3plus.h and
 * FFmpeg's decoder in ffmpeg/atrac3plusdec.c (LGPL-2.1-or-later module, see
 * README.md).
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "compat/codec_internal.h"
#include "compat/get_bits.h"
#include "ffmpeg/atrac3plus.h"
#include "include/p3p_atrac3plus.h"

extern const FFCodec ff_atrac3p_decoder;

struct P3pAtrac3plus {
    AVCodecContext avctx;
    void *priv;
    int channels;
    float *planes[8];
    uint8_t *packet;
    int packet_size;
};

P3pAtrac3plus *p3p_atrac3plus_open(int channels, int block_align)
{
    P3pAtrac3plus *d;
    if (channels < 1 || channels > 8 || block_align <= 0)
        return NULL;
    d = av_mallocz(sizeof(*d));
    if (!d)
        return NULL;
    d->channels = channels;
    d->priv = av_mallocz((size_t)ff_atrac3p_decoder.priv_data_size);
    d->packet_size = block_align;
    d->packet = av_mallocz((size_t)block_align + P3P_AT3P_PADDING);
    for (int ch = 0; ch < channels; ch++)
        d->planes[ch] = av_mallocz(ATRAC3P_FRAME_SAMPLES * sizeof(float));
    d->avctx.priv_data = d->priv;
    d->avctx.codec_id = AV_CODEC_ID_ATRAC3P;
    d->avctx.ch_layout.nb_channels = channels;
    d->avctx.block_align = block_align;
    if (!d->priv || !d->packet || !d->planes[channels - 1] || ff_atrac3p_decoder.init(&d->avctx) < 0) {
        p3p_atrac3plus_close(d);
        return NULL;
    }
    return d;
}

void p3p_atrac3plus_close(P3pAtrac3plus *d)
{
    if (!d)
        return;
    if (d->priv)
        ff_atrac3p_decoder.close(&d->avctx); /* FF_CODEC_CAP_INIT_CLEANUP: safe after a failed init */
    av_free(d->priv);
    av_free(d->packet);
    for (int ch = 0; ch < 8; ch++)
        av_free(d->planes[ch]);
    av_free(d);
}

static int16_t to_s16(float x)
{
    const long v = lrintf(x * 32768.0f);
    return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
}

int p3p_atrac3plus_decode(P3pAtrac3plus *d, const uint8_t *data, int size, int16_t *out)
{
    AVFrame frame;
    AVPacket pkt;
    int got = 0, ret;
    if (!d || !data || size <= 0 || !out)
        return AVERROR(EINVAL);
    if (size > d->packet_size) {
        uint8_t *p = av_mallocz((size_t)size + P3P_AT3P_PADDING);
        if (!p)
            return AVERROR(ENOMEM);
        av_free(d->packet);
        d->packet = p;
        d->packet_size = size;
    }
    memcpy(d->packet, data, (size_t)size);
    memset(d->packet + size, 0, P3P_AT3P_PADDING);
    frame.extended_data = (uint8_t **)d->planes;
    frame.nb_samples = 0;
    pkt.data = d->packet;
    pkt.size = size;
    ret = ff_atrac3p_decoder.decode(&d->avctx, &frame, &got, &pkt);
    if (ret < 0)
        return ret;
    for (int i = 0; i < ATRAC3P_FRAME_SAMPLES; i++)
        for (int ch = 0; ch < d->channels; ch++)
            out[i * d->channels + ch] = to_s16(d->planes[ch][i]);
    return ret;
}

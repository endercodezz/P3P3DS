/* P3P3DS: stand-in for FFmpeg's libavutil/channel_layout.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_CHANNEL_LAYOUT_H
#define P3P_AT3P_CHANNEL_LAYOUT_H

#include <stdint.h>
#include <string.h>

typedef struct AVChannelLayout {
    int order;
    int nb_channels;
    uint64_t mask;
} AVChannelLayout;

/* Only the channel count matters here; masks follow FFmpeg's values. */
#define AV_CHANNEL_LAYOUT_MASK(nb, m) { 1, (nb), (m) }
#define AV_CHANNEL_LAYOUT_MONO          AV_CHANNEL_LAYOUT_MASK(1, 0x4ULL)
#define AV_CHANNEL_LAYOUT_STEREO        AV_CHANNEL_LAYOUT_MASK(2, 0x3ULL)
#define AV_CHANNEL_LAYOUT_SURROUND      AV_CHANNEL_LAYOUT_MASK(3, 0x7ULL)
#define AV_CHANNEL_LAYOUT_4POINT0       AV_CHANNEL_LAYOUT_MASK(4, 0x107ULL)
#define AV_CHANNEL_LAYOUT_5POINT1_BACK  AV_CHANNEL_LAYOUT_MASK(6, 0x3FULL)
#define AV_CHANNEL_LAYOUT_6POINT1_BACK  AV_CHANNEL_LAYOUT_MASK(7, 0x13FULL)
#define AV_CHANNEL_LAYOUT_7POINT1       AV_CHANNEL_LAYOUT_MASK(8, 0x63FULL)

static inline void av_channel_layout_uninit(AVChannelLayout *layout)
{
    memset(layout, 0, sizeof(*layout));
}

#endif

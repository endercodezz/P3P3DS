/* P3P3DS: stand-in for FFmpeg's libavutil/attributes.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_ATTRIBUTES_H
#define P3P_AT3P_ATTRIBUTES_H

#define av_cold
#if defined(__GNUC__) || defined(__clang__)
#define av_always_inline inline __attribute__((always_inline))
#define av_unused __attribute__((unused))
#else
#define av_always_inline inline
#define av_unused
#endif
#define av_const

#endif

/* P3P3DS: stand-in for FFmpeg's libavutil/mem_internal.h (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_MEM_INTERNAL_H
#define P3P_AT3P_MEM_INTERNAL_H

#include "common.h"

#if defined(__GNUC__) || defined(__clang__)
#define DECLARE_ALIGNED(n, t, v) t __attribute__((aligned(n))) v
#elif defined(_MSC_VER)
#define DECLARE_ALIGNED(n, t, v) __declspec(align(n)) t v
#else
#define DECLARE_ALIGNED(n, t, v) t v
#endif

/* LOCAL_ALIGNED(32, float, x, [16]) declares an aligned local array. */
#define LOCAL_ALIGNED(a, t, v, s) DECLARE_ALIGNED(a, t, v) s
#define LOCAL_ALIGNED_16(t, v, s) LOCAL_ALIGNED(16, t, v, s)
#define LOCAL_ALIGNED_32(t, v, s) LOCAL_ALIGNED(32, t, v, s)

#endif

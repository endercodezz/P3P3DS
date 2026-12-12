/*
 * P3P3DS: stand-in for FFmpeg's libavutil/thread.h (LGPL-2.1-or-later module).
 * One-time initialisation without a thread library: p3p_atrac3plus.c runs the
 * static initialisers under its own lock before any decoder is created, so the
 * calls the decoder makes later only see a set flag.
 */
#ifndef P3P_AT3P_THREAD_H
#define P3P_AT3P_THREAD_H

typedef int AVOnce;
#define AV_ONCE_INIT 0

static inline int ff_thread_once(AVOnce *control, void (*routine)(void))
{
    if (!*control) {
        *control = 1;
        routine();
    }
    return 0;
}

#endif

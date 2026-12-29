/* ui/smooth.h - the same Smooth playback steps at Home and over a stream. */
#ifndef HOTARU_SMOOTH_H
#define HOTARU_SMOOTH_H

#include "../config/config.h"

static const int g_smooth_ms[] = { 0, 100, 150, 200, SMOOTH_AUTO };
enum { SMOOTH_COUNT = sizeof(g_smooth_ms) / sizeof(g_smooth_ms[0]) };

/* Numeric limits in existing config files still round down to the nearest preset. */
static inline int smooth_index(int ms) {
    if (ms == SMOOTH_AUTO) return SMOOTH_COUNT - 1;
    int best = 0;
    for (int i = 1; i < SMOOTH_COUNT - 1; i++)
        if (ms >= g_smooth_ms[i]) best = i;
    return best;
}

#endif

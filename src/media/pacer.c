/* media/pacer.c - even playout for frames that arrive in bursts (see pacer.h). */
#include "pacer.h"

#include <string.h>

void pacer_reset(pacer_t *p) { memset(p, 0, sizeof(*p)); }

double pacer_schedule(pacer_t *p, double arrival_ms, double interval_ms, double max_ms) {
    if (p->target_ms > 0) { /* leaving Auto: keep the cadence, start a fresh measurement */
        p->target_ms = 0;
        p->win_ms = p->adjust_ms = 0;
    }
    if (p->next_ms <= 0) {
        p->next_ms = arrival_ms + max_ms;
    } else {
        p->next_ms += interval_ms + p->adjust_ms;
        if (p->next_ms < arrival_ms) { /* a stall longer than the delay: start over with all of it */
            p->next_ms = arrival_ms + max_ms;
            p->adjust_ms = 0;
            p->win_ms = 0;
            p->restarts++;
        } else if (p->next_ms > arrival_ms + max_ms) { /* never hold a frame longer than asked */
            p->next_ms = arrival_ms + max_ms;
        }
    }
    double lead = p->next_ms - arrival_ms;
    if (p->win_ms <= 0 || lead < p->win_min) p->win_min = lead;
    p->delay_ms = p->delay_ms > 0 ? p->delay_ms * 0.95 + lead * 0.05 : lead;
    p->win_ms += interval_ms;
    if (p->win_ms >= PACER_WINDOW_MS) {
        /* spend the spare lead (or win some back) over the next window, within PACER_MAX_SPEED */
        double frames = PACER_WINDOW_MS / interval_ms;
        double adj = (PACER_MARGIN_MS - p->win_min) / frames;
        double lim = interval_ms * PACER_MAX_SPEED;
        p->adjust_ms = adj < -lim ? -lim : adj > lim ? lim : adj;
        p->win_ms = 0;
    }
    return p->next_ms;
}

#define AUTO_START_MS  150.0
#define AUTO_MAX_MS    200.0
#define AUTO_WINDOW_MS 500.0
#define AUTO_DECAY_MS  5.0

/* The span of arrival offsets measures how much of a burst we need to cover. Move the
 * source clock to the earliest arrival each window so 59.94 fps does not look like a stall.
 * Grow the target at once, but forget an isolated spike a little at a time. */
static void track_arrivals(pacer_t *p, double offset, double interval_ms) {
    if (!p->win_ms || offset < p->low_ms) p->low_ms = offset;
    if (!p->win_ms || offset > p->high_ms) p->high_ms = offset;
    p->win_ms += interval_ms;
    if (p->win_ms + 0.01 < AUTO_WINDOW_MS) return;

    p->source_ms += p->low_ms;
    double needed = p->high_ms - p->low_ms + PACER_MARGIN_MS + interval_ms;
    p->target_ms -= AUTO_DECAY_MS;
    if (needed > p->target_ms) p->target_ms = needed;
    if (p->target_ms > AUTO_MAX_MS) p->target_ms = AUTO_MAX_MS;

    double rate = (p->target_ms - (p->next_ms - p->source_ms)) / p->win_ms;
    if (rate > PACER_MAX_SPEED) rate = PACER_MAX_SPEED;
    if (rate < -PACER_MAX_SPEED) rate = -PACER_MAX_SPEED;
    p->adjust_ms = interval_ms * rate;
    p->win_ms = 0;
}

double pacer_auto(pacer_t *p, double arrival_ms, double interval_ms) {
    if (p->target_ms <= 0) {
        p->target_ms = AUTO_START_MS;
        p->last_ms = arrival_ms;
        p->source_ms = arrival_ms - interval_ms;
        p->win_ms = p->adjust_ms = p->batch_ms = 0;
        if (p->next_ms <= 0) {
            p->delay_ms = p->target_ms;
            p->next_ms = arrival_ms + p->target_ms - interval_ms;
        }
    }
    p->source_ms += interval_ms;
    double offset = arrival_ms - p->source_ms;
    double gap = arrival_ms - p->last_ms;
    if (gap > interval_ms / 2) {
        p->batch_ms = 0;
        if (p->next_ms == p->last_ms && gap < interval_ms * 1.5) {
            /* A miss followed by normal arrivals, not a batch: the timeline moved. */
            p->source_ms = arrival_ms;
            p->adjust_ms = interval_ms * PACER_MAX_SPEED;
            p->win_ms = p->delay_ms = offset = 0;
        }
    }
    /* A long silence may be an outage with no backlog. Allow the initial delay
     * to fill normally before compressing the tail of such a batch. */
    double keep = p->batch_ms > AUTO_WINDOW_MS ? AUTO_START_MS : 0;
    double step = interval_ms + p->adjust_ms;
    if (p->batch_ms > AUTO_MAX_MS && p->next_ms + step - arrival_ms > keep)
        step = interval_ms * (AUTO_MAX_MS - keep) / (p->batch_ms - keep);
    p->next_ms += step;
    if (p->next_ms < arrival_ms) {
        /* Send the first frame now. Spread an oversized batch across the available
         * delay instead of pinning its tail to a single deadline. */
        p->restarts++;
        p->next_ms = arrival_ms;
        p->batch_ms = offset;
        if (offset > AUTO_WINDOW_MS && gap > AUTO_WINDOW_MS) {
            /* A tracking window went missing. Re-anchor at the first new arrival. */
            p->source_ms = arrival_ms;
            p->win_ms = p->delay_ms = offset = 0;
            p->adjust_ms = interval_ms * PACER_MAX_SPEED;
        }
    }
    if (p->next_ms > arrival_ms + AUTO_MAX_MS) p->next_ms = arrival_ms + AUTO_MAX_MS;
    p->last_ms = arrival_ms;
    p->delay_ms += (p->next_ms - arrival_ms - p->delay_ms) * 0.05;
    track_arrivals(p, offset, interval_ms);
    return p->next_ms;
}

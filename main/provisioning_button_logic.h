#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Decision logic of the provisioning input (GPIO16, active LOW, internal pull-up) - 1.3.0 long-press toggle.
 * Pure C, no hardware access, so it is unit tested on a host (main/test/host/test_button_logic.c).
 * Time is a monotonic microsecond clock (esp_timer_get_time()); never loop counts.
 *
 *   IDLE      --LOW seen-->                          DEBOUNCE   (hold timer starts at the first LOW sample)
 *   DEBOUNCE  --still LOW after debounce-->          HOLDING    (HIGH before that: glitch, back to IDLE)
 *   HOLDING   --LOW continuously for hold_us-->      TRIGGERED  (ONE action; needs AirNgin RUNNING)
 *   HOLDING   --HIGH stable for debounce-->          IDLE       (hold interrupted, timer discarded)
 *   TRIGGERED --HIGH stable for debounce-->          IDLE       (re-armed)
 *
 * A short press does nothing. Holding longer than hold_us does not repeat the action. A pin that is already LOW
 * at boot (also after the provisioning restart) is just the start of a hold: the full hold time is required.
 * Which action runs (request vs cancel) is decided by the caller at trigger time from the public status.
 */
#define PB_DEFAULT_HOLD_US     10000000LL
#define PB_DEFAULT_DEBOUNCE_US 50000LL
#define PB_US_PER_SEC          1000000LL

typedef enum { PB_IDLE = 0, PB_DEBOUNCE, PB_HOLDING, PB_TRIGGERED } pb_phase_t;

typedef struct {
    int64_t hold_us;
    int64_t debounce_us;
} pb_cfg_t;

typedef struct {
    pb_phase_t phase;
    int64_t hold_start_us;     /* first LOW sample of the current hold */
    int64_t high_since_us;     /* start of the current HIGH run (valid when high_run) */
    bool high_run;
    int32_t last_progress_s;
} pb_t;

typedef struct {
    bool hold_started;         /* LOW confirmed (debounced): a hold began */
    int32_t progress_s;        /* >0: whole seconds held, once per second, below the trigger */
    bool trigger;              /* the hold reached hold_us: run the action exactly now */
    bool hold_interrupted;     /* HIGH long enough to discard an unfinished hold */
    bool rearmed;              /* stable HIGH after a trigger */
} pb_out_t;

static inline pb_cfg_t pb_cfg_make(int64_t hold_ms, int64_t debounce_ms)
{
    pb_cfg_t c = { hold_ms * 1000LL, debounce_ms * 1000LL };
    return c;
}

static inline void pb_step(pb_t *b, const pb_cfg_t *cfg, int level, bool airngin_running, int64_t now_us, pb_out_t *out)
{
    out->hold_started = out->trigger = out->hold_interrupted = out->rearmed = false;
    out->progress_s = 0;

    /* a HIGH run only counts once it has lasted the debounce time */
    bool high_stable = false;
    if (level != 0) {
        if (!b->high_run) { b->high_run = true; b->high_since_us = now_us; }
        high_stable = (now_us - b->high_since_us) >= cfg->debounce_us;
    } else {
        b->high_run = false;
    }

    switch (b->phase) {
    case PB_IDLE:
        if (level == 0) {
            b->phase = PB_DEBOUNCE;
            b->hold_start_us = now_us;
            b->last_progress_s = 0;
        }
        break;
    case PB_DEBOUNCE:
        if (level != 0) {
            b->phase = PB_IDLE;                       /* contact bounce / glitch shorter than the debounce */
        } else if (now_us - b->hold_start_us >= cfg->debounce_us) {
            b->phase = PB_HOLDING;
            out->hold_started = true;
        }
        break;
    case PB_HOLDING:
        if (high_stable) {
            b->phase = PB_IDLE;
            out->hold_interrupted = true;
            break;
        }
        if (level == 0) {
            const int64_t held = now_us - b->hold_start_us;
            if (held >= cfg->hold_us) {
                if (airngin_running) {                /* otherwise keep holding; fires once AirNgin is RUNNING */
                    b->phase = PB_TRIGGERED;
                    out->trigger = true;
                }
            } else {
                const int32_t s = (int32_t)(held / PB_US_PER_SEC);
                if (s > b->last_progress_s) { b->last_progress_s = s; out->progress_s = s; }
            }
        }
        break;
    case PB_TRIGGERED:
        if (high_stable) {
            b->phase = PB_IDLE;
            out->rearmed = true;
        }
        break;
    }
}

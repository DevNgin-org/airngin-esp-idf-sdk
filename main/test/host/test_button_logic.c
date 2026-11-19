#include "provisioning_button_logic.h"
#include <assert.h>
#include <stdio.h>

#define MS 1000LL
static pb_t b;
static pb_cfg_t cfg;
static int triggers, starts, interrupts, rearms, progress_calls, last_progress;
static int64_t now;       /* fake monotonic clock */
static bool running = true;

/* sample every 20 ms for `ms` milliseconds at a constant level */
static void run(int level, int ms)
{
    for (int t = 0; t < ms; t += 20) {
        pb_out_t o;
        pb_step(&b, &cfg, level, running, now, &o);
        triggers += o.trigger; starts += o.hold_started; interrupts += o.hold_interrupted; rearms += o.rearmed;
        if (o.progress_s) { progress_calls++; last_progress = o.progress_s; }
        now += 20 * MS;
    }
}
static void reset(void)
{
    b = (pb_t){ .phase = PB_IDLE };
    cfg = pb_cfg_make(10000, 50);
    triggers = starts = interrupts = rearms = progress_calls = last_progress = 0;
    now = 5000 * MS; running = true;
}

int main(void)
{
    /* idle and released: nothing */
    reset(); run(1, 5000); assert(triggers == 0 && starts == 0);

    /* short press does nothing */
    reset(); run(0, 300); run(1, 500); assert(triggers == 0 && b.phase == PB_IDLE);

    /* 9.9 s then HIGH: no action */
    reset(); run(0, 9900); run(1, 500);
    assert(triggers == 0 && interrupts == 1 && b.phase == PB_IDLE);

    /* >= 10 s: exactly one action; the action is NOT repeated while still held (30 s) */
    reset(); run(0, 10100); assert(triggers == 1 && b.phase == PB_TRIGGERED);
    run(0, 20000); assert(triggers == 1);
    run(1, 20); assert(rearms == 0);                           /* not re-armed until HIGH is stable */
    run(1, 200); assert(rearms == 1 && b.phase == PB_IDLE);

    /* releasing after the trigger changes nothing: no further action, no cancel */
    assert(triggers == 1);

    /* release then second hold: second action (the caller turns enter -> exit by status) */
    run(0, 10100); assert(triggers == 2);
    run(1, 200); assert(rearms == 2);

    /* HIGH glitch shorter than the debounce does not reset a running hold */
    reset(); run(0, 5000); run(1, 20); run(0, 5200);
    assert(triggers == 1 && interrupts == 0);

    /* interrupted: 6 s, HIGH 100 ms, 6 s -> no action (timer restarted) */
    reset(); run(0, 6000); run(1, 100); run(0, 6000);
    assert(triggers == 0 && interrupts == 1);
    run(0, 4200); assert(triggers == 1);                       /* the SECOND hold reaches 10 s on its own */

    /* boot with GPIO already LOW (also after a provisioning restart): needs the full 10 s */
    reset(); run(0, 9900); assert(triggers == 0 && b.phase == PB_HOLDING);
    run(0, 200); assert(triggers == 1);

    /* AirNgin not RUNNING at 10 s: keep holding, act once RUNNING, never twice */
    reset(); running = false; run(0, 12000); assert(triggers == 0 && b.phase == PB_HOLDING);
    running = true; run(0, 100); assert(triggers == 1); run(0, 5000); assert(triggers == 1);

    /* contact bounce at the start is ignored */
    reset(); run(0, 20); run(1, 20); run(0, 20); run(1, 200); assert(triggers == 0 && starts == 0 && b.phase == PB_IDLE);

    /* progress is reported once per second below the trigger */
    reset(); run(0, 9500); assert(progress_calls == 9 && last_progress == 9 && starts == 1);

    /* monotonic time, not loop counts: slow sampling (500 ms) still triggers at 10 s of elapsed time */
    reset();
    for (int t = 0; t < 9500; t += 500) { pb_out_t o; pb_step(&b, &cfg, 0, true, now, &o); now += 500 * MS; assert(!o.trigger); }
    for (int t = 0; t < 1000; t += 500) { pb_out_t o; pb_step(&b, &cfg, 0, true, now, &o); triggers += o.trigger; now += 500 * MS; }
    assert(triggers == 1);

    puts("button logic tests passed");
    return 0;
}

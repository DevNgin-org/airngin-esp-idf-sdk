/* Owner-task provisioning decisions (airngin_prov_fsm.h) against fake side effects. */
#include "airngin_prov_fsm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int calls[8];            /* indexed by op */
    esp_err_t stop_mqtt_r, open_r, close_r, resume_r;
    airngin_event_t ev[16]; int nev;
    char order[64];          /* call order, one letter per op */
    bool profile_touched;    /* would be set by a save; open/close/resume never do it */
} fake_t;
enum { O_STOP, O_OPEN, O_CLOSE, O_RESUME };

static esp_err_t f_stop(void *c) { fake_t *f = c; f->calls[O_STOP]++; strcat(f->order, "s"); return f->stop_mqtt_r; }
static esp_err_t f_open(void *c) { fake_t *f = c; f->calls[O_OPEN]++; strcat(f->order, "o"); return f->open_r; }
static esp_err_t f_close(void *c) { fake_t *f = c; f->calls[O_CLOSE]++; strcat(f->order, "c"); return f->close_r; }
static esp_err_t f_resume(void *c, int64_t n) { (void)n; fake_t *f = c; f->calls[O_RESUME]++; strcat(f->order, "r"); return f->resume_r; }
static void f_emit(void *c, airngin_event_t e, esp_err_t err) { fake_t *f = c; (void)err; if (f->nev < 16) f->ev[f->nev++] = e; }
static const airngin_prov_ops_t OPS = { f_stop, f_open, f_close, f_resume, f_emit };

static int count_ev(const fake_t *f, airngin_event_t e) { int n = 0; for (int i = 0; i < f->nev; i++) n += f->ev[i] == e; return n; }

static airngin_prov_in_t base_in(int64_t now)
{
    airngin_prov_in_t in = { .now_us = now, .has_profile = true };
    return in;
}

int main(void)
{
    fake_t f; airngin_prov_fsm_t fsm; airngin_prov_in_t in; airngin_prov_out_t out;
#define RESET() do { memset(&f, 0, sizeof(f)); memset(&fsm, 0, sizeof(fsm)); } while (0)

    /* manual request, running with a working station session: MQTT stopped BEFORE the radio changes */
    RESET(); in = base_in(1000); in.manual_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(!strcmp(f.order, "so") && out.clear_manual_request);
    assert(f.nev == 1 && f.ev[0] == AIRNGIN_EVENT_PROVISIONING_STARTED && fsm.resume_after_panel);

    /* multiple requests: while the panel is open they coalesce (no second open, no session extension) */
    f.order[0] = 0; in = base_in(2000); in.manual_request = true; in.panel_open = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.order[0] == 0 && out.clear_manual_request && f.calls[O_OPEN] == 1);

    /* timeout without a new profile: panel closed, station mode RESUMED with the stored profile,
     * events TIMEOUT then STOPPED (never SUCCESS); nothing touches the stored profile */
    f.nev = 0; in = base_in(3000); in.panel_open = true; in.session_expired = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.nev == 2 && f.ev[0] == AIRNGIN_EVENT_PROVISIONING_TIMEOUT && f.ev[1] == AIRNGIN_EVENT_PROVISIONING_STOPPED);
    assert(f.calls[O_CLOSE] == 1 && f.calls[O_RESUME] == 1 && !f.profile_touched && !fsm.resume_pending);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_SUCCESS) == 0);
    in = base_in(4000); airngin_prov_step(&fsm, &in, &out, &OPS, &f);        /* no duplicates later */
    assert(f.nev == 2 && f.calls[O_CLOSE] == 1 && f.calls[O_RESUME] == 1);

    /* resume failure is retried (device never left permanently idle) */
    RESET(); f.resume_r = ESP_FAIL; fsm.resume_pending = true; fsm.resume_retry_at = 0;
    in = base_in(10); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_RESUME] == 1 && fsm.resume_pending);
    in = base_in(10 + AIRNGIN_PROV_RESUME_RETRY_US - 1); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_RESUME] == 1);                                           /* waits for the retry interval */
    f.resume_r = ESP_OK; in = base_in(10 + AIRNGIN_PROV_RESUME_RETRY_US); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_RESUME] == 2 && !fsm.resume_pending);

    /* MQTT connected during the request but it cannot be stopped: radio untouched, retried later */
    RESET(); f.stop_mqtt_r = ESP_FAIL; in = base_in(100); in.manual_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(!strcmp(f.order, "s") && !out.clear_manual_request && f.calls[O_OPEN] == 0);
    in = base_in(100 + AIRNGIN_PROV_MANUAL_RETRY_US - 1); in.manual_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); assert(f.calls[O_STOP] == 1);   /* rate limited */
    f.stop_mqtt_r = ESP_OK; in = base_in(100 + AIRNGIN_PROV_MANUAL_RETRY_US); in.manual_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_STOP] == 2 && f.calls[O_OPEN] == 1 && out.clear_manual_request);

    /* panel cannot be opened: FAILED event, station mode restored (resumable), request consumed */
    RESET(); f.open_r = ESP_FAIL; in = base_in(500); in.manual_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_FAILED) == 1 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_STARTED) == 0);
    assert(out.clear_manual_request && fsm.resume_pending);
    in = base_in(501); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_RESUME] == 1 && !fsm.resume_pending);

    /* no valid profile / credential recovery: panel (re)opened, nothing to resume after its timeout */
    RESET(); in = base_in(10); in.manual_request = true; in.has_profile = false;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_OPEN] == 1 && !fsm.resume_after_panel);
    in = base_in(20); in.panel_open = true; in.session_expired = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_RESUME] == 0 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_TIMEOUT) == 1);
    RESET(); in = base_in(10); in.manual_request = true; in.recovery = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); assert(!fsm.resume_after_panel && f.calls[O_OPEN] == 1);

    /* not applicable while a restart is pending or a recovery panel is about to open: coalesced */
    RESET(); in = base_in(10); in.manual_request = true; in.restart_pending = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); assert(out.clear_manual_request && f.calls[O_STOP] == 0);
    RESET(); in = base_in(10); in.manual_request = true; in.marking = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); assert(out.clear_manual_request && f.calls[O_STOP] == 0);

    /* a close that fails is retried until it works; TIMEOUT is emitted exactly once */
    RESET(); f.close_r = ESP_FAIL; in = base_in(10); in.panel_open = true; in.session_expired = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.nev == 0 && f.calls[O_CLOSE] == 2 && fsm.expiry_pending);
    f.close_r = ESP_OK; in.session_expired = false; airngin_prov_step(&fsm, &in, &out, &OPS, &f);   /* latched */
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_TIMEOUT) == 1);

    /* new profile success path: SUCCESS exactly once; timeout is suppressed while the restart runs;
     * the panel is not closed as a TIMEOUT (restart owns it) and no STOPPED is emitted */
    RESET(); in = base_in(10); in.panel_open = true; in.provisioned_bit = true; in.restart_pending = true; in.session_expired = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.nev == 1 && f.ev[0] == AIRNGIN_EVENT_PROVISIONING_SUCCESS && f.calls[O_CLOSE] == 0);

    /* ordering of a full manual cycle: STARTED < TIMEOUT < STOPPED */
    RESET(); in = base_in(1); in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(2); in.panel_open = true; in.session_expired = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.nev == 3 && f.ev[0] == AIRNGIN_EVENT_PROVISIONING_STARTED && f.ev[1] == AIRNGIN_EVENT_PROVISIONING_TIMEOUT &&
           f.ev[2] == AIRNGIN_EVENT_PROVISIONING_STOPPED);

    /* ================= 1.3.0 manual cancel ================= */
    /* stored profile: CANCELLED then STOPPED (never TIMEOUT/SUCCESS), close once, STA resume once */
    RESET(); in = base_in(1); in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(2); in.panel_open = true; in.cancel_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.nev == 3 && f.ev[1] == AIRNGIN_EVENT_PROVISIONING_CANCELLED &&
           f.ev[2] == AIRNGIN_EVENT_PROVISIONING_STOPPED);
    assert(f.calls[O_CLOSE] == 1 && f.calls[O_RESUME] == 1 && !fsm.cancel_pending && !f.profile_touched);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_TIMEOUT) == 0 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_SUCCESS) == 0);
    in = base_in(3); airngin_prov_step(&fsm, &in, &out, &OPS, &f);                  /* nothing repeats */
    assert(f.nev == 3 && f.calls[O_CLOSE] == 1 && f.calls[O_RESUME] == 1);

    /* no profile: closed, nothing resumed, and NO automatic reopen; a later request reopens */
    RESET(); in = base_in(1); in.manual_request = true; in.has_profile = false; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(2); in.has_profile = false; in.panel_open = true; in.cancel_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_CLOSE] == 1 && f.calls[O_RESUME] == 0 && !fsm.resume_pending && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 1);
    for (int i = 3; i < 20; i++) { in = base_in(i * 1000000LL); in.has_profile = false; airngin_prov_step(&fsm, &in, &out, &OPS, &f); }
    assert(f.calls[O_OPEN] == 1);                                                   /* no auto reopen */
    in = base_in(30000000); in.has_profile = false; in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.calls[O_OPEN] == 2);                                                   /* another request reopens */

    /* duplicate cancel while pending/after: exactly one CANCELLED and one close */
    RESET(); in = base_in(1); in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(2); in.panel_open = true; in.cancel_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in.panel_open = false;                                                          /* panel is closed now; a second cancel arrives */
    airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 1 && f.calls[O_CLOSE] == 1 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_STOPPED) == 1);

    /* cancel while the request has not opened the panel yet: request dropped, nothing opens */
    RESET(); f.stop_mqtt_r = ESP_FAIL; in = base_in(100); in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(101); in.manual_request = true; in.cancel_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && out.clear_manual_request && f.calls[O_OPEN] == 0 && f.calls[O_CLOSE] == 0 && f.nev == 0);

    /* cancel and timeout in the same step: one reason, one cleanup */
    RESET(); in = base_in(1); in.manual_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in = base_in(2); in.panel_open = true; in.cancel_request = true; in.session_expired = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_TIMEOUT) + count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 1);
    assert(f.calls[O_CLOSE] == 1 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_STOPPED) == 1 && out.clear_cancel_request);
    /* timeout already latched (close failing), then cancel arrives: still TIMEOUT only */
    RESET(); f.close_r = ESP_FAIL; in = base_in(10); in.panel_open = true; in.session_expired = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in.cancel_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f); assert(out.clear_cancel_request && !fsm.cancel_pending);
    f.close_r = ESP_OK; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_TIMEOUT) == 1 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 0);

    /* success wins: committed profile (provisioned bit / claimed session / restart pending) ignores cancel */
    RESET(); in = base_in(10); in.panel_open = true; in.cancel_request = true; in.provisioned_bit = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.calls[O_CLOSE] == 0 && f.nev == 1 && f.ev[0] == AIRNGIN_EVENT_PROVISIONING_SUCCESS);
    RESET(); in = base_in(10); in.panel_open = true; in.cancel_request = true; in.session_claimed = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.calls[O_CLOSE] == 0 && f.nev == 0);
    RESET(); in = base_in(10); in.panel_open = true; in.cancel_request = true; in.restart_pending = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.calls[O_CLOSE] == 0 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 0);

    /* a save in flight defers the cancel (not cleared); once it resolves as not-saved the cancel proceeds */
    RESET(); in = base_in(10); in.panel_open = true; in.cancel_request = true; in.session_saving = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(!out.clear_cancel_request && f.calls[O_CLOSE] == 0);
    in.session_saving = false; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.calls[O_CLOSE] == 1 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 1);
    /* ...or as saved: success wins */
    RESET(); in = base_in(10); in.panel_open = true; in.cancel_request = true; in.session_saving = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    in.session_saving = false; in.session_claimed = true; in.provisioned_bit = true; in.restart_pending = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.calls[O_CLOSE] == 0 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 0);

    /* cancel with nothing open: dropped */
    RESET(); in = base_in(10); in.cancel_request = true; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(out.clear_cancel_request && f.nev == 0 && f.calls[O_CLOSE] == 0);

    /* close failure on cancel: retried, CANCELLED emitted once */
    RESET(); f.close_r = ESP_FAIL; in = base_in(10); in.panel_open = true; in.cancel_request = true;
    airngin_prov_step(&fsm, &in, &out, &OPS, &f); in.cancel_request = false; airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(f.nev == 0 && fsm.cancel_pending && f.calls[O_CLOSE] == 2);
    f.close_r = ESP_OK; airngin_prov_step(&fsm, &in, &out, &OPS, &f); airngin_prov_step(&fsm, &in, &out, &OPS, &f);
    assert(count_ev(&f, AIRNGIN_EVENT_PROVISIONING_CANCELLED) == 1 && f.calls[O_CLOSE] == 3 && count_ev(&f, AIRNGIN_EVENT_PROVISIONING_STOPPED) == 1);

    puts("provisioning fsm tests passed");
    return 0;
}

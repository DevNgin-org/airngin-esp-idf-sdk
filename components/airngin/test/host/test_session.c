#include "airngin_session.h"
#include <assert.h>
#include <stdio.h>
#define TTL 120000000LL
int main(void)
{
    airngin_session_t s = {0};
    assert(airngin_session_check(&s, 0) == AIRNGIN_SESSION_UNAVAILABLE);       /* never opened */
    airngin_session_open(&s, 1000, TTL);
    /* slow clients: many requests may be admitted concurrently; nothing is held yet */
    assert(airngin_session_check(&s, 2000) == AIRNGIN_SESSION_ADMIT);
    assert(airngin_session_check(&s, 3000) == AIRNGIN_SESSION_ADMIT);
    /* only one save slot */
    assert(airngin_session_begin_save(&s, 4000) == AIRNGIN_SESSION_ADMIT);
    assert(airngin_session_begin_save(&s, 4001) == AIRNGIN_SESSION_UNAVAILABLE);
    assert(!airngin_session_expired(&s, 1000 + TTL + 1));                      /* never mid-save */
    airngin_session_end_save(&s, false);                                       /* failed save releases */
    assert(!s.claimed && !s.saving);
    assert(airngin_session_begin_save(&s, 5000) == AIRNGIN_SESSION_ADMIT);
    airngin_session_end_save(&s, true);
    assert(airngin_session_check(&s, 6000) == AIRNGIN_SESSION_CLAIMED);
    assert(airngin_session_begin_save(&s, 6001) == AIRNGIN_SESSION_CLAIMED);
    assert(!airngin_session_expired(&s, 1000 + TTL + 1));                      /* claimed: restart owns it */
    /* expiry boundary */
    airngin_session_open(&s, 0, TTL);
    assert(airngin_session_check(&s, TTL - 1) == AIRNGIN_SESSION_ADMIT);
    assert(airngin_session_check(&s, TTL) == AIRNGIN_SESSION_UNAVAILABLE);
    assert(airngin_session_begin_save(&s, TTL) == AIRNGIN_SESSION_UNAVAILABLE);
    assert(!airngin_session_expired(&s, TTL - 1) && airngin_session_expired(&s, TTL));
    /* request admitted before expiry cannot save after expiry */
    airngin_session_open(&s, 0, TTL);
    assert(airngin_session_check(&s, TTL - 10) == AIRNGIN_SESSION_ADMIT);
    assert(airngin_session_begin_save(&s, TTL + 10) == AIRNGIN_SESSION_UNAVAILABLE);
    airngin_session_close(&s);
    assert(airngin_session_check(&s, 1) == AIRNGIN_SESSION_UNAVAILABLE && !airngin_session_expired(&s, TTL * 2));
    puts("provisioning session tests passed");
    return 0;
}

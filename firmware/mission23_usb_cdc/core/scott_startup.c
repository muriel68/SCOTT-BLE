#include "scott_startup.h"
#include <string.h>

bool scott_startup_init(scott_startup_t *s, uint32_t settle, uint64_t now)
{
    memset(s,0,sizeof(*s));
    if (settle>SCOTT_MAX_SETTLE_MS) { s->phase=STARTUP_HALTED; s->failure="invalid settling configuration"; return false; }
    s->settle_ms=settle; s->phase=STARTUP_WAIT_DSP;
    s->wait_deadline_ms=now+SCOTT_ENUMERATION_DIAGNOSTIC_MS; return true;
}
void scott_startup_attach(scott_startup_t *s, uint32_t generation, uint64_t now)
{
    if (s->phase!=STARTUP_WAIT_DSP) return; // Duplicate NEW_DEV never grants a fresh attempt budget.
    s->generation=generation; s->enumerated_ms=now; s->deadline_ms=now+SCOTT_STARTUP_WINDOW_MS;
    s->eligible_ms=now+s->settle_ms;
    if (s->eligible_ms<s->next_attempt_ms) s->eligible_ms=s->next_attempt_ms;
    s->identity_dispatches=0; s->read_sent=false; s->failure=NULL;
    s->phase=STARTUP_ENUMERATED;
}
void scott_startup_disconnect(scott_startup_t *s, uint64_t now)
{
    if (s->phase!=STARTUP_HALTED) { s->phase=STARTUP_DETACHING; s->eligible_ms=now+SCOTT_DETACH_WAIT_MS; }
}
void scott_startup_detach(scott_startup_t *s, uint64_t now)
{
    if (s->phase==STARTUP_HALTED) return;
    uint64_t cooldown=s->next_attempt_ms; uint32_t settle=s->settle_ms;
    (void)scott_startup_init(s,settle,now); s->next_attempt_ms=cooldown;
}
void scott_startup_halt(scott_startup_t *s) { s->phase=STARTUP_HALTED; }
const char *scott_startup_name(scott_startup_phase_t phase)
{
    switch (phase) {
    case STARTUP_WAIT_DSP: return "WAIT_DSP";
    case STARTUP_ENUMERATED: return "ENUMERATED";
    case STARTUP_OPENING: return "CDC_OPENING";
    case STARTUP_CDC_READY: return "CDC_READY";
    case STARTUP_IDENTITY_WAIT: return "IDENTITY_WAIT";
    case STARTUP_IDENTITY_BACKOFF: return "IDENTITY_BACKOFF";
    case STARTUP_IDENTITY_VALIDATED: return "IDENTITY_VALIDATED";
    case STARTUP_PARAMETER_WAIT: return "PARAMETER_WAIT";
    case STARTUP_PARAMETERS_VALIDATED: return "PARAMETERS_VALIDATED";
    case STARTUP_FINALISING: return "SESSION_VALIDATING";
    case STARTUP_READY: return "READY_IDLE";
    case STARTUP_FAILED: return "FAILED";
    case STARTUP_HALTED: return "HALTED";
    case STARTUP_DETACHING: return "DETACHING";
    default: return "UNKNOWN";
    }
}
static scott_startup_action_t fail(scott_startup_t *s, const char *why)
{
    s->failure=why; s->phase=STARTUP_FAILED; return STARTUP_ABORT;
}
static bool fits(const scott_startup_t *s, uint64_t now, uint64_t duration)
{
    return now<s->deadline_ms && duration<=s->deadline_ms-now;
}
static scott_startup_action_t send_identity(scott_startup_t *s, const scott_link_t *link, uint64_t now)
{
    if (!fits(s,now,SCOTT_RESPONSE_MS)) return fail(s,"identity window exceeds startup budget");
    if (s->identity_dispatches!=link->identity_attempts || s->identity_dispatches>=SCOTT_IDENTITY_MAX_ATTEMPTS)
        return fail(s,"identity attempt accounting mismatch/exhausted");
    ++s->identity_dispatches; s->phase=STARTUP_IDENTITY_WAIT; return STARTUP_SEND_IDENTITY;
}
scott_startup_action_t scott_startup_next(scott_startup_t *s, const scott_link_t *link, uint64_t now)
{
    if (s->phase==STARTUP_HALTED || s->phase==STARTUP_FAILED) return STARTUP_NO_ACTION;
    if (s->phase==STARTUP_WAIT_DSP) {
        if (!s->wait_timeout_reported && now>=s->wait_deadline_ms) {
            s->wait_timeout_reported=true; return STARTUP_REPORT_ENUMERATION_TIMEOUT;
        }
        return STARTUP_NO_ACTION; // Late DSP attachment remains armed; no reset or USB polling commands.
    }
    if (s->phase==STARTUP_DETACHING) {
        if (now<s->eligible_ms) return STARTUP_NO_ACTION;
        s->failure="inspector detach event timeout"; s->phase=STARTUP_HALTED; return STARTUP_ABORT;
    }
    if (s->generation!=link->generation || link->state==SCOTT_FAULT || link->state==SCOTT_DETACHED)
        return fail(s,link->reason?link->reason:"session generation/state invalid");
    if (s->phase==STARTUP_READY)
        return link->state==SCOTT_READ_COMPLETE?STARTUP_NO_ACTION:fail(s,"ready session invalidated");
    if (now>=s->deadline_ms) return fail(s,"30-second post-enumeration budget exhausted");
    switch (s->phase) {
    case STARTUP_ENUMERATED:
        if (link->state!=SCOTT_INSPECTED) return fail(s,"invalid inspected state");
        if (now<s->eligible_ms) return STARTUP_NO_ACTION;
        if (!fits(s,now,SCOTT_CDC_SETUP_BOUND_MS)) return fail(s,"insufficient CDC setup budget");
        s->next_attempt_ms=now+SCOTT_START_INTERVAL_MS; s->phase=STARTUP_OPENING;
        return STARTUP_OPEN_CDC;
    case STARTUP_OPENING:
        if (link->state!=SCOTT_TRANSPORT) return fail(s,"CDC open/configuration failed");
        s->phase=STARTUP_CDC_READY; return STARTUP_NO_ACTION;
    case STARTUP_CDC_READY:
        if (link->state!=SCOTT_TRANSPORT) return fail(s,"invalid CDC readiness state");
        return send_identity(s,link,now);
    case STARTUP_IDENTITY_WAIT:
        if (!s->identity_dispatches || s->identity_dispatches!=link->identity_attempts)
            return fail(s,"identity transaction accounting invalid");
        if (link->state==SCOTT_WAITING) return STARTUP_NO_ACTION;
        if (link->state==SCOTT_IDENTIFIED && link->identity_tx_confirmed) {
            s->phase=STARTUP_IDENTITY_VALIDATED; return STARTUP_NO_ACTION;
        }
        if (link->state!=SCOTT_IDENTITY_SILENT || !link->identity_tx_confirmed || link->received!=0)
            return fail(s,"identity failed without clean confirmed-TX silence");
        if (s->identity_dispatches>=SCOTT_IDENTITY_MAX_ATTEMPTS) return fail(s,"three identity attempts exhausted");
        s->eligible_ms=now+(s->identity_dispatches==1?2000:5000);
        if (!fits(s,s->eligible_ms,SCOTT_RESPONSE_MS)) return fail(s,"identity retry cannot fit startup budget");
        s->phase=STARTUP_IDENTITY_BACKOFF; return STARTUP_NO_ACTION;
    case STARTUP_IDENTITY_BACKOFF:
        if (link->state!=SCOTT_IDENTITY_SILENT || !link->identity_tx_confirmed || link->received!=0)
            return fail(s,"late/partial data or unconfirmed TX during backoff");
        if (now<s->eligible_ms) return STARTUP_NO_ACTION;
        return send_identity(s,link,now);
    case STARTUP_IDENTITY_VALIDATED:
        if (link->state!=SCOTT_IDENTIFIED || !link->identity_tx_confirmed || s->read_sent || link->read_used)
            return fail(s,"parameter read prerequisite failed");
        if (!fits(s,now,SCOTT_RESPONSE_MS)) return fail(s,"parameter window exceeds startup budget");
        s->read_sent=true; s->phase=STARTUP_PARAMETER_WAIT; return STARTUP_READ_147D;
    case STARTUP_PARAMETER_WAIT:
        if (!s->read_sent) return fail(s,"unrequested parameter response");
        if (link->state==SCOTT_WAITING_READ) return STARTUP_NO_ACTION;
        if (link->state!=SCOTT_READ_COMPLETE) return fail(s,"parameter retrieval failed");
        s->phase=STARTUP_PARAMETERS_VALIDATED; return STARTUP_NO_ACTION;
    case STARTUP_PARAMETERS_VALIDATED:
        if (link->state!=SCOTT_READ_COMPLETE) return fail(s,"snapshot invalidated");
        s->phase=STARTUP_FINALISING; return STARTUP_FINISH;
    case STARTUP_FINALISING: return STARTUP_NO_ACTION;
    default: return fail(s,"invalid startup phase");
    }
}
bool scott_startup_finish(scott_startup_t *s, const scott_link_t *link, bool healthy, uint64_t now)
{
    if (s->phase!=STARTUP_FINALISING || s->generation!=link->generation ||
        link->state!=SCOTT_READ_COMPLETE || !link->identity_tx_confirmed ||
        !s->identity_dispatches || !s->read_sent || !healthy || now>=s->deadline_ms) {
        if (s->phase!=STARTUP_HALTED) { s->failure="open-session validation failed"; s->phase=STARTUP_FAILED; }
        return false;
    }
    s->ready_ms=now; s->phase=STARTUP_READY; return true;
}

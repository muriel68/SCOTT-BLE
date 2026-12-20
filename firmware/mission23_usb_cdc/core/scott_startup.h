#pragma once
#include "scott_link.h"

// Laboratory bounds; settle_ms is configurable, not a proven DSP wake-up time.
enum { SCOTT_DEFAULT_SETTLE_MS=1000, SCOTT_MAX_SETTLE_MS=10000,
       SCOTT_START_INTERVAL_MS=10000, SCOTT_DETACH_WAIT_MS=2000,
       SCOTT_STARTUP_WINDOW_MS=30000, SCOTT_ENUMERATION_DIAGNOSTIC_MS=30000,
       SCOTT_CDC_SETUP_BOUND_MS=10500 };
typedef enum { STARTUP_WAIT_DSP, STARTUP_ENUMERATED, STARTUP_OPENING,
               STARTUP_CDC_READY, STARTUP_IDENTITY_WAIT, STARTUP_IDENTITY_BACKOFF,
               STARTUP_IDENTITY_VALIDATED, STARTUP_PARAMETER_WAIT,
               STARTUP_PARAMETERS_VALIDATED, STARTUP_FINALISING, STARTUP_READY,
               STARTUP_FAILED, STARTUP_HALTED, STARTUP_DETACHING } scott_startup_phase_t;
typedef enum { STARTUP_NO_ACTION, STARTUP_OPEN_CDC, STARTUP_SEND_IDENTITY,
               STARTUP_READ_147D, STARTUP_FINISH, STARTUP_ABORT,
               STARTUP_REPORT_ENUMERATION_TIMEOUT } scott_startup_action_t;
typedef struct {
    scott_startup_phase_t phase;
    uint32_t generation, settle_ms;
    uint64_t eligible_ms, next_attempt_ms, enumerated_ms, deadline_ms, wait_deadline_ms, ready_ms;
    unsigned identity_dispatches;
    bool read_sent, wait_timeout_reported;
    const char *failure;
} scott_startup_t;
bool scott_startup_init(scott_startup_t *s, uint32_t settle_ms, uint64_t now_ms);
void scott_startup_attach(scott_startup_t *s, uint32_t generation, uint64_t enumerated_ms);
void scott_startup_disconnect(scott_startup_t *s, uint64_t now_ms);
void scott_startup_detach(scott_startup_t *s, uint64_t now_ms);
void scott_startup_halt(scott_startup_t *s);
const char *scott_startup_name(scott_startup_phase_t phase);
scott_startup_action_t scott_startup_next(scott_startup_t *s, const scott_link_t *link, uint64_t now_ms);
bool scott_startup_finish(scott_startup_t *s, const scott_link_t *link, bool healthy_open_session, uint64_t now_ms);

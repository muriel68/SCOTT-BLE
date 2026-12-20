#pragma once
#include "scott_manual.h"
enum { OVERLAY_ACTIVE,OVERLAY_BYPASSING,OVERLAY_BYPASSED,OVERLAY_ENABLING,OVERLAY_UNCERTAIN };
typedef struct { unsigned state;uint32_t generation;int16_t resume[30]; } scott_overlay_t;
// No transport or coefficient generation. All writes still use scott_manual's verified worker.
void scott_overlay_reset(scott_overlay_t *o,uint32_t generation);
bool scott_overlay_command(scott_overlay_t *o,scott_manual_t *m,manual_command_t c,uint64_t now);
void scott_overlay_tick(scott_overlay_t *o,scott_manual_t *m);

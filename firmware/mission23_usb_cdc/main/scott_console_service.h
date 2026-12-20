#pragma once
#include "scott_manual.h"
#include "scott_overlay.h"
#include "scott_gain.h"
#include "scott_slot.h"
#include "scott_console_wire.h"
bool scott_control_connected(void);
uint32_t scott_control_epoch(void);
bool scott_control_take(manual_command_t *c,uint64_t *received);
void scott_console_tick(uint32_t boot,uint32_t sequence,uint32_t now);
void scott_console_snapshot(const scott_manual_t *m,const scott_overlay_t *o,const scott_gain_t *g,
 const scott_slot_t *slot,const scott_live_t *live,const uint8_t xml[32]);

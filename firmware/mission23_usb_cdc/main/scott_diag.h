#pragma once
#include "scott_journal.h"
void scott_diag_init(void);
void scott_diag_event(uint8_t subsystem,uint8_t severity,uint16_t code,uint32_t generation,uint32_t token,uint32_t a,uint32_t b,uint32_t c);
void scott_diag_owner(const scott_manual_t *m,const scott_live_t *live,unsigned slot,unsigned rx_depth);
bool scott_diag_optional_allowed(void);
bool scott_diag_select(const uint8_t *p,size_t n);
void scott_diag_page(uint8_t out[DIAG_PACKET]);

void scott_diag_mic_health(uint32_t capture_stack,uint32_t analysis_stack,uint32_t controller_stack,uint32_t overflows,uint32_t dropped);

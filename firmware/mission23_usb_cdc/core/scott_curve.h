#pragma once
#include "scott_live.h"
enum { SCOTT_CURVE_PAGE_POINTS=16,SCOTT_CURVE_PAGES=16,SCOTT_CURVE_PACKET=280,SCOTT_CURVE_INFO=240 };
// Session-only saved predictions and live mapped EQ; hybrid retains saved crossovers/gain.
// Big endian centidB; INT16_MIN denotes unknown, never unity. No USB or state mutation.
bool scott_curve_page(const scott_response_model_t *model,const scott_manual_t *manual,const scott_live_t *live,
 unsigned slot,unsigned index,unsigned group,unsigned page,uint8_t packet[SCOTT_CURVE_PACKET]);
void scott_curve_info(const scott_response_model_t *model,const scott_live_t *live,const scott_manual_t *manual,unsigned slot,unsigned index,uint8_t packet[SCOTT_CURVE_INFO]);

// mask=0: initial full layers (16 pages); mask=1/2: one live output (4); mask=3: pair (8).
bool scott_curve_update(const scott_response_model_t *model,const scott_manual_t *manual,const scott_live_t *live,
 unsigned slot,unsigned index,unsigned group,unsigned page,unsigned mask,uint32_t token,uint8_t packet[SCOTT_CURVE_PACKET]);

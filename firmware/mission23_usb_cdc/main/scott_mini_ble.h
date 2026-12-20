#pragma once
#include "scott_names.h"
#include "scott_overlay.h"
#include "scott_eq_view.h"
bool scott_mini_init(void);
scott_names_t *scott_mini_names(void);
bool scott_mini_request(const uint8_t *p,size_t size);
bool scott_mini_take(unsigned *operation,uint32_t *token,uint32_t generation);
void scott_mini_publish(const scott_manual_t *m,const scott_overlay_t *o,uint8_t reported,bool slot_valid,bool busy);
void scott_mini_result(uint32_t token,uint8_t error);
void scott_mini_status(uint8_t p[64]);
bool scott_mini_select(const uint8_t *p,size_t n);
void scott_mini_page(uint8_t p[176]);
bool scott_mini_eq_request(const uint8_t *p,size_t size);
void scott_mini_eq_process(const scott_manual_t *m,const scott_live_t *live,const scott_slot_t *slot,unsigned index,const uint8_t xml[32],bool healthy);
void scott_mini_eq_result(uint8_t p[EQ_VIEW_BYTES]);
#include "scott_gain.h"
unsigned scott_mini_gain_group(void);
void scott_mini_gain_publish(const scott_gain_t *gain);
int scott_mini_gain_value(void);

bool scott_mini_request_for(const uint8_t *p,size_t n,uint32_t expected_epoch);

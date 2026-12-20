#pragma once
#include "scott_acoustic.h"
#include "scott_live.h"
enum {RESEARCH_STATUS=48,RESEARCH_PACKET=144,RESEARCH_BYTES=3776,RESEARCH_PAGES=(RESEARCH_BYTES+127)/128};
bool scott_research_init(void);
void scott_research_invalidate(void);
void scott_research_context(const scott_response_model_t *model,const scott_manual_t *manual,const scott_live_t *live);
void scott_research_begin(unsigned slot,uint32_t id,uint32_t epoch);
void scott_research_capture(unsigned slot,const scott_capture_result_t *capture,bool valid);
void scott_research_poll(bool capture_busy);
bool scott_research_request(const uint8_t *data,size_t n);
void scott_research_status(uint8_t data[RESEARCH_STATUS]);
bool scott_research_select(const uint8_t *data,size_t n);
void scott_research_chunk(uint8_t data[RESEARCH_PACKET]);

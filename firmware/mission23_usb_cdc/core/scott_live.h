#pragma once
#include "scott_manual.h"
enum { LIVE_OFF,LIVE_READING,LIVE_DONE,LIVE_FAILED };
typedef struct {
 unsigned state,completed; uint32_t generation,verified_revision; bool waiting,completion_driven;
 uint64_t started,deadline,frame_ms,next_ms; size_t used;
 uint8_t words[6][30][20],rx[29],sha256[32];
} scott_live_t;
void scott_live_start(scott_live_t *s,uint32_t generation,uint64_t now);
size_t scott_live_next(scott_live_t *s,uint64_t now,uint8_t request[29]);
bool scott_live_receive(scott_live_t *s,const uint8_t *data,size_t size,uint32_t generation,uint64_t now);
bool scott_live_accept(scott_live_t *s,uint32_t generation,bool healthy,uint64_t now);
void scott_live_tick(scott_live_t *s,uint64_t now);
bool scott_live_db(const scott_live_t *s,const scott_manual_t *manual,unsigned output,double hz,double *db);

void scott_live_update_verified(scott_live_t *s,const scott_manual_t *manual);

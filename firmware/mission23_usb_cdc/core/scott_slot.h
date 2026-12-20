#pragma once
#include "scott_live.h"
enum {SLOT_IDLE,SLOT_QUERY_WAIT,SLOT_QUERY_DONE,SLOT_EQ_READING,SLOT_EQ_DONE,SLOT_FAILED,SLOT_SELECT_WAIT,SLOT_SELECT_QUERY_PENDING,SLOT_REFRESH};
enum {SLOT_OK,SLOT_FORMAT,SLOT_TIMEOUT,SLOT_SESSION,SLOT_BUSY,SLOT_APPROVAL,SLOT_UNCERTAIN};
typedef struct {
 unsigned phase,error,changed;uint32_t generation,token,eq_token,previous_generation;
 uint8_t changed_output[6];
 uint8_t reported,expected,snapshot_slot,previous_slot,previous_reported,operation;
 bool completion_driven,hold,query_valid,bracketed,previous_valid,seeded;uint64_t deadline,queried_ms,snapshot_ms;
 size_t used;uint8_t rx[8],previous[6][30][20],previous_hash[32];scott_live_t eq;
 bool selection_attempted,selection_ack,selection_matched;uint8_t selection_target,selection_reported;size_t selection_used;uint8_t selection_tx[14],selection_rx[13];
} scott_slot_t;
extern const uint8_t scott_slot_query[7];
bool scott_slot_selection_request(uint8_t target,uint8_t request[14]);
void scott_slot_session(scott_slot_t *s,uint32_t generation);
bool scott_slot_busy(const scott_slot_t *s);
bool scott_slot_waiting(const scott_slot_t *s);
bool scott_slot_begin(scott_slot_t *s,unsigned operation,uint32_t token,uint8_t expected,bool approved,uint64_t now);
bool scott_slot_receive(scott_slot_t *s,const uint8_t *p,size_t n,uint32_t generation,uint64_t now);
void scott_slot_poll(scott_slot_t *s,uint32_t generation,bool healthy,bool drained,uint64_t now);
void scott_slot_fail(scott_slot_t *s,unsigned error);

#pragma once
#include "scott_link.h"
// Separate scalar path. Candidate names/addresses never activate bindings.
enum { GAIN_IDLE,GAIN_BUSY,GAIN_INSPECTED,GAIN_APPLIED,GAIN_RESTORED,GAIN_REJECTED,GAIN_UNCERTAIN };
enum { GAIN_OK,GAIN_BINDING,GAIN_RANGE,GAIN_SESSION,GAIN_RESPONSE,GAIN_TIMEOUT,GAIN_CHANGED,GAIN_BUSY_ERROR };
typedef struct {
 uint32_t generation,token;uint8_t slot,group,member,phase,operation,mask,read_mask,error;unsigned state;
 bool verified_binding[3],baseline[6],relative_known[3],waiting;int16_t relative[3],requested;
 uint64_t deadline,next_ms;size_t used;uint8_t rx[13],original[6][4],last[6][4],proposed[2][4];
} scott_gain_t;
void scott_gain_session(scott_gain_t *s,uint32_t generation,uint8_t slot);
bool scott_gain_begin(scott_gain_t *s,unsigned group,unsigned operation,int gain_cdb,uint32_t generation,uint8_t slot,uint64_t now);
// op1 inspect only, op2 adjust (verified_binding required), op3 exact restore.
size_t scott_gain_next(scott_gain_t *s,uint64_t now,uint8_t request[14]);
bool scott_gain_receive(scott_gain_t *s,const uint8_t *data,size_t size,uint32_t generation,uint8_t slot,uint64_t now);
bool scott_gain_accept(scott_gain_t *s,uint32_t generation,uint8_t slot,bool healthy,bool drained,uint64_t now);
bool scott_gain_relative(const uint8_t original[4],int gain_cdb,uint8_t result[4]);

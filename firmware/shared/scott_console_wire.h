#pragma once
#include "scott_status_wire.h"
enum { CONSOLE_STATE_BYTES=384, CONSOLE_COMMAND_BYTES=128 };
enum { CONSOLE_HELLO=1,CONSOLE_EQ,CONSOLE_GAIN,CONSOLE_GAIN_READ,CONSOLE_BYPASS,
       CONSOLE_PRESET,CONSOLE_INSPECT,CONSOLE_NAMES };
enum { CONSOLE_NONE,CONSOLE_PENDING,CONSOLE_REJECTED,CONSOLE_CONFIRMED,CONSOLE_UNCERTAIN };
typedef struct {
 uint32_t boot,sequence,generation,revision,age_ms,eq_known,snapshot,command,client;
 uint8_t slot,flags,overlay,gain_busy,result,operation,group,band,gain_known,gain_caps,owned;
 int16_t eq[30],gain[3];uint16_t available[3],names_known;
 uint8_t xml[32],live[32];char names[10][16];
} scott_console_state_t;
typedef struct {
 uint32_t boot,client,sequence,generation,revision,snapshot,sample_sequence;
 uint8_t operation,slot,group,band,target;int16_t value;uint8_t xml[32],live[32];
} scott_console_command_t;
typedef struct {uint8_t bytes[CONSOLE_STATE_BYTES];size_t used;uint32_t received;bool seen;scott_console_state_t state;} scott_console_reader_t;
void scott_console_encode(const scott_console_state_t *s,uint8_t p[CONSOLE_STATE_BYTES]);
bool scott_console_feed(scott_console_reader_t *r,uint8_t byte,uint32_t now);
bool scott_console_fresh(const scott_console_reader_t *r,uint32_t now);
void scott_console_command_encode(const scott_console_command_t *s,uint8_t p[CONSOLE_COMMAND_BYTES]);
bool scott_console_command_decode(const uint8_t p[CONSOLE_COMMAND_BYTES],scott_console_command_t *s);
bool scott_console_context(const scott_console_command_t *c,const scott_console_state_t *s);

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "scott_response.h"
// Fixed storage, owner-task only. No BLE/USB dependencies. Never grants target authority.
enum { MANUAL_GROUPS=3, MANUAL_BANDS=10, MANUAL_MEMBERS=2, MANUAL_PACKET=16 };
extern const double scott_manual_hz[10];
typedef enum { MANUAL_REQUESTED=1, MANUAL_PENDING, MANUAL_CONFIRMED, MANUAL_REJECTED, MANUAL_UNCERTAIN, MANUAL_UNCHANGED } manual_status_t;
typedef enum { MANUAL_OK, MANUAL_DISABLED, MANUAL_UNAVAILABLE, MANUAL_SESSION, MANUAL_RANGE,
 MANUAL_SEQUENCE, MANUAL_FORMAT, MANUAL_TIMEOUT, MANUAL_RESPONSE, MANUAL_BASELINE, MANUAL_LIMIT, MANUAL_DISCONNECTED } manual_error_t;
typedef enum { VERIFY_IDLE,VERIFY_REQUESTED,VERIFY_SENT,VERIFY_WRITE_ACK,VERIFY_READBACK_MATCH,
 VERIFY_READBACK_MISMATCH,VERIFY_UNCERTAIN,VERIFY_UNSUPPORTED,VERIFY_REJECTED } manual_verify_t;
typedef struct { uint8_t op,group,band; int16_t gain; uint32_t sequence,generation; } manual_command_t;
// Produced ONLY by a reviewed local bench target table, never by the BLE client/XML names.
// Supports a separate correction (original gain=0) or an existing peaking filter at fixed f/Q.
typedef struct { bool verified; uint16_t address; double frequency,q,original_gain,min_hz,max_hz; } manual_target_t;
typedef struct { manual_status_t status; manual_error_t error; uint32_t sequence,latency;
 int16_t requested,confirmed; bool confirmed_known; uint8_t verified_mask; } manual_value_t;
typedef struct { manual_target_t target; bool baseline; uint8_t original[20],last[20],proposed[20]; } manual_member_t;
typedef struct { manual_value_t value; bool pending,reset; manual_verify_t verification[2]; uint32_t progress_sequence; uint64_t queued_ms,received_ms; uint32_t queue_ms,spacing_ms,ack_ms[2],read_ms[2]; manual_member_t member[2]; } manual_slot_t;
typedef struct {
 bool allocated,inspection_busy;
 unsigned free_stages[6],occupied_stages[6],allocated_stages[6];
 bool enabled,healthy,connected,fault,active,waiting,resetting,tx_issued;
 uint32_t generation,last_sequence,coalesced,rejected,transactions,verified_revision,output_revision[6];
 uint64_t deadline,next_ms,started_ms,frame_ms,tx_ms,last_accept_ms;
 int16_t operation_gain; uint32_t operation_sequence;
 unsigned current,member,phase; // 0 pre-read, 1 write echo, 2 verify
 size_t used; uint8_t rx[29];
 manual_slot_t slots[30];
} scott_manual_t;
bool scott_manual_decode(const uint8_t *data,size_t n,manual_command_t *out);
bool scott_manual_coefficients(double frequency,double q,double gain,uint8_t words[20]);
void scott_manual_init(scott_manual_t *m,bool enabled);
void scott_manual_session(scott_manual_t *m,uint32_t generation,bool healthy,bool connected);
bool scott_manual_bind(scott_manual_t *m,unsigned group,unsigned band,unsigned member,manual_target_t target);
// Bridge from a reviewed explicit output/record/stage association, never inferred by name.
bool scott_manual_bind_saved(scott_manual_t *m,const scott_response_model_t *model,
 unsigned group,unsigned band,unsigned member,unsigned xml_index,unsigned filter_index,
 uint16_t address,double approved_min_hz,double approved_max_hz,bool binding_approved);
// Explicit ten-band bench policy. Uses only the pinned EQ stage catalogue; no routing/gain changes.
bool scott_manual_allocate(scott_manual_t *m,const scott_response_model_t *model);
enum { MANUAL_MAPPING_BYTES=328 };
void scott_manual_mapping(const scott_manual_t *m,unsigned group,uint8_t data[MANUAL_MAPPING_BYTES]);
bool scott_manual_command(scott_manual_t *m,manual_command_t command,uint64_t now);
// Caller transmits once, then must call receive/tick; all failure paths invalidate adjustments.
size_t scott_manual_next(scott_manual_t *m,uint64_t now,uint8_t request[30]);
bool scott_manual_receive(scott_manual_t *m,const uint8_t *bytes,size_t n,uint64_t now);
// Owner calls only after draining RX and checking transport/generation. 20ms complete-frame quiet guard.
bool scott_manual_accept(scott_manual_t *m,uint32_t generation,bool queue_drained_and_healthy,uint64_t now);
void scott_manual_tick(scott_manual_t *m,uint64_t now);
void scott_manual_fail(scott_manual_t *m,manual_error_t error);
uint16_t scott_manual_available(const scott_manual_t *m,unsigned group);
void scott_manual_telemetry(const scott_manual_t *m,unsigned group,unsigned band,uint8_t data[20]);

// v3 extends the original 20-byte telemetry with per-output progress and verified-only revision.
void scott_manual_progress(const scott_manual_t *m,unsigned group,unsigned band,uint8_t data[32]);

void scott_manual_timing(const scott_manual_t *m,unsigned group,unsigned band,uint8_t data[56]);

#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "scott_live.h"
enum { JOURNAL_RECORD=32,JOURNAL_CAPACITY=64,DIAG_PACKET=224 };
enum { J_BOOT=1,J_BLE_CONNECT=2,J_BLE_DISCONNECT=3,J_BLE_ERROR=4,J_USB_ATTACH=5,J_USB_DETACH=6,J_DSP_REQUEST=7,J_DSP_ACK=8,J_DSP_MATCH=9,J_DSP_FAULT=10,J_GAIN=11,J_SLOT=12,J_MIC_START=13,J_MIC_STOP=14,J_MIC_FAULT=15,J_RESOURCE_SHED=16,J_RESOURCE_CLEAR=17,J_OWNER_GAP=18,J_USB_FAULT=19,J_DSP_PRE_READ=20,J_DSP_SENT=21,J_GAIN_PROGRESS=22 };
typedef struct {uint32_t next,count;uint8_t records[JOURNAL_CAPACITY][JOURNAL_RECORD];} scott_journal_t;
void scott_journal_begin(scott_journal_t *j);
void scott_journal_add(scott_journal_t *j,uint32_t ms,uint8_t severity,uint8_t subsystem,uint16_t code,uint32_t generation,uint32_t token,uint32_t a,uint32_t b,uint32_t c);
unsigned scott_journal_copy(const scott_journal_t *j,uint8_t out[JOURNAL_CAPACITY][JOURNAL_RECORD]);
uint32_t scott_journal_checksum(const uint8_t *p,size_t n);
// Read-only proof using independently acquired live words and the EXISTING strict coefficient policy.
bool scott_baseline_matches(const scott_manual_t *m,const scott_live_t *live);
typedef struct {unsigned bad,good;bool shed;} scott_health_t;
bool scott_health_sample(scott_health_t *h,bool bad); // 3 bad samples latch;5 good clear; no restart.

// 0 match,1 session/pending,2 unmapped stage,3 word mismatch,4 unsupported maths,5 no targets.
unsigned scott_baseline_check(const scott_manual_t *m,const scott_live_t *live,uint8_t *control,uint16_t *address);

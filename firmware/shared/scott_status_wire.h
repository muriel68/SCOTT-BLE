#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* V1 is a one-way status broadcast. There are deliberately no command types. */
enum { SCOTT_STATUS_BYTES=64, SCOTT_STATUS_STALE_MS=2000 };
enum { STATUS_HEALTHY=1, STATUS_BLE=2, STATUS_FAULT=4,
       STATUS_BASELINE=8, STATUS_BUSY=16 };
typedef struct {
    uint32_t boot, sequence, uptime_ms, source_age_ms, generation, revision;
    uint8_t slot, flags, baseline_reason, baseline_control;
    uint16_t baseline_address;
    char version[16];
} scott_status_t;
typedef struct {
    uint8_t bytes[SCOTT_STATUS_BYTES];
    size_t used;
    bool seen;
    uint32_t received_ms, previous_boot;
    scott_status_t status;
} scott_status_reader_t;
uint32_t scott_status_crc(const uint8_t *p,size_t n);
void scott_status_encode(const scott_status_t *s,uint8_t out[SCOTT_STATUS_BYTES]);
bool scott_status_decode(const uint8_t in[SCOTT_STATUS_BYTES],scott_status_t *s);
bool scott_status_feed(scott_status_reader_t *r,uint8_t byte,uint32_t now);
bool scott_status_fresh(const scott_status_reader_t *r,uint32_t now);

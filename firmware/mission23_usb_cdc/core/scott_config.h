#pragma once
#include "scott_link.h"

enum { SCOTT_CONFIG_BLOCK_MAX=8192, SCOTT_CONFIG_XML_MAX=65536,
       SCOTT_CONFIG_SEQUENCE_MS=120000, SCOTT_CONFIG_REQUEST_MAX=44 };
typedef enum { CONFIG_OFF, CONFIG_ID_BEFORE, CONFIG_BLOCK, CONFIG_ID_AFTER,
               CONFIG_DECODE, CONFIG_DISPLAY, CONFIG_DONE, CONFIG_UNSUPPORTED, CONFIG_FAILED } scott_config_phase_t;
typedef struct {
    scott_config_phase_t phase;
    bool used, waiting, candidate_seen, tx_confirmed, frame_complete, last_accepted_early;
    uint32_t generation;
    uint8_t candidate_slot, index, step, indexed_slot, identity_slot;
    unsigned requests, block_responses, chunks;
    uint16_t last_offset;
    uint8_t last_count;
    uint64_t request_started_ms, last_rx_ms, last_latency_ms, chunk_min_ms, chunk_max_ms, retrieval_finished_ms;
    uint16_t container_bytes, reported_bytes;
    uint64_t sequence_deadline_ms, response_deadline_ms;
    size_t received, block_bytes, xml_bytes, display_offset;
    uint8_t request[12], response[SCOTT_RX_LIMIT], block[SCOTT_CONFIG_BLOCK_MAX], decoded[SCOTT_CONFIG_BLOCK_MAX];
    char xml[SCOTT_CONFIG_XML_MAX+1];
    const char *reason;
} scott_config_t;
void scott_config_reset(scott_config_t *c);
bool scott_config_active(const scott_config_t *c);
bool scott_config_start(scott_config_t *c, uint32_t generation, uint64_t now_ms);
bool scott_config_start_indexed(scott_config_t *c,uint32_t generation,uint64_t now_ms,uint8_t slot);
const uint8_t *scott_config_request(const scott_config_t *c, size_t *length);
bool scott_config_begin_request(scott_config_t *c, uint32_t generation, uint64_t now_ms);
bool scott_config_confirm_tx(scott_config_t *c);
void scott_config_fail(scott_config_t *c, const char *reason);
bool scott_config_receive(scott_config_t *c, const uint8_t *data, size_t length, uint32_t generation, uint64_t now_ms);
void scott_config_poll(scott_config_t *c, uint32_t generation, uint64_t now_ms, bool rx_drained, bool owner_healthy);
bool scott_config_decode(scott_config_t *c);

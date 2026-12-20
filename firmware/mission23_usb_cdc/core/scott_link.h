#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Portable, allocation-free state/protocol core. Caller serialises all access.
enum { SCOTT_IDENTITY_BYTES = 179, SCOTT_PARAMETER_BYTES = 29, SCOTT_RX_LIMIT = 256, SCOTT_RESPONSE_MS = 2000, SCOTT_IDENTITY_MAX_ATTEMPTS = 3 };
extern const uint8_t scott_identity_request[7];
// Frozen Mission16 read: five words starting at 0x147D; no address/count arguments.
extern const uint8_t scott_parameter_request[29];
typedef enum { SCOTT_DETACHED, SCOTT_INSPECTED, SCOTT_TRANSPORT,
               SCOTT_WAITING, SCOTT_IDENTIFIED, SCOTT_FAULT, SCOTT_WAITING_READ, SCOTT_READ_COMPLETE, SCOTT_IDENTITY_SILENT } scott_state_t;
typedef struct {
    scott_state_t state;
    uint32_t generation;
    bool transport_used, identity_used, read_used, identity_tx_confirmed;
    unsigned identity_attempts;
    uint64_t deadline_ms;
    size_t received;
    uint8_t response[SCOTT_RX_LIMIT];
    const char *reason;
} scott_link_t;
bool scott_match_descriptors(uint16_t vid, uint16_t pid, const uint8_t *config, size_t length);
bool scott_frame_valid(const uint8_t *frame, size_t length, uint8_t marker);
bool scott_identity_valid(const uint8_t *frame, size_t length);
bool scott_parameter_valid(const uint8_t *frame, size_t length);
void scott_attach(scott_link_t *link);
void scott_detach(scott_link_t *link);
void scott_fail(scott_link_t *link, const char *reason);
bool scott_open_once(scott_link_t *link);
bool scott_begin_identity(scott_link_t *link, uint64_t now_ms);
bool scott_confirm_identity_tx(scott_link_t *link);
bool scott_begin_parameter_read(scott_link_t *link, uint64_t now_ms);
bool scott_receive(scott_link_t *link, const uint8_t *data, size_t length, uint64_t now_ms);
void scott_poll(scott_link_t *link, uint64_t now_ms);

bool scott_complete_read(scott_link_t *s,uint32_t generation,uint64_t now,bool healthy,bool drained);

#pragma once
#include "scott_slot.h"
enum {SLOT_STATUS_BYTES=320,SLOT_PAGE_BYTES=136};
bool scott_slot_service_init(void);
scott_slot_t *scott_slot_owner(void);
bool scott_slot_request(const uint8_t *data,size_t size);
bool scott_slot_take(unsigned *op,uint32_t *token,uint8_t *expected,uint32_t generation);
void scott_slot_publish(uint8_t candidate,const char *profile,const uint8_t xml[32],const uint8_t *identity);
void scott_slot_status(uint8_t data[SLOT_STATUS_BYTES]);
bool scott_slot_select(const uint8_t *data,size_t size);
void scott_slot_page(uint8_t data[SLOT_PAGE_BYTES]);
void scott_slot_service_invalidate(void);

bool scott_slot_request_for(const uint8_t *p,size_t n,uint32_t expected_epoch);

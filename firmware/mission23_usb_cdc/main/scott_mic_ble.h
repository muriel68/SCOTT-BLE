#pragma once
#include "scott_capture.h"
bool scott_mic_ble_init(void);
bool scott_mic_ble_request(const uint8_t *data,size_t n);
void scott_mic_ble_status(uint8_t data[MIC_STATUS_BYTES]);
bool scott_mic_ble_select(const uint8_t *data,size_t n);
void scott_mic_ble_chunk(uint8_t data[MIC_CHUNK_BYTES]);

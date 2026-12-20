#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "scott_live.h"
bool scott_ble_start(void);
// Owner receives bounded commands tagged with current connection epoch.
bool scott_ble_take(manual_command_t *command,uint64_t *received_ms);
bool scott_ble_connected(void);
uint32_t scott_ble_epoch(void);
void scott_ble_publish(const scott_manual_t *manual,unsigned usb_state,bool model_ready);
void scott_ble_value(const scott_manual_t *manual,unsigned group,unsigned band);

// Bounded owner-task RAM export only; never initiates DSP transactions.
void scott_ble_curves(const scott_response_model_t *model,const scott_manual_t *manual,const scott_live_t *live,unsigned slot,unsigned index);

void scott_ble_mic_notify(const uint8_t *data,size_t n);

void scott_ble_invalidate_curves(void);

// Disposable microphone notifications; returns false on congestion/control activity.
bool scott_ble_spectrum_notify(const uint8_t *data,size_t n);

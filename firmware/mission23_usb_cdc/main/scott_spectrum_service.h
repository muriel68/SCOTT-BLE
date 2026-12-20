#pragma once
#include "scott_spectrum.h"
#include <stdbool.h>
bool scott_spectrum_request(const uint8_t *p,size_t n);
void scott_spectrum_status(uint8_t out[SPECTRUM_BYTES]);
void scott_spectrum_subscribed(bool on);
void scott_spectrum_poll(void); // Existing microphone controller task only.
void scott_spectrum_publish(const scott_spectrum_t *s); // Analysis task, latest value only.

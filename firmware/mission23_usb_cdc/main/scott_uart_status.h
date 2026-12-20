#pragma once
#include "scott_status_wire.h"
void scott_uart_status_init(void);
/* Copies reported state only; no access to manual/USB command APIs. */
void scott_uart_status_publish(const scott_status_t *status);

bool scott_uart_status_baseline(void);

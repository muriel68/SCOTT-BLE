#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "scott_slot_ble.h"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
typedef int portMUX_TYPE;
static bool peer=true;
static uint32_t ble_epoch=9;
static uint32_t scott_ble_epoch(void){return ble_epoch;}
static bool scott_ble_connected(void){return peer;}

static bool allocation_fail;
static void *heap_caps_calloc(size_t n,size_t bytes,unsigned caps){assert(caps==3);return allocation_fail?NULL:calloc(n,bytes);}

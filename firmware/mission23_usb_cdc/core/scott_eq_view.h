#pragma once
#include "scott_slot.h"
enum { EQ_VIEW_BYTES=192,EQ_VIEW_EMPTY=0,EQ_VIEW_PENDING,EQ_VIEW_COMPLETE,EQ_VIEW_FAILED };
// Read-only owner-task projection. It neither queries hardware nor creates restoration authority.
void scott_eq_view(const uint8_t request[16],const scott_manual_t *manual,const scott_live_t *live,
    const scott_slot_t *slot,unsigned index,const uint8_t xml[32],bool healthy,uint8_t result[EQ_VIEW_BYTES]);

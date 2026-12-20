#include "scott_overlay.h"
#include <string.h>
void scott_overlay_reset(scott_overlay_t *o,uint32_t gen){memset(o,0,sizeof(*o));o->generation=gen;}
static bool idle(const scott_manual_t *m){if(m->active||m->waiting||m->resetting)return false;for(unsigned i=0;i<30;++i)if(m->slots[i].pending)return false;return true;}
static void uncertain(scott_overlay_t *o,scott_manual_t *m){o->state=OVERLAY_UNCERTAIN;scott_manual_fail(m,MANUAL_BASELINE);}
bool scott_overlay_command(scott_overlay_t *o,scott_manual_t *m,manual_command_t c,uint64_t now){
 if(o->generation!=m->generation)scott_overlay_reset(o,m->generation);
 if(c.op<=3){
  if(c.op==1&&o->state!=OVERLAY_ACTIVE)return false;
  bool ok=scott_manual_command(m,c,now);if(ok&&c.op==2)scott_overlay_reset(o,m->generation);return ok;
 }
 if((c.op!=4&&c.op!=5)||c.gain||c.group||c.band||!m->healthy||!m->connected||!m->enabled||m->fault||m->inspection_busy||!idle(m)||c.generation!=m->generation||!c.sequence||c.sequence<=m->last_sequence)return false;
 if(c.op==4){
  if(o->state!=OVERLAY_ACTIVE)return false;
  int16_t resume[30]={0};
  for(unsigned i=0;i<30;++i){const manual_slot_t *s=&m->slots[i];bool modified=false;
   for(unsigned j=0;j<2;++j)if(s->member[j].baseline&&memcmp(s->member[j].original,s->member[j].last,20))modified=true;
   if(modified){if(!s->value.confirmed_known||s->value.status!=MANUAL_CONFIRMED)return false;resume[i]=s->value.confirmed;}
  }
  manual_command_t reset=c;reset.op=2;if(!scott_manual_command(m,reset,now))return false;
  memcpy(o->resume,resume,sizeof(resume));o->state=OVERLAY_BYPASSING;return true;
 }
 if(o->state!=OVERLAY_BYPASSED)return false;
 // One explicit authorization queues only controller-retained, previously confirmed offsets.
 // The existing worker pre-reads exact originals, screens aggregate limits, writes and verifies.
 for(unsigned i=0;i<30;++i)if(o->resume[i]){
  manual_slot_t *s=&m->slots[i];unsigned required=s->member[1].target.verified?2:1;
  for(unsigned j=0;j<required;++j)if(!s->member[j].baseline||memcmp(s->member[j].last,s->member[j].original,20))return false;
 }
 m->last_sequence=c.sequence;o->state=OVERLAY_ENABLING;
 for(unsigned i=0;i<30;++i)if(o->resume[i]){
  manual_slot_t *s=&m->slots[i];s->pending=true;s->reset=false;s->queued_ms=s->received_ms=now;
  s->value.sequence=c.sequence;s->value.requested=o->resume[i];s->value.status=MANUAL_PENDING;s->value.error=MANUAL_OK;
  s->progress_sequence=c.sequence;for(unsigned j=0;j<2;++j)s->verification[j]=s->member[j].target.verified?VERIFY_REQUESTED:VERIFY_UNSUPPORTED;
 }
 return true;
}
void scott_overlay_tick(scott_overlay_t *o,scott_manual_t *m){
 if(o->generation!=m->generation){scott_overlay_reset(o,m->generation);return;}
 if(o->state!=OVERLAY_BYPASSING&&o->state!=OVERLAY_ENABLING)return;
 if(m->fault||!m->healthy||!m->connected){uncertain(o,m);return;}
 for(unsigned i=0;i<30;++i)if(o->resume[i]&&(m->slots[i].value.status==MANUAL_REJECTED||m->slots[i].value.status==MANUAL_UNCERTAIN)){uncertain(o,m);return;}
 if(!idle(m))return;
 for(unsigned i=0;i<30;++i)if(o->resume[i]){
  const manual_slot_t *s=&m->slots[i];if(!s->value.confirmed_known||s->value.confirmed!=(o->state==OVERLAY_BYPASSING?0:o->resume[i])){uncertain(o,m);return;}
  if(o->state==OVERLAY_BYPASSING)for(unsigned j=0;j<2;++j)if(s->member[j].baseline&&memcmp(s->member[j].last,s->member[j].original,20)){uncertain(o,m);return;}
 }
 if(o->state==OVERLAY_BYPASSING)o->state=OVERLAY_BYPASSED;
 else scott_overlay_reset(o,m->generation);
}

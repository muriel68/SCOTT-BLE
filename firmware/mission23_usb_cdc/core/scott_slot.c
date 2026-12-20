#include "scott_slot.h"
#include "scott_link.h"
#include <string.h>
const uint8_t scott_slot_query[7]={0x42,0x03,0xfc,0x01,0x28,0x40,0x68};
bool scott_slot_selection_request(uint8_t target,uint8_t request[14]){
 // Captured zero-based selector pattern; other targets are derived, not individually bench-proven.
 if(!request||(target<1||target>10))return false;
 const uint8_t p[14]={0x42,0x0a,0xf5,1,0x1f,0,0,9,1,0,0,0,0,0x29};memcpy(request,p,14);
 request[9]=request[12]=(uint8_t)(target-1);request[13]=(uint8_t)(0x29+2*(target-1));return true;
}
bool scott_slot_busy(const scott_slot_t *s){return s&&(s->phase==SLOT_QUERY_WAIT||s->phase==SLOT_EQ_READING||s->phase==SLOT_SELECT_WAIT||s->phase==SLOT_SELECT_QUERY_PENDING||s->phase==SLOT_REFRESH);}
bool scott_slot_waiting(const scott_slot_t *s){return s&&(s->phase==SLOT_QUERY_WAIT||s->phase==SLOT_SELECT_WAIT||(s->phase==SLOT_EQ_READING&&s->eq.waiting));}
void scott_slot_fail(scott_slot_t *s,unsigned error){s->phase=SLOT_FAILED;s->error=error;s->hold=true;s->query_valid=false;s->bracketed=false;}
void scott_slot_session(scott_slot_t *s,uint32_t gen){
 if(s->generation==gen)return;
 // Retained words are historical comparison evidence only, never restoration authority.
 s->generation=gen;s->phase=SLOT_IDLE;s->error=0;s->reported=0;s->query_valid=false;s->bracketed=false;s->hold=false;s->used=0;s->token=0;
 s->selection_attempted=false;s->selection_ack=false;s->selection_matched=false;s->selection_target=0;s->selection_reported=0;s->selection_used=0;
}
bool scott_slot_begin(scott_slot_t *s,unsigned op,uint32_t token,uint8_t expected,bool approved,uint64_t now){
 if(!s||!approved||!token||expected>10||op<1||op>4||scott_slot_busy(s)||s->phase==SLOT_FAILED)return false;
 if(op==3&&(!s->query_valid||now-s->queried_ms>30000||s->reported==expected||(expected<1||expected>10)))return false;
 s->token=token;s->operation=(uint8_t)op;s->expected=expected;s->error=0;
 if(op==3){
  if(!scott_slot_selection_request(expected,s->selection_tx))return false;
  s->selection_attempted=true;s->selection_ack=false;s->selection_matched=false;s->selection_target=expected;s->selection_reported=0;s->selection_used=0;memset(s->selection_rx,0,13);
  s->hold=true;s->query_valid=false;s->bracketed=false;s->eq_token=0;s->phase=SLOT_SELECT_WAIT;s->deadline=now+2000;return true;
 }
 if(op==1||op==4){if(op==4){s->hold=true;s->query_valid=false;s->bracketed=false;s->eq_token=0;}s->used=0;memset(s->rx,0,8);s->phase=SLOT_QUERY_WAIT;s->deadline=now+2000;return true;}
 if(!s->query_valid||!s->reported||now-s->queried_ms>30000)return false;
 if(s->eq.state==LIVE_DONE){memcpy(s->previous,s->eq.words,sizeof(s->previous));memcpy(s->previous_hash,s->eq.sha256,32);s->previous_slot=s->snapshot_slot;s->previous_generation=s->eq.generation;s->previous_valid=true;}
 s->snapshot_slot=s->reported;s->eq_token=token;s->bracketed=false;s->changed=0;memset(s->changed_output,0,6);scott_live_start(&s->eq,s->generation,now);s->phase=SLOT_EQ_READING;return true;
}
bool scott_slot_receive(scott_slot_t *s,const uint8_t *p,size_t n,uint32_t gen,uint64_t now){
 if(gen!=s->generation){scott_slot_fail(s,SLOT_SESSION);return false;}
 if(s->phase==SLOT_SELECT_WAIT){
  if(now>=s->deadline||!n||n>13-s->selection_used){scott_slot_fail(s,SLOT_FORMAT);return false;}
  memcpy(s->selection_rx+s->selection_used,p,n);s->selection_used+=n;
  const uint8_t *r=s->selection_rx;
  if(s->selection_used==13&&(!scott_frame_valid(r,13,0x43)||r[1]!=8||r[3]!=1||r[4]!=0x1f||r[5]||r[6]||r[7]!=9||r[8]||r[9]!=s->expected-1||r[10]||r[11])){scott_slot_fail(s,SLOT_FORMAT);return false;}
  return true;
 }
 if(s->phase==SLOT_EQ_READING){if(!scott_live_receive(&s->eq,p,n,gen,now)){scott_slot_fail(s,SLOT_FORMAT);return false;}return true;}
 if(s->phase!=SLOT_QUERY_WAIT||now>=s->deadline||!n||n>8-s->used){scott_slot_fail(s,SLOT_FORMAT);return false;}
 memcpy(s->rx+s->used,p,n);s->used+=n;
 if(s->used==8&&(!scott_frame_valid(s->rx,8,0x43)||s->rx[1]!=3||s->rx[3]!=1||s->rx[4]!=0x28||s->rx[5]!=0x40||s->rx[6]<1||s->rx[6]>10)){scott_slot_fail(s,SLOT_FORMAT);return false;}
 return true;
}
void scott_slot_poll(scott_slot_t *s,uint32_t gen,bool healthy,bool drained,uint64_t now){
 if(!scott_slot_busy(s))return;
 if(gen!=s->generation||!healthy){scott_slot_fail(s,SLOT_SESSION);return;}
 if(s->phase==SLOT_SELECT_WAIT){
  if(now<s->deadline)return;
  if(s->selection_used!=13||!drained){scott_slot_fail(s,SLOT_TIMEOUT);return;}
  s->selection_ack=true;s->phase=SLOT_SELECT_QUERY_PENDING;return;
 }
 if(s->phase==SLOT_SELECT_QUERY_PENDING||s->phase==SLOT_REFRESH)return;
 if(s->phase==SLOT_QUERY_WAIT){
  if(now<s->deadline&&!(s->completion_driven&&s->used==8&&drained))return;
  if(s->used!=8||!drained){scott_slot_fail(s,SLOT_TIMEOUT);return;}
  s->previous_reported=s->reported;s->reported=s->rx[6];s->query_valid=true;s->queried_ms=now;s->phase=SLOT_QUERY_DONE;
  if((s->previous_reported&&s->reported!=s->previous_reported)||(s->expected&&s->reported!=s->expected))s->hold=true;
  if((s->operation==3||s->operation==4)&&s->expected&&s->reported!=s->expected){scott_slot_fail(s,SLOT_UNCERTAIN);return;}
  if(s->operation==3){s->selection_reported=s->reported;s->selection_matched=s->reported==s->selection_target;}
  if(s->eq.state==LIVE_DONE&&s->eq.generation==gen&&s->eq_token&&s->snapshot_ms<=now)s->bracketed=s->reported==s->snapshot_slot;
  return;
 }
 scott_live_tick(&s->eq,now);if(s->eq.state==LIVE_FAILED){scott_slot_fail(s,SLOT_TIMEOUT);return;}
 if(s->eq.waiting&&drained&&scott_live_accept(&s->eq,gen,healthy,now)&&s->eq.state==LIVE_DONE){
  s->phase=SLOT_EQ_DONE;s->snapshot_ms=now;
  if(s->previous_valid)for(unsigned o=0;o<6;++o)for(unsigned k=0;k<30;++k)if(memcmp(s->previous[o][k],s->eq.words[o][k],20)){++s->changed;++s->changed_output[o];}
 }
}

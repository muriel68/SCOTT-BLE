#include "sdkconfig.h"
#include "scott_console_service.h"
#if CONFIG_SCOTT_SCREEN_CONTROL
#include "scott_ble.h"
#include "scott_mini_ble.h"
#include "scott_slot_ble.h"
#include "scott_uart_status.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <string.h>
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static scott_console_state_t state;
static uint32_t sample_at,client,last_sequence,last_rx,session_epoch,controller_boot,wire_sequence,previous_client;
static bool sampled,lease,pending;
static manual_command_t queued;
static scott_console_command_t last_command;
static uint32_t queued_at;
static uint8_t result;
static bool modified,inspected;
static unsigned preflight;
static uint32_t operation_epoch,worker_token,token_floor;
static uint32_t ms(void){return (uint32_t)(esp_timer_get_time()/1000);}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
bool scott_control_connected(void){
 if(scott_ble_connected())return true;
 uint32_t now=ms();portENTER_CRITICAL(&lock);bool ok=lease&&(uint32_t)(now-last_rx)<2000;portEXIT_CRITICAL(&lock);return ok;
}
uint32_t scott_control_epoch(void){
 if(scott_ble_connected())return scott_ble_epoch();
 uint32_t now=ms(),ble_epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);uint32_t e=lease&&(uint32_t)(now-last_rx)<2000?(0x80000000u|session_epoch):ble_epoch;portEXIT_CRITICAL(&lock);return e;
}
bool scott_control_take(manual_command_t *c,uint64_t *received){
 if(scott_ble_connected()){portENTER_CRITICAL(&lock);pending=false;lease=false;inspected=false;if(result==CONSOLE_PENDING)result=CONSOLE_UNCERTAIN;portEXIT_CRITICAL(&lock);return scott_ble_take(c,received);}
 uint32_t now=ms();portENTER_CRITICAL(&lock);bool ok=pending&&lease&&(uint32_t)(now-last_rx)<2000;
 if(pending){pending=false;if(ok){*c=queued;*received=queued_at;}}
 portEXIT_CRITICAL(&lock);return ok;
}
void scott_console_snapshot(const scott_manual_t *m,const scott_overlay_t *o,const scott_gain_t *g,
 const scott_slot_t *slot,const scott_live_t *live,const uint8_t xml[32]){
 scott_console_state_t s={0};s.generation=m->generation;s.revision=m->verified_revision;
 s.slot=slot&&slot->query_valid&&!slot->hold?slot->reported:0;s.overlay=(uint8_t)o->state;s.gain_busy=g->state==GAIN_BUSY;
 bool busy=m->active||m->waiting||m->resetting||s.gain_busy||(slot&&scott_slot_busy(slot));
 for(unsigned i=0;i<30;++i)if(m->slots[i].pending)busy=true;
 /* Use the same exact independent baseline comparison; never adopt unknown live coefficients. */
 bool proof=!busy&&scott_uart_status_baseline();
 bool owned=false;for(unsigned i=0;i<30;++i)for(unsigned j=0;j<2;++j)if(m->slots[i].member[j].baseline&&memcmp(m->slots[i].member[j].last,m->slots[i].member[j].original,20))owned=true;
 for(unsigned i=0;i<6;++i)if(g->baseline[i]&&memcmp(g->last[i],g->original[i],4))owned=true;
 bool gain_current=s.slot&&g->slot==s.slot&&g->generation==s.generation;
 bool fault=m->fault||(gain_current&&g->state==GAIN_UNCERTAIN)||o->state==OVERLAY_UNCERTAIN||(slot&&slot->phase==SLOT_FAILED);
 s.flags=(m->healthy?STATUS_HEALTHY:0)|(scott_ble_connected()?STATUS_BLE:0)|(fault?STATUS_FAULT:0)|((proof&&!fault)?STATUS_BASELINE:0)|(busy?STATUS_BUSY:0);
 for(unsigned i=0;i<30;++i){const manual_slot_t *v=&m->slots[i];s.eq[i]=v->value.confirmed;
  if(v->value.confirmed_known&&v->value.verified_mask==3)s.eq_known|=1u<<i;
  else if(proof&&!v->member[0].baseline&&!v->member[1].baseline&&v->member[0].target.verified&&v->member[1].target.verified){s.eq[i]=0;s.eq_known|=1u<<i;}}
 for(unsigned i=0;i<3;++i){s.available[i]=scott_manual_available(m,i);s.gain[i]=gain_current?g->relative[i]:0;if(gain_current&&g->relative_known[i])s.gain_known|=1u<<i;if(g->verified_binding[i])s.gain_caps|=1u<<i;}
 if(slot){s.snapshot=slot->eq_token;}
 memcpy(s.xml,xml,32);memcpy(s.live,live->sha256,32);
 const scott_names_t *names=scott_mini_names();if(names)for(unsigned i=0;i<10;++i)if(names->known[i]==1||names->known[i]==4){s.names_known|=1u<<i;memcpy(s.names[i],names->names[i],15);}
 uint8_t mini_status[64];scott_mini_status(mini_status);
 uint32_t now=ms();portENTER_CRITICAL(&lock);
 if(result==CONSOLE_PENDING){
  uint32_t token=worker_token;bool done=false,failed=fault||(u32(mini_status+16)==worker_token+(last_command.operation==CONSOLE_NAMES?1:0)&&mini_status[28]);
  if(last_command.operation==CONSOLE_PRESET||last_command.operation==CONSOLE_INSPECT)token=worker_token+(last_command.operation==CONSOLE_PRESET?1:0);
  if(last_command.operation==CONSOLE_EQ){const manual_value_t *v=&m->slots[last_command.group*10+last_command.band].value;
   done=v->sequence==token&&(v->status==MANUAL_CONFIRMED||v->status==MANUAL_UNCHANGED);failed|=v->sequence==token&&(v->status==MANUAL_REJECTED||v->status==MANUAL_UNCERTAIN);}
  else if(last_command.operation==CONSOLE_GAIN||last_command.operation==CONSOLE_GAIN_READ){done=g->token==token&&(g->state==GAIN_APPLIED||g->state==GAIN_INSPECTED);failed|=g->token==token&&(g->state==GAIN_REJECTED||g->state==GAIN_UNCERTAIN);}
  else if(last_command.operation==CONSOLE_BYPASS){done=!busy&&o->state==(last_command.target?OVERLAY_BYPASSED:OVERLAY_ACTIVE);failed|=o->state==OVERLAY_UNCERTAIN;}
  else if(last_command.operation==CONSOLE_NAMES){token=worker_token+1;done=names&&names->token==token&&names->phase==NAMES_DONE;failed|=names&&names->token==token&&names->phase==NAMES_FAILED;}
  else {done=preflight!=1&&slot&&slot->token==token&&slot->query_valid&&slot->bracketed&&(slot->phase==SLOT_EQ_DONE||slot->phase==SLOT_QUERY_DONE)&&!slot->hold;failed|=slot&&slot->token==token&&slot->phase==SLOT_FAILED;}
  if(slot&&(slot->token==worker_token||slot->token==worker_token+1)&&slot->error)failed=true;
  if(failed)result=CONSOLE_UNCERTAIN;else if(done){result=CONSOLE_CONFIRMED;if(last_command.operation==CONSOLE_INSPECT||last_command.operation==CONSOLE_PRESET)inspected=proof;}
 }
 bool follow=result==CONSOLE_PENDING&&preflight==1&&slot&&slot->token==worker_token&&slot->phase==SLOT_QUERY_DONE&&slot->query_valid;
 scott_console_command_t follow_command=last_command;uint32_t follow_epoch=operation_epoch,follow_token=worker_token;
 if(follow)preflight=2;
 uint32_t observed=m->last_sequence;if(g->token>observed)observed=g->token;if(slot&&slot->token>observed)observed=slot->token;if(names&&names->token>observed)observed=names->token;
 const unsigned token_offsets[]={16,20,32};for(unsigned i=0;i<3;++i){uint32_t v=u32(mini_status+token_offsets[i]);if(v>observed)observed=v;}
 if(observed>token_floor)token_floor=observed;
 s.owned=owned;state=s;modified=owned;sample_at=now;sampled=true;portEXIT_CRITICAL(&lock);
 if(follow){
  bool ok=false;
  if(!(s.flags&STATUS_BLE)&&scott_control_epoch()==follow_epoch&&!slot->hold){
   uint8_t p[16]={1,0,0,1};p32(p+8,follow_command.generation);
   if(follow_command.operation==CONSOLE_PRESET){p[1]=3;p[2]=follow_command.target;p32(p+4,follow_token+1);ok=scott_slot_request_for(p,16,follow_epoch);}
   else {p[1]=1;p32(p+4,follow_token+1);ok=scott_mini_request_for(p,16,follow_epoch);}
  }
  if(!ok){portENTER_CRITICAL(&lock);result=CONSOLE_UNCERTAIN;portEXIT_CRITICAL(&lock);}
 }
}
static void command(const scott_console_command_t *c,uint32_t now){
 if(c->boot!=controller_boot||!c->sample_sequence||(uint32_t)(wire_sequence-c->sample_sequence)>3||scott_ble_connected())return; /* Mini has priority. */
 portENTER_CRITICAL(&lock);
 bool current=lease&&(uint32_t)(now-last_rx)<2000;
 if(c->operation==CONSOLE_HELLO){
  if((current&&client!=c->client)||c->client==previous_client){portEXIT_CRITICAL(&lock);return;}
  if(client==c->client&&c->sequence<=last_sequence){portEXIT_CRITICAL(&lock);return;}
  if(!current||client!=c->client){if(client!=c->client){previous_client=client;last_sequence=0;}client=c->client;pending=false;lease=true;inspected=false;++session_epoch;}
  if(c->sequence>last_sequence){last_sequence=c->sequence;last_rx=now;}
  portEXIT_CRITICAL(&lock);return;
 }
 bool valid=current&&client==c->client&&c->sequence>last_sequence&&sampled&&(uint32_t)(now-sample_at)<1500&&result!=CONSOLE_PENDING&&token_floor<UINT32_MAX-8;
 scott_console_state_t s=state;s.boot=controller_boot;
 valid=valid&&scott_console_context(c,&s)&&!(s.flags&(STATUS_BLE|STATUS_BUSY|STATUS_FAULT));
 bool inspection=c->operation==CONSOLE_INSPECT;
 if(inspection&&modified)valid=false;
 valid=valid&&(s.flags&STATUS_HEALTHY)&&(inspection||(inspected&&((s.flags&(STATUS_HEALTHY|STATUS_BASELINE))==(STATUS_HEALTHY|STATUS_BASELINE)&&s.slot&&s.snapshot)));
 if(!valid){portEXIT_CRITICAL(&lock);return;}
 last_sequence=c->sequence;last_rx=now;last_command=*c;worker_token=(token_floor+4u)&~3u;token_floor=worker_token+2;result=CONSOLE_REJECTED;
 portEXIT_CRITICAL(&lock);
 uint32_t request_epoch=scott_control_epoch();if(!(request_epoch&0x80000000u))return;
 bool ok=false;uint8_t p[16]={1,0,0,1};p32(p+4,worker_token);p32(p+8,c->generation);
 switch(c->operation){
 case CONSOLE_EQ:
  if((s.eq_known&(1u<<(c->group*10+c->band)))&&(s.available[c->group]&(1u<<c->band))&&c->value>=-600&&c->value<=200){
   portENTER_CRITICAL(&lock);if(!pending){queued=(manual_command_t){1,c->group,c->band,c->value,worker_token,c->generation};queued_at=now;pending=true;ok=true;}portEXIT_CRITICAL(&lock);}break;
 case CONSOLE_GAIN:case CONSOLE_GAIN_READ:
  if(c->operation==CONSOLE_GAIN_READ||((s.gain_known&s.gain_caps&(1u<<c->group))&&c->value>=-2000&&c->value<=300)){
   p[1]=c->operation==CONSOLE_GAIN?5:4;p[2]=c->group;p[12]=(uint8_t)((uint16_t)c->value>>8);p[13]=(uint8_t)c->value;ok=scott_mini_request_for(p,16,request_epoch);}break;
 case CONSOLE_BYPASS:p[1]=c->target?2:3;ok=scott_mini_request_for(p,16,request_epoch);break;
 case CONSOLE_PRESET:
  if(c->sequence<=0x3fffffffu&&c->target>=1&&c->target<=10&&c->target!=s.slot&&(s.names_known&(1u<<(c->target-1)))){p[1]=1;p32(p+4,worker_token);ok=scott_slot_request_for(p,16,request_epoch);}break;
 case CONSOLE_INSPECT:if(c->sequence<=0x3fffffffu){p[1]=4;p32(p+4,worker_token);ok=scott_slot_request_for(p,16,request_epoch);}break;
 case CONSOLE_NAMES:if(c->sequence<=0x3fffffffu){p[1]=1;p32(p+4,worker_token);ok=scott_slot_request_for(p,16,request_epoch);}break;
 default:break;
 }
 portENTER_CRITICAL(&lock);preflight=ok&&(c->operation==CONSOLE_PRESET||c->operation==CONSOLE_NAMES)?1:0;operation_epoch=request_epoch;result=ok?CONSOLE_PENDING:CONSOLE_REJECTED;portEXIT_CRITICAL(&lock);
}
void scott_console_tick(uint32_t boot,uint32_t sequence,uint32_t now){
 controller_boot=boot;wire_sequence=sequence;
 if(scott_ble_connected()){portENTER_CRITICAL(&lock);pending=false;lease=false;inspected=false;if(result==CONSOLE_PENDING)result=CONSOLE_UNCERTAIN;portEXIT_CRITICAL(&lock);}
 static uint8_t bytes[CONSOLE_COMMAND_BYTES];static unsigned used;
 uint8_t incoming[256];int n=uart_read_bytes(UART_NUM_1,incoming,sizeof(incoming),0);
 for(int i=0;i<n;++i){if(used==sizeof(bytes))memmove(bytes,bytes+1,--used);bytes[used++]=incoming[i];
  if(used==sizeof(bytes)){scott_console_command_t c;if(scott_console_command_decode(bytes,&c)){used=0;command(&c,now);}}}
 scott_console_state_t s;portENTER_CRITICAL(&lock);s=state;s.age_ms=sampled?now-sample_at:UINT32_MAX;
 s.command=last_command.sequence;s.operation=last_command.operation;s.group=last_command.group;s.band=last_command.band;s.result=result;
 s.client=lease&&(uint32_t)(now-last_rx)<2000?client:0;
 portEXIT_CRITICAL(&lock);s.boot=boot;s.sequence=sequence;
 uint8_t out[CONSOLE_STATE_BYTES];scott_console_encode(&s,out);(void)uart_write_bytes(UART_NUM_1,out,sizeof(out));
}
#endif

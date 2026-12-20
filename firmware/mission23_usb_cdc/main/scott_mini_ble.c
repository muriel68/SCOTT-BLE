#include "scott_mini_ble.h"
#include "scott_ble.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include <string.h>
#include "sdkconfig.h"
#if CONFIG_SCOTT_SCREEN_CONTROL
#include "scott_console_service.h"
#define scott_ble_connected scott_control_connected
#define scott_ble_epoch scott_control_epoch
#endif
typedef struct {scott_names_t names;uint8_t status[64],pages[10][176],page;bool pending;unsigned operation,gain_group;int gain_value;uint32_t token,generation,epoch,last_epoch,last_token,completed_token;uint8_t error;uint8_t eq_request[16],eq_result[EQ_VIEW_BYTES];bool eq_pending,eq_inflight;uint32_t eq_epoch,eq_last_token;} mini_t;
static mini_t *mini;
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put32(uint8_t *p,uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
bool scott_mini_init(void){mini=heap_caps_calloc(1,sizeof(*mini),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return mini!=NULL;}
scott_names_t *scott_mini_names(void){return mini?&mini->names:NULL;}
bool scott_mini_request_for(const uint8_t *p,size_t size,uint32_t expected_epoch){
 if(!mini||size!=16||p[0]!=1||p[1]<1||p[1]>6||(p[1]>=4?p[2]>=3:p[2]!=0)||p[3]!=1||!get32(p+4)||(p[1]!=5&&(p[12]||p[13]))||p[14]||p[15]||!scott_ble_connected())return false;
 int gain=(int16_t)((uint16_t)p[12]<<8|p[13]);if(p[1]==5&&(gain>300||gain < -2000))return false;
 uint32_t epoch=scott_ble_epoch();if(expected_epoch&&epoch!=expected_epoch)return false;portENTER_CRITICAL(&lock);if(epoch!=mini->last_epoch){mini->last_epoch=epoch;mini->last_token=0;}
 bool ok=(p[1]<5||(mini->status[61]&(1u<<p[2])))&&!mini->pending&&!mini->status[15]&&get32(p+8)==get32(mini->status+4)&&get32(p+4)>mini->last_token;
 if(ok){mini->pending=true;mini->operation=p[1];mini->gain_group=p[2];mini->gain_value=gain;mini->token=get32(p+4);mini->generation=get32(p+8);mini->epoch=epoch;mini->last_token=mini->token;mini->status[15]=1;}
 portEXIT_CRITICAL(&lock);return ok;
}
bool scott_mini_request(const uint8_t *p,size_t n){return scott_mini_request_for(p,n,0);}

bool scott_mini_take(unsigned *op,uint32_t *token,uint32_t gen){if(!mini)return false;uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);bool ok=mini->pending&&epoch==mini->epoch&&gen==mini->generation;if(mini->pending){mini->pending=false;if(ok){*op=mini->operation;*token=mini->token;}}portEXIT_CRITICAL(&lock);return ok;}
void scott_mini_publish(const scott_manual_t *m,const scott_overlay_t *o,uint8_t reported,bool valid,bool busy){
 if(!mini)return;
 scott_names_t *n=&mini->names;uint8_t p[64]={1,1,(uint8_t)n->phase,(uint8_t)o->state};put32(p+4,m->generation);put32(p+8,n->token);p[12]=(uint8_t)n->completed;p[13]=valid?reported:0;p[14]=m->fault;p[15]=(uint8_t)(busy||o->state==OVERLAY_BYPASSING||o->state==OVERLAY_ENABLING);put32(p+16,mini->completed_token);p[28]=mini->error;put32(p+20,m->last_sequence);put32(p+24,m->verified_revision);p[31]=1;put32(p+32,mini->eq_last_token);p[29]=(uint8_t)(m->active||m->resetting);for(unsigned i=0;i<30;++i)for(unsigned j=0;j<2;++j)if(m->slots[i].member[j].baseline&&memcmp(m->slots[i].member[j].last,m->slots[i].member[j].original,20)){++p[30];break;}for(unsigned i=0;i<30;++i)if(m->slots[i].pending)p[29]=1;
 portENTER_CRITICAL(&lock);
 // Retain scalar telemetry until its owner publishes the next complete update.
 // GATT readers must never see transient zero capabilities between publications.
 if(get32(mini->status+4)==m->generation){memcpy(p+36,mini->status+36,26);}
 memcpy(mini->status,p,64);
 for(unsigned i=0;i<10;++i){uint8_t *r=mini->pages[i];memset(r,0,176);r[0]=1;r[1]=(uint8_t)(i+1);r[2]=n->known[i];put32(r+4,n->generation);put32(r+8,n->token);memcpy(r+16,n->hash[i],32);memcpy(r+48,n->names[i],128);}
 portEXIT_CRITICAL(&lock);
}
void scott_mini_result(uint32_t token,uint8_t error){if(mini){mini->completed_token=token;mini->error=error;}}
void scott_mini_status(uint8_t p[64]){memset(p,0,64);p[0]=1;if(!mini)return;portENTER_CRITICAL(&lock);memcpy(p,mini->status,64);portEXIT_CRITICAL(&lock);}
bool scott_mini_select(const uint8_t *p,size_t n){if(!mini||n!=12||p[0]!=1||p[1]<1||p[1]>10||p[2]||p[3])return false;portENTER_CRITICAL(&lock);bool ok=get32(p+4)==get32(mini->status+4)&&get32(p+8)==get32(mini->status+8);if(ok)mini->page=(uint8_t)(p[1]-1);portEXIT_CRITICAL(&lock);return ok;}
void scott_mini_page(uint8_t p[176]){memset(p,0,176);if(!mini)return;portENTER_CRITICAL(&lock);memcpy(p,mini->pages[mini->page],176);portEXIT_CRITICAL(&lock);}

bool scott_mini_eq_request(const uint8_t *p,size_t size){
 if(!mini||size!=16||p[0]!=1||p[1]>=3||p[2]>=10||p[3]<1||p[3]>10||!get32(p+4)||!get32(p+12)||!scott_ble_connected())return false;
 uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);
 if(mini->eq_epoch!=epoch){mini->eq_epoch=epoch;mini->eq_last_token=0;mini->eq_pending=mini->eq_inflight=false;memset(mini->eq_result,0,EQ_VIEW_BYTES);}
 bool ok=!mini->eq_pending&&!mini->eq_inflight&&get32(p+8)==get32(mini->status+4)&&get32(p+4)>mini->eq_last_token;
 if(ok){memcpy(mini->eq_request,p,16);mini->eq_pending=true;mini->eq_last_token=get32(p+4);memset(mini->eq_result,0,EQ_VIEW_BYTES);uint8_t *r=mini->eq_result;r[0]=1;r[1]=EQ_VIEW_PENDING;r[2]=p[1];r[3]=p[2];r[16]=p[3];memcpy(r+4,p+4,12);}
 portEXIT_CRITICAL(&lock);return ok;
}
void scott_mini_eq_process(const scott_manual_t *m,const scott_live_t *live,const scott_slot_t *s,unsigned index,const uint8_t xml[32],bool healthy){
 if(!mini)return;
 uint32_t epoch=scott_ble_epoch();bool connected=scott_ble_connected();uint8_t request[16];bool take=false;
 bool coherent=!m->active&&!m->waiting&&!m->resetting;for(unsigned i=0;i<30;++i)if(m->slots[i].pending)coherent=false;
 portENTER_CRITICAL(&lock);
 if(!connected||mini->eq_epoch!=epoch){mini->eq_pending=false;memset(mini->eq_result,0,EQ_VIEW_BYTES);}
 else if(mini->eq_pending){memcpy(request,mini->eq_request,16);mini->eq_pending=false;mini->eq_inflight=true;take=true;}
 else if(mini->eq_result[1]==EQ_VIEW_COMPLETE&&(!healthy||!s||s->hold||scott_slot_busy(s)||!s->query_valid||!s->bracketed||m->fault||get32(mini->eq_result+8)!=m->generation||get32(mini->eq_result+12)!=s->eq_token||mini->eq_result[16]!=s->reported||memcmp(mini->eq_result+24,xml,32))){mini->eq_result[1]=EQ_VIEW_FAILED;mini->eq_result[18]=1;}
 // A revision/coherence transition is normal worker progress, not loss of snapshot identity.
 // Refresh from the same request in the owner; the builder retains every context/fault guard.
 else if(mini->eq_result[1]==EQ_VIEW_COMPLETE&&(get32(mini->eq_result+20)!=m->verified_revision||!!(mini->eq_result[19]&2)!=coherent)){
  memcpy(request,mini->eq_request,16);mini->eq_inflight=true;take=true;
 }
 portEXIT_CRITICAL(&lock);
 if(!take)return;
 uint8_t result[EQ_VIEW_BYTES];scott_eq_view(request,m,live,s,index,xml,healthy,result);
 bool current=scott_ble_connected()&&scott_ble_epoch()==epoch;
 portENTER_CRITICAL(&lock);if(current&&mini->eq_epoch==epoch)memcpy(mini->eq_result,result,EQ_VIEW_BYTES);else if(mini->eq_epoch==epoch)memset(mini->eq_result,0,EQ_VIEW_BYTES);mini->eq_inflight=false;portEXIT_CRITICAL(&lock);
}
void scott_mini_eq_result(uint8_t p[EQ_VIEW_BYTES]){
 memset(p,0,EQ_VIEW_BYTES);p[0]=1;if(!mini)return;
 uint32_t epoch=scott_ble_epoch();bool connected=scott_ble_connected();portENTER_CRITICAL(&lock);
 if(connected&&mini->eq_epoch==epoch&&mini->eq_result[0]==1&&get32(mini->eq_result+8)==get32(mini->status+4))memcpy(p,mini->eq_result,EQ_VIEW_BYTES);
 portEXIT_CRITICAL(&lock);
}

unsigned scott_mini_gain_group(void){if(!mini)return 3;portENTER_CRITICAL(&lock);unsigned group=mini->gain_group;portEXIT_CRITICAL(&lock);return group;}
void scott_mini_gain_publish(const scott_gain_t *s){
 if(!mini)return;
 portENTER_CRITICAL(&lock);uint8_t *p=mini->status;p[36]=(uint8_t)s->state;p[37]=s->group;p[38]=s->read_mask;p[39]=s->error;put32(p+40,s->token);unsigned group=s->group<3?s->group:0;memcpy(p+44,s->last[group*2],4);memcpy(p+48,s->last[group*2+1],4);p[52]=(uint8_t)((uint16_t)s->requested>>8);p[53]=(uint8_t)s->requested;p[54]=s->relative_known[group];p[55]=s->mask;p[56]=(uint8_t)((uint16_t)s->relative[group]>>8);p[57]=(uint8_t)s->relative[group];p[60]=1;p[61]=(uint8_t)((s->verified_binding[0]?1:0)|(s->verified_binding[1]?2:0)|(s->verified_binding[2]?4:0)); // Explicit per-group bench authority.
 if(s->state==GAIN_BUSY){p[15]=1;}
 portEXIT_CRITICAL(&lock);
}

int scott_mini_gain_value(void){if(!mini)return 1;portENTER_CRITICAL(&lock);int gain=mini->gain_value;portEXIT_CRITICAL(&lock);return gain;}

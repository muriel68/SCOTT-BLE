#include "scott_slot_ble.h"
#include "scott_ble.h"
#include "scott_eq_catalog.h"
#include "scott_link.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"
#include <string.h>
#include "sdkconfig.h"
#if CONFIG_SCOTT_SCREEN_CONTROL
#include "scott_console_service.h"
#define scott_ble_connected scott_control_connected
#define scott_ble_epoch scott_control_epoch
#endif
typedef struct {scott_slot_t core;uint8_t status[320],words[6][30][20];bool pending;unsigned operation;uint32_t token,epoch,generation,last_token,last_epoch;uint8_t expected,page;} service_t;
static service_t *service;
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static void put16(uint8_t *p,unsigned n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
bool scott_slot_service_init(void){service=heap_caps_calloc(1,sizeof(*service),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return service!=NULL;}
scott_slot_t *scott_slot_owner(void){return service?&service->core:NULL;}
bool scott_slot_request_for(const uint8_t *p,size_t n,uint32_t expected_epoch){
 if(!service||n!=16||p[0]!=1||p[1]<1||p[1]>4||p[2]>10||p[3]!=1||p[12]||p[13]||p[14]||p[15]||!get32(p+4)||!scott_ble_connected())return false;
 if(p[1]==3){
#if !CONFIG_SCOTT_TEN_BAND_BENCH_WRITES
  return false;
#endif
  if(p[2]<1||p[2]>10)return false;
 }
 uint32_t epoch=scott_ble_epoch();if(expected_epoch&&epoch!=expected_epoch)return false;portENTER_CRITICAL(&lock);
 if(epoch!=service->last_epoch){service->last_epoch=epoch;service->last_token=0;}
 bool ok=!service->pending&&!(service->status[15]&32)&&get32(p+4)>service->last_token&&get32(p+8)==get32(service->status+4);
 if(ok){service->status[15]|=32;service->pending=true;service->operation=p[1];service->expected=p[2];service->token=get32(p+4);service->generation=get32(p+8);service->epoch=epoch;service->last_token=service->token;}
 portEXIT_CRITICAL(&lock);return ok;
}
bool scott_slot_request(const uint8_t *p,size_t n){return scott_slot_request_for(p,n,0);}

bool scott_slot_take(unsigned *op,uint32_t *token,uint8_t *expected,uint32_t gen){if(!service)return false;uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);bool ok=service->pending&&epoch==service->epoch&&gen==service->generation;if(service->pending){service->pending=false;if(ok){*op=service->operation;*token=service->token;*expected=service->expected;}}portEXIT_CRITICAL(&lock);return ok;}
void scott_slot_publish(uint8_t candidate,const char *profile,const uint8_t xml[32],const uint8_t *identity){
 if(!service)return;
 scott_slot_t *s=&service->core;uint8_t p[320]={1,(uint8_t)s->phase,s->reported,candidate};put32(p+4,s->generation);put32(p+8,s->token);p[12]=s->expected;p[13]=s->operation;p[14]=s->hold;
 bool fresh=s->query_valid&&s->phase!=SLOT_FAILED&&s->eq.state==LIVE_DONE&&s->eq.generation==s->generation&&s->eq_token&&s->snapshot_slot==s->reported;
 p[15]=(uint8_t)((s->query_valid?1:0)|(fresh?2:0)|(s->bracketed?4:0)|(s->previous_valid?8:0)|(s->expected&&s->reported==s->expected?16:0)|(scott_slot_busy(s)?32:0));put16(p+16,s->eq.completed);put16(p+18,s->changed);p[20]=s->previous_slot;p[21]=s->snapshot_slot;p[22]=(uint8_t)s->error;put32(p+24,s->eq_token);put32(p+28,s->previous_generation);
 memcpy(p+32,scott_slot_query,7);memcpy(p+40,s->rx,s->used<=8?s->used:8);if(fresh)memcpy(p+48,s->eq.sha256,32);memcpy(p+80,s->previous_hash,32);if(xml)memcpy(p+112,xml,32);
 size_t n=profile?strlen(profile):0;if(n>127)n=127;p[144]=(uint8_t)n;if(n)memcpy(p+145,profile,n);
 if(identity&&scott_identity_valid(identity,179))for(unsigned i=4;i+10<178;++i)if(identity[i]>='0'&&identity[i]<='9'&&identity[i+4]=='.'&&identity[i+7]=='.'){unsigned j=0;while(i+j<178&&identity[i+j]>=32&&identity[i+j]<127&&j<31){p[272+j]=identity[i+j];++j;}break;}
 memcpy(p+304,s->changed_output,6);
 p[310]=s->selection_attempted;p[311]=s->selection_ack;p[312]=s->selection_target;p[314]=s->selection_reported;p[315]=s->selection_matched;p[317]=1;
#if CONFIG_SCOTT_TEN_BAND_BENCH_WRITES
 p[313]=1;
#endif
 portENTER_CRITICAL(&lock);if(fresh&&(get32(service->status+24)!=s->eq_token||get32(service->status+4)!=s->generation))memcpy(service->words,s->eq.words,sizeof(service->words));memcpy(service->status,p,sizeof(p));portEXIT_CRITICAL(&lock);
}
void scott_slot_status(uint8_t p[320]){memset(p,0,320);p[0]=1;if(!service){p[1]=SLOT_FAILED;p[22]=SLOT_UNCERTAIN;return;}portENTER_CRITICAL(&lock);memcpy(p,service->status,320);portEXIT_CRITICAL(&lock);}
bool scott_slot_select(const uint8_t *p,size_t n){if(!service||n!=12||p[0]!=1||p[1]>=36||p[2]||p[3])return false;portENTER_CRITICAL(&lock);bool ok=(service->status[15]&2)&&get32(p+4)==get32(service->status+24)&&get32(p+8)==get32(service->status+4);if(ok)service->page=p[1];portEXIT_CRITICAL(&lock);return ok;}
void scott_slot_page(uint8_t p[136]){memset(p,0,136);if(!service)return;portENTER_CRITICAL(&lock);if(service->status[15]&2){unsigned page=service->page,start=page*5;p[0]=1;p[1]=(uint8_t)page;p[2]=5;memcpy(p+4,service->status+4,4);memcpy(p+8,service->status+24,4);put16(p+12,start);for(unsigned i=0;i<5;++i){unsigned stage=start+i,out=stage/30,filter=stage%30;uint8_t *r=p+16+i*24;r[0]=(uint8_t)out;r[1]=(uint8_t)filter;put16(r+2,scott_eq_stage[out][filter]);memcpy(r+4,service->words[out][filter],20);}}portEXIT_CRITICAL(&lock);}
void scott_slot_service_invalidate(void){if(!service)return;service->core.query_valid=false;service->core.bracketed=false;service->core.reported=0;if(scott_slot_busy(&service->core))scott_slot_fail(&service->core,SLOT_SESSION);portENTER_CRITICAL(&lock);service->pending=false;service->status[15]=0;service->status[2]=0;service->status[1]=SLOT_FAILED;service->status[22]=SLOT_SESSION;portEXIT_CRITICAL(&lock);}

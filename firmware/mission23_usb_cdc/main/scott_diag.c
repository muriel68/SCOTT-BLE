#include "scott_diag.h"
#include "sdkconfig.h"
#if CONFIG_SCOTT_UART_STATUS
#include "scott_uart_status.h"
#endif
#if CONFIG_SCOTT_DIAGNOSTICS
#include "scott_ble.h"
#include "scott_mic.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#ifndef SCOTT_SOURCE_SHA
#define SCOTT_SOURCE_SHA "unavailable"
#endif
typedef struct {uint32_t magic,boots;uint8_t last[JOURNAL_RECORD];uint32_t checksum;} retained_t;
static RTC_NOINIT_ATTR retained_t retained;
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static scott_journal_t journal;
static uint8_t metadata[DIAG_PACKET-32],export_meta[DIAG_PACKET-32],records[JOURNAL_CAPACITY][JOURNAL_RECORD];
static unsigned count,page,pages;static uint32_t token,export_epoch,boot,reset_reason,snapshot_at;static scott_health_t health;static bool mic_pressure;static uint32_t mic_health_ms;
static void p32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static uint32_t g32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
void scott_diag_event(uint8_t sub,uint8_t severity,uint16_t code,uint32_t gen,uint32_t correlation,uint32_t a,uint32_t b,uint32_t c){portENTER_CRITICAL(&lock);scott_journal_add(&journal,(uint32_t)(esp_timer_get_time()/1000),severity,sub,code,gen,correlation,a,b,c);if(severity>=2){memcpy(retained.last,journal.records[(journal.next-2)%JOURNAL_CAPACITY],JOURNAL_RECORD);retained.checksum=scott_journal_checksum((const uint8_t *)&retained,sizeof(retained)-4);}portEXIT_CRITICAL(&lock);}
void scott_diag_init(void){bool valid=retained.magic==0x53434a31&&retained.checksum==scott_journal_checksum((const uint8_t *)&retained,sizeof(retained)-4);if(!valid)memset(&retained,0,sizeof(retained));memcpy(metadata+72,retained.last,JOURNAL_RECORD);retained.magic=0x53434a31;boot=++retained.boots;retained.checksum=scott_journal_checksum((const uint8_t *)&retained,sizeof(retained)-4);reset_reason=(uint32_t)esp_reset_reason();strncpy((char *)metadata,esp_app_get_description()->version,31);const char sha[]=SCOTT_SOURCE_SHA;memcpy(metadata+32,sha,sizeof(sha)-1<40?sizeof(sha)-1:40);scott_journal_begin(&journal);scott_diag_event(1,0,J_BOOT,0,0,reset_reason,valid,boot);
#if CONFIG_SCOTT_UART_STATUS
scott_uart_status_init();
#endif
}
bool scott_diag_optional_allowed(void){portENTER_CRITICAL(&lock);bool allowed=!health.shed;portEXIT_CRITICAL(&lock);return allowed;}
void scott_diag_owner(const scott_manual_t *m,const scott_live_t *live,unsigned slot,unsigned rx_depth){
 static uint32_t last,maximum,last_health,last_gen,last_revision;static unsigned last_slot,last_state;static uint8_t hash[32];static unsigned baseline_reason;static uint8_t baseline_control;static uint16_t baseline_address;static bool proof,last_alloc,last_healthy,last_connected;
 uint32_t now=(uint32_t)(esp_timer_get_time()/1000),gap=last?now-last:0;if(gap>maximum)maximum=gap;last=now;
 bool busy=m->active||m->waiting||m->resetting;for(unsigned i=0;i<30;++i)if(m->slots[i].pending)busy=true;
 bool changed=last_alloc!=m->allocated||last_healthy!=m->healthy||last_connected!=m->connected||last_gen!=m->generation||last_revision!=m->verified_revision||last_slot!=slot||last_state!=live->state||memcmp(hash,live->sha256,32);
 if(changed&&!busy){baseline_reason=scott_baseline_check(m,live,&baseline_control,&baseline_address);proof=baseline_reason==0;last_alloc=m->allocated;last_healthy=m->healthy;last_connected=m->connected;last_gen=m->generation;last_revision=m->verified_revision;last_slot=slot;last_state=live->state;memcpy(hash,live->sha256,32);}
 portENTER_CRITICAL(&lock);p32(metadata+104,m->generation);metadata[108]=(uint8_t)(proof&&!m->fault&&m->healthy&&!busy);metadata[109]=(uint8_t)slot;metadata[110]=(uint8_t)m->fault;metadata[111]=(uint8_t)scott_ble_connected();metadata[172]=(uint8_t)baseline_reason;metadata[173]=baseline_control;metadata[174]=(uint8_t)(baseline_address>>8);metadata[175]=(uint8_t)baseline_address;p32(metadata+128,(uint32_t)uxTaskGetStackHighWaterMark(NULL));p32(metadata+132,now);p32(metadata+136,maximum);if(rx_depth>g32(metadata+144))p32(metadata+144,rx_depth);portEXIT_CRITICAL(&lock);
#if CONFIG_SCOTT_UART_STATUS
 scott_status_t status={.generation=m->generation,.revision=m->verified_revision,
  .slot=(uint8_t)slot,.flags=(m->healthy?STATUS_HEALTHY:0)|(scott_ble_connected()?STATUS_BLE:0)|
   (m->fault?STATUS_FAULT:0)|((proof&&!m->fault&&m->healthy&&!busy)?STATUS_BASELINE:0)|(busy?STATUS_BUSY:0),
  .baseline_reason=(uint8_t)baseline_reason,.baseline_control=baseline_control,.baseline_address=baseline_address};
 scott_uart_status_publish(&status);
#endif
 if(now-last_health<1000||m->active)return;
 last_health=now;uint32_t free=(uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),minimum=(uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),dma=(uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA),psram=(uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);// Running I2S already owns its DMA buffers; spare contiguous DMA is a startup gate.
 bool bad=free<8192||(!scott_mic_busy()&&dma<4096)||(now-mic_health_ms<3000&&mic_pressure);
 portENTER_CRITICAL(&lock);p32(metadata+112,free);p32(metadata+116,minimum);p32(metadata+120,dma);p32(metadata+124,psram);bool transition=scott_health_sample(&health,bad);metadata[148]=health.shed;portEXIT_CRITICAL(&lock);if(transition)scott_diag_event(6,health.shed?1:0,health.shed?J_RESOURCE_SHED:J_RESOURCE_CLEAR,m->generation,0,free,dma,0);if(gap>3000)scott_diag_event(6,1,J_OWNER_GAP,m->generation,0,gap,0,0);
}
bool scott_diag_select(const uint8_t *p,size_t n){if(n!=8||p[0]!=1||(p[1]!=1&&p[1]!=2)||!g32(p+4)||!scott_ble_connected())return false;unsigned requested=(unsigned)p[2]<<8|p[3];uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);bool ok=true;if(p[1]==1){if(requested)ok=false;else{count=scott_journal_copy(&journal,records);memcpy(export_meta,metadata,sizeof(metadata));token=g32(p+4);export_epoch=epoch;snapshot_at=(uint32_t)(esp_timer_get_time()/1000);pages=1+(count+5)/6;page=0;}}else if(g32(p+4)!=token||epoch!=export_epoch||requested>=pages)ok=false;else page=requested;portEXIT_CRITICAL(&lock);return ok;}
void scott_diag_page(uint8_t p[DIAG_PACKET]){memset(p,0,DIAG_PACKET);portENTER_CRITICAL(&lock);p[0]=1;p[1]=page?1:0;p[3]=JOURNAL_RECORD;p32(p+4,token);p[8]=(uint8_t)(page>>8);p[9]=(uint8_t)page;p[10]=(uint8_t)(pages>>8);p[11]=(uint8_t)pages;p[12]=(uint8_t)(count>>8);p[13]=(uint8_t)count;p32(p+16,snapshot_at);p32(p+20,boot);p32(p+24,reset_reason);if(!page)memcpy(p+32,export_meta,sizeof(export_meta));else{unsigned at=(page-1)*6,n=count-at;if(n>6)n=6;p[2]=(uint8_t)n;memcpy(p+32,records[at],n*JOURNAL_RECORD);}portEXIT_CRITICAL(&lock);p32(p+28,scott_journal_checksum(p+32,DIAG_PACKET-32));}

void scott_diag_mic_health(uint32_t capture,uint32_t analysis,uint32_t controller,uint32_t overflows,uint32_t dropped){static uint32_t last_overflows,last_dropped,last;uint32_t now=(uint32_t)(esp_timer_get_time()/1000);if(now-last<1000)return;last=now;portENTER_CRITICAL(&lock);mic_pressure=(capture&&capture<768)||(analysis&&analysis<1024)||(controller&&controller<768)||overflows>last_overflows||dropped>last_dropped;mic_health_ms=now;p32(metadata+152,capture);p32(metadata+156,analysis);p32(metadata+160,controller);p32(metadata+164,overflows);p32(metadata+168,dropped);portEXIT_CRITICAL(&lock);last_overflows=overflows;last_dropped=dropped;}

#else
#include <string.h>
void scott_diag_init(void){}
void scott_diag_event(uint8_t a,uint8_t b,uint16_t c,uint32_t d,uint32_t e,uint32_t f,uint32_t g,uint32_t h){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;}
void scott_diag_owner(const scott_manual_t *m,const scott_live_t *l,unsigned s,unsigned d){(void)m;(void)l;(void)s;(void)d;}
bool scott_diag_optional_allowed(void){return true;}
bool scott_diag_select(const uint8_t *p,size_t n){(void)p;(void)n;return false;}
void scott_diag_page(uint8_t p[DIAG_PACKET]){memset(p,0,DIAG_PACKET);}
void scott_diag_mic_health(uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e){(void)a;(void)b;(void)c;(void)d;(void)e;}
#endif

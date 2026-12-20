#include "scott_mic_ble.h"
#include "scott_mic.h"
#include "scott_spectrum_service.h"
#include "scott_ble.h"
#include "scott_research_ble.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include <math.h>
#include <string.h>
#ifndef CONFIG_SCOTT_MIC_BLE_CAPTURE
#define CONFIG_SCOTT_MIC_BLE_CAPTURE 0
#endif
typedef struct {uint32_t id,epoch;unsigned slot;} request_t;
static bool available;
static QueueHandle_t requests;static StaticQueue_t queue_mem;static uint8_t queue_storage[4*sizeof(request_t)];
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static uint8_t status_cache[MIC_STATUS_BYTES],chunks[MIC_CHUNKS][MIC_CHUNK_BYTES],selected;
static scott_capture_result_t result;
static uint8_t levels[SCOTT_PCM_BINS*2],prepared[MIC_CHUNKS][MIC_CHUNK_BYTES];
static uint32_t read32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put32(uint8_t *p,uint32_t v){for(int i=3;i>=0;--i){p[i]=(uint8_t)v;v>>=8;}}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void level16(uint8_t *p,float v){int s=-32768;if(isfinite(v)){double value=round(v*100);if(value>32767)value=32767;if(value< -32767)value= -32767;s=(int)value;}put16(p,(uint16_t)s);}
static void publish(uint32_t id,unsigned state,unsigned error,const scott_mic_stats_t *s,uint32_t revision){
 uint8_t p[MIC_STATUS_BYTES]={1,(uint8_t)state,CONFIG_SCOTT_MIC_BLE_CAPTURE,(uint8_t)error};put32(p+4,id);put32(p+8,16000);put32(p+12,48000);
 if(s){p[2]|=s->continuous?2:0;put32(p+16,(uint32_t)s->samples_processed);put32(p+20,s->windows);put32(p+24,s->windows*512);put32(p+28,(uint32_t)s->analysis_tail_samples);put32(p+32,(uint32_t)s->queue_drop_samples);put32(p+36,s->dma_overflows);put32(p+40,(uint32_t)s->measured_us);put32(p+44,(uint32_t)s->elapsed_us);put32(p+60,s->min_internal_heap_bytes);put32(p+64,s->capture_stack_bytes);put32(p+68,s->analysis_stack_bytes);put16(p+76,(unsigned)(s->samples_read-s->warmup_discarded)*1000/48000);put32(p+88,(uint32_t)s->warmup_discarded);}
 put32(p+72,(uint32_t)uxTaskGetStackHighWaterMark(NULL));put16(p+78,MIC_CHUNKS);put16(p+80,SCOTT_PCM_BINS);put16(p+82,MIC_CHUNK_BINS);put16(p+84,SCOTT_PCM_N);put16(p+86,SCOTT_MIC_WARMUP);put32(p+92,revision);
 if(state==MIC_COMPLETE){put32(p+20,result.windows);put32(p+24,result.spectral_samples);put32(p+28,result.tail);level16(p+48,result.rms_dbfs);level16(p+50,result.peak_dbfs);level16(p+52,result.ac_dbfs);put16(p+54,(uint16_t)(int16_t)lroundf(result.dc*10000));put32(p+56,result.clipped);if(result.clipped)p[2]|=4;if(result.rms==0)p[2]|=8;if(result.tail)p[2]|=16;put32(p+96,scott_capture_hash(levels,sizeof(levels)));}
 portENTER_CRITICAL(&lock);memcpy(status_cache,p,sizeof(p));portEXIT_CRITICAL(&lock);scott_ble_mic_notify(p,sizeof(p));
}
static void controller(void *unused){
 (void)unused;bool active=false,aborted=false;uint32_t id=0,epoch=0,revision=0;unsigned state=MIC_IDLE,slot=0;int64_t last=0;
 for(;;){request_t q;
  for(unsigned i=0;i<4&&xQueueReceive(requests,&q,0)==pdTRUE;++i){if(!scott_ble_connected()||q.epoch!=scott_ble_epoch())continue;
   if(scott_capture_request(id,state,q.id)!=1)continue;
   if(scott_mic_busy())continue;
   id=q.id;epoch=q.epoch;slot=q.slot;scott_research_begin(slot,id,epoch);aborted=false;memset(&result,0,sizeof(result));scott_mic_config_t config={4,5,6,16000,3000,0,true,true};esp_err_t error=scott_mic_start_capture(&config,id);
   if(error!=ESP_OK){state=MIC_FAILED;publish(id,state,MIC_IO,NULL,++revision);continue;}
   active=true;state=MIC_CAPTURING;last=esp_timer_get_time();scott_mic_stats_t s;scott_mic_stats(&s);publish(id,state,MIC_OK,&s,++revision);
  }
  if(active){if(!scott_ble_connected()||scott_ble_epoch()!=epoch){aborted=true;scott_mic_request_stop();}
   scott_mic_stats_t s;scott_mic_stats(&s);unsigned next=(s.processing||aborted)?MIC_PROCESSING:MIC_CAPTURING;int64_t now=esp_timer_get_time();
   if(!scott_mic_busy()){
    bool complete=!aborted&&s.complete&&scott_mic_aggregate(&result)&&result.state==MIC_COMPLETE;
    if(complete){state=MIC_PROCESSING;publish(id,state,MIC_OK,&s,++revision);scott_capture_levels(&result,levels);for(unsigned chunk=0;chunk<MIC_CHUNKS;++chunk)(void)scott_capture_chunk(&result,chunk,prepared[chunk]);portENTER_CRITICAL(&lock);memcpy(chunks,prepared,sizeof(chunks));selected=0;portEXIT_CRITICAL(&lock);}
    scott_research_capture(slot,complete?&result:NULL,complete);
    state=complete?MIC_COMPLETE:MIC_FAILED;unsigned reason=aborted?MIC_INTERRUPTED:s.queue_drop_samples||s.dma_overflows?MIC_GAPS:MIC_IO;publish(id,state,complete?MIC_OK:reason,&s,++revision);active=false;
   }else if(next!=state||now-last>=250000){state=next;publish(id,state,MIC_OK,&s,++revision);last=now;}
  }
  scott_research_poll(active);
  scott_spectrum_poll();
  vTaskDelay(pdMS_TO_TICKS(25));
 }
}
bool scott_mic_ble_init(void){memset(status_cache,0,sizeof(status_cache));status_cache[0]=1;status_cache[2]=CONFIG_SCOTT_MIC_BLE_CAPTURE;put32(status_cache+8,16000);put32(status_cache+12,48000);put16(status_cache+78,MIC_CHUNKS);put16(status_cache+80,SCOTT_PCM_BINS);put16(status_cache+82,MIC_CHUNK_BINS);put16(status_cache+84,SCOTT_PCM_N);put16(status_cache+86,SCOTT_MIC_WARMUP);
 if(!CONFIG_SCOTT_MIC_BLE_CAPTURE)return true;
 (void)scott_research_init();
 requests=xQueueCreateStatic(4,sizeof(request_t),queue_storage,&queue_mem);
 available=requests&&xTaskCreatePinnedToCore(controller,"mic_control",6144,NULL,1,NULL,1)==pdPASS;
 if(!available){status_cache[1]=MIC_FAILED;status_cache[2]=0;status_cache[3]=MIC_IO;}
 return available;
}
bool scott_mic_ble_request(const uint8_t *p,size_t n){if(!CONFIG_SCOTT_MIC_BLE_CAPTURE||!available||!requests||!((n==6&&p[0]==1)||(n==7&&p[0]==2&&p[6]<3))||p[1]!=1||!scott_ble_connected())return false;
 uint32_t id=read32(p+2);portENTER_CRITICAL(&lock);int gate=scott_capture_request(read32(status_cache+4),status_cache[1],id);portEXIT_CRITICAL(&lock);if(gate<0)return false;
 request_t q={id,scott_ble_epoch(),n==7?p[6]:0};return xQueueSend(requests,&q,0)==pdTRUE;
}
void scott_mic_ble_status(uint8_t p[MIC_STATUS_BYTES]){portENTER_CRITICAL(&lock);memcpy(p,status_cache,MIC_STATUS_BYTES);portEXIT_CRITICAL(&lock);}
bool scott_mic_ble_select(const uint8_t *p,size_t n){if(n!=6||p[0]!=1||p[5]>=MIC_CHUNKS)return false;portENTER_CRITICAL(&lock);bool ok=status_cache[1]==MIC_COMPLETE&&read32(status_cache+4)==read32(p+1);if(ok)selected=p[5];portEXIT_CRITICAL(&lock);return ok;}
void scott_mic_ble_chunk(uint8_t p[MIC_CHUNK_BYTES]){portENTER_CRITICAL(&lock);memcpy(p,chunks[selected],MIC_CHUNK_BYTES);portEXIT_CRITICAL(&lock);}

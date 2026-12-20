#include "scott_spectrum_service.h"
#include "sdkconfig.h"
#include "scott_mic.h"
#include "scott_diag.h"
#include "scott_ble.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#ifndef CONFIG_SCOTT_LIVE_SPECTRUM
#define CONFIG_SCOTT_LIVE_SPECTRUM 0
#endif
// No USB headers, addresses, coefficients, profile storage or DSP calls here.
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static uint8_t cache[SPECTRUM_BYTES],latest[SPECTRUM_BANDS];
static bool wanted,subscribed;static uint32_t request_epoch,request_stream,produced;
static void put32(uint8_t *p,uint32_t n){for(int i=3;i>=0;--i){p[i]=(uint8_t)n;n>>=8;}}
static void put16(uint8_t *p,uint32_t n){if(n>65535)n=65535;p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
bool scott_spectrum_request(const uint8_t *p,size_t n){if(!CONFIG_SCOTT_LIVE_SPECTRUM||n!=6||p[0]!=1||p[1]>1||(p[1]&&!(p[2]|p[3]|p[4]|p[5]))||!scott_ble_connected())return false;uint32_t epoch=scott_ble_epoch();portENTER_CRITICAL(&lock);wanted=p[1]!=0;request_epoch=epoch;request_stream=(uint32_t)p[2]<<24|(uint32_t)p[3]<<16|(uint32_t)p[4]<<8|p[5];portEXIT_CRITICAL(&lock);return true;}
void scott_spectrum_subscribed(bool on){portENTER_CRITICAL(&lock);subscribed=on;if(!on)wanted=false;portEXIT_CRITICAL(&lock);}
void scott_spectrum_status(uint8_t out[SPECTRUM_BYTES]){portENTER_CRITICAL(&lock);memcpy(out,cache,SPECTRUM_BYTES);portEXIT_CRITICAL(&lock);out[0]=1;if(!CONFIG_SCOTT_LIVE_SPECTRUM){out[1]=3;out[2]=4;}}
void scott_spectrum_publish(const scott_spectrum_t *s){portENTER_CRITICAL(&lock);memcpy(latest,s->levels,sizeof(latest));produced=s->frames;cache[3]=s->silent;portEXIT_CRITICAL(&lock);}
void scott_spectrum_poll(void){
 if(!CONFIG_SCOTT_LIVE_SPECTRUM)return;
 static bool owned;static uint32_t epoch,stream,sequence,sent,dropped,last_produced;static uint8_t transfer[SPECTRUM_BYTES];static unsigned page=SPECTRUM_PAGES;static int64_t last_send,started,last_analysis;
 uint32_t current=scott_ble_epoch();bool connected=scott_ble_connected(),on;uint32_t desired_stream;portENTER_CRITICAL(&lock);on=wanted&&subscribed&&request_epoch==current;desired_stream=request_stream;portEXIT_CRITICAL(&lock);
 if(!connected||current!=epoch){if(owned)scott_mic_request_stop();owned=false;epoch=current;page=SPECTRUM_PAGES;portENTER_CRITICAL(&lock);if(request_epoch!=current)wanted=false;cache[1]=0;portEXIT_CRITICAL(&lock);return;}
#if CONFIG_SCOTT_DIAGNOSTICS
 if(on&&!scott_diag_optional_allowed()){portENTER_CRITICAL(&lock);wanted=false;cache[1]=3;cache[2]=5;portEXIT_CRITICAL(&lock);if(owned){scott_mic_request_stop();if(scott_mic_busy())return;owned=false;}return;}
#endif
 if(!on){if(owned){scott_mic_request_stop();if(scott_mic_busy())return;owned=false;
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_event(5,0,J_MIC_STOP,0,stream,produced,0,0);
#endif
 }portENTER_CRITICAL(&lock);if(cache[1]!=3)cache[1]=0;portEXIT_CRITICAL(&lock);page=SPECTRUM_PAGES;return;}
 if(owned&&on&&stream!=desired_stream){scott_mic_request_stop();if(scott_mic_busy())return;owned=false;page=SPECTRUM_PAGES;}
 if(!owned){
  if(scott_mic_busy()){portENTER_CRITICAL(&lock);cache[1]=3;cache[2]=3;wanted=false;portEXIT_CRITICAL(&lock);return;}
  portENTER_CRITICAL(&lock);memset(cache,0,sizeof(cache));cache[0]=1;cache[1]=1;produced=0;portEXIT_CRITICAL(&lock);
  if(scott_mic_start_live()!=0){
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_event(5,2,J_MIC_FAULT,0,desired_stream,1,0,0);
#endif
portENTER_CRITICAL(&lock);cache[1]=3;cache[2]=1;wanted=false;portEXIT_CRITICAL(&lock);return;}
#if CONFIG_SCOTT_DIAGNOSTICS
  scott_diag_event(5,0,J_MIC_START,0,desired_stream,32000,1024,32);
#endif
  stream=desired_stream;owned=true;sent=dropped=last_produced=0;started=last_analysis=esp_timer_get_time();last_send=0;
 }
 scott_mic_stats_t s;scott_mic_stats(&s);
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_mic_health(s.capture_stack_bytes,s.analysis_stack_bytes,(uint32_t)uxTaskGetStackHighWaterMark(NULL),s.dma_overflows,(uint32_t)s.queue_drop_samples);
#endif
 uint8_t state=scott_mic_busy()?(s.windows?2:1):3;if(state==3){
#if CONFIG_SCOTT_DIAGNOSTICS
 scott_diag_event(5,2,J_MIC_FAULT,0,stream,2,(uint32_t)s.error,s.dma_overflows);
#endif
 portENTER_CRITICAL(&lock);wanted=false;portEXIT_CRITICAL(&lock);owned=false;}
 int64_t now=esp_timer_get_time();uint32_t frames;portENTER_CRITICAL(&lock);frames=produced;portEXIT_CRITICAL(&lock);
 if(page==SPECTRUM_PAGES&&now-last_send>=500000){
  if(frames!=last_produced)last_analysis=now;
  if(frames>last_produced+1)dropped+=frames-last_produced-1;
  last_produced=frames;last_send=now;++sequence;
  uint8_t p[SPECTRUM_BYTES]={1,state,state==3?2:0,0};put32(p+4,stream);put32(p+8,sequence);put32(p+12,(uint32_t)(now/1000));put32(p+16,(uint32_t)s.samples_processed);put32(p+20,frames);put32(p+24,sent);put32(p+28,dropped);put32(p+32,s.min_internal_heap_bytes);put32(p+36,(uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));put16(p+40,s.capture_stack_bytes);put16(p+42,s.analysis_stack_bytes);put16(p+44,now>started?(uint32_t)(s.analysis_us*1000/(now-started)):0);put16(p+46,uxTaskGetStackHighWaterMark(NULL));put16(p+48,s.dma_overflows);put16(p+50,(uint32_t)s.queue_drop_samples);
  portENTER_CRITICAL(&lock);p[3]=cache[3];memcpy(p+52,latest,SPECTRUM_BANDS);if(now-last_analysis>400000){memset(p+52,0,SPECTRUM_BANDS);p[3]=1;}memcpy(cache,p,sizeof(cache));portEXIT_CRITICAL(&lock);memcpy(transfer,p,sizeof(transfer));page=0;
 }
 if(page<SPECTRUM_PAGES){uint8_t p[20]={1,(uint8_t)page};put32(p+2,sequence);memcpy(p+6,transfer+page*14,14);if(scott_ble_spectrum_notify(p,sizeof(p))){if(++page==SPECTRUM_PAGES)++sent;}else{++dropped;page=SPECTRUM_PAGES;}}
}

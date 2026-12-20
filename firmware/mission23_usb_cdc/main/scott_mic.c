#include "scott_mic.h"
#include "scott_spectrum_service.h"
#include "scott_diag.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <string.h>
#include <inttypes.h>
#include <math.h>
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_psram.h"
#ifndef CONFIG_SCOTT_MIC_FRAMEWORK
#define CONFIG_SCOTT_MIC_FRAMEWORK 0
#endif
static const char *TAG="SCOTT_MIC";
typedef struct {uint64_t first;uint32_t epoch,count;int32_t samples[SCOTT_MIC_BLOCK];} pcm_block_t;
static StaticQueue_t pcm_queue_mem,result_queue_mem;
static uint8_t pcm_queue_storage[SCOTT_MIC_QUEUE*sizeof(pcm_block_t)],result_queue_storage[sizeof(scott_mic_result_t)];
static QueueHandle_t pcm_queue,result_queue;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static scott_mic_stats_t stats;
static scott_mic_config_t settings;
static atomic_bool active,stop_requested,capture_done,cleanup_failed;
static atomic_uint overflow_events;
// PSRAM is task-context only; I2S DMA, queues and worker stacks stay internal.
static scott_capture_t *aggregate;
static scott_mic_result_t latest;
#if CONFIG_SCOTT_LIVE_SPECTRUM
static scott_spectrum_t *spectrum;
static bool live_mode;
#endif

static void error(esp_err_t e){ESP_LOGE(TAG,"ERROR %s",esp_err_to_name(e));portENTER_CRITICAL(&mux);stats.error=e;stats.continuous=false;portEXIT_CRITICAL(&mux);}
static void headroom(bool capture){uint32_t heap=(uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),internal=(uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),stack=(uint32_t)uxTaskGetStackHighWaterMark(NULL);portENTER_CRITICAL(&mux);if(heap<stats.min_heap_bytes)stats.min_heap_bytes=heap;if(internal<stats.min_internal_heap_bytes)stats.min_internal_heap_bytes=internal;uint32_t *s=capture?&stats.capture_stack_bytes:&stats.analysis_stack_bytes;if(!*s||stack<*s)*s=stack;portEXIT_CRITICAL(&mux);}
static bool IRAM_ATTR overflow(i2s_chan_handle_t handle,i2s_event_data_t *event,void *ctx){(void)handle;(void)event;(void)ctx;atomic_fetch_add_explicit(&overflow_events,1,memory_order_relaxed);return false;}
static void analyse_task(void *unused){
 (void)unused;pcm_block_t block;
 while(!atomic_load(&capture_done)||uxQueueMessagesWaiting(pcm_queue)){
  if(xQueueReceive(pcm_queue,&block,pdMS_TO_TICKS(25))!=pdTRUE)continue;
#if CONFIG_SCOTT_LIVE_SPECTRUM
  if(live_mode){int64_t began=esp_timer_get_time();static uint64_t expected_sample;static uint32_t last_epoch;if(block.first==0){expected_sample=0;last_epoch=block.epoch;}if(block.first!=expected_sample||block.epoch!=last_epoch)scott_spectrum_gap(spectrum);expected_sample=block.first+block.count;last_epoch=block.epoch;bool fresh=scott_spectrum_feed(spectrum,block.samples,block.count);uint64_t cost=(uint64_t)(esp_timer_get_time()-began);portENTER_CRITICAL(&mux);stats.samples_processed+=block.count;stats.windows=spectrum->frames;stats.analysis_us+=cost;portEXIT_CRITICAL(&mux);headroom(false);if(fresh)scott_spectrum_publish(spectrum);continue;}
#endif
  uint32_t before_windows=aggregate->result.windows;int64_t before=esp_timer_get_time();
  if(aggregate->result.state!=MIC_FAILED&&!scott_capture_feed(aggregate,block.first,block.epoch,block.samples,block.count)){error(ESP_ERR_INVALID_RESPONSE);atomic_store(&stop_requested,true);}
  uint64_t elapsed=(uint64_t)(esp_timer_get_time()-before);
  if(aggregate->result.windows!=before_windows){latest.pcm=aggregate->last;latest.first_sample=aggregate->result.spectral_samples-512;latest.overflow_epoch=block.epoch;latest.capture_loss_observed=aggregate->result.state==MIC_FAILED;xQueueOverwrite(result_queue,&latest);}
  portENTER_CRITICAL(&mux);stats.samples_processed+=block.count;stats.windows=aggregate->result.windows;stats.analysis_us+=elapsed;portEXIT_CRITICAL(&mux);headroom(false);
 }
#if CONFIG_SCOTT_LIVE_SPECTRUM
 if(live_mode){headroom(false);portENTER_CRITICAL(&mux);stats.running=false;stats.processing=false;portEXIT_CRITICAL(&mux);atomic_store(&active,false);ESP_LOGI(TAG,"LIVE_STOP samples=%llu error=%d",(unsigned long long)stats.samples_processed,stats.error);vTaskDelete(NULL);return;}
#endif
 bool interrupted=atomic_load(&stop_requested);
 bool valid=scott_capture_finish(aggregate,interrupted);
 headroom(false);portENTER_CRITICAL(&mux);stats.analysis_tail_samples=aggregate->used;stats.running=false;stats.processing=false;stats.cleanup_failed=atomic_load(&cleanup_failed);stats.stopped=atomic_load(&stop_requested);stats.dma_overflows=atomic_load(&overflow_events);if(stats.dma_overflows)stats.continuous=false;stats.complete=valid&&!stats.stopped&&stats.error==ESP_OK&&stats.continuous&&stats.samples_processed==(uint64_t)settings.sample_rate*settings.duration_ms/1000;scott_mic_stats_t final=stats;portEXIT_CRITICAL(&mux);
 ESP_LOGI(TAG,"%s complete=%u error=%d samples=%" PRIu64 " drops=%" PRIu64 " DMA_overflows=%" PRIu32 " windows=%" PRIu32 " measured_us=%" PRIu64 " min_internal=%" PRIu32 " stacks=%" PRIu32 "/%" PRIu32,final.complete?"DONE":"FAIL",final.complete,final.error,final.samples_processed,final.queue_drop_samples,final.dma_overflows,final.windows,final.measured_us,final.min_internal_heap_bytes,final.capture_stack_bytes,final.analysis_stack_bytes);
 atomic_store(&active,false);vTaskDelete(NULL);
}
static void dma_memory(const char *phase,esp_err_t result){
 const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA;
 size_t workspace=sizeof(scott_capture_t);
#if CONFIG_SCOTT_LIVE_SPECTRUM
 if(live_mode)workspace=sizeof(scott_spectrum_t);
#endif
 bool psram_ready=false;
#if CONFIG_SPIRAM
 psram_ready=esp_psram_is_initialized();
#endif
 ESP_LOGI(TAG,"MIC_MEM %s dma_free=%u dma_largest=%u psram_ready=%u psram_free=%u workspace=%u error=%d",phase,(unsigned)heap_caps_get_free_size(caps),(unsigned)heap_caps_get_largest_free_block(caps),psram_ready,(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT),(unsigned)workspace,result);
}
static void release_channel(i2s_chan_handle_t rx){
 if(rx){esp_err_t e=i2s_del_channel(rx);if(e!=ESP_OK){error(e);atomic_store(&cleanup_failed,true);}}
}
static esp_err_t prepare_channel(i2s_chan_handle_t *rx){
 dma_memory("BEFORE",ESP_OK);
 i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO,I2S_ROLE_MASTER);channel.dma_desc_num=6;channel.dma_frame_num=SCOTT_MIC_BLOCK;
 esp_err_t e=i2s_new_channel(&channel,NULL,rx);
 if(e==ESP_OK){i2s_std_config_t config={.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(settings.sample_rate),.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,I2S_SLOT_MODE_STEREO),.gpio_cfg={.mclk=I2S_GPIO_UNUSED,.bclk=settings.bclk,.ws=settings.ws,.dout=I2S_GPIO_UNUSED,.din=settings.din}};e=i2s_channel_init_std_mode(*rx,&config);}
 if(e==ESP_OK){i2s_event_callbacks_t callbacks={.on_recv_q_ovf=overflow};e=i2s_channel_register_event_callback(*rx,&callbacks,NULL);}
 dma_memory("AFTER",e);
 return e;
}
static void capture_task(void *handle){
 i2s_chan_handle_t rx=(i2s_chan_handle_t)handle;bool enabled=false;int64_t began=esp_timer_get_time();
 esp_err_t e=i2s_channel_enable(rx);enabled=e==ESP_OK;
 bool continuous=false;
#if CONFIG_SCOTT_LIVE_SPECTRUM
 continuous=live_mode;
#endif
 uint64_t target=(uint64_t)settings.sample_rate*settings.duration_ms/1000,processed=0;int64_t measurement_started=0;unsigned warmup_frames=continuous?SCOTT_MIC_WARMUP*2:SCOTT_MIC_WARMUP;unsigned warmup=warmup_frames;int32_t stereo[SCOTT_MIC_BLOCK*2];pcm_block_t block;unsigned failures=0;
 uint64_t budget_us=(uint64_t)settings.duration_ms*1000+(uint64_t)SCOTT_MIC_WARMUP*1000000/settings.sample_rate+1500000;
 ESP_LOGI(TAG,"START rate=%u duration_ms=%u BCLK=%d WS=%d DIN=%d slot=%u DMA=6x128 stereo32 queue=4 warmup_frames=%u; no_EQ_link",settings.sample_rate,continuous?0:settings.duration_ms,settings.bclk,settings.ws,settings.din,settings.slot,warmup_frames);
 while(e==ESP_OK&&!atomic_load(&stop_requested)&&(warmup||continuous||processed<target)){
  if(!continuous&&(uint64_t)(esp_timer_get_time()-began)>budget_us){e=ESP_ERR_TIMEOUT;break;}
  unsigned wanted=SCOTT_MIC_BLOCK;uint64_t remaining=continuous?SCOTT_MIC_BLOCK:warmup+(target-processed);if(remaining<wanted)wanted=(unsigned)remaining;
  size_t bytes=0;esp_err_t read=i2s_channel_read(rx,stereo,wanted*2*sizeof(int32_t),&bytes,100);
  if(read!=ESP_OK&&read!=ESP_ERR_TIMEOUT){e=read;break;}
  if(bytes%8||bytes>wanted*8){e=ESP_ERR_INVALID_SIZE;break;}
  if(read==ESP_ERR_TIMEOUT){portENTER_CRITICAL(&mux);++stats.read_timeouts;portEXIT_CRITICAL(&mux);}
  if(!bytes){if(++failures>=3){e=ESP_ERR_TIMEOUT;break;}continue;}failures=0;
  unsigned frames=(unsigned)(bytes/8),skip=warmup<frames?warmup:frames;warmup-=skip;block.count=frames-skip;if(!warmup&&!measurement_started)measurement_started=esp_timer_get_time()-(int64_t)block.count*1000000/settings.sample_rate;block.first=processed;block.epoch=atomic_load(&overflow_events);
  for(unsigned i=0;i<block.count;++i)block.samples[i]=stereo[(i+skip)*2+settings.slot];
  portENTER_CRITICAL(&mux);stats.samples_read+=frames;stats.warmup_discarded+=skip;portEXIT_CRITICAL(&mux);
  if(block.count){if(xQueueSend(pcm_queue,&block,0)!=pdTRUE){portENTER_CRITICAL(&mux);stats.queue_drop_samples+=block.count;stats.continuous=false;portEXIT_CRITICAL(&mux);}else{portENTER_CRITICAL(&mux);stats.samples_queued+=block.count;portEXIT_CRITICAL(&mux);}processed+=block.count;}
  headroom(true);
 }
 portENTER_CRITICAL(&mux);stats.processing=true;stats.measured_us=measurement_started?(uint64_t)(esp_timer_get_time()-measurement_started):0;portEXIT_CRITICAL(&mux);
 if(e!=ESP_OK)error(e);
 if(enabled){esp_err_t close=i2s_channel_disable(rx);if(close!=ESP_OK){error(close);atomic_store(&cleanup_failed,true);}}
 if(rx){esp_err_t close=i2s_del_channel(rx);if(close!=ESP_OK){error(close);atomic_store(&cleanup_failed,true);}}
 headroom(true);portENTER_CRITICAL(&mux);stats.elapsed_us=(uint64_t)(esp_timer_get_time()-began);portEXIT_CRITICAL(&mux);atomic_store(&capture_done,true);vTaskDelete(NULL);
}
scott_mic_config_t scott_mic_defaults(void){return (scott_mic_config_t){CONFIG_SCOTT_MIC_BCLK,CONFIG_SCOTT_MIC_WS,CONFIG_SCOTT_MIC_DIN,CONFIG_SCOTT_MIC_RATE,CONFIG_SCOTT_MIC_DURATION_MS,0,false,false};}
static esp_err_t start_mode(const scott_mic_config_t *config,uint32_t id,bool live){
#if !CONFIG_SCOTT_LIVE_SPECTRUM
 if(live)return ESP_ERR_NOT_SUPPORTED;
#endif
#if CONFIG_SCOTT_DIAGNOSTICS
 if(!scott_diag_optional_allowed())return ESP_ERR_NO_MEM;
#endif
 if(!CONFIG_SCOTT_MIC_FRAMEWORK)return ESP_ERR_NOT_SUPPORTED;
 if(atomic_load(&cleanup_failed))return ESP_ERR_INVALID_STATE;
 if(!id||!scott_mic_config_valid(config))return ESP_ERR_INVALID_ARG;
 bool expected=false;if(!atomic_compare_exchange_strong(&active,&expected,true))return ESP_ERR_INVALID_STATE;
#if CONFIG_SCOTT_LIVE_SPECTRUM
 live_mode=live;
#endif
 settings=*config;atomic_store(&stop_requested,false);atomic_store(&capture_done,false);atomic_store(&overflow_events,0);
 if(!pcm_queue){pcm_queue=xQueueCreateStatic(SCOTT_MIC_QUEUE,sizeof(pcm_block_t),pcm_queue_storage,&pcm_queue_mem);result_queue=xQueueCreateStatic(1,sizeof(scott_mic_result_t),result_queue_storage,&result_queue_mem);}
 xQueueReset(pcm_queue);xQueueReset(result_queue);uint32_t initial_heap=(uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),initial_internal=(uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);portENTER_CRITICAL(&mux);memset(&stats,0,sizeof(stats));stats.running=true;stats.continuous=true;stats.min_heap_bytes=initial_heap;stats.min_internal_heap_bytes=initial_internal;portEXIT_CRITICAL(&mux);
 // Reserve DMA before the large internal worker stacks. Workspace never falls back to internal RAM.
 i2s_chan_handle_t rx=NULL;
 esp_err_t prepared=prepare_channel(&rx);
#if CONFIG_SCOTT_LIVE_SPECTRUM
 if(live){if(prepared==ESP_OK&&!spectrum)spectrum=heap_caps_calloc(1,sizeof(*spectrum),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!spectrum)prepared=ESP_ERR_NO_MEM;}
#endif
 if(!live&&prepared==ESP_OK&&!aggregate){
  aggregate=heap_caps_calloc(1,sizeof(*aggregate),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  if(!aggregate)prepared=ESP_ERR_NO_MEM;
 }
 if(prepared!=ESP_OK){
  error(prepared);release_channel(rx);
  portENTER_CRITICAL(&mux);stats.running=false;portEXIT_CRITICAL(&mux);
  atomic_store(&active,false);
  ESP_LOGE(TAG,"FAIL complete=0 samples=0 initialisation_error=%d",prepared);return prepared;
 }
 if(!live)scott_capture_begin(aggregate,id,config->sample_rate,(uint32_t)((uint64_t)config->sample_rate*config->duration_ms/1000));
#if CONFIG_SCOTT_LIVE_SPECTRUM
 if(live)scott_spectrum_begin(spectrum);
#endif
 if(xTaskCreatePinnedToCore(analyse_task,"mic_analyse",8192,NULL,1,NULL,1)!=pdPASS){release_channel(rx);error(ESP_ERR_NO_MEM);portENTER_CRITICAL(&mux);stats.running=false;portEXIT_CRITICAL(&mux);atomic_store(&active,false);return ESP_ERR_NO_MEM;}
 if(xTaskCreatePinnedToCore(capture_task,"mic_capture",6144,rx,2,NULL,1)!=pdPASS){release_channel(rx);error(ESP_ERR_NO_MEM);atomic_store(&capture_done,true);return ESP_ERR_NO_MEM;}
 return ESP_OK;
}
void scott_mic_request_stop(void){atomic_store(&stop_requested,true);}
void scott_mic_stats(scott_mic_stats_t *out){if(!out)return;portENTER_CRITICAL(&mux);*out=stats;out->dma_overflows=atomic_load(&overflow_events);if(out->dma_overflows)out->continuous=false;portEXIT_CRITICAL(&mux);}
bool scott_mic_latest(scott_mic_result_t *out){if(!out||!result_queue||xQueuePeek(result_queue,out,0)!=pdTRUE)return false;for(unsigned k=0;k<SCOTT_PCM_BINS;++k)out->pcm.spectrum_dbfs[k]=out->pcm.spectrum_power[k]>0?10*log10f(out->pcm.spectrum_power[k]):-INFINITY;return true;}
esp_err_t scott_mic_start(const scott_mic_config_t *config){return scott_mic_start_capture(config,aggregate?aggregate->result.id+1:1);}
bool scott_mic_busy(void){return atomic_load(&active);}
bool scott_mic_aggregate(scott_capture_result_t *out){if(!out||atomic_load(&active)||!aggregate||!aggregate->result.id)return false;*out=aggregate->result;return true;}

esp_err_t scott_mic_start_capture(const scott_mic_config_t *c,uint32_t id){return start_mode(c,id,false);}
esp_err_t scott_mic_start_live(void){scott_mic_config_t c={4,5,6,32000,3000,0,true,true};return start_mode(&c,1,true);}

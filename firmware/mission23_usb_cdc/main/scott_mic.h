#pragma once
#include "esp_err.h"
#include "scott_capture.h"
typedef struct {
 bool processing,running,complete,stopped,continuous,cleanup_failed;int error;
 uint64_t samples_read,warmup_discarded,samples_queued,samples_processed,queue_drop_samples,analysis_tail_samples,elapsed_us,analysis_us,measured_us;
 uint32_t dma_overflows,read_timeouts,windows,sequence_resets,min_heap_bytes,min_internal_heap_bytes,capture_stack_bytes,analysis_stack_bytes;
} scott_mic_stats_t;
typedef struct { scott_pcm_result_t pcm;uint64_t first_sample;uint32_t overflow_epoch;bool capture_loss_observed; } scott_mic_result_t;
// Explicit start only, from an application/controller task AFTER approved bench checks.
// This service is never called by the USB owner, BLE callbacks or default app startup.
esp_err_t scott_mic_start(const scott_mic_config_t *config);
void scott_mic_request_stop(void);
void scott_mic_stats(scott_mic_stats_t *out);
bool scott_mic_latest(scott_mic_result_t *out);
scott_mic_config_t scott_mic_defaults(void);

esp_err_t scott_mic_start_capture(const scott_mic_config_t *config,uint32_t id);
bool scott_mic_busy(void);
bool scott_mic_aggregate(scott_capture_result_t *out);

// Optional read-only continuous observer; same exclusive DMA owner as finite captures.
esp_err_t scott_mic_start_live(void);

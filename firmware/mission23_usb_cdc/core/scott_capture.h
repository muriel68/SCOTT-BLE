#pragma once
#include "scott_pcm.h"
enum { MIC_IDLE,MIC_CAPTURING,MIC_PROCESSING,MIC_COMPLETE,MIC_FAILED };
enum { MIC_OK,MIC_BUSY,MIC_STALE,MIC_FORMAT,MIC_IO,MIC_GAPS,MIC_INTERRUPTED,MIC_INCOMPLETE,MIC_DISABLED };
enum { MIC_STATUS_BYTES=100,MIC_CHUNK_BYTES=84,MIC_CHUNKS=9,MIC_CHUNK_BINS=32 };
typedef struct {unsigned state,error,rate;uint32_t id,expected,samples,windows,spectral_samples,tail,clipped;float rms,ac_rms,dc,peak,rms_dbfs,peak_dbfs,ac_dbfs,spectrum_dbfs[SCOTT_PCM_BINS];} scott_capture_result_t;
typedef struct {scott_capture_result_t result;uint32_t used;double sum,squares,power[SCOTT_PCM_BINS];int32_t window[SCOTT_PCM_N];scott_pcm_workspace_t work;scott_pcm_result_t last;} scott_capture_t;
void scott_capture_begin(scott_capture_t *c,uint32_t id,unsigned rate,uint32_t samples);
bool scott_capture_feed(scott_capture_t *c,uint64_t first,uint32_t epoch,const int32_t *data,size_t n);
bool scott_capture_finish(scott_capture_t *c,bool interrupted);
uint32_t scott_capture_hash(const uint8_t *data,size_t n);
void scott_capture_levels(const scott_capture_result_t *r,uint8_t data[SCOTT_PCM_BINS*2]);
bool scott_capture_chunk(const scott_capture_result_t *r,unsigned chunk,uint8_t data[MIC_CHUNK_BYTES]);
// Start request gate: 1=start, 0=idempotent duplicate, -1=busy/stale/invalid. Never restarts a duplicate.
int scott_capture_request(uint32_t current,unsigned state,uint32_t requested);

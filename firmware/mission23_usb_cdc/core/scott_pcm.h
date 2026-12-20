#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { SCOTT_PCM_N=512,SCOTT_PCM_BINS=257,SCOTT_MIC_BLOCK=128,SCOTT_MIC_QUEUE=4,SCOTT_MIC_WARMUP=4096 };
typedef struct { int bclk,ws,din;unsigned sample_rate,duration_ms,slot;bool pins_confirmed,bench_confirmed; } scott_mic_config_t;
bool scott_mic_config_valid(const scott_mic_config_t *config);
// Signed 24-bit I2S data in the upper 24 bits of a 32-bit slot; no implementation-defined shift.
float scott_pcm_decode(int32_t slot);
typedef struct { float real[SCOTT_PCM_N],imag[SCOTT_PCM_N]; } scott_pcm_workspace_t;
typedef struct { unsigned sample_rate,peak_bin,clipped;float dc,rms,ac_rms,peak,rms_dbfs,spectrum_dbfs[SCOTT_PCM_BINS],spectrum_power[SCOTT_PCM_BINS]; } scott_pcm_result_t;
// 512-sample non-overlapping Hann spectrum, DC removed; peak-amplitude bins, not PSD/SPL.
bool scott_pcm_analyse(const int32_t *slots,size_t count,unsigned rate,scott_pcm_workspace_t *work,scott_pcm_result_t *result);

// Linear-power variant avoids per-window logarithms during finite acquisition.
bool scott_pcm_analyse_linear(const int32_t *slots,size_t count,unsigned rate,scott_pcm_workspace_t *work,scott_pcm_result_t *result);

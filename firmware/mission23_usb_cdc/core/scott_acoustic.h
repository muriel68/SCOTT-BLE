#pragma once
#include "scott_capture.h"
#include "scott_manual.h"
// Portable, bounded research model. No transport or write-authorisation API.
typedef struct {bool valid;uint32_t epoch,generation,revision,order;uint64_t captured_ms;uint8_t xml[32];scott_capture_result_t data;} acoustic_capture_t;
typedef struct {bool usable,approx,boost_allowed;manual_target_t target;int16_t current;uint8_t baseline[20],live[20];} acoustic_filter_t;
typedef struct {bool ready;uint32_t generation,revision,serial;uint8_t xml[32];acoustic_filter_t filters[6][10];} acoustic_context_t;
enum {ACOUSTIC_BAND_UNKNOWN,ACOUSTIC_BAND_MASKING,ACOUSTIC_BAND_MUSIC,ACOUSTIC_BAND_CONTRADICTORY,ACOUSTIC_BAND_SILENT,ACOUSTIC_BAND_INVALID,ACOUSTIC_BAND_NO_REFERENCE};
typedef struct {bool valid,demo,analysis_ready;unsigned group,error,confidence;uint32_t generation,revision,capture_ids[3];unsigned compared,consistent,contradictory;float noise_music[10],combination_error[10],band_predicted[10],band_measured[10];uint8_t band_state[10];float predicted[257],measured[257],ratio[257],residual[257];int16_t requested[10],proposed[2][10];uint8_t quality[2][10];float change[2][256];} acoustic_preview_t;
enum {ACOUSTIC_OK,ACOUSTIC_MISSING,ACOUSTIC_INVALID,ACOUSTIC_STALE,ACOUSTIC_INCONSISTENT,ACOUSTIC_NO_MAPPING,ACOUSTIC_LIMIT};
bool scott_acoustic_generate(const acoustic_capture_t captures[3],const acoustic_context_t *context,unsigned group,uint32_t epoch,bool demo,acoustic_preview_t *out);
// Measured regional power; rejects absent/silent reference bins rather than manufacturing a ratio.
bool scott_acoustic_region(const scott_capture_result_t *capture,double hz,double *power);

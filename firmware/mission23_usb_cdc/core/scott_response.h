#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SCOTT_RESPONSE_POINTS=256, SCOTT_RESPONSE_OUTPUTS=16, SCOTT_RESPONSE_FILTERS=40 };
enum { RESPONSE_HAS_TYPE=1, RESPONSE_HAS_F=2, RESPONSE_HAS_G=4, RESPONSE_HAS_Q=8 };
enum { RESPONSE_DISABLED=1, RESPONSE_EQ_BYPASS_UNRESOLVED=2, RESPONSE_GAIN_UNKNOWN=4,
       RESPONSE_UNKNOWN_ACTIVE=8, RESPONSE_INVALID_FILTER=16, RESPONSE_EXTRA_PROCESSING=32 };
enum { RESPONSE_ANALOG_PROTOTYPE=1, RESPONSE_SAMPLE_RATE_UNVERIFIED=2,
       RESPONSE_PHYSICAL_MAPPING_UNVERIFIED=4, RESPONSE_FIL_VOL_SCOPE_ONLY=8, RESPONSE_CANONICAL_CROSSOVER_POLES=16 };
typedef enum { RESPONSE_INACTIVE, RESPONSE_SUPPORTED, RESPONSE_UNSUPPORTED, RESPONSE_INVALID } scott_response_kind_t;
// Original numerical fields/presence/bypass retained. Exact source XML remains attached separately.
typedef struct {
    double frequency_hz,gain_or_slope,q;
    int type;
    uint8_t present;
    int8_t bypass; // -1 unknown, 0 false, 1 true
} scott_response_filter_t;
typedef struct {
    unsigned xml_index;
    int assigned_cn;
    int8_t enabled,eq_bypass;
    bool gain_present,extra_processing,computed,computable,eq_computable;
    double gain_linear;
    unsigned filter_count,known_definitions,unknown_definitions,inactive,active_supported,unknown_active,invalid;
    unsigned flags,eq_flags;
    scott_response_filter_t filters[SCOTT_RESPONSE_FILTERS];
    float magnitude_db[SCOTT_RESPONSE_POINTS];
    float eq_magnitude_db[SCOTT_RESPONSE_POINTS]; // EQ only, excludes crossover and output gain
} scott_response_output_t;
typedef struct {
    bool loaded,ready,baseline_eligible; // baseline_eligible remains false
    uint32_t generation;
    unsigned assumptions;
    uint8_t source_xml_sha256[32];
    const char *source_xml; // borrowed immutable session buffer; invalidated before reuse
    size_t source_xml_bytes;
    char profile[128];
    unsigned output_count,next_output;
    int parsing_output;
    double frequency_hz[SCOTT_RESPONSE_POINTS];
    scott_response_output_t outputs[SCOTT_RESPONSE_OUTPUTS];
} scott_response_model_t;

// Analogue-prototype magnitude only. No digital sampling rate or DSP coefficients are invented.
scott_response_kind_t scott_response_filter_db(const scott_response_filter_t *filter,double hz,double *db);
void scott_response_invalidate(scott_response_model_t *model);
bool scott_response_load(scott_response_model_t *model,const char *xml,size_t bytes,
                         uint32_t generation,const uint8_t xml_sha256[32]);
bool scott_response_guard(scott_response_model_t *model,uint32_t generation,
                          const uint8_t xml_sha256[32],bool healthy);
bool scott_response_step(scott_response_model_t *model); // one bounded logical output per call
bool scott_response_recalculate(scott_response_model_t *model); // same retained definitions
bool scott_response_output_db(const scott_response_output_t *output,double hz,double *db);

// Known EQ-only contribution; complete response validity is independent.
bool scott_response_eq_db(const scott_response_output_t *output,double hz,double *db);

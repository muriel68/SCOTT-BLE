#pragma once
#include "scott_config.h"
enum { NAMES_IDLE,NAMES_READING,NAMES_DONE,NAMES_FAILED,NAMES_BRACKETING };
typedef struct {scott_config_t reader;uint32_t generation,token;uint64_t deadline;unsigned phase,index,completed;uint8_t reported;bool header_only;char names[10][128];uint8_t known[10],hash[10][32];} scott_names_t;
void scott_names_reset(scott_names_t *n,uint32_t generation);
bool scott_names_begin(scott_names_t *n,uint32_t token,uint8_t reported,uint64_t now);
bool scott_names_record(scott_names_t *n,const uint8_t xml_sha[32],uint64_t now);

bool scott_names_begin_headers(scott_names_t *n,uint32_t token,uint8_t reported,uint64_t now);
bool scott_names_record_header(scott_names_t *n,uint64_t now);

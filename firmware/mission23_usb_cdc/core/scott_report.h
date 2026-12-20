#pragma once
#include "scott_response.h"
// Presentation only; assignment is not a physical mapping or compensation permission.
bool scott_report_meaningful(const scott_response_output_t *output);
bool scott_report_output(const scott_response_output_t *output,char *line,size_t capacity);

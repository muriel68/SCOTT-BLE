#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
enum { SPECTRUM_N=1024, SPECTRUM_BANDS=32, SPECTRUM_RATE=32000, SPECTRUM_BYTES=84, SPECTRUM_PAGES=6 };
typedef struct {
 float real[SPECTRUM_N],imag[SPECTRUM_N],smooth[SPECTRUM_BANDS],reference;
 int32_t pcm[SPECTRUM_N]; unsigned used,skip;
 uint32_t frames; bool silent; uint8_t levels[SPECTRUM_BANDS];
} scott_spectrum_t;
void scott_spectrum_begin(scott_spectrum_t *s);
// 1024-point Hann FFT every fourth window (7.8125 Hz). No raw audio retained beyond one window.
bool scott_spectrum_feed(scott_spectrum_t *s,const int32_t *pcm,size_t count);
void scott_spectrum_gap(scott_spectrum_t *s);

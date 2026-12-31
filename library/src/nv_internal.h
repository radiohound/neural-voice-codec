// Shared between neural_voice.c and the ESP32 streams. Not part of the interface.
#pragma once
#include "neural_voice.h"
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif
#include "fargan.h"
#include "lpcnet.h"
#ifdef ESP_PLATFORM
void s3_forget(void);
extern const void *s3_outside[4];
#endif
// The two halves of fargan_synthesize, for two cores (in our fargan.c).
int fargan_conditioning(FARGANState *st, float *cond, const float *features);
void fargan_subframes(FARGANState *st, float *pcm, const float *cond, int period);
extern const float NV_TABLES[];
int lvn_load_mem(const float *p);
void *lvn_encoder(void);
void lvn_encode(void *state, const short *pcm, unsigned char *out);
void lvn_analyse(void *state, const short *pcm, float *out);
void lvn_pack(const float *in, unsigned char *out);
void lvn_features(const unsigned char *in, float *out);
void lvn_steady(float *first, const float *prev);
void lvn_free_encoder(void *state);
#define NV_FEATURES 20
#define NV_ANALYSIS (2 * NB_TOTAL_FEATURES)
#define NV_FADE 3                       /* frames a gap with nothing after it is filled for before it goes silent */
struct nv_decoder { FARGANState fargan; float last[NV_FEATURES]; int warm, have, lost; };
int nv_rows(nv_decoder *d, const uint8_t *frame, const uint8_t *next, int ahead, float rows[2][NV_FEATURES], float fade[3]);
void nv_warm(nv_decoder *d, const float *row);
void nv_pcm(const float *in, int16_t *out, float from, float to);
#ifdef __cplusplus
}
#endif

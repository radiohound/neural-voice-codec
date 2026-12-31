// The public calls, over lvn.c (quantizer and feature extraction) and FARGAN. BSD 3-clause, copyright K6ATV.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "nv_internal.h"

static int loaded;
static void load(void) { if (!loaded) { lvn_load_mem(NV_TABLES); loaded = 1; } }

nv_encoder *nv_encoder_new(void) { load(); return (nv_encoder *)lvn_encoder(); }
void nv_encode(nv_encoder *e, const int16_t *pcm, uint8_t *frame) { lvn_encode(e, pcm, frame); }
void nv_encoder_free(nv_encoder *e) { if (e) lvn_free_encoder(e); }

void nv_decoder_reset(nv_decoder *d) {
  fargan_init(&d->fargan);
  d->warm = 0; d->have = 0; d->lost = 0;
#ifdef ESP_PLATFORM
  // The conditioning network runs least often: its two large layers stay in external memory, to leave room for the rest.
  s3_outside[0] = d->fargan.model.cond_net_fconv1.weights;
  s3_outside[1] = d->fargan.model.cond_net_fdense2.weights;
#endif
}
nv_decoder *nv_decoder_new(void) {
  load();
#ifdef ESP_PLATFORM
  nv_decoder *d = heap_caps_calloc(1, sizeof *d, MALLOC_CAP_SPIRAM);
#else
  nv_decoder *d = calloc(1, sizeof *d);
#endif
  if (d) nv_decoder_reset(d);
  return d;
}
void nv_decoder_free(nv_decoder *d) { free(d); }

// The two 10 ms rows of features for a frame, or for a missing one (f == NULL), with the loudness to fade from and to. For a missing
// one, `next` is a frame heard `ahead` frames later, or NULL.
int nv_rows(nv_decoder *d, const uint8_t *f, const uint8_t *next, int ahead, float rows[2][NV_FEATURES], float fade[3]) {
  fade[0] = fade[1] = fade[2] = 1;
  if (f) {
    lvn_features(f, rows[0]);
    if (d->have) lvn_steady(rows[0], d->last);                        // no step in pitch where the frames meet
    memcpy(d->last, rows[1], sizeof d->last); d->have = 1; d->lost = 0;
    return 1;
  }
  if (!d->have) return 0;                                             // nothing to go on: silence
  if (next && ahead >= 1 && ahead <= NV_REACH) {                      // each lost frame goes its share of the way to the next one heard
    float after[2][NV_FEATURES];
    lvn_features(next, after[0]);
    for (int i = 1; i <= 2; i++) for (int k = 0; k < NV_FEATURES; k++) rows[i - 1][k] = d->last[k] + (after[0][k] - d->last[k]) * i / (2 * ahead + 1);
    memcpy(d->last, rows[1], sizeof d->last); d->lost = 0;
    return 1;
  }
  if (++d->lost > NV_FADE) return 0;                                  // faded out: silence
  memcpy(rows[0], d->last, sizeof d->last); memcpy(rows[1], d->last, sizeof d->last);
  const float a = 1.f - (d->lost - 1.f) / NV_FADE, b = 1.f - (float)d->lost / NV_FADE;
  fade[0] = a; fade[1] = (a + b) / 2; fade[2] = b;
  return 1;
}
void nv_warm(nv_decoder *d, const float *row) {
  float first[5 * NV_FEATURES], zeros[320] = {0};
  for (int i = 0; i < 5; i++) memcpy(first + i * NV_FEATURES, row, NV_FEATURES * sizeof(float));
  fargan_cont(&d->fargan, zeros, first);
  d->warm = 1;
}
void nv_pcm(const float *in, int16_t *out, float from, float to) {
  for (int i = 0; i < 160; i++) {
    float x = 32768.f * in[i] * (from + (to - from) * i / 160);
    x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
    out[i] = (int16_t)floorf(.5f + x);
  }
}
static void decode(nv_decoder *d, const uint8_t *frame, const uint8_t *next, int ahead, int16_t *pcm) {
  float rows[2][NV_FEATURES], fade[3], out[160];
  if (!nv_rows(d, frame, next, ahead, rows, fade)) { memset(pcm, 0, NV_FRAME_SAMPLES * sizeof *pcm); return; }
  if (!d->warm) nv_warm(d, rows[0]);
  for (int k = 0; k < 2; k++) { fargan_synthesize(&d->fargan, out, rows[k]); nv_pcm(out, pcm + 160 * k, fade[k], fade[k + 1]); }
}
void nv_decode(nv_decoder *d, const uint8_t *frame, int16_t *pcm) { decode(d, frame, NULL, 0, pcm); }
void nv_decode_lost(nv_decoder *d, int16_t *pcm) { decode(d, NULL, NULL, 0, pcm); }
void nv_decode_toward(nv_decoder *d, const uint8_t *next, int ahead, int16_t *pcm) { decode(d, NULL, next, ahead, pcm); }

void nv_release(void) {
#ifdef ESP_PLATFORM
  s3_forget();
#endif
}

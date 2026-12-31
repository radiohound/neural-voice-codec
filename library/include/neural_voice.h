// neural-voice-codec: speech at 2400 bit/s. 320 samples (20 ms, 16 kHz, 16-bit mono) <-> 6 bytes.
// BSD 3-clause, copyright K6ATV. Built on Opus's FARGAN and features (see OPUS-COPYING).
//
// One encoder and one decoder at a time: the codec keeps working storage that is shared. Not for use from several threads at once.
// On an ESP32-S3 the calls below need a large stack (encode 64 KB, decode 24 KB) and are slower than the two-core streams in
// neural_voice_esp32.h; use those.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define NV_RATE 16000
#define NV_FRAME_SAMPLES 320
#define NV_FRAME_BYTES 6

typedef struct nv_encoder nv_encoder;
typedef struct nv_decoder nv_decoder;

nv_encoder *nv_encoder_new(void);                                                       // NULL when out of memory
void nv_encode(nv_encoder *e, const int16_t pcm[NV_FRAME_SAMPLES], uint8_t frame[NV_FRAME_BYTES]);   // give it the speech in order
void nv_encoder_free(nv_encoder *e);

nv_decoder *nv_decoder_new(void);
void nv_decode(nv_decoder *d, const uint8_t frame[NV_FRAME_BYTES], int16_t pcm[NV_FRAME_SAMPLES]);
void nv_decode_lost(nv_decoder *d, int16_t pcm[NV_FRAME_SAMPLES]);   // a frame that did not arrive: the last sound again, fading out
void nv_decoder_reset(nv_decoder *d);                                 // before a new transmission
void nv_decoder_free(nv_decoder *d);

// ESP32-S3: the encoder and decoder each keep a copy of their network weights in internal memory (about 68 KB and 140 KB).
// This frees them, for a half-duplex radio that is changing direction. Nothing may be encoding or decoding. No effect elsewhere.
void nv_release(void);
#ifdef __cplusplus
}
#endif

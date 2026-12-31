#include <Arduino.h>
#include <math.h>
extern "C" {
#include "fargan.h"
#include "lpcnet.h"
}
#include "feat.h"
#include "pcm.h"
extern "C" { unsigned long long linear_cycles = 0; }
static uint32_t encMem[11000];
static FARGANState st;
static void bench(void *) {
  const int frames = sizeof FEAT / sizeof FEAT[0] / NB_FEATURES;
  static float first[5 * NB_FEATURES], zeros[320], pcm[160];
  for (;;) {
    delay(3000);
    for (int i = 0; i < 5; i++) memcpy(first + i * NB_FEATURES, FEAT, NB_FEATURES * sizeof(float));
    fargan_init(&st);
    Serial.println("start");
    fargan_cont(&st, zeros, first);
    Serial.println("primed");
    linear_cycles = 0;
    double e = 0; uint32_t worst = 0; uint64_t total = 0; int done = 0;
    for (int f = 1; f < frames && f <= 100; f++) {                       // the first second of speech
      const uint32_t t = micros(); fargan_synthesize(&st, pcm, FEAT + f * NB_FEATURES); const uint32_t d = micros() - t;
      total += d; if (d > worst) worst = d; done++;
      for (int i = 0; i < 160; i++) e += pcm[i] * pcm[i];
      delay(1); if (done <= 3 || done % 10 == 0) Serial.printf("frame %d: %lu us\n", done, (unsigned long)d);
    }
    Serial.printf("fargan: cpu %d MHz, %d frames of 10 ms: mean %llu us, worst %lu us per frame = %.2f x real time; rms %.6f; stack left %u\n",
                  getCpuFrequencyMhz(), done, total / done, (unsigned long)worst, total / done / 10000.0, sqrt(e / (done * 160.0)), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    Serial.printf("matrix math: %llu us per frame\n", linear_cycles / 240 / done);
    if (lpcnet_encoder_get_size() <= (int)sizeof encMem) {
      LPCNetEncState *enc = (LPCNetEncState *)encMem; lpcnet_encoder_init(enc);
      static float feats[NB_TOTAL_FEATURES]; uint64_t et = 0; uint32_t ew = 0;
      for (int f = 0; f < 100; f++) { const uint32_t t = micros(); lpcnet_compute_single_frame_features(enc, PCM + f * 160, feats, 0); const uint32_t d = micros() - t; et += d; if (d > ew) ew = d; delay(1); }
      Serial.printf("encoder features: mean %llu us, worst %lu us per 10 ms frame = %.2f x real time\n", et / 100, (unsigned long)ew, et / 100 / 10000.0);
    } else Serial.printf("encoder needs %d bytes\n", lpcnet_encoder_get_size());
  }
}
void setup() {
  Serial.begin(115200);
  setCpuFrequencyMhz(240);
  xTaskCreatePinnedToCore(bench, "bench", 100000, NULL, 2, NULL, 1);
}
void loop() { delay(2000); Serial.printf("alive: reset reason %d, free heap %u, largest block %u\n", (int)esp_reset_reason(), ESP.getFreeHeap(), ESP.getMaxAllocHeap()); }

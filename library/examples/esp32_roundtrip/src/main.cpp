// Encode three seconds of speech to 6-byte frames, then decode them, each with the codec's two-core stream. BSD 3-clause, copyright K6ATV.
#include <Arduino.h>
#include "neural_voice_esp32.h"
#include "clip.h"                                      // made by setup.sh from samples/

static const int BLOCKS = sizeof CLIP / sizeof CLIP[0] / NV_FRAME_SAMPLES;
static uint8_t frames[BLOCKS][NV_FRAME_BYTES];
static volatile int nFrames = 0, nSamples = 0;
static void gotFrame(const uint8_t f[NV_FRAME_BYTES], void *) { if (nFrames < BLOCKS) { memcpy(frames[nFrames], f, NV_FRAME_BYTES); nFrames = nFrames + 1; } }
static void gotPcm(const int16_t *, int n, void *) { nSamples = nSamples + n; }     // a radio would play these

static unsigned internalFree() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }

static void run() {
  Serial.printf("free internal memory %u\n", internalFree());
  static NvEncoderStream enc; static NvDecoderStream dec;
  nFrames = nSamples = 0;
  if (!enc.begin(gotFrame)) { Serial.println("the encoder could not start"); return; }
  uint32_t t = millis();
  for (int i = 0; i < BLOCKS; i++) enc.write(CLIP + i * NV_FRAME_SAMPLES, 1000);
  enc.flush();
  const uint32_t te = millis() - t; const unsigned during = internalFree();
  enc.end();                                                    // half duplex: the decoder needs the memory
  Serial.printf("encoded %d frames (%.2f s of speech) in %.2f s; free internal then %u\n", nFrames, BLOCKS * 0.02f, te / 1000.0f, during);
  if (!dec.begin(gotPcm)) { Serial.println("the decoder could not start"); return; }
  t = millis();
  for (int i = 0; i < nFrames; i++) dec.write(frames[i], 1000);
  dec.flush();
  const uint32_t td = millis() - t; const unsigned after = internalFree();
  // Again with gaps, as from a radio that missed frames, and with the tasks on the other cores
  dec.end();
  NvDecoderTasks swapped; swapped.soundCore = 0; swapped.condCore = 1; swapped.soundStack = 20 * 1024;
  const int sent = nSamples; nSamples = 0;
  if (!dec.begin(gotPcm, nullptr, swapped)) { Serial.println("the decoder could not start on the other cores"); return; }
  const uint32_t tg = millis();
  for (int i = 0; i < nFrames; i++) {
    const int in = i % 25;                                     // of every 25 frames, two are lost and later five
    if (i + 2 < nFrames && (in == 10 || in == 11)) dec.writeToward(frames[i + (12 - in)], 12 - in, 1000);
    else if (in >= 18 && in < 23) dec.writeLost(1000);
    else dec.write(frames[i], 1000);
  }
  dec.flush();
  Serial.printf("with gaps, cores swapped: %d samples in %.2f s\n", nSamples, (millis() - tg) / 1000.0f);
  dec.end(); nSamples = sent;
  Serial.printf("decoded %d samples (%.2f s) in %.2f s; free internal then %u\n", nSamples, nSamples / 16000.0f, td / 1000.0f, after);
  Serial.printf("first frames:"); for (int i = 0; i < 3; i++) { Serial.print(' '); for (int k = 0; k < NV_FRAME_BYTES; k++) Serial.printf("%02x", frames[i][k]); }
  Serial.println();
}

void setup() { Serial.begin(115200); delay(1500); run(); }
// 'r' runs it again, 'm' runs it ten times and shows whether any memory is lost
void loop() {
  const int c = Serial.available() ? Serial.read() : 0;
  if (c == 'r') run();
  if (c == 'm') for (int i = 0; i < 10; i++) { run(); Serial.printf("after round %d: free internal %u, free PSRAM %u\n", i + 1, internalFree(), (unsigned)ESP.getFreePsram()); }
  delay(10);
}

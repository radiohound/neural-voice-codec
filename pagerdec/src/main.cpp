// Pager decoder speed test (not a release): the T-Deck test (../tdeckdec) without screen or sound. No radio code at all.
// USB: 'b' runs the timing, first with all the memory a bare program has, then with internal memory filled down to 195 KB free.
#include <Arduino.h>
extern "C" {
#include "fargan.h"
extern int s3_check, s3_differences, s3_compared, s3_internal;
extern size_t s3_bytes_internal, s3_bytes_external;
void s3_forget(void);
extern int s3_fast;
extern unsigned long long act_cycles, quant_cycles;
extern const void *s3_outside[4];
int fargan_conditioning(FARGANState *st, float *cond, const float *features);
void fargan_subframes(FARGANState *st, float *pcm, const float *cond, int period);
unsigned long long linear_cycles = 0;            // time in the matrix products
}
extern const uint8_t clipStart[] asm("_binary_clip_f32_start");
extern const uint8_t clipEnd[] asm("_binary_clip_f32_end");
static const int FRAME = 160, FEAT = 20;
static int16_t *pcm = nullptr;
static int frames = 0;
static FARGANState *state = nullptr;
static TaskHandle_t mainTask = nullptr;
// Decodes the clip as Opus's fargan_demo does: started on the first set of features repeated five times, then one set every 10 ms.
static float decode(float *worstMs) {
  const float *f = (const float *)clipStart;
  const int n = (clipEnd - clipStart) / (FEAT * 4);
  static float first[5 * FEAT], zeros[320];
  for (int i = 0; i < 5; i++) memcpy(first + i * FEAT, f, FEAT * 4);
  fargan_init(state);
  fargan_cont(state, zeros, first);
  uint64_t total = 0; uint32_t worst = 0; frames = 0;
  for (int i = 1; i < n; i++) {
    float out[FRAME];
    const uint32_t t0 = micros();
    fargan_synthesize(state, out, f + i * FEAT);
    const uint32_t t = micros() - t0; total += t; if (t > worst) worst = t;
    for (int k = 0; k < FRAME; k++) pcm[frames * FRAME + k] = (int16_t)constrain((long)lrintf(32768.f * out[k]), -32767L, 32767L);
    frames++;
    if (!(i & 31)) delay(1);
  }
  if (worstMs) *worstMs = worst / 1000.0f;
  return total / 1000.0f / frames;
}

// ---- the same, with the conditioning on the other core, a few frames ahead ----
static const int AHEAD = 4;
static float condRing[AHEAD][COND_NET_FDENSE2_OUT_SIZE];
static int periodRing[AHEAD];
static volatile int condMade = 0, condUsed = 0, condTotal = 0;
static volatile uint64_t condMicros = 0;
static TaskHandle_t condTask = nullptr;
static void condRun(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const float *f = (const float *)clipStart;
    for (int i = 0; i < condTotal; i++) {
      while (condMade - condUsed >= AHEAD) vTaskDelay(1);
      const uint32_t t0 = micros();
      periodRing[i % AHEAD] = fargan_conditioning(state, condRing[i % AHEAD], f + (i + 1) * FEAT);
      condMicros += micros() - t0;
      __sync_synchronize(); condMade = i + 1; xTaskNotifyGive(mainTask);
      if (!(i & 63)) vTaskDelay(1);
    }
  }
}
// As decode(), but two cores. Gives the time per frame from start to finish, waiting included.
static float decodeTwo(float *condMs) {
  const float *f = (const float *)clipStart;
  const int n = (clipEnd - clipStart) / (FEAT * 4);
  static float first[5 * FEAT], zeros[320];
  for (int i = 0; i < 5; i++) memcpy(first + i * FEAT, f, FEAT * 4);
  fargan_init(state);
  fargan_cont(state, zeros, first);
  condMade = condUsed = 0; condTotal = n - 1; condMicros = 0; frames = 0;
  const uint32_t start = micros(); uint32_t pauses = 0;
  xTaskNotifyGive(condTask);
  for (int i = 0; i < n - 1; i++) {
    float out[FRAME];
    while (condMade <= i) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
    fargan_subframes(state, out, condRing[i % AHEAD], periodRing[i % AHEAD]);
    condUsed = i + 1;
    for (int k = 0; k < FRAME; k++) pcm[frames * FRAME + k] = (int16_t)constrain((long)lrintf(32768.f * out[k]), -32767L, 32767L);
    frames++;
    if (!(i & 31)) { const uint32_t t0 = micros(); delay(1); pauses += micros() - t0; }
  }
  const float ms = (micros() - start - pauses) / 1000.0f / frames;
  *condMs = condMicros / 1000.0f / frames;
  return ms;
}

static unsigned freeIn() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); }
static const void *const condW(int i) { return i ? (const void *)state->model.cond_net_fdense2.weights : (const void *)state->model.cond_net_fconv1.weights; }
static void timing(const char *what) {
  Serial.printf("== %s: free internal %u before the weights are copied, largest %u\n", what, freeIn(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  static const char *WHERE[3] = {"all internal", "conditioning part external", "all external"};
  for (int v = 0; v < 3; v++) {
    s3_forget(); s3_internal = v < 2;
    s3_outside[0] = v == 1 ? condW(0) : nullptr; s3_outside[1] = v == 1 ? condW(1) : nullptr;
    decode(nullptr);
    float worst; const float ms = decode(&worst);
    Serial.printf("one core, %s: %.2f ms per 10 ms (%.0f%% of real time), worst %.2f; copies %u internal, %u external; free internal %u; stack unused %u\n",
                  WHERE[v], ms, ms * 10, worst, (unsigned)s3_bytes_internal, (unsigned)s3_bytes_external, freeIn(), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  }
  for (int v = 0; v < 2; v++) {
    s3_forget(); s3_internal = 1;
    s3_outside[0] = v ? condW(0) : nullptr; s3_outside[1] = v ? condW(1) : nullptr;
    decode(nullptr);
    float condMs; const float ms = decodeTwo(&condMs);
    Serial.printf("TWO CORES, %s: %.2f ms per 10 ms (%.0f%% of real time); conditioning %.2f ms; copies %u internal, %u external; free internal %u; other stack unused %u\n",
                  WHERE[v], ms, ms * 10, condMs, (unsigned)s3_bytes_internal, (unsigned)s3_bytes_external, freeIn(), (unsigned)uxTaskGetStackHighWaterMark(condTask));
  }
  s3_forget();
}
static void run(void *) {
  for (;;) {
    if (Serial.available() && Serial.read() == 'b') {
      s3_check = 1; s3_differences = s3_compared = 0; s3_internal = 1; s3_outside[0] = condW(0); s3_outside[1] = condW(1);
      decode(nullptr); s3_check = 0;
      Serial.printf("vector matrix products differ from the plain ones in %d of %d values\n", s3_differences, s3_compared);
      timing("bare program");
      static void *fill[200]; int n = 0;
      while (freeIn() > 195 * 1024 + 4096 && n < 200 && (fill[n] = heap_caps_malloc(4096, MALLOC_CAP_INTERNAL))) n++;
      timing("as in a voice-only start");
      while (n) free(fill[--n]);
      Serial.println("timing: done");
    }
    delay(20);
  }
}
void setup() {
  Serial.begin(115200);
  delay(600);
  pcm = (int16_t *)ps_malloc(1024 * 1024);
  state = (FARGANState *)calloc(1, sizeof *state);
  fargan_init(state);
  xTaskCreatePinnedToCore(condRun, "cond", 12 * 1024, nullptr, 2, &condTask, 0);
  xTaskCreatePinnedToCore(run, "decode", 24 * 1024, nullptr, 2, &mainTask, 1);
}
void loop() { vTaskDelay(1000); }

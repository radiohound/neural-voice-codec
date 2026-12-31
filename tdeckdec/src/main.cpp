// T-Deck neural voice decoder test: the small FARGAN, 8-bit weights, decodes a built-in clip. See platformio.ini.
// At start it decodes and plays the result; the trackball press plays again. USB: 'b' time again, 'd' dump the decoded audio.
#include <Arduino.h>
#include <SPI.h>
#include <driver/i2s.h>
#include "pins.h"
#include "display.h"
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
static const int FRAME = 160, FEAT = 20, SPK_BCLK = 7, SPK_WS = 5, SPK_DOUT = 6;
static TDeckDisplay tft;
static int16_t *pcm = nullptr;
static int frames = 0;
static FARGANState *state = nullptr;
static TaskHandle_t mainTask = nullptr;

static void show(const char *a, const char *b = "", const char *c = "") {
  tft.fillScreen(TFT_BLACK); tft.setTextDatum(textdatum_t::middle_center); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setFont(&fonts::Font4); tft.drawString(a, 160, 80); tft.setFont(&fonts::Font2); tft.drawString(b, 160, 130); tft.drawString(c, 160, 160);
  Serial.printf("%s | %s | %s\n", a, b, c);
}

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

static void timing() {
  s3_forget(); s3_internal = 1; s3_check = 1; s3_differences = s3_compared = 0;
  show("Checking", "vector math against plain");
  decode(nullptr); s3_check = 0;
  Serial.printf("vector matrix products differ from the plain ones in %d of %d values\n", s3_differences, s3_compared);
  static int16_t *keep = (int16_t *)ps_malloc(1024 * 1024);
  // all weights inside; then the conditioning part (run once every 10 ms; the rest runs four times as often) outside; then all outside
  static const char *WHERE[3] = {"all internal", "conditioning part external", "all external"};
  for (int v = 0; v < 3; v++) {
    s3_forget(); s3_internal = v < 2;
    s3_outside[0] = v == 1 ? (const void *)state->model.cond_net_fconv1.weights : nullptr;
    s3_outside[1] = v == 1 ? (const void *)state->model.cond_net_fdense2.weights : nullptr;
    decode(nullptr);                                  // the first run makes the copies
    float worst; linear_cycles = 0; const float ms = decode(&worst);
    Serial.printf("decode, %s: %.2f ms per 10 ms (%.0f%% of real time), worst %.2f; matrix products %.2f; copies %u internal, %u external; free internal %u; stack never used %u\n",
                  WHERE[v], ms, ms * 10, worst, linear_cycles / 240000.0f / frames, (unsigned)s3_bytes_internal, (unsigned)s3_bytes_external,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    memcpy(keep, pcm, frames * FRAME * 2);
  }
  // where the time goes, Opus's C arithmetic against the faster one (one core, all internal)
  int16_t *plain = (int16_t *)ps_malloc(frames * FRAME * 2);
  s3_outside[0] = s3_outside[1] = nullptr; s3_internal = 1;
  for (int fast = 0; fast < 2; fast++) {
    s3_forget(); s3_fast = fast; decode(nullptr);
    linear_cycles = act_cycles = quant_cycles = 0;
    const float ms = decode(nullptr), per = 240000.0f * frames;
    const float lin = linear_cycles / per, act = act_cycles / per, q = quant_cycles / per;
    Serial.printf("decode, %s arithmetic: %.2f ms per 10 ms; matrix %.2f (of it turning inputs to 8-bit %.2f), tanh and sigmoid %.2f, the rest %.2f\n",
                  fast ? "faster" : "plain", ms, lin, q, act, ms - lin - act);
    if (!fast) memcpy(plain, pcm, frames * FRAME * 2);
  }
  int changed = 0, biggest = 0;
  for (int i = 0; i < frames * FRAME; i++) { const int d = abs(pcm[i] - plain[i]); changed += d != 0; biggest = max(biggest, d); }
  Serial.printf("decode, faster against plain: %d of %d samples differ, by %d at most (of 32767)\n", changed, frames * FRAME, biggest);
  free(plain);
  // two cores, conditioning external: the same audio?
  int16_t *one = (int16_t *)ps_malloc(frames * FRAME * 2);
  s3_forget(); s3_internal = 1;
  s3_outside[0] = state->model.cond_net_fconv1.weights; s3_outside[1] = state->model.cond_net_fdense2.weights;
  decode(nullptr); memcpy(one, pcm, frames * FRAME * 2);
  float condMs; const float ms = decodeTwo(&condMs);
  int differ = 0; for (int i = 0; i < frames * FRAME; i++) differ += one[i] != pcm[i];
  Serial.printf("decode, TWO CORES, conditioning external: %.2f ms per 10 ms (%.0f%% of real time); conditioning on the other core %.2f ms; samples differing from one core %d; copies %u internal, %u external; free internal %u\n",
                ms, ms * 10, condMs, differ, (unsigned)s3_bytes_internal, (unsigned)s3_bytes_external, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  free(one);
  Serial.println("timing: done");
}

static void play() {
  show("Playing", "decoded on this T-Deck");
  i2s_config_t c = {};
  c.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX); c.sample_rate = 16000; c.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  c.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT; c.communication_format = I2S_COMM_FORMAT_STAND_I2S; c.dma_buf_count = 6; c.dma_buf_len = 256; c.tx_desc_auto_clear = true;
  if (i2s_driver_install(I2S_NUM_0, &c, 0, nullptr) != ESP_OK) return;
  i2s_pin_config_t p = {}; p.mck_io_num = I2S_PIN_NO_CHANGE; p.bck_io_num = SPK_BCLK; p.ws_io_num = SPK_WS; p.data_out_num = SPK_DOUT; p.data_in_num = I2S_PIN_NO_CHANGE;
  i2s_set_pin(I2S_NUM_0, &p);
  int peak = 1; for (int i = 0; i < frames * FRAME; i++) peak = max(peak, abs((int)pcm[i]));
  const float gain = min(8.0f, 12000.0f / peak);       // as loud as the pager's voice playback allows
  static int16_t st[512];
  for (int i = 0; i < frames * FRAME; i += 256) {
    for (int k = 0; k < 256; k++) { const int16_t v = i + k < frames * FRAME ? (int16_t)(pcm[i + k] * gain) : 0; st[2 * k] = st[2 * k + 1] = v; }
    size_t w; i2s_write(I2S_NUM_0, st, sizeof st, &w, portMAX_DELAY);
  }
  delay(150); i2s_driver_uninstall(I2S_NUM_0);
  for (int pin : {SPK_BCLK, SPK_WS, SPK_DOUT}) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
}
static void ready() { show("Press ball to play", "small model, 8-bit"); }

// The decoder uses a lot of stack, so everything runs in a task of its own.
static void run(void *) {
  show("Decoding", (String((clipEnd - clipStart) / (FEAT * 4) / 100.0f, 1) + " s of speech").c_str(), "takes nearly as long");
  s3_internal = 1;
  s3_outside[0] = state->model.cond_net_fconv1.weights; s3_outside[1] = state->model.cond_net_fdense2.weights;
  { fargan_init(state); s3_outside[0] = state->model.cond_net_fconv1.weights; s3_outside[1] = state->model.cond_net_fdense2.weights; }
  float condMs; decodeTwo(&condMs); play(); ready();         // 'b' over USB runs the timing and the check
  for (;;) {
    if (Serial.available()) {
      const int c = Serial.read();
      if (c == 'b') { timing(); ready(); }
      else if (c == 'd') {
        Serial.printf("PCM %d\n", frames * FRAME * 2); Serial.flush();
        const uint8_t *p = (const uint8_t *)pcm;
        for (size_t left = frames * FRAME * 2; left;) { const size_t w = Serial.write(p, min(left, (size_t)1024)); p += w; left -= w; if (!w) delay(2); }
        Serial.println("\nEND");
      }
    }
    if (digitalRead(PIN_BALL_PRESS) == LOW) { play(); ready(); }
    delay(20);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_POWERON, OUTPUT); digitalWrite(PIN_POWERON, HIGH);
  for (uint8_t p : {PIN_LORA_CS, PIN_SD_CS, PIN_DISP_CS}) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }
  pinMode(PIN_BALL_PRESS, INPUT_PULLUP);
  delay(600);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI);
  tft.init(); tft.setRotation(1); tft.setBrightness(160);
  pcm = (int16_t *)ps_malloc(1024 * 1024);
  state = (FARGANState *)calloc(1, sizeof *state);
  delay(1500);
  xTaskCreatePinnedToCore(condRun, "cond", 16 * 1024, nullptr, 2, &condTask, 0);
  xTaskCreatePinnedToCore(run, "decode", 24 * 1024, nullptr, 2, &mainTask, 1);
}
void loop() { vTaskDelay(1000); }

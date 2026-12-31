// Receiving: neural voice packets (mode 5 plain, mode 6 error-corrected) are decoded as they arrive and played. The radio is read by loop();
// the decoding is done by the encoder's analysis task, which has nothing else to do while we listen. Half duplex, so the two share memory:
// whichever side starts frees the other's working copies of the network weights.
#pragma once
#include <driver/i2s.h>
extern "C" {
#include "../../tdeckdec/src/fargan.h"
void lvn_features(const unsigned char *in, float *out);
void lvn_steady(float *first, const float *prev);
void s3_forget(void);
extern size_t s3_bytes_internal, s3_bytes_external;
extern const void *s3_outside[4];
}
namespace rx {
#ifndef SPK_BCLK
static const int SPK_BCLK = 7, SPK_WS = 5, SPK_DOUT = 6;
#endif
static const int MAXF = 255 * 8, FEAT = 20, OUT = 160, REACH = 3;
static uint8_t (*frame)[6] = nullptr;
static uint8_t *have = nullptr;                                   // 0: not heard; 1: heard; 2: from a damaged packet
static FARGANState *dec = nullptr;
static volatile bool active = false, stop = false;                // a transmission is being received; loop() wants it over
static volatile bool ec = false, ended = false;
static volatile int maxSeq = -1, totalPackets = -1, toneStart = 0;
static volatile uint32_t startAt = 0, heardAt = 0;                // when to begin playing (0: not yet known)
static char who[12] = "";
static int nPlayed, nFilled, nFaded, nSilent, nDamaged, nWaits;
static float msSum, msMax; static unsigned freeLow;

static bool setup() {
  frame = (uint8_t (*)[6])ps_malloc(MAXF * 6); have = (uint8_t *)ps_malloc(MAXF); dec = (FARGANState *)ps_malloc(sizeof(FARGANState));
  return frame && have && dec;
}
static void begin(const char *call) {
  memset(have, 0, MAXF); ec = false; ended = false; stop = false; maxSeq = -1; totalPackets = -1; startAt = 0; heardAt = millis();
  strlcpy(who, call, sizeof who); nDamaged = 0;
  active = true;                                                   // the decode task takes it from here
}
static void put(int f, const uint8_t *b, int how) { if (f >= 0 && f < MAXF && (how == 1 || !have[f])) { memcpy(frame[f], b, 6); __sync_synchronize(); have[f] = how; } }
// A packet from the radio (or the self-test). Returns true if it began a transmission (the screen may then be drawn).
static bool packet(const uint8_t *p, int n, bool crcGood) {
  if (n < 3) return false;
  vf::Unpacked u;
  bool isEc = (n == vf::PACKET_BYTES || n == vf::PACKET_BYTES + 1) && vf::unpackPacket(p, n, u) && u.hdrOk && u.hdrByte == 0x26 && u.seq < vf::MAX_PACKETS;
  const int kind = p[0] >> 4, mode = p[0] & 15;
  if (!isEc && !crcGood) return false;
  bool began = false;
  if (!isEc && kind == 1 && (mode == 5 || mode == 6) && n >= 6) {             // the call sign, ahead of the speech
    if (active) return false;
    char c[12] = ""; memcpy(c, p + 6, min(n - 6, 9)); begin(c); return true;
  }
  if (!isEc && kind == 3 && (mode == 5 || mode == 6)) {                       // the end, with the number of packets
    if (!active) return false;
    int total = p[1] | p[2] << 8; if (!total && n >= 5) total = p[3] | p[4] << 8;      // the Pi and the pager put it in bytes 3, 4
    totalPackets = total; ended = true; heardAt = millis(); return false;
  }
  if (isEc) {
    if (!crcGood && (u.avgDist > 2.0f || (int)u.seq > (maxSeq < 0 ? 6 : maxSeq + 4) || ((int)u.seq > maxSeq + 1 && u.hdrDist[0] + u.hdrDist[1] > 2))) return false;   // the Pi's rule for a damaged packet
    if (!active) { begin("?"); began = true; }
    ec = true; nDamaged += !crcGood;
    for (int k = 0; k < vf::FRAMES_PER_PACKET; k++) {
      const int block = (int)u.seq - (k & 1);
      if (block >= 0 && u.frameOk[k]) put(block * vf::FRAMES_PER_PACKET + k, u.frame[k], crcGood ? 1 : 2);
    }
    if ((int)u.seq > maxSeq) maxSeq = u.seq;
    if (!startAt && maxSeq >= 1) startAt = millis() + 250;            // a block is complete once the next packet is in; the rest is slack
  } else if (kind == 2 && mode == 5 && n >= 3 + 48) {
    const int seq = p[1] | p[2] << 8;
    if (seq >= 255) return false;
    if (!active) { begin("?"); began = true; }
    for (int k = 0; k < 8; k++) put(seq * 8 + k, p + 3 + 6 * k, 1);
    if (seq > maxSeq) maxSeq = seq;
    if (!startAt) startAt = millis() + 250;
  } else return false;
  heardAt = millis();
  return began;
}
// Has the packet that carries frame f been passed, heard or lost?
static bool known(int f) {
  const int pkt = ec ? f / vf::FRAMES_PER_PACKET + (f & 1) : f / 8;
  return pkt <= maxSeq || ended;
}
static int count() { if (!ended || totalPackets < 0) return MAXF; return min(MAXF, ec ? max(totalPackets - 1, 0) * vf::FRAMES_PER_PACKET : totalPackets * 8); }

static void speakerOn() {
  i2s_config_t c = {};
  c.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX); c.sample_rate = 16000; c.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  c.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT; c.communication_format = I2S_COMM_FORMAT_STAND_I2S; c.dma_buf_count = 8; c.dma_buf_len = 256; c.tx_desc_auto_clear = true;
  i2s_driver_install(I2S_NUM_0, &c, 0, nullptr);
  i2s_pin_config_t p = {}; p.mck_io_num = I2S_PIN_NO_CHANGE; p.bck_io_num = SPK_BCLK; p.ws_io_num = SPK_WS; p.data_out_num = SPK_DOUT; p.data_in_num = I2S_PIN_NO_CHANGE;
  i2s_set_pin(I2S_NUM_0, &p);
}
static void speakerOff() {
  delay(150); i2s_driver_uninstall(I2S_NUM_0);
  for (int pin : {SPK_BCLK, SPK_WS, SPK_DOUT}) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
}
static float gain;
static void write(const float *x) {                               // 10 ms to the speaker, turned up but never past the limit
  static int16_t st[2 * OUT];
  float peak = 1e-6f; for (int i = 0; i < OUT; i++) peak = max(peak, fabsf(x[i]) * 32768.f);
  const float want = min(3.0f, 14000.f / peak);
  gain = want < gain ? want : gain + 0.05f * (want - gain);
  for (int i = 0; i < OUT; i++) st[2 * i] = st[2 * i + 1] = (int16_t)constrain((int)(x[i] * 32768.f * gain), -32767, 32767);
  size_t w; i2s_write(I2S_NUM_0, st, sizeof st, &w, portMAX_DELAY);
}
static void quiet() { static const float z[OUT] = {0}; write(z); write(z); }
static void synth(const float *row, float fadeFrom, float fadeTo) {
  float out[OUT];
  const uint32_t t0 = micros();
  fargan_synthesize(dec, out, row);
  const float ms = (micros() - t0) / 1000.0f; msSum += ms; msMax = max(msMax, ms);
  if (fadeFrom != 1.f || fadeTo != 1.f) for (int i = 0; i < OUT; i++) out[i] *= fadeFrom + (fadeTo - fadeFrom) * i / OUT;
  write(out);
}
// The whole of one transmission, in the decode task.
static void run() {
  nPlayed = nFilled = nFaded = nSilent = nWaits = 0; msSum = msMax = 0; gain = 3.0f; freeLow = ~0u;
  s3_forget();                                                     // the encoder's copies make way
  speakerOn();
  fargan_init(dec);
  s3_outside[0] = dec->model.cond_net_fconv1.weights; s3_outside[1] = dec->model.cond_net_fdense2.weights;
  bool warm = false; int gap = 0; bool haveLast = false; float last[FEAT];
  while (!stop && (!startAt || (int32_t)(millis() - startAt) < 0)) { if (ended || millis() - heardAt > 1500) break; vTaskDelay(pdMS_TO_TICKS(5)); }
  for (int f = 0; !stop && f < count();) {
    if (!have[f] && !known(f)) {                                   // its packet may still come
      if (millis() - heardAt > 1500) break;
      nWaits++; vTaskDelay(pdMS_TO_TICKS(5)); continue;
    }
    float rows[2][FEAT]; float fade[2][2] = {{1, 1}, {1, 1}};
    bool speak = true;
    if (have[f]) { lvn_features(frame[f], rows[0]); if (haveLast) lvn_steady(rows[0], last); memcpy(last, rows[1], sizeof last); haveLast = true; gap = 0; }
    else if (!haveLast) speak = false;
    else {
      // As the Pi fills a hole: move evenly from the sound before it to the next one heard; with none near, hold the last and fade.
      int ahead = 1;
      while (ahead <= REACH && known(f + ahead) && !have[f + ahead]) ahead++;
      if (ahead <= REACH && known(f + ahead) && have[f + ahead]) {
        float after[2][FEAT]; lvn_features(frame[f + ahead], after[0]);
        for (int i = 1; i <= 2; i++) for (int k = 0; k < FEAT; k++) rows[i - 1][k] = last[k] + (after[0][k] - last[k]) * i / (2 * ahead + 1);
        memcpy(last, rows[1], sizeof last); gap = 0; nFilled++;
      } else if (++gap > REACH) speak = false;
      else {
        memcpy(rows[0], last, sizeof last); memcpy(rows[1], last, sizeof last); nFaded++;
        const float a = 1.f - (gap - 1.f) / REACH, b = 1.f - (float)gap / REACH, mid = (a + b) / 2;
        fade[0][0] = a; fade[0][1] = mid; fade[1][0] = mid; fade[1][1] = b;
      }
    }
    if (speak) {
      if (!warm) { static float first[5 * FEAT], zeros[320]; for (int i = 0; i < 5; i++) memcpy(first + i * FEAT, rows[0], sizeof rows[0]); fargan_cont(dec, zeros, first); warm = true; }
      synth(rows[0], fade[0][0], fade[0][1]); synth(rows[1], fade[1][0], fade[1][1]);
    } else { quiet(); nSilent++; }
    freeLow = min(freeLow, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    nPlayed++; f++;
  }
  speakerOff();
  const int spoken = nPlayed - nSilent;
  Serial.printf("received %s from %s: %d frames played (%.1f s), %d filled in, %d faded, %d silent, %d damaged packets used; waited %d times; decode %.2f ms per 10 ms, worst %.2f\n",
                ec ? "EC" : "plain", who, nPlayed, nPlayed * 0.02f, nFilled, nFaded, nSilent, nDamaged, nWaits, spoken ? msSum / (spoken * 2) : 0, msMax);
  Serial.printf("decoder copies: %u internal, %u external; lowest free internal %u; stack never used %u\n", (unsigned)s3_bytes_internal, (unsigned)s3_bytes_external, freeLow, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  s3_forget();
  active = false;
}
}  // namespace rx

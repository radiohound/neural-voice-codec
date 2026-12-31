// T-Deck neural voice encoder test. Hold the trackball or space and talk; let go to encode and send. See platformio.ini.
// USB commands: 'd' dumps the last recording (raw PCM) and its encoded frames; 's' sends the last one again; 't' turns sending off or on.
#include <Arduino.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <SPI.h>
#include <Wire.h>
#include "pins.h"
#include "neuralec.h"
#include "display.h"
#include "kbproto.h"
static bool ballPressed() { return digitalRead(PIN_BALL_PRESS) == LOW; }
#include "voicemic.h"
extern "C" {
int lvn_load_mem(const float *p);
void *lvn_encoder(void);
void lvn_encode(void *state, const short *pcm, unsigned char *out);
void lvn_analyse(void *state, const short *pcm, float *out);
void lvn_pack(const float *in, unsigned char *out);
void lvn_free_encoder(void *state);
extern int lvn_keep, lvn_fast;
extern unsigned long long lvn_us_features, lvn_us_search;
}
extern const uint8_t benchStart[] asm("_binary_bench_s16_start");
extern const uint8_t benchEnd[] asm("_binary_bench_s16_end");
extern "C" { unsigned long long linear_cycles = 0; }     // time in the network layers (the matrix products)
extern "C" unsigned long long an_cycles[8];
extern "C" int s3_fast;                                  // 0: Opus's own arithmetic
extern "C" int s3_check, s3_differences, s3_compared;     // the speed test's counter, still in its copy of the Opus sources
SET_LOOP_TASK_STACK_SIZE(16 * 1024);     // the encoder and decoder run in their own task

static const float FREQ_MHZ = 433.2f, TCXO_VOLTS = 1.6f;
static const int DBM = 10, MODE_NEURAL = 5, FRAMES = 8, FRAME_BYTES = 6, FRAME_SAMPLES = 320;     // a packet: 8 frames of 20 ms
static const int RATE = 16000, MAX_SAMPLES = RATE * 30;
static const float GAIN = 1.2f;                              // as the pager's voice: 18 dB in the chip, then this
extern const uint8_t tablesStart[] asm("_binary_tables_bin_start");
extern const uint8_t tablesEnd[] asm("_binary_tables_bin_end");

static TDeckDisplay tft;
static SX1262 radio = new Module(PIN_LORA_CS, PIN_LORA_IRQ, PIN_LORA_RST, PIN_LORA_BUSY);
static bool radioOk = false, micOk = false, sending = true;
static bool useEc = false;                 // trackball left: plain (mode 5); right: error-corrected (mode 6, as the Pi's "neural-ec")
static const int MODE_EC = 6, EC_PACKET_MS = 120;
static void *enc = nullptr;
static int16_t *pcm = nullptr;
static float *tables = nullptr;
static uint8_t *frames = nullptr;
static volatile int nSamples = 0;                // written by loop() as the microphone delivers
static volatile int nAnalysed = 0, nPacked = 0;  // frames done by each half of the encoder
static int nFrames = 0;
// The ending: the last moments hold the sound of the button being let go, so they are not sent; and the last packet is filled up with silence.
static const int TRIM_FRAMES = 5, TAIL_FRAMES = 3;       // 100 ms cut off; at least 60 ms of silence after the speech
static uint8_t silence[FRAME_BYTES];
static const int FEATS = 72;                     // numbers between the two halves, per frame
static float *feats = nullptr;
static TaskHandle_t analyseTask = nullptr, packTask = nullptr;

#include "rx.h"

// The encoder runs while you talk: the analysis on this core, below loop() in priority (the microphone comes first), the search on the other core.
static void analyseRun(void *) {
  for (;;) {
    if (rx::active) rx::run();
    else if (nAnalysed < nSamples / FRAME_SAMPLES) {
      lvn_analyse(enc, pcm + nAnalysed * FRAME_SAMPLES, feats + nAnalysed * FEATS);
      __sync_synchronize(); nAnalysed = nAnalysed + 1; xTaskNotifyGive(packTask);
    } else ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
  }
}
static void packRun(void *) {
  for (int k = 0;;) {
    if (nPacked < nAnalysed) {
      lvn_pack(feats + nPacked * FEATS, frames + nPacked * FRAME_BYTES);
      __sync_synchronize(); nPacked = nPacked + 1;
      if (++k >= 32) { k = 0; vTaskDelay(1); }       // a breath for the core's idle task
    } else ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
  }
}
static char myCall[12] = "N0CALL";

static void show(const char *a, const char *b = "", const char *c = "") {
  tft.fillScreen(TFT_BLACK); tft.setTextDatum(textdatum_t::middle_center); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setFont(&fonts::Font4); tft.drawString(a, 160, 80); tft.setFont(&fonts::Font2); tft.drawString(b, 160, 130); tft.drawString(c, 160, 160);
  Serial.printf("%s | %s | %s\n", a, b, c);
}
static void ready() {
  show(useEc ? "Neural EC" : "Neural plain", !sending ? "sending is OFF" : "hold ball or space to talk", "roll left: plain, right: EC    433.200 SF7");
}

// Sending, in a task of its own, while you are still talking. Each packet goes as soon as its frames are encoded, except that the newest
// TRIM_FRAMES are held back, since they may turn out to be the button being let go. The screen shares the radio's SPI wires, so it is not
// drawn on while this task is busy.
static volatile bool sendBusy = false;          // set by loop() to start a transmission, cleared here when it is over
static volatile int finalFrames = -1;           // -1 while talking; then how many frames there are to send (0: send nothing)
static const char *volatile sendTrouble = nullptr;
static TaskHandle_t sendTask = nullptr;
static int lateMs = 0, packetsSent = 0, packetsFailed = 0;
static uint32_t firstSentAt = 0;

static bool packet(const uint8_t *p, size_t n) {
  if (radio.startTransmit((uint8_t *)p, n) != RADIOLIB_ERR_NONE) return false;
  const uint32_t t0 = millis();
  while (!digitalRead(PIN_LORA_IRQ) && millis() - t0 < 1000) vTaskDelay(1);        // waiting, not spinning: the search shares this core
  const bool done = digitalRead(PIN_LORA_IRQ);
  radio.finishTransmit();
  return done;
}
// The talker's slow data, as the pager and the Pi send it: call sign (base 40), nobody called, no position, no report.
static void slowBlock(uint8_t *b) {
  static const char A[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
  uint64_t v = 0;
  for (int i = min((int)strlen(myCall), 9) - 1; i >= 0; i--) { const char *at = strchr(A, myCall[i]); v = v * 40 + (at ? at - A : 0); }
  memset(b, 0, 20); for (int i = 0; i < 6; i++) b[i] = v >> (8 * i);
  memset(b + 12, 0xFF, 6);
}
// The error-corrected packets: six frames' time each, but packet p carries the even frames of block p and the odd ones of block p-1.
static void sendEc(uint16_t session) {
  const int cl = strlen(myCall); uint8_t o[64], slow[20];
  slowBlock(slow);
  o[0] = 0x10 | MODE_EC; o[1] = session; o[2] = session >> 8; o[3] = 7; o[4] = 0x40; o[5] = MODE_EC; memcpy(o + 6, myCall, cl);
  packetsFailed += !packet(o, 6 + cl);
  firstSentAt = millis();
  uint32_t next = millis() + 60;
  int p = 0;
  for (;; p++) {
    for (;;) {
      const int f = finalFrames;
      if (f >= 0 ? nPacked >= f : nPacked >= (p + 1) * vf::FRAMES_PER_PACKET + TRIM_FRAMES) break;
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    const int f = finalFrames;
    const int blocks = f < 0 ? 1 << 20 : (f + TAIL_FRAMES + vf::FRAMES_PER_PACKET - 1) / vf::FRAMES_PER_PACKET;
    if (p > blocks) break;                              // packet "blocks" is the extra one, with the last block's odd frames
    uint8_t six[vf::FRAMES_PER_PACKET][vf::FRAME_BYTES];
    for (int k = 0; k < vf::FRAMES_PER_PACKET; k++) {
      const int block = vf::frameBlock(p, k), i = block * vf::FRAMES_PER_PACKET + k;
      if (block < 0 || block >= blocks) memset(six[k], 0, FRAME_BYTES);
      else memcpy(six[k], (f < 0 || i < f) ? frames + i * FRAME_BYTES : silence, FRAME_BYTES);
    }
    vf::packPacket(o, 0x20 | MODE_EC, p, slow + 2 * (p % 10), six);
    const bool last = p == blocks;
    if (last) o[vf::PACKET_BYTES] = 0x04;
    while ((int32_t)(millis() - next) < 0) vTaskDelay(1);
    const int late = (int32_t)(millis() - next);
    if (late > lateMs) lateMs = late;
    next = millis() - min(late, 15) + EC_PACKET_MS;
    packetsFailed += !packet(o, vf::PACKET_BYTES + last);
    packetsSent++;
    if (last) { p++; break; }
  }
  o[0] = 0x30 | MODE_EC; o[1] = 0; o[2] = 0; o[3] = p; o[4] = p >> 8; memcpy(o + 5, myCall, cl);
  vTaskDelay(pdMS_TO_TICKS(20));
  packetsFailed += !packet(o, 5 + cl);
  radio.standby();
}
static void sendOne() {
  const int cl = strlen(myCall); uint8_t o[64];
  // Nothing goes out until there is half a second of speech: a tap of the button sends nothing.
  while (finalFrames < 0 && (nSamples < RATE / 2 || nPacked < FRAMES + TRIM_FRAMES)) vTaskDelay(pdMS_TO_TICKS(5));
  if (finalFrames == 0) return;
  while (radio.scanChannel() == RADIOLIB_LORA_DETECTED) {
    if (finalFrames >= 0 && millis() - firstSentAt > 3000) { sendTrouble = "channel busy"; return; }
    if (finalFrames < 0) firstSentAt = millis();
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  const uint16_t session = (uint16_t)esp_random();
  if (useEc) { sendEc(session); return; }
  o[0] = 0x10 | MODE_NEURAL; o[1] = session; o[2] = session >> 8; o[3] = 7; o[4] = 0; o[5] = MODE_NEURAL; memcpy(o + 6, myCall, cl);
  packetsFailed += !packet(o, 6 + cl);
  firstSentAt = millis();
  // Packets are kept 160 ms apart on a fixed timetable, with a little slack, so that the receiver's speaker does not run dry between them.
  uint32_t next = millis() + 60;
  int k = 0;
  for (;; k++) {
    for (;;) {                                  // until packet k is complete, or it is known to be the last
      const int f = finalFrames;
      if (f >= 0 ? nPacked >= f : nPacked >= (k + 1) * FRAMES + TRIM_FRAMES) break;
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    const int f = finalFrames;
    if (f >= 0 && k * FRAMES >= f + TAIL_FRAMES) break;
    o[0] = 0x20 | MODE_NEURAL; o[1] = k; o[2] = k >> 8;
    for (int j = 0; j < FRAMES; j++) {
      const int i = k * FRAMES + j;
      memcpy(o + 3 + j * FRAME_BYTES, (f < 0 || i < f) ? frames + i * FRAME_BYTES : silence, FRAME_BYTES);
    }
    while ((int32_t)(millis() - next) < 0) vTaskDelay(1);
    const int late = (int32_t)(millis() - next);
    if (late > lateMs) lateMs = late;
    next = millis() - min(late, 30) + 160;      // after a hold-up, catch up gently
    packetsFailed += !packet(o, 3 + FRAMES * FRAME_BYTES);
    packetsSent++;
  }
  o[0] = 0x30 | MODE_NEURAL; o[1] = k; o[2] = k >> 8; memcpy(o + 3, myCall, cl);
  vTaskDelay(pdMS_TO_TICKS(20));
  packetsFailed += !packet(o, 3 + cl);
  radio.standby();
}
static void listen() { if (radioOk) radio.startReceive(); }
// n frames of what is in pcm, through the two encoder tasks, from a fresh start.
static void encodeAll(int n) {
  nSamples = 0; nAnalysed = 0; nPacked = 0;
  lvn_free_encoder(enc); enc = lvn_encoder();
  __sync_synchronize(); nSamples = n * FRAME_SAMPLES; xTaskNotifyGive(analyseTask);
  while (nPacked < n) delay(2);
}
static void sendRun(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (sendBusy) { sendOne(); listen(); sendBusy = false; }
  }
}
static void sendStart() {
  sendTrouble = nullptr; lateMs = packetsSent = packetsFailed = 0; firstSentAt = 0;
  if (!sending) return;
  if (!radioOk) { sendTrouble = "no radio"; return; }
  if (!strcmp(myCall, "N0CALL")) { sendTrouble = "no call sign set"; return; }
  sendBusy = true; xTaskNotifyGive(sendTask);
}
// finalFrames has been set: wait for the last packets to go.
static void sendFinish() {
  const uint32_t t0 = millis();
  while (sendBusy) delay(5);
  if (packetsSent) Serial.printf("sent %d packets, %d failed; finished %lu ms after release; latest a packet was %d ms\n", packetsSent, packetsFailed, (unsigned long)(millis() - t0), lateMs);
  if (sendTrouble) { show("Not sent", sendTrouble); delay(2000); }
}

// The microphone has stopped: let the encoder catch up, and say how long that took.
static void encodeLast() {
  const int total = nSamples / FRAME_SAMPLES;
  const int behind = total - nPacked;
  const uint32_t t0 = millis();
  while (nPacked < total) delay(2);
  const uint32_t took = millis() - t0;
  nFrames = max(total - TRIM_FRAMES, 0);
  int peak = 0; for (int i = 0; i < nSamples; i++) peak = max(peak, abs((int)pcm[i]));
  Serial.printf("encoded %d frames; %d were left at release, %lu ms wait; analysis %.1f ms, search %.1f ms a frame; mic peak %d\n", total, behind, (unsigned long)took,
                total ? lvn_us_features / 1000.0f / total : 0.0f, total ? lvn_us_search / 1000.0f / total : 0.0f, peak);
}

// 'b': encodes the built-in clip the old way (floating point) and the vector way, compares what they send, and says where the time went.
static void dump() {
  Serial.printf("BYTES %d\n", nFrames * FRAME_BYTES);
  for (int i = 0; i < nFrames * FRAME_BYTES; i++) Serial.printf("%02x", frames[i]);
  Serial.printf("\nPCM %d\n", nSamples * 2);
  Serial.flush();
  const uint8_t *p = (const uint8_t *)pcm;
  for (size_t left = nSamples * 2; left;) { const size_t w = Serial.write(p, min(left, (size_t)1024)); p += w; left -= w; if (!w) delay(2); }
  Serial.println("\nEND");
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_POWERON, OUTPUT); digitalWrite(PIN_POWERON, HIGH);
  for (uint8_t p : {PIN_LORA_CS, PIN_SD_CS, PIN_DISP_CS}) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }
  pinMode(PIN_BALL_PRESS, INPUT_PULLUP); pinMode(PIN_BALL_LEFT, INPUT_PULLUP); pinMode(PIN_BALL_RIGHT, INPUT_PULLUP);
  delay(600);
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI);
  tft.init(); tft.setRotation(1); tft.setBrightness(160);
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  show("Starting");
  Preferences p; if (p.begin("pgr-aprs", true)) { String c = p.getString("call", "N0CALL"); c.toUpperCase(); strlcpy(myCall, c.c_str(), 10); p.end(); }
  radioOk = radio.begin(FREQ_MHZ, 125.0f, 7, 5, 0x12, DBM, 8, TCXO_VOLTS) == RADIOLIB_ERR_NONE;
  if (radioOk) { radio.setCurrentLimit(140.0); radio.standby(); }
  pcm = (int16_t *)ps_malloc(MAX_SAMPLES * 2);
  frames = (uint8_t *)ps_malloc(MAX_SAMPLES / FRAME_SAMPLES * FRAME_BYTES);
  tables = (float *)ps_malloc(tablesEnd - tablesStart);
  memcpy(tables, tablesStart, tablesEnd - tablesStart);
  lvn_load_mem(tables);
  enc = lvn_encoder();
  feats = (float *)ps_malloc(MAX_SAMPLES / FRAME_SAMPLES * FEATS * sizeof(float));
  vTaskPrioritySet(nullptr, 3);
  xTaskCreatePinnedToCore(sendRun, "send", 8 * 1024, nullptr, 3, &sendTask, 1 - xPortGetCoreID());      // above the search: it spends its time waiting
  xTaskCreatePinnedToCore(packRun, "pack", 16 * 1024, nullptr, 2, &packTask, 1 - xPortGetCoreID());
  xTaskCreatePinnedToCore(analyseRun, "analyse", 64 * 1024, nullptr, 2, &analyseTask, xPortGetCoreID());
  { memset(pcm, 0, 10 * FRAME_SAMPLES * 2); encodeAll(10); memcpy(silence, frames + 9 * FRAME_BYTES, FRAME_BYTES); }
  micOk = vmStart(18);
  if (!rx::setup()) Serial.println("no memory for receiving");
  listen();
  vmKeysStart();
  Serial.printf("radio %d, mic %d, encoder %d, free internal %u\n", radioOk, micOk, enc != nullptr, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  if (!micOk || !enc || !pcm || !frames || !feats) show("Failed to start", "see USB log"); else ready();
}

// 'x': one EC packet built from known bytes, to check this build's packing against the Pi's.
static void ecSample() {
  uint8_t six[vf::FRAMES_PER_PACKET][vf::FRAME_BYTES], slow[2] = {0x12, 0x34}, o[vf::PACKET_BYTES];
  for (int k = 0; k < vf::FRAMES_PER_PACKET; k++) for (int b = 0; b < FRAME_BYTES; b++) six[k][b] = k * 37 + b * 11 + 5;
  vf::packPacket(o, 0x20 | MODE_EC, 261 % 255, slow, six);
  Serial.print("EC "); for (int i = 0; i < vf::PACKET_BYTES; i++) Serial.printf("%02x", o[i]); Serial.println();
}
// A roll of the ball left or right (two steps, so a brush does not count) chooses the mode.
static void ballMode() {
  static int was[2] = {-1, -1}, steps[2] = {0, 0}; static uint32_t at = 0;
  if (millis() - at > 600) steps[0] = steps[1] = 0;
  const int pin[2] = {PIN_BALL_LEFT, PIN_BALL_RIGHT};
  for (int d = 0; d < 2; d++) {
    const int v = digitalRead(pin[d]);
    if (was[d] >= 0 && v != was[d]) { steps[d]++; steps[1 - d] = 0; at = millis(); }
    was[d] = v;
    if (steps[d] >= 2) { steps[d] = 0; if (useEc != (d == 1)) { useEc = d == 1; ready(); } }
  }
}
static void rxScreen() { show("Receiving", rx::who, "hold ball or space to talk over it"); }
// The self-test ('r': all packets arrive; 'l': some are lost): the built-in clip as packets of the chosen mode, delivered at the sender's pace.
static uint8_t *simFrames = nullptr; static int simCount = 0, simNext = -1, simPackets = 0; static bool simLoss = false; static uint32_t simAt = 0;
static void simStart(bool loss) {
  const int n = (benchEnd - benchStart) / 2 / FRAME_SAMPLES;
  if (!simFrames) {
    show("Self test", "encoding the built-in clip");
    simFrames = (uint8_t *)ps_malloc(n * FRAME_BYTES);
    s3_forget();
    memcpy(pcm, benchStart, n * FRAME_SAMPLES * 2); encodeAll(n);
    memcpy(simFrames, frames, n * FRAME_BYTES);
    nSamples = 0; nAnalysed = 0; nPacked = 0; nFrames = 0;
    simCount = n;
  }
  simPackets = useEc ? (simCount + vf::FRAMES_PER_PACKET - 1) / vf::FRAMES_PER_PACKET + 1 : (simCount + FRAMES - 1) / FRAMES;
  simLoss = loss; simNext = 0; simAt = millis();
}
static void simStep() {
  if (simNext < 0 || (int32_t)(millis() - simAt) < 0) return;
  uint8_t o[64];
  if (simNext == simPackets) {                  // the END packet, in the Pi's form
    o[0] = 0x30 | (useEc ? MODE_EC : MODE_NEURAL); o[1] = o[2] = 0; o[3] = simPackets; o[4] = simPackets >> 8;
    rx::packet(o, 5, true); simNext = -1; return;
  }
  int n;
  if (useEc) {
    uint8_t six[vf::FRAMES_PER_PACKET][vf::FRAME_BYTES], slow[2] = {0, 0};
    for (int k = 0; k < vf::FRAMES_PER_PACKET; k++) {
      const int block = vf::frameBlock(simNext, k), i = block * vf::FRAMES_PER_PACKET + k;
      if (block < 0 || i >= simCount) memset(six[k], 0, FRAME_BYTES); else memcpy(six[k], simFrames + i * FRAME_BYTES, FRAME_BYTES);
    }
    vf::packPacket(o, 0x20 | MODE_EC, simNext, slow, six); n = vf::PACKET_BYTES;
  } else {
    o[0] = 0x20 | MODE_NEURAL; o[1] = simNext; o[2] = simNext >> 8;
    for (int j = 0; j < FRAMES; j++) { const int i = simNext * FRAMES + j; memcpy(o + 3 + j * FRAME_BYTES, i < simCount ? simFrames + i * FRAME_BYTES : silence, FRAME_BYTES); }
    n = 3 + FRAMES * FRAME_BYTES;
  }
  const bool lost = simLoss && (simNext % 7 == 3 || simNext % 17 == 9);
  if (!lost && rx::packet(o, n, true)) { strcpy(rx::who, "self test"); rxScreen(); }
  simNext++; simAt += useEc ? EC_PACKET_MS : 160;
}
static void rxPoll() {
  static bool was = false;
  if (radioOk && !sendBusy && digitalRead(PIN_LORA_IRQ)) {
    uint8_t p[256];
    const int n = radio.getPacketLength();
    const int st = radio.readData(p, min(n, 255));
    const bool began = (st == RADIOLIB_ERR_NONE || st == RADIOLIB_ERR_CRC_MISMATCH) && rx::packet(p, min(n, 255), st == RADIOLIB_ERR_NONE);
    listen();
    if (began) rxScreen();
  }
  if (was && !rx::active) ready();
  was = rx::active;
}
void loop() {
  static bool was = false; static VmKeys k;
  static int16_t blk[vmic::BLK];
  if (Serial.available()) {
    const int c = Serial.read();
    if (c == 'd') dump();
    else if (c == 's' && nFrames) { finalFrames = nFrames; sendStart(); sendFinish(); ready(); } else if (c == 't') { sending = !sending; ready(); }
    else if (c == 'e') { useEc = !useEc; ready(); }
    else if (c == 'x') ecSample();
    else if (c == 'r') simStart(false);
    else if (c == 'l') simStart(true);
  }
  if (!micOk || !enc) { delay(100); return; }
  if (!vmBlock(blk)) return;                                 // the microphone runs all the time, so the first word is not lost
  k.space = false; vmKeysPoll(k);
  const bool held = k.space;
  if (!held && !was) { simStep(); rxPoll(); if (!rx::active) ballMode(); }      // (the screen is left alone while receiving)
  if (held && !was) {
    simNext = -1; rx::stop = true; while (rx::active) delay(2); rx::stop = false;      // talking ends the listening
    s3_forget();                                             // the decoder's copies make way
    nSamples = 0; nAnalysed = 0; nPacked = 0; lvn_us_features = lvn_us_search = 0;   // both halves are idle: the last one was waited for
    lvn_free_encoder(enc); enc = lvn_encoder();
    show(useEc ? "TALK (EC)" : "TALK (plain)", "let go to finish");                         // drawn before the sender starts
    finalFrames = -1; sendStart();
  }
  if (held) {
    int n = nSamples;
    for (int i = 0; i < vmic::BLK && n < MAX_SAMPLES; i++) pcm[n++] = (int16_t)constrain((int)(blk[i] * GAIN), -32768, 32767);
    __sync_synchronize(); nSamples = n; xTaskNotifyGive(analyseTask);
  }
  if (!held && was) {
    const bool meant = nSamples >= RATE / 2;
    if (!meant) finalFrames = 0;
    encodeLast();                                            // always: the encoder must be idle before the next press
    if (meant) finalFrames = nFrames;
    sendFinish();
    ready();
  }
  was = held;
}

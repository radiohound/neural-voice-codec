// Pager neural voice RECEIVER test (not a release): listens on the lora-aprs-pi's neural voice channel (433.2 MHz, SF7), decodes on both cores
// and plays through the speaker. RECEIVE ONLY: there is no transmit call anywhere in this program. The screen stays blank; one beep = listening.
// USB: 'r' self test (packets made in the pager, no radio), 'l' the same with packets missing, 'e' plain or error-corrected for the self test.
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <RadioLib.h>
#include "pins.h"
#include "xl9555.h"
extern "C" {
void *lvn_encoder(void);
void lvn_free_encoder(void *state);
void lvn_encode(void *state, const short *pcm, unsigned char *out);
int lvn_load_mem(const float *p);
}
#include "../../tdeckenc/src/neuralec.h"
XL9555 xp;
extern "C" unsigned long long linear_cycles; unsigned long long linear_cycles = 0;      // the matrix code counts its time here
#include "rx.h"
extern const uint8_t benchStart[] asm("_binary_bench_s16_start");
extern const uint8_t benchEnd[] asm("_binary_bench_s16_end");
extern const uint8_t tablesStart[] asm("_binary_tables_bin_start");
extern const uint8_t tablesEnd[] asm("_binary_tables_bin_end");
static SX1262 radio = new Module(PIN_LORA_CS, PIN_LORA_IRQ, PIN_LORA_RST, PIN_LORA_BUSY);
static bool radioOk = false, useEc = false;
static TaskHandle_t rxTask = nullptr;

static void rxRun(void *) {                                  // the gap filling; rx::run returns when the transmission is over
  for (;;) { if (rx::active) rx::run(); else vTaskDelay(pdMS_TO_TICKS(5)); }
}
static void beep() {
  speakerOn(); rx::gain = 1;
  float x[rx::OUT];
  for (int f = 0; f < 20; f++) { for (int i = 0; i < rx::OUT; i++) x[i] = 0.15f * sinf(2 * PI * 800 * (f * rx::OUT + i) / 16000.f); rx::write(x); }
  speakerOff();
}
// ---- self test: the built-in clip is encoded once, then handed to the receiver as packets at the rate they would arrive
static uint8_t *simFrames = nullptr; static int simCount = 0, simNext = -1, simPackets = 0; static bool simLoss = false; static uint32_t simAt = 0;
static void encodeClip(void *back) {
  void *enc = lvn_encoder();
  for (int i = 0; i < simCount; i++) { short blk[320]; memcpy(blk, benchStart + i * 640, 640); lvn_encode(enc, blk, simFrames + i * 6); if (!(i & 15)) delay(1); }
  lvn_free_encoder(enc); s3_forget();
  xTaskNotifyGive(*(TaskHandle_t *)back); vTaskDelete(nullptr);
}
static void simStart(bool loss) {
  if (!simFrames) {
    Serial.println("self test: encoding the built-in clip");
    simCount = (benchEnd - benchStart) / 2 / 320;
    simFrames = (uint8_t *)ps_malloc(simCount * 6);
    static TaskHandle_t back; back = xTaskGetCurrentTaskHandle();                  // the encoder needs a deep stack: a task just for this
    if (xTaskCreatePinnedToCore(encodeClip, "enc", 64 * 1024, &back, 2, nullptr, 1) != pdPASS) { Serial.println("self test: no memory for the encoder"); return; }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  }
  simPackets = useEc ? (simCount + vf::FRAMES_PER_PACKET - 1) / vf::FRAMES_PER_PACKET + 1 : (simCount + 7) / 8;
  simLoss = loss; simNext = 0; simAt = millis();
  Serial.printf("self test: %d packets, %s%s\n", simPackets, useEc ? "EC" : "plain", loss ? ", some missing" : "");
}
static void simStep() {
  if (simNext < 0 || (int32_t)(millis() - simAt) < 0) return;
  uint8_t o[64] = {0};
  if (simNext == simPackets) {                               // the END packet, in the Pi's form
    o[0] = 0x30 | (useEc ? 6 : 5); o[3] = simPackets; o[4] = simPackets >> 8;
    rx::packet(o, 5, true); simNext = -1; return;
  }
  int n;
  if (useEc) {
    uint8_t six[vf::FRAMES_PER_PACKET][vf::FRAME_BYTES], slow[2] = {0, 0};
    for (int k = 0; k < vf::FRAMES_PER_PACKET; k++) {
      const int block = vf::frameBlock(simNext, k), i = block * vf::FRAMES_PER_PACKET + k;
      if (block < 0 || i >= simCount) memset(six[k], 0, 6); else memcpy(six[k], simFrames + i * 6, 6);
    }
    vf::packPacket(o, 0x26, simNext, slow, six); n = vf::PACKET_BYTES;
  } else {
    o[0] = 0x25; o[1] = simNext; o[2] = simNext >> 8;
    for (int j = 0; j < 8; j++) { const int i = simNext * 8 + j; if (i < simCount) memcpy(o + 3 + j * 6, simFrames + i * 6, 6); }
    n = 3 + 48;
  }
  const bool lost = simLoss && (simNext % 7 == 3 || simNext % 17 == 9);
  if (!lost && rx::packet(o, n, true)) strcpy(rx::who, "self test");
  simNext++; simAt += useEc ? 120 : 160;
}
static void listen() { if (radioOk) radio.startReceive(); }

// The radio has a task of its own, above the decoder: read late, the next packet is lost while the radio is not listening.
static void radioRun(void *) {
  for (;;) {
    if (radioOk && digitalRead(PIN_LORA_IRQ)) {
      uint8_t p[256];
      const int n = radio.getPacketLength();
      const int st = radio.readData(p, min(n, 255));
      { static uint32_t lastAt = 0; const uint32_t now = millis();       // one short line a packet: its number, the time since the last, CRC
        Serial.printf("p %02x %d %d %lu %s\n", p[0], p[0] == 0x25 ? p[1] | p[2] << 8 : -1, n, (unsigned long)(now - lastAt), st == RADIOLIB_ERR_NONE ? "ok" : st == RADIOLIB_ERR_CRC_MISMATCH ? "CRC" : "ERR"); lastAt = now; }
      if (st == RADIOLIB_ERR_NONE || st == RADIOLIB_ERR_CRC_MISMATCH) {
        { vf::Unpacked u; const bool fec = (n == vf::PACKET_BYTES || n == vf::PACKET_BYTES + 1) && vf::unpackPacket(p, min(n, 255), u) && u.hdrOk;
          static uint32_t lastKey = 0; const uint32_t key = (uint32_t)n << 16 | (fec ? 0x100 | u.hdrByte : p[0]);
          if (key != lastKey) { lastKey = key; Serial.printf("packet %d bytes, first byte %02x, %s %02x, rssi %.0f snr %.1f, start of name \"%.9s\"\n", n, p[0], fec ? "EC header byte" : "no EC header", fec ? u.hdrByte : 0, radio.getRSSI(), radio.getSNR(), n < 20 && n > 6 ? (const char *)p + 6 : ""); } }
        rx::packet(p, min(n, 255), st == RADIOLIB_ERR_NONE);
      }
      listen();
    }
    vTaskDelay(1);
  }
}

void setup() {
  Serial.begin(115200); delay(800);
  Wire.begin(PIN_SDA, PIN_SCL);
  if (!xp.begin()) Serial.println("I/O expander did not answer");
  for (uint8_t p : {XP_LORA_EN, XP_SD_EN}) { xp.output(p, HIGH); delay(2); }          // the SD card is powered: unpowered, it upsets the radio's bus
  for (uint8_t p : {PIN_LORA_CS, PIN_LORA_RST, PIN_SD_CS, PIN_DISP_CS, PIN_NFC_CS}) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI);
  delay(100);
  radioOk = radio.begin(433.2f, 125.0f, 7, 5, 0x12, -9, 8, 3.0f) == RADIOLIB_ERR_NONE;
  if (radioOk) radio.setDio2AsRfSwitch(true);
  lvn_load_mem((const float *)tablesStart);
  const bool ok = rx::setup() && rx::startTasks() && xTaskCreatePinnedToCore(rxRun, "rx", 10 * 1024, nullptr, 2, &rxTask, 1) == pdPASS;
  listen();
  xTaskCreatePinnedToCore(radioRun, "radio", 8 * 1024, nullptr, 5, nullptr, 0);
  Serial.printf("listening: radio %s, decoder %s, free internal %u\n", radioOk ? "ok" : "FAILED", ok ? "ok" : "FAILED", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  beep();
}
void loop() {
  if (Serial.available()) {
    const int c = Serial.read();
    if (c == 'i') Serial.printf("status: radio %s, free internal %u, largest %u\n", radioOk ? "ok, listening" : "FAILED", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    else if (c == 'r') simStart(false);
    else if (c == 'l') simStart(true);
    else if (c == 'e') { useEc = !useEc; Serial.println(useEc ? "self test: EC" : "self test: plain"); }
  }
  simStep();
  delay(2);
}

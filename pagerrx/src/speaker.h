// The pager's speaker: ES8311 sound chip and an amplifier on the I/O expander. From lora-aprs-pager src/boards/tpager/speaker.h.
// The chip's register values follow es8311.c in LilyGO's LilyGoLib (from Espressif's esp_codec_dev, SPDX Apache-2.0, (c) 2023 Espressif).
#pragma once
#include <Wire.h>
#include <driver/i2s.h>
#include "pins.h"
#include "xl9555.h"
extern XL9555 xp;
static const int SPK_MCLK = 10, SPK_BCLK = 11, SPK_WS = 18, SPK_DOUT = 45;
static uint8_t spkVolume = 0xBF;                            // 0 dB
static bool spkWrite(uint8_t reg, uint8_t v) { Wire.beginTransmission(ADDR_ES8311); Wire.write(reg); Wire.write(v); return Wire.endTransmission() == 0; }
static int spkWriteAll(const uint8_t (*seq)[2], size_t n) { int bad = 0; for (size_t i = 0; i < n; i++) if (!spkWrite(seq[i][0], seq[i][1])) bad++; return bad; }
static int spkCodecOn() {                                   // LilyGoLib's open, sample rate, start, volume, unmute. Returns the writes not answered.
  static const uint8_t SEQ[][2] = {
    {0x44, 0x08}, {0x44, 0x08}, {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24}, {0x04, 0x10}, {0x05, 0x00}, {0x0B, 0x00}, {0x0C, 0x00},
    {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80}, {0x01, 0x3F}, {0x06, 0x00}, {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A}, {0x44, 0x08},
    {0x09, 0x0C}, {0x0A, 0x0C},                                                                          // 16 bit, I2S format
    {0x02, 0x00}, {0x05, 0x00}, {0x03, 0x10}, {0x04, 0x20}, {0x07, 0x00}, {0x08, 0xFF}, {0x06, 0x03},    // 4.096 MHz to 16 kHz
    {0x00, 0x80}, {0x01, 0x3F}, {0x09, 0x0C}, {0x0A, 0x4C}, {0x17, 0xBF}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, 0x1A}, {0x0D, 0x01},   // start: playback only
    {0x15, 0x40}, {0x37, 0x08}, {0x45, 0x00}};
  int bad = spkWriteAll(SEQ, sizeof SEQ / sizeof SEQ[0]);
  if (!spkWrite(0x32, spkVolume)) bad++;                     // volume, then unmute
  if (!spkWrite(0x31, 0x00)) bad++;
  return bad;
}
static int spkCodecOff() {                                  // LilyGoLib's es8311_suspend(), same registers in the same order
  static const uint8_t SEQ[][2] = {{0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA}, {0x15, 0x00}, {0x02, 0x10},
                                   {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00}};
  return spkWriteAll(SEQ, sizeof SEQ / sizeof SEQ[0]);
}
static void speakerOn() {
  i2s_config_t c = {};
  c.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX); c.sample_rate = 16000; c.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  c.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT; c.communication_format = I2S_COMM_FORMAT_STAND_I2S; c.dma_buf_count = 8; c.dma_buf_len = 256;
  c.tx_desc_auto_clear = true; c.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  i2s_driver_install(I2S_NUM_0, &c, 0, nullptr);
  i2s_pin_config_t p = {}; p.mck_io_num = SPK_MCLK; p.bck_io_num = SPK_BCLK; p.ws_io_num = SPK_WS; p.data_out_num = SPK_DOUT; p.data_in_num = I2S_PIN_NO_CHANGE;
  i2s_set_pin(I2S_NUM_0, &p);
  delay(5);
  if (spkCodecOn()) Serial.println("speaker: the sound chip did not answer");
  xp.output(XP_AMP_EN, HIGH); delay(30);
}
static void speakerOff() {
  delay(150); xp.output(XP_AMP_EN, LOW); spkCodecOff(); i2s_driver_uninstall(I2S_NUM_0);
}

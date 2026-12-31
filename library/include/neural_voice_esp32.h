// ESP32-S3, Arduino: the codec on both cores. Needs PSRAM. BSD 3-clause, copyright K6ATV.
// Half duplex: end() one stream before begin() of the other (there is not internal memory for both).
#pragma once
#include <Arduino.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include "neural_voice.h"

class NvEncoderStream {
public:
  typedef void (*OnFrame)(const uint8_t frame[NV_FRAME_BYTES], void *user);   // called from a codec task
  bool begin(OnFrame fn, void *user = nullptr);
  bool write(const int16_t pcm[NV_FRAME_SAMPLES], uint32_t waitMs = 0);      // 20 ms of speech; false if the encoder is behind
  void flush();                                                              // returns when every written block has come out
  void end();
private:
  static void analyseTask(void *self);
  static void packTask(void *self);
  nv_encoder *enc = nullptr; OnFrame fn = nullptr; void *user = nullptr;
  QueueHandle_t in = nullptr, mid = nullptr; SemaphoreHandle_t done = nullptr; TaskHandle_t a = nullptr, p = nullptr;
  void *work = nullptr;                                                      // the tasks' buffers
};

// Where the decoder's two tasks run. The sound task does most of the work and calls OnPcm; keep whatever must not wait (reading a radio)
// on the other core, or in a task of higher priority. Arduino's loop() is on core 1 at priority 1, so a radio read from loop() wants
// soundCore 0 and condCore 1.
struct NvDecoderTasks {
  int soundCore = 1, condCore = 0;
  int soundPriority = 3, condPriority = 2;
  uint32_t soundStack = 24 * 1024, condStack = 8 * 1024;      // bytes of internal memory; 20 KB has been enough for the sound task
};
class NvDecoderStream {
public:
  typedef void (*OnPcm)(const int16_t *pcm, int samples, void *user);        // 160 samples at a time, from a codec task: play or store them there, keep it light
  bool begin(OnPcm fn, void *user = nullptr, const NvDecoderTasks &tasks = NvDecoderTasks());
  bool write(const uint8_t frame[NV_FRAME_BYTES], uint32_t waitMs = 0);      // false if the queue is full
  bool writeLost(uint32_t waitMs = 0);                                       // a frame that did not arrive
  bool writeToward(const uint8_t next[NV_FRAME_BYTES], int ahead, uint32_t waitMs = 0);   // the same, as nv_decode_toward
  void flush();                                                              // returns when everything written has been played out
  void reset();                                                              // before a new transmission (flushes first)
  void end();
private:
  static void condTask(void *self);
  static void soundTask(void *self);
  nv_decoder *dec = nullptr; OnPcm fn = nullptr; void *user = nullptr;
  QueueHandle_t in = nullptr, mid = nullptr; SemaphoreHandle_t done = nullptr, warmed = nullptr; TaskHandle_t cnd = nullptr, snd = nullptr;
  void *work = nullptr;                                                      // the tasks' buffers
};

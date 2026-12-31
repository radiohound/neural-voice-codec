// The two-core streams. Each half of the codec is a task on its own core, with queues between. BSD 3-clause, copyright K6ATV.
#ifdef ESP_PLATFORM
#include "neural_voice_esp32.h"
#include "nv_internal.h"

namespace {
struct Block { int16_t pcm[NV_FRAME_SAMPLES]; bool mark; };
struct Analysis { float f[NV_ANALYSIS]; bool mark; };
struct Frame { uint8_t b[NV_FRAME_BYTES]; uint8_t kind, ahead; };               // 0: a frame, 1: a lost one (ahead > 0: b is a later frame), 2: a marker for flush
struct Rows { float cond[2][COND_NET_FDENSE2_OUT_SIZE]; int period[2]; float fade[3]; float first[NV_FEATURES]; uint8_t kind; };   // kind 0, 1: speech, 2: marker, 3: silence, 4: warm up
struct EncoderWork { Block block; Analysis made, taken; };                      // one buffer each, freed by end()
struct DecoderWork { Rows made, taken; };
QueueHandle_t psramQueue(int n, size_t size) { return xQueueCreateWithCaps(n, size, MALLOC_CAP_SPIRAM); }
}

// ---- encoding: analysis on the caller's core, the codebook search on the other
void NvEncoderStream::analyseTask(void *self) {
  NvEncoderStream &s = *(NvEncoderStream *)self; Block *b = &((EncoderWork *)s.work)->block; Analysis *m = &((EncoderWork *)s.work)->made;
  for (;;) {
    xQueueReceive(s.in, b, portMAX_DELAY);
    m->mark = b->mark;
    if (!b->mark) lvn_analyse(s.enc, b->pcm, m->f);
    xQueueSend(s.mid, m, portMAX_DELAY);
  }
}
void NvEncoderStream::packTask(void *self) {
  NvEncoderStream &s = *(NvEncoderStream *)self; Analysis *m = &((EncoderWork *)s.work)->taken; uint8_t out[NV_FRAME_BYTES];
  for (;;) {
    xQueueReceive(s.mid, m, portMAX_DELAY);
    if (m->mark) { xSemaphoreGive(s.done); continue; }
    lvn_pack(m->f, out);
    s.fn(out, s.user);
  }
}
bool NvEncoderStream::begin(OnFrame f, void *u) {
  fn = f; user = u; enc = nv_encoder_new(); work = ps_malloc(sizeof(EncoderWork));
  in = psramQueue(25, sizeof(Block)); mid = psramQueue(25, sizeof(Analysis)); done = xSemaphoreCreateBinary();
  const int here = xPortGetCoreID();
  const bool ok = enc && work && in && mid && done &&
      xTaskCreatePinnedToCore(packTask, "nv-pack", 16 * 1024, this, 2, &p, 1 - here) == pdPASS &&
      xTaskCreatePinnedToCore(analyseTask, "nv-analyse", 64 * 1024, this, 2, &a, here) == pdPASS;
  if (!ok) end();
  return ok;
}
bool NvEncoderStream::write(const int16_t *pcm, uint32_t waitMs) {
  Block b; memcpy(b.pcm, pcm, sizeof b.pcm); b.mark = false;
  return xQueueSend(in, &b, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}
void NvEncoderStream::flush() {
  Block *b = (Block *)ps_calloc(1, sizeof(Block)); b->mark = true;
  xQueueSend(in, b, portMAX_DELAY); free(b);
  xSemaphoreTake(done, portMAX_DELAY);
}
void NvEncoderStream::end() {
  if (a) vTaskDelete(a); if (p) vTaskDelete(p); a = p = nullptr;
  if (in) vQueueDeleteWithCaps(in); if (mid) vQueueDeleteWithCaps(mid); if (done) vSemaphoreDelete(done); in = mid = nullptr; done = nullptr;
  nv_encoder_free(enc); enc = nullptr; free(work); work = nullptr;
  nv_release();
}

// ---- decoding: the conditioning network on core 0, the sound on core 1
void NvDecoderStream::condTask(void *self) {
  NvDecoderStream &s = *(NvDecoderStream *)self; Frame f; Rows *r = &((DecoderWork *)s.work)->made; float rows[2][NV_FEATURES];
  for (;;) {
    xQueueReceive(s.in, &f, portMAX_DELAY);
    r->kind = f.kind;
    if (f.kind != 2) {
      if (!nv_rows(s.dec, f.kind == 1 ? nullptr : f.b, f.kind == 1 && f.ahead ? f.b : nullptr, f.ahead, rows, r->fade)) r->kind = 3;          // silence
      else {
        if (!s.dec->warm) {                     // the warm-up needs the deep stack of the sound task, and must finish first
          r->kind = 4; memcpy(r->first, rows[0], sizeof r->first);
          xQueueSend(s.mid, r, portMAX_DELAY); xSemaphoreTake(s.warmed, portMAX_DELAY);
          r->kind = f.kind;
        }
        for (int k = 0; k < 2; k++) r->period[k] = fargan_conditioning(&s.dec->fargan, r->cond[k], rows[k]);
      }
    }
    xQueueSend(s.mid, r, portMAX_DELAY);
  }
}
void NvDecoderStream::soundTask(void *self) {
  NvDecoderStream &s = *(NvDecoderStream *)self; Rows *r = &((DecoderWork *)s.work)->taken; float out[160]; int16_t pcm[160];
  for (;;) {
    xQueueReceive(s.mid, r, portMAX_DELAY);
    if (r->kind == 2) { xSemaphoreGive(s.done); continue; }
    if (r->kind == 3) { memset(pcm, 0, sizeof pcm); s.fn(pcm, 160, s.user); s.fn(pcm, 160, s.user); continue; }
    if (r->kind == 4) { nv_warm(s.dec, r->first); xSemaphoreGive(s.warmed); continue; }
    for (int k = 0; k < 2; k++) {
      fargan_subframes(&s.dec->fargan, out, r->cond[k], r->period[k]);
      nv_pcm(out, pcm, r->fade[k], r->fade[k + 1]);
      s.fn(pcm, 160, s.user);
    }
  }
}
bool NvDecoderStream::begin(OnPcm f, void *u, const NvDecoderTasks &t) {
  fn = f; user = u; dec = nv_decoder_new(); work = ps_malloc(sizeof(DecoderWork));
  in = xQueueCreate(64, sizeof(Frame)); mid = psramQueue(4, sizeof(Rows)); done = xSemaphoreCreateBinary(); warmed = xSemaphoreCreateBinary();
  const bool ok = dec && work && in && mid && done && warmed &&
      xTaskCreatePinnedToCore(soundTask, "nv-sound", t.soundStack, this, t.soundPriority, &snd, t.soundCore) == pdPASS &&
      xTaskCreatePinnedToCore(condTask, "nv-cond", t.condStack, this, t.condPriority, &cnd, t.condCore) == pdPASS;
  if (!ok) end();
  return ok;
}
bool NvDecoderStream::write(const uint8_t *frame, uint32_t waitMs) {
  Frame f; memcpy(f.b, frame, NV_FRAME_BYTES); f.kind = 0; f.ahead = 0;
  return xQueueSend(in, &f, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}
bool NvDecoderStream::writeLost(uint32_t waitMs) { Frame f = {}; f.kind = 1; return xQueueSend(in, &f, pdMS_TO_TICKS(waitMs)) == pdTRUE; }
bool NvDecoderStream::writeToward(const uint8_t *next, int ahead, uint32_t waitMs) {
  if (!next || ahead < 1 || ahead > NV_REACH) return writeLost(waitMs);
  Frame f; memcpy(f.b, next, NV_FRAME_BYTES); f.kind = 1; f.ahead = ahead;
  return xQueueSend(in, &f, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}
void NvDecoderStream::flush() { Frame f = {}; f.kind = 2; xQueueSend(in, &f, portMAX_DELAY); xSemaphoreTake(done, portMAX_DELAY); }
void NvDecoderStream::reset() { flush(); nv_decoder_reset(dec); }
void NvDecoderStream::end() {
  if (cnd) vTaskDelete(cnd); if (snd) vTaskDelete(snd); cnd = snd = nullptr;
  if (warmed) vSemaphoreDelete(warmed); warmed = nullptr;
  if (in) vQueueDelete(in); if (mid) vQueueDeleteWithCaps(mid); if (done) vSemaphoreDelete(done); in = mid = nullptr; done = nullptr;
  nv_decoder_free(dec); dec = nullptr; free(work); work = nullptr;
  nv_release();
}
#endif

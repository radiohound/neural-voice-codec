/* Copyright (c) 2018-2019 Mozilla
                 2023 Amazon */
/*
   Redistribution and use in source and binary forms, with or without
   modification, are permitted provided that the following conditions
   are met:

   - Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

   - Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
   ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
   LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
   A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR
   CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
   EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
   PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
   PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
   LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
   NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
   SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif


#define RTCD_ARCH c

#include "vec.h"
/* The 8-bit matrix product with the ESP32-S3's vector instructions, 16 multiplies at a time. The layer's weights come in blocks of 8 rows by
   4 columns; a copy in plain row order (rows padded to a multiple of 16, 16-byte aligned) is made the first time each layer is used.
   All sums are whole numbers well inside what a float holds exactly, so the result is the same as the plain routine's, bit for bit. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
/* The faster arithmetic, and timers for it (the timers only mean something when one core is decoding). */
int s3_fast = 1;                           /* 0: Opus's own C code, to compare */
unsigned long long act_cycles, quant_cycles;
static inline unsigned cycles_(void) { unsigned c; __asm__ volatile("rsr.ccount %0" : "=r"(c)); return c; }
/* The same tanh formula as vec.h's, but the division is done with the floating point unit's reciprocal estimate and two refinements;
   left to itself the compiler calls a software division routine. */
static inline float tanh_s3(float x) {
   const float X2 = x * x;
   const float num = ((0.60863042f * X2 + 96.39235687f) * X2 + 952.52801514f) * x;
   const float den = (11.88600922f * X2 + 413.36801147f) * X2 + 952.72399902f;
   float r;
   __asm__("recip0.s %0, %1" : "=f"(r) : "f"(den));
   r += r * (1.f - den * r);
   r += r * (1.f - den * r);
   const float y = num * r;
   return MAX32(-1.f, MIN32(1.f, y));
}
static void act_tanh_(float *y, const float *x, int N) {
   const unsigned t0 = cycles_();
   if (s3_fast) for (int i = 0; i < N; i++) y[i] = tanh_s3(x[i]);
   else vec_tanh(y, x, N);
   act_cycles += cycles_() - t0;
}
static void act_sigmoid_(float *y, const float *x, int N) {
   const unsigned t0 = cycles_();
   if (s3_fast) for (int i = 0; i < N; i++) y[i] = .5f + .5f * tanh_s3(.5f * x[i]);
   else vec_sigmoid(y, x, N);
   act_cycles += cycles_() - t0;
}
static portMUX_TYPE claim_ = portMUX_INITIALIZER_UNLOCKED;
int s3_check;                      /* 1: run the plain routine beside this one and count differences */
int s3_differences, s3_compared;
int s3_internal = 1;                       /* 0: keep the copies in external memory */
size_t s3_bytes_internal, s3_bytes_external;
const void *s3_outside[4];                /* layers whose copy is to stay in external memory */
#define S3_LAYERS 32
#ifndef S3_RESERVE                         /* internal memory to leave free; a firmware can set it with -D */
#define S3_RESERVE (12 * 1024)
#endif
static struct { const opus_int8 *w; int8_t *m; } copy[S3_LAYERS];
void s3_forget(void) {
   for (int k = 0; k < S3_LAYERS; k++) { free(copy[k].m); copy[k].m = 0; copy[k].w = 0; }
   s3_bytes_internal = s3_bytes_external = 0;
}
static void cgemv8x4_s3(float *out, const opus_int8 *w, const float *scale, int rows, int cols, const float *_x)
{
   
   static int8_t x_[2][512] __attribute__((aligned(16)));
   int8_t *const x = x_[xPortGetCoreID()];
   const int pad = (cols + 15) & ~15;
   int i, j, k = 0;
   int make = 0;
   portENTER_CRITICAL(&claim_);
   while (k < S3_LAYERS && copy[k].w && copy[k].w != w) k++;
   if (k < S3_LAYERS && !copy[k].w) { copy[k].w = w; make = 1; }      /* each layer is only ever used by one core */
   portEXIT_CRITICAL(&claim_);
   if (k == S3_LAYERS || pad > 512 || (!make && !copy[k].m)) { cgemv8x4(out, w, scale, rows, cols, _x); return; }
   if (make) {
      const int out_ = w == s3_outside[0] || w == s3_outside[1] || w == s3_outside[2] || w == s3_outside[3];
      int8_t *m = s3_internal && !out_ && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) > (size_t)rows * pad + S3_RESERVE ? heap_caps_aligned_alloc(16, rows * pad, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : 0;
      if (m) s3_bytes_internal += rows * pad;
      else { m = heap_caps_aligned_alloc(16, rows * pad, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); if (m) s3_bytes_external += rows * pad; }
      if (!m) { cgemv8x4(out, w, scale, rows, cols, _x); return; }
      memset(m, 0, rows * pad);
      const opus_int8 *p = w;
      for (i = 0; i < rows; i += 8)
         for (j = 0; j < cols; j += 4)
            for (int r = 0; r < 8; r++) for (int c = 0; c < 4; c++) m[(i + r) * pad + j + c] = *p++;
      copy[k].m = m;
   }
   const unsigned q0_ = cycles_();
   if (s3_fast) for (i = 0; i < cols; i++) { int v; __asm__("floor.s %0, %1, 0" : "=a"(v) : "f"(.5f + 127.f * _x[i])); x[i] = v; }
   else for (i = 0; i < cols; i++) x[i] = (int)floorf(.5f + 127.f * _x[i]);
   quant_cycles += cycles_() - q0_;
   for (; i < pad; i++) x[i] = 0;
   for (i = 0; i < rows; i++) {
      const int8_t *a = copy[k].m + i * pad, *b = x;
      uint32_t lo, hi;
      __asm__ volatile(
         "ee.zero.accx\n"
         "loopnez %4, 1f\n"
         "ee.vld.128.ip q0, %0, 16\n"
         "ee.vld.128.ip q1, %1, 16\n"
         "ee.vmulas.s8.accx q0, q1\n"
         "1:\n"
         "rur.accx_0 %2\n"
         "rur.accx_1 %3\n"
         : "+r"(a), "+r"(b), "=r"(lo), "=r"(hi) : "r"(pad >> 4) : "memory");
      out[i] = (float)(int32_t)lo * scale[i];                  /* the sum fits 32 bits */
   }
   if (s3_check) {
      static float ref[512];
      cgemv8x4(ref, w, scale, rows, cols, _x);
      for (i = 0; i < rows; i++) { s3_compared++; if (ref[i] != out[i]) s3_differences++; }
   }
}
#define cgemv8x4 cgemv8x4_s3
#define vec_tanh act_tanh_
#define vec_sigmoid act_sigmoid_
#include "nnet_arch.h"

/* Opus's layer code with the 8-bit matrix product done by the Cortex-M7's DSP instructions (2 multiplies an instruction).
   The weights are used where they lie, in Opus's 8 rows by 4 columns blocks: no copy. Sums are whole numbers, so the result
   is the same as the plain routine's, bit for bit (checked on the board). */
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif
#define RTCD_ARCH c
#include "vec.h"
#include <stdint.h>
#include "stm32h743xx.h"

int m7_fast = 0, m7_check = 0, m7_differences = 0, m7_compared = 0;
unsigned long long linear_cycles = 0;

static void cgemv8x4_m7(float *out, const opus_int8 *w, const float *scale, int rows, int cols, const float *_x)
{
   const uint32_t t0 = DWT->CYCCNT;
   if (!m7_fast) { cgemv8x4(out, w, scale, rows, cols, _x); linear_cycles += DWT->CYCCNT - t0; return; }
   static uint32_t x2[MAX_INPUTS / 2];                 /* for each 4 inputs: (x0,x2) and (x1,x3) as 16-bit pairs */
   for (int j = 0; j < cols; j += 4) {
      int v[4];
      for (int k = 0; k < 4; k++) v[k] = (int)floorf(.5f + 127.f * _x[j + k]);
      x2[j / 2] = (uint16_t)v[0] | ((uint32_t)v[2] << 16);
      x2[j / 2 + 1] = (uint16_t)v[1] | ((uint32_t)v[3] << 16);
   }
   for (int i = 0; i < rows; i += 8) {
      for (int half = 0; half < 2; half++) {           /* 4 rows at a time, so the sums stay in registers */
         const uint32_t *p = (const uint32_t *)(w + i * cols) + half * 4;
         const uint32_t *x = x2, *end = x2 + cols / 2;
         int32_t a = 0, b = 0, c = 0, d = 0;
         while (x < end) {
            const uint32_t e = *x++, o = *x++;
            const uint32_t r0 = p[0], r1 = p[1], r2 = p[2], r3 = p[3];
            p += 8;
            a = __SMLAD(__SXTB16(r0), e, a); b = __SMLAD(__SXTB16(r1), e, b);
            c = __SMLAD(__SXTB16(r2), e, c); d = __SMLAD(__SXTB16(r3), e, d);
            a = __SMLAD(__SXTB16(__ROR(r0, 8)), o, a); b = __SMLAD(__SXTB16(__ROR(r1, 8)), o, b);
            c = __SMLAD(__SXTB16(__ROR(r2, 8)), o, c); d = __SMLAD(__SXTB16(__ROR(r3, 8)), o, d);
         }
         const int r = i + half * 4;
         out[r] = (float)a * scale[r]; out[r + 1] = (float)b * scale[r + 1];
         out[r + 2] = (float)c * scale[r + 2]; out[r + 3] = (float)d * scale[r + 3];
      }
   }
   linear_cycles += DWT->CYCCNT - t0;
   if (m7_check) {
      static float ref[512];
      cgemv8x4(ref, w, scale, rows, cols, _x);
      for (int i = 0; i < rows; i++) { m7_compared++; if (ref[i] != out[i]) m7_differences++; }
   }
}
#define cgemv8x4 cgemv8x4_m7
#include "nnet_arch.h"

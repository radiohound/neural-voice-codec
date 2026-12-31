/* Nucleo-H753ZI neural voice DECODER timing (not a release): the small 8-bit FARGAN decodes a built-in clip.
   Set up like the CS7000-M17 Plus under OpenRTX: 400 MHz, both caches, data cache write-through, everything in AXI SRAM.
   Results on the ST-LINK serial port (USART3, 115200). No radio, no audio. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include "stm32h743xx.h"
#include "fargan.h"

extern int m7_fast, m7_check, m7_differences, m7_compared;
extern unsigned long long linear_cycles;
extern const float clip[], clipEnd[];
#define FEAT 20
#define FRAME 160
#define KEEP 500                                   /* frames of audio kept for the computer to read back: 5 s */
int16_t pcm[KEEP * FRAME];
static FARGANState state;
static uint8_t axiW[200 * 1024] __attribute__((aligned(32)));
static uint8_t dtcmW[128 * 1024] __attribute__((section(".dtcm"), aligned(32)));

static void uartPut(const char *s) { while (*s) { while (!(USART3->ISR & USART_ISR_TXE_TXFNF)) {} USART3->TDR = *s++; } }
#define say(...) do { char b_[256]; snprintf(b_, sizeof b_, __VA_ARGS__); uartPut(b_); } while (0)

static void clocks(void) {
   PWR->CR3 &= ~PWR_CR3_SCUEN;
   PWR->D3CR = PWR_D3CR_VOS_1 | PWR_D3CR_VOS_0;
   while (!(PWR->D3CR & PWR_D3CR_VOSRDY)) {}
   RCC->CR |= RCC_CR_HSEBYP; RCC->CR |= RCC_CR_HSEON;          /* 8 MHz from the ST-LINK */
   while (!(RCC->CR & RCC_CR_HSERDY)) {}
   RCC->PLLCKSELR = (2 << RCC_PLLCKSELR_DIVM1_Pos) | RCC_PLLCKSELR_PLLSRC_HSE;     /* 4 MHz */
   RCC->PLL1DIVR = (1u << 24) | (7u << 16) | (1u << 9) | (200 - 1);                /* 800 MHz, P = 2 -> 400 */
   RCC->PLLCFGR = (2 << RCC_PLLCFGR_PLL1RGE_Pos) | RCC_PLLCFGR_DIVP1EN;
   RCC->CR |= RCC_CR_PLL1ON;
   while (!(RCC->CR & RCC_CR_PLL1RDY)) {}
   RCC->D1CFGR = RCC_D1CFGR_HPRE_DIV2 | RCC_D1CFGR_D1PPRE_DIV2;                    /* bus 200 MHz */
   RCC->D2CFGR = RCC_D2CFGR_D2PPRE1_DIV2 | RCC_D2CFGR_D2PPRE2_DIV2;                /* peripherals 100 MHz */
   RCC->D3CFGR = RCC_D3CFGR_D3PPRE_DIV2;
   FLASH->ACR = FLASH_ACR_WRHIGHFREQ_1 | FLASH_ACR_LATENCY_3WS;
   RCC->CFGR |= RCC_CFGR_SW_PLL1;
   while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL1) {}
}
static void uart(void) {
   RCC->AHB4ENR |= RCC_AHB4ENR_GPIODEN; RCC->APB1LENR |= RCC_APB1LENR_USART3EN; (void)RCC->APB1LENR;
   GPIOD->MODER = (GPIOD->MODER & ~(3u << 16)) | (2u << 16);
   GPIOD->AFR[1] = (GPIOD->AFR[1] & ~0xFu) | 7u;
   USART3->BRR = 100000000 / 115200;
   USART3->CR1 = USART_CR1_TE | USART_CR1_UE;
}

/* The 8-bit weight tables of the layers, in the order they are moved to faster memory: the ones run 4 times per 10 ms first. */
static LinearLayer *layers[32];
static const opus_int8 *original[32];
static int nLayers;
static void findLayers(void) {
   FARGAN *m = &state.model;
   LinearLayer *order[] = { &m->sig_net_fwc0_conv, &m->sig_net_fwc0_glu_gate, &m->sig_net_gru1_input, &m->sig_net_gru1_recurrent,
      &m->sig_net_gru2_input, &m->sig_net_gru2_recurrent, &m->sig_net_gru3_input, &m->sig_net_gru3_recurrent, &m->sig_net_gru1_glu_gate,
      &m->sig_net_gru2_glu_gate, &m->sig_net_gru3_glu_gate, &m->sig_net_skip_glu_gate, &m->sig_net_skip_dense, &m->sig_net_sig_dense_out,
      &m->sig_net_gain_dense_out, &m->sig_net_cond_gain_dense, &m->cond_net_fconv1, &m->cond_net_fdense2 };
   nLayers = 0;
   for (unsigned i = 0; i < sizeof order / sizeof *order; i++)
      if (order[i]->weights) { layers[nLayers] = order[i]; original[nLayers] = order[i]->weights; nLayers++; }
}
/* 0: leave in flash, 1: AXI SRAM, 2: DTCM as far as it goes, the rest AXI */
static void place(int where, unsigned *inAxi, unsigned *inDtcm) {
   size_t a = 0, d = 0;
   for (int i = 0; i < nLayers; i++) {
      LinearLayer *l = layers[i];
      const size_t n = (size_t)l->nb_inputs * l->nb_outputs;
      l->weights = original[i];
      if (!where) continue;
      uint8_t *to = 0;
      if (where == 2 && d + n <= sizeof dtcmW) { to = dtcmW + d; d += (n + 31) & ~31u; }
      else if (a + n <= sizeof axiW) { to = axiW + a; a += (n + 31) & ~31u; }
      if (to) { memcpy(to, original[i], n); l->weights = (const opus_int8 *)to; }
   }
   *inAxi = a; *inDtcm = d;
}

typedef struct { float meanMs, worstMs, matrixMs; uint32_t sum; } Result;
static Result decode(void) {
   const int n = (clipEnd - clip) / FEAT;
   static float first[5 * FEAT], zeros[320];
   for (int i = 0; i < 5; i++) memcpy(first + i * FEAT, clip, FEAT * 4);
   /* fargan_init puts the pointers back to flash, so only the memory of past audio is cleared */
   memset(&state.FARGAN_RESET_START, 0, sizeof state - ((char *)&state.FARGAN_RESET_START - (char *)&state));
   fargan_cont(&state, zeros, first);
   unsigned long long total = 0; uint32_t worst = 0, sum = 2166136261u; linear_cycles = 0;
   for (int i = 1; i < n; i++) {
      float out[FRAME];
      const uint32_t t0 = DWT->CYCCNT;
      fargan_synthesize(&state, out, clip + i * FEAT);
      const uint32_t t = DWT->CYCCNT - t0; total += t; if (t > worst) worst = t;
      for (int k = 0; k < FRAME; k++) {
         long v = lrintf(32768.f * out[k]); if (v > 32767) v = 32767; if (v < -32767) v = -32767;
         sum = (sum ^ (uint16_t)v) * 16777619u;
         if (i - 1 < KEEP) pcm[(i - 1) * FRAME + k] = v;
      }
   }
   const float per = 400000.0f * (n - 1);
   return (Result){ total / per, worst / 400000.0f, linear_cycles / per, sum };
}

int main(void) {
   clocks(); uart();
   CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->LAR = 0xC5ACCE55; DWT->CYCCNT = 0; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
   RCC->AHB4ENR |= RCC_AHB4ENR_GPIOCEN;
   say("\r\n== FARGAN small int8 decoder, H753 at 400 MHz, caches on (write-through) ==\r\n");
   fargan_init(&state); findLayers();
   extern uint32_t _stack_low[], _stack_top[];
   for (;;) {
      unsigned axi, dtcm;
      for (uint32_t *p = _stack_low; p < (uint32_t *)__get_MSP() - 64; p++) *p = 0xDEADBEEF;
      static const char *WHERE[3] = { "weights in flash", "weights in AXI SRAM", "weights in DTCM+AXI" };
      uint32_t ref = 0;
      for (int fast = 0; fast < 2; fast++)
         for (int where = 0; where < 3; where++) {
            place(where, &axi, &dtcm); m7_fast = fast;
            const Result r = decode();
            if (!fast && !where) ref = r.sum;
            say("%-8s %-20s %6.2f ms per 10 ms (%3.0f%%), worst %5.2f, matrix %5.2f; copied %u AXI %u DTCM; audio %s\r\n",
                fast ? "M7 DSP" : "plain C", WHERE[where], r.meanMs, r.meanMs * 10, r.worstMs, r.matrixMs, axi, dtcm,
                r.sum == ref ? "same" : "DIFFERENT");
         }
      place(1, &axi, &dtcm); m7_fast = 1; m7_check = 1; m7_differences = m7_compared = 0; decode(); m7_check = 0;
      say("M7 against plain matrix products: %d of %d values differ\r\n", m7_differences, m7_compared);
      uint32_t *p = _stack_low; while (*p == 0xDEADBEEF) p++;
      say("decoder state %u bytes, stack used %u bytes, %d layers with 8-bit weights\r\n",
          (unsigned)sizeof state, (unsigned)((char *)_stack_top - (char *)p), nLayers);
      say("done\r\n");
      for (volatile uint32_t i = 0; i < 400000000u; i++) {}
   }
}

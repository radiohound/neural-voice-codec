/* Nucleo-H753ZI neural voice ENCODER timing (not a release): the T-Deck's encoder on a built-in clip, 20 ms of speech at a time.
   Same board set-up as main.c. Results on the ST-LINK serial port; the 6-byte frames are kept in RAM for the computer to read back. */
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "stm32h743xx.h"
#include "lpcnet.h"
#include "lpcnet_private.h"

extern int m7_fast, m7_check, m7_differences, m7_compared;
extern unsigned long long linear_cycles;
extern int lvn_dsp, lvn_flash, lvn_keep;
extern unsigned long long lvn_us_features, lvn_us_search;      /* cycles here */
int lvn_load_mem(const float *p);
void *lvn_encoder(void);
void lvn_analyse(void *state, const short *pcm, float *out);
void lvn_pack(const float *in, unsigned char *out);
void lvn_free_encoder(void *state);
extern const short speech[], speechEnd[];
extern const float books[];
#define MAXF 1000
uint8_t frames[MAXF * 6];
static uint8_t dtcmW[128 * 1024] __attribute__((section(".dtcm"), aligned(32)));
static size_t used;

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


static const void *toDtcm(const void *p, size_t n) {
   if (!p || used + n > sizeof dtcmW) return p;
   void *to = dtcmW + used; memcpy(to, p, n); used += (n + 31) & ~31u; return to;
}
/* The pitch network's weights into fast RAM. */
static void place(void *enc) {
   PitchDNN *m = &(*(LPCNetEncState **)enc)->pitchdnn.model   /* lvn_encoder() gives a wrapper holding the pointer */;
   LinearLayer *l[] = { &m->dense_if_upsampler_1, &m->dense_if_upsampler_2, &m->dense_downsampler, &m->gru_1_input, &m->gru_1_recurrent, &m->dense_final_upsampler };
   used = 0;
   for (unsigned i = 0; i < sizeof l / sizeof *l; i++) {
      const size_t n = (size_t)l[i]->nb_inputs * l[i]->nb_outputs;
      if (l[i]->weights) l[i]->weights = toDtcm(l[i]->weights, n);
      if (l[i]->float_weights) l[i]->float_weights = toDtcm(l[i]->float_weights, n * 4);
   }
   Conv2dLayer *c[] = { &m->conv2d_1, &m->conv2d_2 };
   for (int i = 0; i < 2; i++)
      c[i]->float_weights = toDtcm(c[i]->float_weights, (size_t)c[i]->in_channels * c[i]->out_channels * c[i]->ktime * c[i]->kheight * 4);
}

int main(void) {
   clocks(); uart();
   CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->LAR = 0xC5ACCE55; DWT->CYCCNT = 0; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
   say("\r\n== neural voice 2400 encoder, H753 at 400 MHz, caches on (write-through) ==\r\n");
   lvn_load_mem(books);
   extern uint32_t _stack_low[], _stack_top[];
   const int n = (speechEnd - speech) / 320 > MAXF ? MAXF : (speechEnd - speech) / 320;
   for (;;) {
      static uint8_t ref[MAXF * 6];
      for (uint32_t *p = _stack_low; p < (uint32_t *)__get_MSP() - 64; p++) *p = 0xDEADBEEF;
      static const char *NAME[5] = { "plain C, all in flash", "M7 matrix only", "M7 matrix and search", "  + pitch weights in DTCM", "  + search tables in RAM" };
      for (int v = 0; v < 5; v++) {
         m7_fast = v >= 1; lvn_dsp = v >= 2; lvn_flash = v < 4;
         void *enc = lvn_encoder();
         if (v >= 3) place(enc);
         float f[72];
         if (v == 4) { float z[72] = {0}; uint8_t o[6]; lvn_pack(z, o); }         /* makes the RAM tables, outside the timing */
         lvn_us_features = lvn_us_search = 0; linear_cycles = 0;
         uint32_t worst = 0; unsigned long long total = 0;
         for (int i = 0; i < n; i++) {
            const uint32_t t0 = DWT->CYCCNT;
            lvn_analyse(enc, speech + i * 320, f);
            lvn_pack(f, frames + i * 6);
            const uint32_t t = DWT->CYCCNT - t0; total += t; if (t > worst) worst = t;
         }
         lvn_free_encoder(enc);
         if (!v) memcpy(ref, frames, n * 6);
         int differ = 0; for (int i = 0; i < n; i++) differ += memcmp(ref + i * 6, frames + i * 6, 6) != 0;
         const float per = 400000.0f * n;
         say("%-28s %6.2f ms per 20 ms (%3.0f%%), worst %5.2f; analysis %5.2f, search %5.2f, matrix %5.2f; frames differing %d of %d\r\n", NAME[v],
             total / per, total / per * 5, worst / 400000.0f, lvn_us_features / per, lvn_us_search / per, linear_cycles / per, differ, n);
      }
      { void *enc = lvn_encoder(); float f[72]; m7_fast = 1; m7_check = 1; m7_differences = m7_compared = 0;
        for (int i = 0; i < n; i++) { lvn_analyse(enc, speech + i * 320, f); }
        m7_check = 0; lvn_free_encoder(enc); }
      say("M7 against plain matrix products: %d of %d values differ\r\n", m7_differences, m7_compared);
      uint32_t *p = _stack_low; while (*p == 0xDEADBEEF) p++;
      say("encoder state %u bytes, stack used %u bytes, %u bytes of DTCM used\r\n",
          (unsigned)lpcnet_encoder_get_size(), (unsigned)((char *)_stack_top - (char *)p), (unsigned)used);
      say("done\r\n");
      for (volatile uint32_t i = 0; i < 400000000u; i++) {}
   }
}

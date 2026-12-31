// NeuralVoice on a Nucleo-H753ZI (the H743 is the same chip without the crypto unit): encode and decode 3 s of speech and print timings on the
// ST-LINK serial port (115200). 400 MHz, both caches, data cache write-through. No radio, no audio. BSD 3-clause, copyright K6ATV.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include "stm32h743xx.h"
#include "neural_voice.h"
#include "../esp32_roundtrip/src/clip.h"                 // made by setup.sh from samples/

#define BLOCKS ((int)(sizeof CLIP / sizeof CLIP[0] / NV_FRAME_SAMPLES))
#define MS(cycles) ((cycles) / 400000.0f)
int16_t decoded[150 * NV_FRAME_SAMPLES] __attribute__((section(".dtcm")));      // for the computer to read back
static uint8_t frames[150][NV_FRAME_BYTES];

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


int main(void) {
  clocks(); uart();
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->LAR = 0xC5ACCE55; DWT->CYCCNT = 0; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  extern uint32_t _stack_low[], _stack_top[];
  extern char _heap[];
  say("\r\n== NeuralVoice library on STM32H7 at 400 MHz ==\r\n");
  for (uint32_t *p = _stack_low; p < (uint32_t *)__get_MSP() - 64; p++) *p = 0xDEADBEEF;
  const int n = BLOCKS < 150 ? BLOCKS : 150;

  nv_encoder *e = nv_encoder_new();
  uint32_t total = 0, worst = 0, first = 0;
  for (int i = 0; i < n; i++) {
    const uint32_t t0 = DWT->CYCCNT;
    nv_encode(e, CLIP + i * NV_FRAME_SAMPLES, frames[i]);
    const uint32_t t = DWT->CYCCNT - t0;
    if (!i) first = t; else { total += t; if (t > worst) worst = t; }          // the first call also builds the search tables
  }
  say("encode: %.2f ms per 20 ms (%.0f%%), worst %.2f; first call %.0f ms\r\n", MS(total) / (n - 1), MS(total) / (n - 1) * 5, MS(worst), MS(first));

  nv_decoder *d = nv_decoder_new();
  total = worst = 0;
  for (int i = 0; i < n; i++) {
    const uint32_t t0 = DWT->CYCCNT;
    nv_decode(d, frames[i], decoded + i * NV_FRAME_SAMPLES);
    const uint32_t t = DWT->CYCCNT - t0;
    if (!i) first = t; else { total += t; if (t > worst) worst = t; }          // the first call also warms the network up
  }
  say("decode: %.2f ms per 20 ms (%.0f%%), worst %.2f; first call %.0f ms\r\n", MS(total) / (n - 1), MS(total) / (n - 1) * 5, MS(worst), MS(first));

  // Again with gaps: of every 25 frames, two are lost (with a later one in hand) and later five (with nothing)
  static int16_t gap[NV_FRAME_SAMPLES];
  nv_decoder_reset(d);
  total = worst = 0; int lost = 0;
  for (int i = 0; i < n; i++) {
    const int in = i % 25;
    const uint32_t t0 = DWT->CYCCNT;
    if (i + 2 < n && (in == 10 || in == 11)) { nv_decode_toward(d, frames[i + (12 - in)], 12 - in, gap); lost++; }
    else if (in >= 18 && in < 23) { nv_decode_lost(d, gap); lost++; }
    else nv_decode(d, frames[i], gap);
    const uint32_t t = DWT->CYCCNT - t0;
    if (i) { total += t; if (t > worst) worst = t; }
  }
  say("with gaps: %d frames lost, %.2f ms per 20 ms, worst %.2f\r\n", lost, MS(total) / (n - 1), MS(worst));

  uint32_t *p = _stack_low; while (*p == 0xDEADBEEF) p++;
  say("stack used %u bytes, heap used %u bytes\r\n", (unsigned)((char *)_stack_top - (char *)p), (unsigned)((char *)sbrk(0) - _heap));
  for (int i = 0; i < n; i++) say("F %02x%02x%02x%02x%02x%02x\r\n", frames[i][0], frames[i][1], frames[i][2], frames[i][3], frames[i][4], frames[i][5]);
  say("done\r\n");
  for (;;) {}
}

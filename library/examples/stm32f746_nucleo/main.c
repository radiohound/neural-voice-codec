// NeuralVoice on a Nucleo-F746ZG (216 MHz): encode and decode 3 s of speech and print timings on the
// ST-LINK serial port (115200). 216 MHz, both caches, data cache write-through. No radio, no audio. The decoded audio is printed, as there is
// no room to keep it. BSD 3-clause, copyright K6ATV.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include "stm32f746xx.h"
#include "neural_voice.h"
#include "../esp32_roundtrip/src/clip.h"                 // made by setup.sh from samples/

#define BLOCKS ((int)(sizeof CLIP / sizeof CLIP[0] / NV_FRAME_SAMPLES))
#define MS(cycles) ((cycles) / 216000.0f)
static int16_t decoded[NV_FRAME_SAMPLES];
static uint8_t frames[150][NV_FRAME_BYTES];

static void uartPut(const char *s) { while (*s) { while (!(USART3->ISR & USART_ISR_TXE)) {} USART3->TDR = *s++; } }
#define say(...) do { char b_[256]; snprintf(b_, sizeof b_, __VA_ARGS__); uartPut(b_); } while (0)

static void clocks(void) {
   RCC->APB1ENR |= RCC_APB1ENR_PWREN; (void)RCC->APB1ENR;
   PWR->CR1 |= PWR_CR1_VOS;                                                        /* scale 1 */
   RCC->CR |= RCC_CR_HSEBYP; RCC->CR |= RCC_CR_HSEON;                              /* 8 MHz from the ST-LINK */
   while (!(RCC->CR & RCC_CR_HSERDY)) {}
   RCC->PLLCFGR = 4 | (216u << 6) | (0u << 16) | RCC_PLLCFGR_PLLSRC_HSE | (9u << 24);   /* 2 MHz x 216 = 432, P = 2 -> 216 */
   RCC->CR |= RCC_CR_PLLON;
   PWR->CR1 |= PWR_CR1_ODEN;  while (!(PWR->CSR1 & PWR_CSR1_ODRDY)) {}             /* over-drive, needed for 216 MHz */
   PWR->CR1 |= PWR_CR1_ODSWEN; while (!(PWR->CSR1 & PWR_CSR1_ODSWRDY)) {}
   FLASH->ACR = FLASH_ACR_PRFTEN | FLASH_ACR_ARTEN | FLASH_ACR_LATENCY_7WS;
   while (!(RCC->CR & RCC_CR_PLLRDY)) {}
   RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2;                          /* 54 and 108 MHz */
   RCC->CFGR |= RCC_CFGR_SW_PLL;
   while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}
}
static void uart(void) {
   RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN; RCC->APB1ENR |= RCC_APB1ENR_USART3EN; (void)RCC->APB1ENR;
   GPIOD->MODER = (GPIOD->MODER & ~(3u << 16)) | (2u << 16);                        /* PD8 */
   GPIOD->AFR[1] = (GPIOD->AFR[1] & ~0xFu) | 7u;
   USART3->BRR = 54000000 / 115200;
   USART3->CR1 = USART_CR1_TE | USART_CR1_UE;
}

int main(void) {
  clocks(); uart();
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk; DWT->LAR = 0xC5ACCE55; DWT->CYCCNT = 0; DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  extern uint32_t _stack_low[], _stack_top[];
  extern char _heap[];
  say("\r\n== NeuralVoice library on STM32F746 at 216 MHz ==\r\n");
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
    nv_decode(d, frames[i], decoded);
    const uint32_t t = DWT->CYCCNT - t0;
    if (!i) first = t; else { total += t; if (t > worst) worst = t; }          // the first call also warms the network up
    say("A ");                                                                  // the printing is outside the timing
    for (int k = 0; k < NV_FRAME_SAMPLES; k++) say("%04x", (uint16_t)decoded[k]);
    say("\r\n");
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

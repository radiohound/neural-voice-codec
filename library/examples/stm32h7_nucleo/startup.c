#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include "stm32h743xx.h"
extern uint32_t _sidata[], _sdata[], _edata[], _sbss[], _ebss[], _stack_top[];
extern char _heap[];
int main(void);
void Reset_Handler(void) {
   SCB->CPACR |= 0xFu << 20; __DSB(); __ISB();
   for (uint32_t *s = _sidata, *d = _sdata; d < _edata;) *d++ = *s++;
   for (uint32_t *d = _sbss; d < _ebss;) *d++ = 0;
   SCB_EnableICache();
   SCB->CACR |= SCB_CACR_FORCEWT_Msk;
   SCB_EnableDCache();
   main();
   for (;;) {}
}
static void Fault(void) { for (;;) {} }
__attribute__((section(".vectors"), used)) void *const vectors[16] = {
   _stack_top, (void *)Reset_Handler, (void *)Fault, (void *)Fault, (void *)Fault, (void *)Fault, (void *)Fault };
void *_sbrk(ptrdiff_t n) { static char *end = _heap; char *p = end; end += n; return p; }

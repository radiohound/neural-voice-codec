// The matrix product for the chip being built for. BSD licence, as the rest.
#if defined(__XTENSA__)
#include <sdkconfig.h>
#endif
#if defined(CONFIG_IDF_TARGET_ESP32S3)
unsigned long long linear_cycles;      // the timing tests' counter, still in their copy of the Opus sources
#include "nnet_s3.inc"
#elif defined(__ARM_FEATURE_DSP) && !defined(__aarch64__)
#include "nnet_dsp.inc"
#else
#include "nnet_c.inc"
#endif

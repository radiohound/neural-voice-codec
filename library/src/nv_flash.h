// NV_FLASH_TABLES: where the encoder's codebook search tables are. BSD 3-clause, copyright K6ATV.
//   1: in flash (nv_qtables.c). About 180 KB less RAM and 140 KB more flash. The default on Cortex-M.
//   0: made in RAM when the encoder first runs. The default elsewhere.
// Choose with -DNV_FLASH_TABLES=0 or =1. The encoded frames are the same either way.
// ESP32-S3: always 0. The tables go to PSRAM there, and its vector search needs them laid out differently.
#pragma once
#if defined(ESP_PLATFORM)
#undef NV_FLASH_TABLES
#define NV_FLASH_TABLES 0
#elif !defined(NV_FLASH_TABLES)
#if defined(__ARM_ARCH_PROFILE) && __ARM_ARCH_PROFILE == 'M'
#define NV_FLASH_TABLES 1
#else
#define NV_FLASH_TABLES 0
#endif
#endif

# NeuralVoice library

Speech at 2400 bit/s: 320 samples (20 ms of 16 kHz, 16-bit mono) to 6 bytes and back. New on 2026-12-31: expect changes.

**Using the release zip** (PlatformIO): nothing to run first. The sources in it are complete.

```ini
lib_deps = https://github.com/radiohound/neural-voice-codec/releases/download/v0.2.0/NeuralVoice-0.2.0.zip
```

**Using a clone of the repository:** run `../setup.sh` once first. It downloads Opus and completes `src/codec/`, which is not stored in the repository.
The examples and scripts named below are in the repository, not in the zip.

On the Pi, `../setup.sh` itself was not completed: it needs autoconf, automake and libtool, which that Pi did not have. The library was
completed on a Mac and copied over.

## Use

```c
#include "neural_voice.h"

nv_encoder *e = nv_encoder_new();
nv_encode(e, pcm, frame);        // int16_t pcm[320] -> uint8_t frame[6]

nv_decoder *d = nv_decoder_new();
nv_decode(d, frame, pcm);        // frame[6] -> pcm[320]
nv_decode_lost(d, pcm);          // instead, when a frame did not arrive
nv_decode_toward(d, next, n, pcm);  // instead, when it did not but the frame n later has (n up to NV_REACH)
nv_decoder_reset(d);             // before the next transmission
```

One encoder and one decoder at a time, from one thread at a time. Packets, error correction and the radio are yours to do.

## Small or full model

The library uses the **small model**, which fits an ESP32-S3 or STM32. Computers and Linux boards can build Opus's **full-size FARGAN**
instead, for better sound: `make MODEL=full` in `examples/wavtool`, giving `nvtool-full`. Both use the same 6-byte frames, so a radio with the
small model can talk to a computer with the full one. On a Raspberry Pi 4, in plain C on one core, decoding used 1.8% of real time with the
small model and 8.0% with the full one.

## Where it runs

| | How | State on 2027-01-01 |
|---|---|---|
| Mac | `make` in `examples/wavtool`: WAV to 2400 bit/s and back | built and run |
| Linux | the same | built and run on a Raspberry Pi 4 (64-bit, gcc 14): decoding used about 2% of real time |
| ESP32-S3 with PSRAM | PlatformIO library; `examples/esp32_roundtrip` (T-Deck and T-LoRa Pager) | T-Deck: run, see below. T-LoRa Pager: run, in the [pager firmware](https://github.com/radiohound/lora-aprs-pager) from v0.1.0-alpha.18 |
| STM32H7 and other Cortex-M7 | compile `src/*.c` and `src/codec/*.c` into your project; `examples/stm32h7_nucleo` | run on a Nucleo-H753ZI, see below |
| STM32F746 | the same, with `-mfpu=fpv5-sp-d16`; `examples/stm32f746_nucleo` | run on a Nucleo-F746ZG, see below |

### ESP32-S3

`examples/esp32_roundtrip` on a T-Deck, 2027-01-01, with nothing else running and the USB serial port closed: 3.00 s of speech encoded in 1.5 s
and decoded in 1.3 s, that is 50% and 45% of real time. About 186 KB of internal memory was still free while encoding and 144 KB while
decoding. The first three frames were the same as a Mac's. A computer reading the port slows the chip, so time your own code with it closed
([why](https://github.com/radiohound/neural-voice-codec#timing-on-the-esp32-s3)).

Use the two-core streams in `neural_voice_esp32.h`: `NvEncoderStream` and `NvDecoderStream`. You give them speech or frames and they call
you back. Each needs much of the internal memory, so end one before beginning the other.

By default the decoder's sound task is on core 1. If your radio is read from Arduino's `loop()`, put it on core 0:

```c
NvDecoderTasks t; t.soundCore = 0; t.condCore = 1;
decoder.begin(onPcm, nullptr, t);
```

`NV_PROTECT_BITS` lists the 12 bits of a frame for error correction to protect.

`NvDecoderTasks` also sets the tasks' priorities and stack sizes. `-D S3_RESERVE=bytes` sets how much internal memory the codec leaves free
when it copies its weights there (12 KB unless set).

`./package.sh` makes `dist/NeuralVoice-<version>.zip`, the library with its sources completed, which is what the release carries. To use a
clone from another project instead:

```ini
lib_deps = NeuralVoice=symlink://path/to/library
build_unflags = -Os
build_flags = -O3 -D BOARD_HAS_PSRAM
```

### Search tables: flash or RAM

The encoder searches about 180 KB of codebook tables. On Cortex-M they are read from flash, which leaves that RAM to the rest of your program
and costs about 140 KB more flash. Elsewhere they are made in RAM when the encoder first runs (on an ESP32-S3 that is PSRAM).
`-DNV_FLASH_TABLES=0` or `=1` chooses (no effect on ESP32). The encoded frames are the same either way.

### STM32H7

The plain `nv_` calls, on one core. Compiler flags (`$F` is this folder):

```
-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -O3 -ffast-math -fsingle-precision-constant
-DHAVE_CONFIG_H -DFLOAT_APPROX=1 -I$F/include -I$F/src -I$F/src/codec
```

`examples/stm32h7_nucleo` on a Nucleo-H753ZI at 400 MHz, 2026-12-31, nothing else running (the H743 is the same chip without the crypto
unit; not measured):

| Per 20 ms of speech | Time | Of real time |
|---|---|---|
| Encode | 6.34 ms | 32% |
| Decode | 8.71 ms | 44% |

- About 850 KB of flash for the whole test program.
- Stack for the calling thread: 56 KB. Heap with an encoder and a decoder: about 40 KB (measured on the F746 below).
- The weights and search tables are read from flash.
- The times above, and the comparison below, are from before the search tables moved to flash. An earlier test on this board found the search
  took the same time either way. The present build compiles for it but has not been run on it.
- 146 of 150 encoded frames were the same as a Mac's. The decoded audio is not the same sample for sample as a Mac's, but measured just as
  close to the original recording (spectrum distance 9.05 dB, Mac 9.03 dB). The Cortex-M routines give the same output as plain C on the board.

### STM32F746

`examples/stm32f746_nucleo` on a Nucleo-F746ZG at 216 MHz, 2026-12-31, nothing else running:

| Per 20 ms of speech | Time | Of real time |
|---|---|---|
| Encode | 12.14 ms | 61% |
| Decode | 16.23 ms | 81% |

It is in real time with little processor to spare: 19% while decoding. About 215 KB of the 320 KB of RAM is free with both an encoder and a
decoder loaded, and the whole test program takes about 850 KB of the 1 MB of flash. The encoded frames were the same as the H753's.
With the search tables in RAM instead, only about 35 KB of RAM was free; the frames and the decoded audio were the same.

## Trying it on another Linux board (LinHT, for example)

`linht/make_package.sh`, run on a Raspberry Pi, makes `linht-test.tar.gz`: both programs statically linked, a speech clip and `run.sh`, which
times them and saves what they sound like. Copy it to any 64-bit ARM Linux board; no compiler or sound card is needed. It has been run on a
Raspberry Pi 4 only, **not on a LinHT**. It tests speed, not the radio's microphone, speaker or transmitter.

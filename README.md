# neural-voice-codec

A low-bit-rate voice codec, built on [Opus](https://github.com/xiph/opus)'s neural vocoder, FARGAN.

It was designed for slow LoRa radio links, but the codec itself is not tied to LoRa: it turns speech into a plain 2400 bit/s stream, so it
could also work with other digital radios that can carry that rate (M17, for example; not yet tried). The small model is meant for radios with
slower processors, of about ESP32-S3 class; the full model needs a Raspberry Pi or a phone. Both ends of a link need this codec.

**Compared with Codec2.** To our ear, neural often sounds clearer than Codec2 2400 on clean recordings, but it depends on the voice: some
voices sound better with Codec2 and others with neural. This is one listener's opinion.

Sounding clearer is not the same as being easier to understand. In a speech recognition test (Whisper, 40 LibriSpeech speakers not used in
training), the small model and Codec2 made a similar number of errors on clean speech. With background noise and RNNoise noise suppression
ahead of the codec, Codec2 3200 made clearly fewer errors than the small model, and Codec2 2400 as many or somewhat fewer. A recogniser is not
a human listener.

**[Listen to the samples](https://radiohound.github.io/neural-voice-codec/)**, side by side with Codec2 2400.

## Library

`library/` has the codec ready to use in your own project: 320 samples in, 6 bytes out, and back. It has been run on a Mac, a Raspberry Pi 4,
an ESP32-S3 (T-Deck), an STM32H753 and an STM32F746. All ran it faster than real time; only the STM32F746 had little to spare.
See [library/README.md](library/README.md).

## Where it stands, 2027-01-01

| Device | Encode | Decode | Over the air |
|---|---|---|---|
| Raspberry Pi 4 (full model, in [lora-aprs-pi](https://github.com/radiohound/lora-aprs-pi)) | yes | yes | yes |
| iPhone app (full model), with a LilyGO T3 v1.6.1 as its radio | yes | yes | sent and received, with a Pi |
| LilyGO T-Deck Plus (ESP32-S3), small model | yes, live | yes, live | sent and received, with a Pi |
| LilyGO T-LoRa Pager (ESP32-S3), small model | not tried | yes, live | received |
| STM32H753 (Cortex-M7), small model | timed | timed | not tried |
| STM32F746 (Cortex-M7, 216 MHz), small model | timed, 65% of real time | timed, 80% of real time | not tried |

The ESP32-S3 results are from test firmware. **Neural voice is not yet part of the everyday [pager or T-Deck firmware](https://github.com/radiohound/lora-aprs-pager):** internal memory is the
obstacle (see the pager section). The small model's 100 polishing passes are finished.

The phone app has the same codebooks and packet format as the test firmware here, so it should also work with the T-Deck, and the pager should
hear it. Neither has been tried yet.

**iPhone app testers:** the app isn't open to outside testers yet. If you'd like to try it when it is, contact me (K6ATV, via
[QRZ.com](https://www.qrz.com/db/K6ATV)).

## Whose work is what

| Part | From |
|---|---|
| Speech features (pitch, spectrum) | Opus |
| FARGAN's design, its training scripts and the trained full-size model | Opus |
| Noise filter for the microphone (RNNoise; used in lora-aprs-pi, not by the firmware here) | Xiph |
| Quantizing the features to 2400 or 1600 bit/s | this project |
| Error protection and lost-packet handling | this project |
| The smaller model sizes and their training runs | this project, from Opus's design and scripts |

## What is here

| Path | What |
|---|---|
| `quant/` | the quantizer and its tables (trained on LibriSpeech dev-clean; see License). `to_bin.py` writes them for the C encoder |
| `train/` | Opus's FARGAN training scripts, changed for selectable sizes and Apple GPUs (BSD, see `train/OPUS-COPYING`) |
| `s3bench/` | FARGAN decode timing on an ESP32-S3 |
| `tdeckenc/` | T-Deck test firmware: talk and listen over LoRa, live (see below) |
| `tdeckdec/` | T-Deck test firmware: the decoder on a built-in clip (see below) |
| `pagerdec/` | pager test firmware: decoder timing on a built-in clip (see below) |
| `pagerrx/` | pager test firmware: receives and plays over the air; no transmit code (see below) |
| `models/` | the finished small model (PyTorch weights, after all 100 polishing passes) |
| `embedded/`, `setup.sh` | our changes to Opus for the ESP32-S3, and the script that fetches Opus and applies them (see Building) |
| `samples/` | listening comparisons with Codec2 2400 (CMU ARCTIC voices) and with AMBE+2 (NIST recordings) |
| `stm32dec/` | decoder and encoder timing on the STM32H753 / H743 (see below) |
| `export.sh` | remakes the C weights from a model |
| `experiments/` | working scripts: listening comparisons, error-protection trials; most will not run from a fresh clone |

## The model

The codebooks used over the air are `tdeckenc/tables.bin` (the same file as `pagerrx/tables.bin`), made from `quant/tables.npz` by
`quant/to_bin.py`, which also sets the order of the entries so that a bit error does less harm.

Rounding to the codebooks loses some detail, which can be heard as a drone. The decoder makes up part of it: it stretches the tone
numbers back out and steadies the pitch from frame to frame (`tdeckenc/src/lvn.c`). The 6 bytes are the same either way.

The finished small model is here in two forms: `models/small-pass100.pth` (PyTorch) and `tdeckdec/src/fargan_data.c` / `.h` (its weights
exported for C, 8-bit). It was trained on about 6 hours of [LibriSpeech](https://www.openslr.org/12) `dev-clean` (CC BY 4.0), the set the
quantizer's tables were also trained on. The full-size model is Opus's own and comes with Opus.

A further 20 passes on features squeezed to 2400 bit/s made no difference that we could hear, or measure on 40 held-out speakers, so they
are not used.

## Building the device tests

`./setup.sh` fetches [Opus](https://github.com/xiph/opus) at `02ba31e` with its model data, builds it, copies the files the firmware needs
into `s3bench/src`, applies `embedded/opus-s3.patch`, and makes short test clips from `samples/`. It needs git, a C compiler, make, patch,
autoconf, automake, libtool, curl or wget, sox, and python3 with numpy. On Debian or Ubuntu that is

    sudo apt install git build-essential patch autoconf automake libtool curl sox python3-numpy zip

(setup has been run on macOS and on Linux Mint 22.3, x86_64). Then, with [PlatformIO](https://platformio.org):

    pio run -d tdeckenc      # or tdeckdec, pagerdec, pagerrx, s3bench

Flashing one of these replaces the radio's firmware with a test program. `tdeckenc` uses the
same partition table as lora-aprs-pager, so its saved settings stay. Flash your normal firmware again afterwards.

Training is not yet documented step by step: `train/` holds the scripts, which take Opus's arguments plus `--size`. For training or for
`export.sh` you also need: `venv/` with torch, torchaudio, numpy, scipy, tqdm, pyyaml and matplotlib, and the
speech. The noise-filter trials need xiph/rnnoise in `rnnoise/`.

## Model sizes

| Size | Layers (conv, GRU 1-3, skip) | Weights in the per-subframe net | State, 2026-12-30 |
|---|---|---|---|
| full | 192, 160, 128, 128, 128 | 747,253 | Opus's own model |
| medium | 96, 80, 64, 64, 64 | 231,845 | not trained |
| small | 80, 64, 48, 48, 48 | 157,701 | finished: 200 passes on 6 h; then all 100 adversarial (polishing) passes, audibly better |

The conditioning net (70,272 weights) is the same in all three.

## Timing on the ESP32-S3

While a program on a computer has the board's USB serial port open, one of the chip's two cores (core 1, where Arduino runs a sketch) loses a
good part of its time. The same decoder test on the same T-Deck, on two cores, read 41% of real time with nothing reading the port, 57% with a
Mac reading it and 74% with a Linux laptop reading it. The Arduino core's USB serial driver takes an interrupt every time the computer asks the
board for data.

The ESP32-S3 figures on this page were measured on 2027-01-01 with the port closed. The earlier ones were read over that port, and most were too
high. The test programs here still report over it while they time, so their own output reads high: to see the real figure, have the board
keep the result and read it afterwards, or show it on the screen.

## T-Deck: talking and listening, 2026-12-29

**This firmware transmits, and you need an amateur radio licence to use it.** It sends on 433.2 MHz (LoRa, 125 kHz wide, SF7) at
10 dBm while you hold the trackball or space, or re-sends the last message on `s` over USB. Check that your band plan and local rules allow
this; it is not for licence-free use. The call sign is read from the settings saved by
[lora-aprs-pager](https://github.com/radiohound/lora-aprs-pager) and goes out in each message's first and last packets. Set it there first: without
a call sign the firmware will not transmit. `pagerrx` only receives, and the other test programs do not use the radio.

`tdeckenc/` runs on a LilyGO T-Deck Plus (ESP32-S3). Hold the trackball or space and it encodes and sends as you talk; otherwise it listens,
decodes packets as they arrive and plays them. Plain packets (mode 5) and error-corrected ones (mode 6), 433.2 MHz, SF7. Worked both ways over
the air with a lora-aprs-pi, which uses the full model.

Encoding and decoding take turns (half duplex): each direction needs its own copy of the network in internal memory, so the other's is freed first.

### Encoding

Time per 20 ms of speech (on a built-in clip). "Plain C" is ordinary C code, working on one number at a time. "Now" uses the
**ESP32-S3 vector instructions**, which work on several numbers at once.

| Part | Plain C | Now | How |
|---|---|---|---|
| Analysis | 16.2 ms | 8.1 ms | ESP32-S3 vector instructions for the pitch network's 8-bit matrix products; same results bit for bit |
| Codebook search | 33.2 ms | 9.7 ms | ESP32-S3 vector instructions on whole numbers, 8 at a time; same frame as the float search in 198 of 200 |

**Do not add the two rows:** they run at the same time, one on each core, while you talk. The slower one sets the pace, about
10 ms for every 20 ms of speech, so the encoder keeps up. (One after the other they would take about 18 ms, with little to spare.)

Live test: a message of 20.8 s of speech was encoded and sent as it was spoken. One frame was left to encode at release and
sending finished 0.6 s later; 130 packets, none lost at the Pi. Near the Pi only; distance not yet tried.

- The internal-RAM copy of the network layers takes about 64 KB. In external RAM the analysis takes 11.1 ms instead.
- The chip's frames differ slightly from a Mac's for about one frame in ten (rounding); they sounded the same.
- The last 100 ms are not sent (the button being let go), and the message ends with silence.

To build, see Building above. `tdeckenc/src/lpcnet_enc.c`, `pitchdnn.c` and `nnet_default.c` are Opus files (BSD, see `train/OPUS-COPYING`)
changed here for timing and speed.

## T-Deck: decoder timing, 2027-01-01

`tdeckdec/` decodes a built-in clip on the T-Deck with the small model in 8-bit, plays it, and times itself (`b` over USB). The figures below were timed with the serial port closed (see above).
No radio here. The clip is made by `setup.sh`.

| Weights | Cores | Of real time | Free internal RAM in the test |
|---|---|---|---|
| All internal (223 KB) | one | 37% | 57 KB |
| Conditioning part in external RAM | one | 52% | 123 KB |
| Conditioning part in external RAM | two | 41% | 123 KB |
| All external | one | 158% | 280 KB |

The audio differs from the Mac's decoder by 0.7 dB a band on average. Two changes made most of the speed: tanh and sigmoid divide with the FPU's
reciprocal estimate, and inputs are rounded to 8-bit with `floor.s`. The same two changes sped up the encoder's analysis too.

## Pager: decoding and receiving, 2026-12-29

The T-LoRa Pager's external memory (quad PSRAM) is slower than the T-Deck's. One core now keeps up, but the programs here use both.

`pagerdec/`, small model in 8-bit, with internal memory filled to about what a voice-only start of the pager firmware would have, timed 2027-01-01:

| Weights | Cores | Of real time |
|---|---|---|
| Conditioning part in external RAM (154 KB internal) | two | 52% |
| Conditioning part in external RAM | one | 67% |
| All external | one | 303% |

The vector matrix products give the same results as plain C (12.6 million values checked).

`pagerrx/` receives on 433.2 MHz SF7 and plays through the speaker, with the conditioning on one core and the rest on the other. It has no
transmit code. Over the air: 85 of 85 packets of a 13.6 s message, nothing filled in. The radio must be read by a task above the decoder: read
at a lower priority, about one packet in six was never heard. `r` and `l` over USB run a self test with no radio.

**It does not yet fit in the real pager firmware.** The decoder needs about 158 KB of internal memory for weights and 36 to 46 KB for task
stacks. The firmware has about 110 KB free when idle and 189 KB early in start-up. Work on freeing memory is under way.

## STM32H753 / H743 (Cortex-M7), 2026-12-29

**The small model encodes and decodes in real time on an STM32H7 at 400 MHz**, using under half of the processor in either direction
(one at a time, as on a half-duplex radio).

Measured on an STM32H753. The H743 is the same chip without the crypto unit, so the figures should apply to it too (not measured); it is
the processor in the CS7000-M17 Plus. Both caches were on, with the data cache write-through, as OpenRTX sets up that radio.

| | Plain C | M7 DSP instructions, everything in flash | M7 DSP, weights in fast RAM (DTCM) |
|---|---|---|---|
| Decoder, per 10 ms of speech | 13.03 ms (130%) | 4.65 ms (46%) | 3.87 ms (39%) |
| Encoder, per 20 ms of speech | 9.41 ms (47%) | 6.14 ms (31%) | 5.96 ms (30%) |

- The M7 matrix product gives the same results as plain C (all 12.6 million values checked in the decoder, 307,200 in the encoder).
- Decoder RAM with the weights left in flash: about 4 KB of state and 19 KB of stack. In the last column 128 KB of the weights are in DTCM and
  the rest in main RAM.
- Encoder RAM: 38.5 KB of state and **56 KB of stack** (32 KB crashed). The codebook search tables stay in flash at no cost in speed. In the
  last column the pitch network (64 KB) is in DTCM.
- The encoder's frames match a Mac's in 199 of 200 (2 bits differ of 9,600). The decoder's audio is identical to a Mac's plain-C decode for the
  first 0.5 s, then drifts (14 dB below the speech over 5 s), as two differently compiled Mac builds also do.

These are bare-firmware timings on a recorded clip, with no radio, audio, operating system or interrupts. Nothing has been tried in a handheld radio.

**CS7000-M17 Plus:** it should be able to run this codec, having the processor these timings apply to, but **this is untried**. Still to be
shown: that the codec's memory and flash fit beside the radio's firmware, and that its audio path can do 16 kHz (OpenRTX's speaker path is
8 kHz). **It is not M17-compatible:** M17 voice uses Codec2, so other M17 radios would not understand it. It would need its own frame type or
mode, and radios running this codec at both ends.

`stm32dec/` is the test, written for a Nucleo-H753ZI board (its 8 MHz clock and ST-LINK serial port).
To build: run `setup.sh` first, then `CMSIS=<OpenRTX checkout>/platform/mcu/CMSIS ./build.sh` (decoder) or `./build_enc.sh` (encoder), with
arm-none-eabi-gcc and `venv/` for numpy. Flash with OpenOCD; results come out of the ST-LINK serial port at 115200.

## License

This project's own work is BSD 3-clause, copyright K6ATV (`LICENSE`). If you use it, a link back to this repository is appreciated.

The trained small model (`models/`, `tdeckdec/src/fargan_data.c` and `.h`) and the quantizer's tables are this project's work, under the same
license. They were made with Opus's design and scripts from [LibriSpeech](https://www.openslr.org/12) by Vassil Panayotov, Guoguo Chen,
Daniel Povey and Sanjeev Khudanpur, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

Parts copied or changed from Opus stay under Opus's license (`OPUS-COPYING`), with the copyright lines they have in Opus: `train/`, in the test
firmware `lpcnet_enc.c`, `pitchdnn.c`, `nnet_default.c`, `fargan.c` and `fargan.h`, and `embedded/`.

The sound chip setup in `pagerrx/src/speaker.h` and `tdeckenc/src/voicemic.h` follows the register sequences of Espressif's drivers
(Apache-2.0).

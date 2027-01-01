# Comparison samples

Four speakers from [CMU ARCTIC](http://www.festvox.org/cmu_arctic/), studio recordings at 16 kHz, Copyright (c) 2003 Carnegie Mellon
University (terms in `CMU-ARCTIC-COPYING`). Each file is utterances `arctic_a0001` and `arctic_a0003` of one speaker, joined.
Neither these speakers nor this set was used to train the model or the codebooks.

**Modified from the originals:** joined, run through the codecs named below, and all set to the same loudness.

| Here | ARCTIC speaker |
|---|---|
| `man1` | `bdl` |
| `man2` | `rms` |
| `woman1` | `slt` |
| `woman2` | `clb` |

| File | What |
|---|---|
| `*-1-original.wav` | the recording, 16 kHz |
| `*-2-codec2-2400.wav` | Codec2 2400 (works at 8 kHz, so the clip was downsampled for it) |
| `*-3-neural-small-pass100.wav` | this project's small model, 8-bit, 2400 bit/s, after all 100 polishing passes |
| `*-4-neural-full.wav` | Opus's full-size FARGAN with this project's 2400 bit/s quantizer |
| `*-all.wav` | the four in that order |

## `nist/`: beside AMBE+2

Test words from NIST PSCR's [speech intelligibility demo](https://www.nist.gov/ctl/pscr/speech-intelligibility-demo), in quiet and with
nightclub noise at 0 dB. NIST says material on its sites that is not marked as copyrighted may be distributed or copied, and asks for credit
([terms](https://www.nist.gov/copyrights-disclaimers)). NIST does not endorse this project.

| File | What |
|---|---|
| `*-1-original.wav` | NIST's 24 kbit/s (EVS) copy; the untouched recording is not published |
| `*-2-ambe2.wav` | NIST's P25 half-rate (AMBE+2) version. AMBE+2 is closed, owned by DVSI; it takes a DVSI chip or license |
| `*-3-neural-small.wav`, `*-4-neural-full.wav` | the original through this project's codec, 2400 bit/s |
| `*-5-codec2-2400.wav` | the original through Codec2 2400 |
| `noise-6-*`, `noise-7-*` | neural (small) and Codec2 with RNNoise noise removal before encoding |

All were converted to 16 kHz and set to the same loudness.

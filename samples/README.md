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

NeuralVoice test: speech at 2400 bit/s, on one processor core. https://github.com/radiohound/neural-voice-codec

Copy this folder to the board and run:   ./run.sh

Please send back results.txt. If you can, listen to small.wav (small model) and full.wav (full model) against clip.wav, the original.
It needs a 64-bit ARM Linux. It does not use the radio or the sound card.

The speech is from CMU ARCTIC (CMU-ARCTIC-COPYING). The programs contain Opus (OPUS-COPYING) and this project's code (LICENSE), and are
statically linked with the GNU C library; the sources are in the repository above.

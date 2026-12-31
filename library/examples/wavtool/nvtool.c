// nvtool encode in.wav out.nv | nvtool decode in.nv out.wav. The .nv file is just the 6-byte frames, one after another: 2400 bit/s.
// WAV in: 16 kHz, mono, 16-bit. BSD 3-clause, copyright K6ATV.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "neural_voice.h"

static FILE *open_or_die(const char *path, const char *mode) { FILE *f = fopen(path, mode); if (!f) { perror(path); exit(1); } return f; }
static unsigned le(const unsigned char *p, int n) { unsigned v = 0; while (n--) v = v << 8 | p[n]; return v; }

static void seek_to_speech(FILE *f) {                   // to the start of the samples, after checking the format
  unsigned char h[12], c[8], fmt[16]; int ok = 0;
  if (fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4))
    while (fread(c, 1, 8, f) == 8) {
      const unsigned n = le(c + 4, 4);
      if (!memcmp(c, "data", 4) && ok) return;
      if (!memcmp(c, "fmt ", 4) && n >= 16 && fread(fmt, 1, 16, f) == 16) { ok = le(fmt + 2, 2) == 1 && le(fmt + 4, 4) == NV_RATE && le(fmt + 14, 2) == 16; fseek(f, n - 16 + (n & 1), SEEK_CUR); }
      else fseek(f, n + (n & 1), SEEK_CUR);
    }
  fprintf(stderr, "need a WAV file: 16 kHz, mono, 16-bit\n"); exit(1);
}
static void wav_header(FILE *f, unsigned bytes) {
  unsigned char h[44] = "RIFF....WAVEfmt ";
  const unsigned v[][3] = {{4, 4, 36 + bytes}, {16, 4, 16}, {20, 2, 1}, {22, 2, 1}, {24, 4, NV_RATE}, {28, 4, NV_RATE * 2}, {32, 2, 2}, {34, 2, 16}, {40, 4, bytes}};
  memcpy(h + 36, "data", 4);
  for (int i = 0; i < 9; i++) for (unsigned k = 0; k < v[i][1]; k++) h[v[i][0] + k] = v[i][2] >> (8 * k);
  fseek(f, 0, SEEK_SET); fwrite(h, 1, 44, f);
}

int main(int argc, char **argv) {
  if (argc != 4 || (strcmp(argv[1], "encode") && strcmp(argv[1], "decode"))) { fprintf(stderr, "usage: %s encode in.wav out.nv\n       %s decode in.nv out.wav\n", argv[0], argv[0]); return 2; }
  FILE *in = open_or_die(argv[2], "rb"), *out = open_or_die(argv[3], "wb");
  int16_t pcm[NV_FRAME_SAMPLES]; uint8_t frame[NV_FRAME_BYTES]; unsigned frames = 0;
  if (argv[1][0] == 'e') {
    nv_encoder *e = nv_encoder_new(); seek_to_speech(in);
    for (size_t n; (n = fread(pcm, 2, NV_FRAME_SAMPLES, in)) > 0; frames++) {
      memset(pcm + n, 0, (NV_FRAME_SAMPLES - n) * 2);
      nv_encode(e, pcm, frame); fwrite(frame, 1, NV_FRAME_BYTES, out);
    }
    nv_encoder_free(e);
  } else {
    nv_decoder *d = nv_decoder_new(); wav_header(out, 0);
    while (fread(frame, 1, NV_FRAME_BYTES, in) == NV_FRAME_BYTES) { nv_decode(d, frame, pcm); fwrite(pcm, 2, NV_FRAME_SAMPLES, out); frames++; }
    wav_header(out, frames * NV_FRAME_SAMPLES * 2);
    nv_decoder_free(d);
  }
  fclose(out); fclose(in);
  printf("%u frames, %.2f s\n", frames, frames * 0.02);
  return 0;
}

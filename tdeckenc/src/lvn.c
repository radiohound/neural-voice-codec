// Neural voice for LoRa: FARGAN (from Opus) behind a 2400 bit/s quantizer, 6 bytes for every 20 ms of 16 kHz speech.
// Nothing is carried from one 6-byte frame to the next in the bits themselves.
//
// The bits, most significant first: pitch 6, pitch difference 2, voicing 2, mean spectrum 10+10+10, spectrum difference 8.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include <sdkconfig.h>
#endif
#include "fargan.h"
#include "lpcnet.h"

#define NC 18
#define KEEP 8
int lvn_keep = KEEP;                        // paths carried from stage to stage, 1 to KEEP: fewer is faster and a little worse
unsigned long long lvn_us_features, lvn_us_search;      // where the encoder's time goes (on the chip only)
#ifdef ESP_PLATFORM
#include <esp_timer.h>
#define NOW() ((unsigned long long)esp_timer_get_time())
#else
#define NOW() 0ULL
#endif
#define EXPORT __attribute__((visibility("default")))

static const int SIZES[4] = {1024, 1024, 1024, 256};
static float *BOOK[4];          // three stages for the mean of two spectra, one for half their difference

EXPORT int lvn_load(const char *path) {
    if (BOOK[0]) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    float *b[4];
    for (int i = 0; i < 4; i++) {
        b[i] = malloc(sizeof(float) * NC * SIZES[i]);
        if (!b[i] || fread(b[i], sizeof(float) * NC, SIZES[i], f) != (size_t)SIZES[i]) { fclose(f); return -2; }
    }
    fclose(f);
    memcpy(BOOK, b, sizeof b);
    return 0;
}

// The same tables from memory (the firmware carries them in flash; BOOK points into the caller's copy).
EXPORT int lvn_load_mem(const float *p) {
    for (int i = 0; i < 4; i++) { BOOK[i] = (float *)p; p += NC * SIZES[i]; }
    return 0;
}

static float dist(const float *a, const float *b) {
    float d = 0;
    for (int i = 0; i < NC; i++) d += (a[i] - b[i]) * (a[i] - b[i]);
    return d;
}

// Three stages, the best KEEP paths carried from each to the next.
static void search_mean(const float *x, int *index) {
    struct path { float res[NC], err; int idx[3]; } cur[KEEP], nxt[KEEP];
    int n = 1;
    memcpy(cur[0].res, x, sizeof cur[0].res);
    for (int s = 0; s < 3; s++) {
        int found = 0;
        for (int p = 0; p < n; p++)
            for (int c = 0; c < SIZES[s]; c++) {
                const float d = dist(cur[p].res, BOOK[s] + c * NC);
                if (found == lvn_keep && d >= nxt[lvn_keep - 1].err) continue;
                int at = found < lvn_keep ? found++ : lvn_keep - 1;
                while (at > 0 && nxt[at - 1].err > d) { nxt[at] = nxt[at - 1]; at--; }
                nxt[at] = cur[p];
                nxt[at].err = d;
                nxt[at].idx[s] = c;
                for (int i = 0; i < NC; i++) nxt[at].res[i] = cur[p].res[i] - BOOK[s][c * NC + i];
            }
        n = found;
        memcpy(cur, nxt, sizeof cur);
    }
    memcpy(index, cur[0].idx, sizeof cur[0].idx);
}

// ---- the same search in whole numbers, 8 at a time on the ESP32-S3 (plain C elsewhere) ----
// Values are kept times 1024 in 16 bits, a vector of 18 padded to 24 (three 128-bit registers, 16-byte aligned).
// |residual - entry|^2 = |residual|^2 - 2 residual.entry + |entry|^2, so only one dot product per pair is needed.
// The entries are the outer loop: each table is read once per stage, which matters because it sits in external memory.
#define NP 24
#define SCALE 1024.0f
int lvn_fast = 1;
static int16_t *QB[4];
static int64_t *QN[4];          // |entry|^2
static const float *QFROM;      // the float tables the copies were made from

static inline int64_t dot24(const int16_t *a, const int16_t *b) {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    uint32_t lo, hi;
    __asm__ volatile(
        "ee.zero.accx\n"
        "ee.vld.128.ip q0, %0, 16\n" "ee.vld.128.ip q1, %1, 16\n" "ee.vmulas.s16.accx q0, q1\n"
        "ee.vld.128.ip q2, %0, 16\n" "ee.vld.128.ip q3, %1, 16\n" "ee.vmulas.s16.accx q2, q3\n"
        "ee.vld.128.ip q4, %0, 16\n" "ee.vld.128.ip q5, %1, 16\n" "ee.vmulas.s16.accx q4, q5\n"
        "rur.accx_0 %2\n" "rur.accx_1 %3\n"
        : "+r"(a), "+r"(b), "=r"(lo), "=r"(hi) : : "memory");
    return (int64_t)(((uint64_t)(int64_t)(int8_t)hi << 32) | lo);     // the sum is 40 bits wide
#else
    int64_t s = 0;
    for (int i = 0; i < NP; i++) s += (int32_t)a[i] * b[i];
    return s;
#endif
}
static int16_t q16(float v) { const long i = lrintf(v); return i > 32767 ? 32767 : i < -32768 ? -32768 : (int16_t)i; }

static int make_int_tables(void) {
    if (QFROM == BOOK[0]) return 1;
    for (int s = 0; s < 4; s++) {
        if (!QB[s] && !(QB[s] = aligned_alloc(16, sizeof(int16_t) * NP * SIZES[s]))) return 0;
        if (!QN[s] && !(QN[s] = malloc(sizeof(int64_t) * SIZES[s]))) return 0;
        for (int c = 0; c < SIZES[s]; c++) {
            int16_t *e = QB[s] + c * NP;
            for (int i = 0; i < NP; i++) e[i] = i < NC ? q16(SCALE * BOOK[s][c * NC + i]) : 0;
            QN[s][c] = dot24(e, e);
        }
    }
    QFROM = BOOK[0];
    return 1;
}

struct qpath { int16_t res[NP] __attribute__((aligned(16))); int64_t err, norm; int idx[3]; };

static void search_fast(const float *x, int first, int stages, int keep, int *index) {
    struct qpath a[KEEP], b[KEEP], *cur = a, *nxt = b;
    for (int i = 0; i < NP; i++) cur[0].res[i] = i < NC ? q16(SCALE * x[i]) : 0;
    int n = 1;
    for (int s = 0; s < stages; s++) {
        const int t = first + s;
        for (int p = 0; p < n; p++) cur[p].norm = dot24(cur[p].res, cur[p].res);
        struct { int64_t d; int p, c; } best[KEEP];
        int found = 0;
        for (int c = 0; c < SIZES[t]; c++) {
            const int16_t *e = QB[t] + c * NP;
            for (int p = 0; p < n; p++) {
                const int64_t d = cur[p].norm - 2 * dot24(cur[p].res, e) + QN[t][c];
                if (found == keep && d >= best[keep - 1].d) continue;
                int at = found < keep ? found++ : keep - 1;
                while (at > 0 && best[at - 1].d > d) { best[at] = best[at - 1]; at--; }
                best[at].d = d; best[at].p = p; best[at].c = c;
            }
        }
        for (int k = 0; k < found; k++) {
            const struct qpath *from = &cur[best[k].p];
            const int16_t *e = QB[t] + best[k].c * NP;
            memcpy(nxt[k].idx, from->idx, sizeof nxt[k].idx);
            nxt[k].idx[s] = best[k].c;
            for (int i = 0; i < NP; i++) { const int v = from->res[i] - e[i]; nxt[k].res[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
        }
        n = found;
        struct qpath *swap = cur; cur = nxt; nxt = swap;
    }
    memcpy(index, cur[0].idx, sizeof(int) * stages);
}

static int step_of(float v, float lo, float hi, int bits) {
    const int top = (1 << bits) - 1;
    const int i = (int)lrintf((v - lo) / ((hi - lo) / top));
    return i < 0 ? 0 : i > top ? top : i;
}
static float value_of(int i, float lo, float hi, int bits) { return lo + i * (hi - lo) / ((1 << bits) - 1); }

static const float PITCH_HALF[4] = {-.09f, -.02f, .02f, .09f};      // what the sender picks from
static const float PITCH_HALF_OUT[4] = {-.09f, 0, 0, .09f};        // what the receiver does with it: the two small codes mean "steady"
static const float VOICING_OUT[4] = {-.38f, -.20f, .19f, .41f};     // what each voicing code stands for, on average, in real speech
// Rounding the tone to the nearest table entry flattens its finer detail, which sounds as a drone. The receiver stretches each
// number back out from the average of speech (TONE_MID) by what rounding shrank it, at most twice. Stronger sounded worse.
// Both go with tables.bin: work them out again if it changes.
static const float TONE_MID[NC] = {
    2.60216427f, -0.101463534f, 1.04581785f, 0.753769577f, 0.125524968f, -0.109296411f,
    -0.523900568f, -0.177814156f, 0.0087104002f, -0.107811801f, -0.158301517f, 0.0907977447f,
    -0.0818540901f, -0.0122500407f, -0.115756534f, -0.130218178f, -0.0630536899f, -0.0474589467f};
static const float TONE_GAIN[NC] = {
    1.0f, 1.00985062f, 1.01856494f, 1.02899528f, 1.04451621f, 1.04699016f,
    1.07136989f, 1.10425985f, 1.12459552f, 1.14862359f, 1.23142934f, 1.29072809f,
    1.38398337f, 1.58082891f, 1.49135613f, 2.0f, 2.0f, 2.0f};

typedef struct { LPCNetEncState *enc; } Encoder;
typedef struct { FARGANState fargan; int started, have; float last[NB_FEATURES]; } Decoder;

// Steadies the pitch where two frames meet: the first row of a frame goes halfway to `prev`, the row played just before it,
// unless the two are far apart (a real jump). Without this and the zeros above the quantized pitch shakes, which sounds as a drone.
EXPORT void lvn_steady(float *first, const float *prev) {
    if (fabsf(first[NC] - prev[NC]) < .15f) first[NC] = (first[NC] + prev[NC]) / 2;
}

EXPORT void *lvn_encoder(void) {
    Encoder *e = calloc(1, sizeof *e);
    if (e) e->enc = lpcnet_encoder_create();
    return e;
}

// The encoder in two halves, so that each can have its own processor core.
// First half: 320 samples at 16 kHz -> 72 numbers (two 10 ms sets of 36). Carries state from call to call: call it in order.
EXPORT void lvn_analyse(void *state, const short *pcm, float *out) {
    Encoder *e = state;
    float (*f)[NB_TOTAL_FEATURES] = (float (*)[NB_TOTAL_FEATURES])out;
    const unsigned long long t0 = NOW();
    for (int k = 0; k < 2; k++) lpcnet_compute_single_frame_features(e->enc, pcm + k * 160, f[k], opus_select_arch());
    lvn_us_features += NOW() - t0;
}

// Second half: those numbers -> 6 bytes. Carries nothing from call to call.
EXPORT void lvn_pack(const float *in, unsigned char *out) {
    const float (*f)[NB_TOTAL_FEATURES] = (const float (*)[NB_TOTAL_FEATURES])in;
    float mean[NC], diff[NC];
    for (int i = 0; i < NC; i++) { mean[i] = (f[0][i] + f[1][i]) / 2; diff[i] = (f[1][i] - f[0][i]) / 2; }
    const unsigned long long t1 = NOW();
    int m[3], d = 0;
    if (lvn_fast && make_int_tables()) {
        search_fast(mean, 0, 3, lvn_keep, m);
        search_fast(diff, 3, 1, 1, &d);
    } else {
        search_mean(mean, m);
        for (int c = 1; c < SIZES[3]; c++) if (dist(diff, BOOK[3] + c * NC) < dist(diff, BOOK[3] + d * NC)) d = c;
    }
    lvn_us_search += NOW() - t1;
    const int pitch = step_of((f[0][NC] + f[1][NC]) / 2, -1.5f, 1.5f, 6);
    const float half = (f[1][NC] - f[0][NC]) / 2;
    int dp = 0;
    for (int i = 1; i < 4; i++) if (fabsf(half - PITCH_HALF[i]) < fabsf(half - PITCH_HALF[dp])) dp = i;
    const int voicing = step_of((f[0][NC + 1] + f[1][NC + 1]) / 2, -.5f, .5f, 2);
    unsigned long long v = pitch;
    v = v << 2 | dp; v = v << 2 | voicing;
    for (int s = 0; s < 3; s++) v = v << 10 | m[s];
    v = v << 8 | d;
    for (int i = 0; i < 6; i++) out[i] = v >> (40 - 8 * i);
}

// pcm: 320 samples at 16 kHz -> 6 bytes
EXPORT void lvn_encode(void *state, const short *pcm, unsigned char *out) {
    float f[2 * NB_TOTAL_FEATURES];
    lvn_analyse(state, pcm, f);
    lvn_pack(f, out);
}

EXPORT void *lvn_decoder(void) {
    Decoder *s = calloc(1, sizeof *s);
    if (s) fargan_init(&s->fargan);
    return s;
}

// 6 bytes -> what FARGAN works from: 20 numbers for each of the two 10 ms halves
EXPORT void lvn_features(const unsigned char *in, float *out) {
    unsigned long long v = 0;
    for (int i = 0; i < 6; i++) v = v << 8 | in[i];
    const int d = v & 255;
    int m[3];
    for (int i = 2; i >= 0; i--) m[i] = v >> (8 + 10 * (2 - i)) & 1023;
    const int voicing = v >> 38 & 3, dp = v >> 40 & 3, pitch = v >> 42 & 63;
    float f[2][NB_FEATURES];
    for (int i = 0; i < NC; i++) {
        const float mean = BOOK[0][m[0] * NC + i] + BOOK[1][m[1] * NC + i] + BOOK[2][m[2] * NC + i];
        f[0][i] = TONE_MID[i] + (mean - BOOK[3][d * NC + i] - TONE_MID[i]) * TONE_GAIN[i];
        f[1][i] = TONE_MID[i] + (mean + BOOK[3][d * NC + i] - TONE_MID[i]) * TONE_GAIN[i];
    }
    for (int k = 0; k < 2; k++) {
        f[k][NC] = value_of(pitch, -1.5f, 1.5f, 6) + (k ? PITCH_HALF_OUT[dp] : -PITCH_HALF_OUT[dp]);
        f[k][NC + 1] = VOICING_OUT[voicing];
    }
    memcpy(out, f, sizeof f);
}

// 20 numbers -> 160 samples (10 ms). The receiver calls this itself to fill in for a lost frame.
EXPORT void lvn_synth(void *state, const float *feat, short *pcm) {
        Decoder *s = state;
        float out[LPCNET_FRAME_SIZE];
        if (!s->started) {
            float first[5 * NB_FEATURES], zeros[2 * LPCNET_FRAME_SIZE] = {0};
            for (int i = 0; i < 5; i++) memcpy(first + i * NB_FEATURES, feat, NB_FEATURES * sizeof(float));
            fargan_cont(&s->fargan, zeros, first);
            s->started = 1;
        }
        fargan_synthesize(&s->fargan, out, feat);
        for (int i = 0; i < LPCNET_FRAME_SIZE; i++) {
            float x = 32768.f * out[i];
            x = x > 32767 ? 32767 : x < -32767 ? -32767 : x;
            pcm[i] = (short)floorf(.5f + x);
        }
}

// 6 bytes -> 320 samples at 16 kHz
EXPORT void lvn_decode(void *state, const unsigned char *in, short *pcm) {
    Decoder *s = state;
    float f[2][NB_FEATURES];
    lvn_features(in, f[0]);
    if (s->have) lvn_steady(f[0], s->last);
    memcpy(s->last, f[1], sizeof s->last); s->have = 1;
    for (int k = 0; k < 2; k++) lvn_synth(state, f[k], pcm + k * LPCNET_FRAME_SIZE);
}

EXPORT void lvn_free_encoder(void *state) { Encoder *e = state; lpcnet_encoder_destroy(e->enc); free(e); }
EXPORT void lvn_free_decoder(void *state) { free(state); }

// 48 kHz to 16 kHz for the denoised microphone: n samples (a multiple of 3) in, n / 3 out. hist: 48 floats, zero at the start.
EXPORT void lvn_down(float *hist, const float *in, int n, short *out) {
    static float h[48];
    static int ready;
    if (!ready) {
        float sum = 0;
        for (int k = 0; k < 48; k++) {
            const float x = k - 23.5f;
            h[k] = sinf(3.14159265f * x / 3) / (3.14159265f * x) * (0.54f - 0.46f * cosf(6.2831853f * k / 47));
            sum += h[k];
        }
        for (int k = 0; k < 48; k++) h[k] /= sum;
        ready = 1;
    }
    for (int i = 0; i < n; i += 3) {
        memmove(hist, hist + 3, 45 * sizeof(float));
        memcpy(hist + 45, in + i, 3 * sizeof(float));
        float a = 0;
        for (int k = 0; k < 48; k++) a += h[k] * hist[47 - k];
        out[i / 3] = a > 32767 ? 32767 : a < -32767 ? -32767 : (short)a;
    }
}

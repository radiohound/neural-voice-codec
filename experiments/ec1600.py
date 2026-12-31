#!/usr/bin/env python3
"""Neural 1600 with lost packets: plain against error-corrected (the 2400 EC layout: 6 frames per 120 ms packet, odd
frames a packet late), holes filled by the Pi's own neural receiver. Losses at the same moments for both.
Whole packets lost only, so the Golay part (which repairs damaged packets) plays no part here."""
import array, math, os, random, subprocess, sys, tempfile, wave
here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.environ.get("LORA_APRS_PI", os.path.join(here, "pi"))); sys.dont_write_bytecode = True
from lora_aprs_pi import neural
out = os.path.join(here, "out/walter-lpcnet"); tmp = tempfile.mkdtemp(); T = lambda n: os.path.join(tmp, n)
def run(*a): subprocess.run(a, check=True, stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
def read(n):
    with wave.open(os.path.join(out, n)) as w: return w.readframes(w.getnframes())
def save(n, pcm):
    with wave.open(os.path.join(out, n), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(pcm)
demo = os.path.join(here, "opus/fargan_demo")
run("sox", os.path.join(out, "1-original.wav"), "-t", "raw", T("in.s16"))
run(demo, "-features", T("in.s16"), T("feat.f32"))
run("python3", "-I", os.path.join(here, "quant/quant.py"), "apply", os.path.join(here, "quant/tables.npz"), "1600", T("feat.f32"), T("q.f32"))
f = array.array("f", open(T("q.f32"), "rb").read())
frames = [[list(f[i:i+20]), list(f[i+20:i+40])] for i in range(0, len(f) - 39, 40)]     # 20 ms each: two rows of 20
def synth(rows):
    open(T("d.f32"), "wb").write(array.array("f", [x for r in rows for x in r]).tobytes())
    run(demo, "-fargan-synthesis", T("d.f32"), T("d.s16")); return open(T("d.s16"), "rb").read()

dur = len(frames) * 0.02
rng = random.Random(7)                                   # the same loss times as lpcnet_compare.py
total_s = len(read("1-original.wav")) / 32000
lost_at = sorted(rng.uniform(1.0, total_s - 1.0) for _ in range(round(0.05 * total_s / 0.16)))

class Feats:                                             # the receiver asks what a frame stands for
    def features(self, frame): return frame

def receive(ec):
    """For each 20 ms frame: (two feature rows or None, fade)."""
    if not ec:
        lost = {int(t / 0.16) for t in lost_at}
        return [(None, None) if i // 8 in lost else (fr, None) for i, fr in enumerate(frames)]
    rx = neural.Receiver(Feats())
    packets = math.ceil(len(frames) / 6) + 1
    lost = {int(t / 0.12) for t in lost_at}
    for seq in range(packets):
        if seq in lost: continue
        for k in range(6):
            n = (seq if k % 2 == 0 else seq - 1) * 6 + k
            if 0 <= n < len(frames): rx.frames[n] = frames[n]
        rx.max_seq = seq
    rx.total = packets
    print(f"EC: {len(lost)} of {packets} packets lost")
    return [rx.play(i) for i in range(len(frames))]

def render(got):
    pcm = synth([row for fr, _ in got if fr for row in fr])
    res, p = bytearray(), 0
    filled = silent = 0
    for i, (fr, fade) in enumerate(got):
        if not fr: res += bytes(640); silent += 1; continue
        a = array.array("h", pcm[p:p+640].ljust(640, b"\0")); p += 640
        if fade:
            a = array.array("h", [int(v * (fade[0] + (fade[1] - fade[0]) * j / len(a))) for j, v in enumerate(a)])
        if fr is not frames[i]: filled += 1
        res += a.tobytes()
    print(f"  frames guessed {filled}, silent {silent}, of {len(got)}")
    return bytes(res)

save("9-neural-1600-lossy.wav", render(receive(False)))
save("10-neural-1600-ec-lossy.wav", render(receive(True)))
a, b = read("9-neural-1600-lossy.wav"), read("10-neural-1600-ec-lossy.wav"); s = 5 * 32000
save("11-take-turns-plain-then-ec.wav", b"".join(a[i:i+s] + bytes(12800) + b[i:i+s] + bytes(25600) for i in range(0, min(len(a), len(b)) - s // 2, s)))

def airtime(n, sf):                                      # BW 125 kHz, CR 4/5, preamble 8, header and CRC
    sym = 2 ** sf / 125000
    return (12.25 + 8 + max(0, math.ceil((8 * n - 4 * sf + 44) / (4 * sf)) * 5)) * sym
for name, n, ms in (("1600 plain", 32, 160), ("2400 plain", 48, 160), ("1600 EC", 41, 120), ("2400 EC", 53, 120), ("1600 EC, double length", 74, 240)):
    for sf in (7, 8):
        print(f"{name:24s} SF{sf}: {n}+ bytes, {airtime(n + (3 if 'plain' in name else 0), sf) * 1000:.0f} ms on air per {ms} ms = {airtime(n + (3 if 'plain' in name else 0), sf) / ms * 100000:.0f} %")

# the same bytes as 1600 plain (8 frames, 160 ms), only split: odd frames ride in the next packet
from lora_aprs_pi import voicefec
voicefec.FRAMES = 8
def split():
    rx = neural.Receiver(Feats()); packets = math.ceil(len(frames) / 8) + 1
    lost = {int(t / 0.16) for t in lost_at}
    for seq in range(packets):
        if seq in lost: continue
        for k in range(8):
            n = (seq if k % 2 == 0 else seq - 1) * 8 + k
            if 0 <= n < len(frames): rx.frames[n] = frames[n]
        rx.max_seq = seq
    rx.total = packets
    print(f"split: {len(lost)} of {packets} packets lost")
    return [rx.play(i) for i in range(len(frames))]
save("12-neural-1600-split-lossy.wav", render(split()))
c = read("12-neural-1600-split-lossy.wav")
save("13-take-turns-plain-then-split.wav", b"".join(a[i:i+s] + bytes(12800) + c[i:i+s] + bytes(25600) for i in range(0, min(len(a), len(c)) - s // 2, s)))

# ---- click limiter: the features say roughly how loud each 10 ms should be; turn down what comes out far louder ----
def expected(row):                                       # 18 cepstral numbers back to band energies, as RMS in arbitrary units
    c = list(row[:18]); c[0] += 4
    e = sum(10 ** (math.sqrt(2 / 18) * sum(c[j] * math.cos((i + .5) * j * math.pi / 18) * (math.sqrt(.5) if j == 0 else 1) for j in range(18))) for i in range(18))
    return math.sqrt(e)
rms = lambda s: math.sqrt(sum(v * v for v in s) / max(len(s), 1))
HARD = 0.6
synth_raw, MARGIN, stats = synth, 2.5, []                # 2.5 times = 8 dB over what the features ask for
def synth(rows):
    a = array.array("h", synth_raw(rows)); n = len(a) // 160
    exp = [expected(rows[min(k + 1, len(rows) - 1)]) for k in range(n)]          # the synthesizer runs one row ahead
    boosted = [a[i] - 0.85 * a[i-1] if i else 0.0 for i in range(len(a))]          # measured as the features are: treble boosted
    got = [rms(boosted[k*160:(k+1)*160]) for k in range(n)]
    ratio = sorted(g / e for g, e in zip(got, exp) if g > 100)
    cal = ratio[len(ratio) // 2]
    ceil = [MARGIN * cal * max(exp[max(k-1, 0):k+2]) for k in range(n)]
    gain = [ceil[k] / MARGIN * HARD / got[k] if got[k] > 500 and got[k] > ceil[k] else 1.0 for k in range(n)]
    stats.append((sum(g < 1 for g in gain), n))
    g = 1.0
    for k in range(n):
        target = min(gain[k], gain[min(k+1, n-1)])      # start turning down just before
        for j in range(160):
            g += (target - g) * (0.2 if target < g else 0.01)
            i = k * 160 + j; v = a[i] * g
            a[i] = int(max(-26000, min(26000, v)))
    return a.tobytes()
voicefec.FRAMES = 6; print("limited:")
save("15-neural-1600-lossy-limited.wav", render(receive(False)))
voicefec.FRAMES = 8
save("16-neural-1600-split-limited.wav", render(split()))
print("blocks turned down:", stats)
p, c = read("15-neural-1600-lossy-limited.wav"), read("16-neural-1600-split-limited.wav")
save("17-take-turns-plain-then-split-limited.wav", b"".join(p[i:i+s] + bytes(12800) + c[i:i+s] + bytes(25600) for i in range(0, min(len(p), len(c)) - s // 2, s)))
for n_ in ("1-original.wav", "3-neural-2400.wav", "12-neural-1600-split-lossy.wav", "16-neural-1600-split-limited.wav"):
    b = array.array("h", read(n_))
    print(f"{n_:36s}", " ".join(f"{t}s:{max(map(abs, b[int((t-.02)*16000):int((t+.06)*16000)])):5d}" for t in (16.19, 20.91, 22.18, 22.35)))

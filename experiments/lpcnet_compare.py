#!/usr/bin/env python3
"""Usage: python3 lpcnet_compare.py clips/walter.wav out/walter-lpcnet
LPCNet 1733 (FreeDV 2020 direct-split) against our quantized FARGAN 2400, clean and with lost radio packets.
Like the Pi's receiver: a lost packet is silence, and the decoder carries on with the next one that arrived."""
import array, math, os, random, subprocess, sys, tempfile, wave
here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
os.makedirs(out, exist_ok=True); tmp = tempfile.mkdtemp()
T = lambda n: os.path.join(tmp, n)
def run(*a, **k): subprocess.run(a, check=True, stderr=subprocess.DEVNULL, **k)
def save(name, pcm):
    with wave.open(os.path.join(out, name), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(pcm)
run("sox", src, "-c", "1", "-r", "16000", "-b", "16", "-e", "signed", "-t", "raw", T("in.s16"), "gain", "-n", "-3")
speech = open(T("in.s16"), "rb").read(); save("1-original.wav", speech)

# LPCNet 1733: 52 bits (one byte each in the file) per 30 ms. 5 frames = 150 ms in a packet.
lp = os.path.join(here, "lpcnet1733/build/src")
with open(T("in.s16"), "rb") as i, open(T("lp.bit"), "wb") as o: run(lp + "/lpcnet_enc", "-s", stdin=i, stdout=o)
lp_bits = open(T("lp.bit"), "rb").read()
def lp_decode(bits):
    return subprocess.run([lp + "/lpcnet_dec", "-s"], input=bits, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True).stdout

# Ours: 20 floats per 10 ms, quantized in 20 ms blocks of 48 bits. 16 frames = 160 ms in a packet.
demo = os.path.join(here, "opus/fargan_demo")
run(demo, "-features", T("in.s16"), T("feat.f32"))
run("python3", "-I", os.path.join(here, "quant/quant.py"), "apply", os.path.join(here, "quant/tables.npz"), "2400", T("feat.f32"), T("q.f32"))
q = open(T("q.f32"), "rb").read()
def nn_decode(feat):
    open(T("d.f32"), "wb").write(feat)
    run(demo, "-fargan-synthesis", T("d.f32"), T("d.s16"))
    return open(T("d.s16"), "rb").read()

PACKET_S = {"lp": 0.15, "nn": 0.16}
def with_loss(data, bytes_per_packet, packet_s, decode, lost_at):
    """Drop the packet covering each time in lost_at."""
    n = math.ceil(len(data) / bytes_per_packet)
    lost = {int(t / packet_s) for t in lost_at}
    got = decode(b"".join(data[k*bytes_per_packet:(k+1)*bytes_per_packet] for k in range(n) if k not in lost))
    step = int(packet_s * 16000) * 2
    res, p = bytearray(), 0
    for k in range(n):
        if k in lost: res += bytes(step)
        else: res += got[p:p+step]; p += step
    return bytes(res), len(lost & set(range(n))), n

dur = len(speech) / 32000
rng = random.Random(7)
lost_at = sorted(rng.uniform(1.0, dur - 1.0) for _ in range(round(0.05 * dur / 0.16)))   # about 5 % of packets
files = {"2-lpcnet-1733.wav": lp_decode(lp_bits), "3-neural-2400.wav": nn_decode(q)}
for name, pcm in files.items(): save(name, pcm)
for name, args in (("4-lpcnet-1733-lossy.wav", (lp_bits, 52*5, PACKET_S["lp"], lp_decode)),
                   ("5-neural-2400-lossy.wav", (q, 20*4*16, PACKET_S["nn"], nn_decode))):
    pcm, k, n = with_loss(*args, lost_at); save(name, pcm); print(f"{name}: {k} of {n} packets lost")
print("lost at (s):", " ".join(f"{t:.1f}" for t in lost_at))
gap = bytes(int(0.8 * 16000) * 2)
def read(n):
    with wave.open(os.path.join(out, n)) as w: return w.readframes(w.getnframes())
save("all.wav", gap.join(read(n) for n in ["1-original.wav", "2-lpcnet-1733.wav", "3-neural-2400.wav", "4-lpcnet-1733-lossy.wav", "5-neural-2400-lossy.wav"]))
# a short back-and-forth: the same 5 seconds, LPCNet then ours
a, b = read("2-lpcnet-1733.wav"), read("3-neural-2400.wav"); s = 5 * 32000
save("6-take-turns.wav", b"".join(a[i:i+s] + bytes(12800) + b[i:i+s] + bytes(25600) for i in range(0, min(len(a), len(b)) - s // 2, s)))

# our 1600 against LPCNet 1733: near-equal bit rates
run("python3", "-I", os.path.join(here, "quant/quant.py"), "apply", os.path.join(here, "quant/tables.npz"), "1600", T("feat.f32"), T("q16.f32"))
save("7-neural-1600.wav", nn_decode(open(T("q16.f32"), "rb").read()))
c = read("7-neural-1600.wav")
save("8-take-turns-1600.wav", b"".join(a[i:i+s] + bytes(12800) + c[i:i+s] + bytes(25600) for i in range(0, min(len(a), len(c)) - s // 2, s)))

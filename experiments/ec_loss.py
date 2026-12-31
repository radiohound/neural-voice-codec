# Plain neural against neural EC with packets lost and damaged, through the station's own Talker and Player.
import os, sys, time, random, wave, logging
import numpy as np
base = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.environ['LVN_DIR'] = base + '/maclib'
sys.path.insert(0, os.environ.get('LORA_APRS_PI', base + '/pi'))      # a copy of lora-aprs-pi: pi/, or $LORA_APRS_PI
from lora_aprs_pi import talk, voice, voicefec
logging.disable(logging.INFO)
pcm = open(base + '/out/ec/in.s16', 'rb').read()

class Mic:
    def __init__(self, device, gain=1.2): self.at = 0
    def read(self, n):
        d = pcm[self.at:self.at + n]; self.at += n
        if self.at >= len(pcm): talker.release()
        return d + bytes(n - len(d))
    def close(self): pass

def send(mode):
    global talker
    talker = talk.Talker('N0CALL-1', mode, 'x', 1, mic=Mic, clock=lambda: 0.0)
    talker._run(); out = []
    while (p := talker.queue.get()) is not None: out.append(p)
    return out

def play(packets, loss, damage, seed):
    rnd = random.Random(seed); got = []
    class Speaker:
        def __init__(self, device, rate=8000): assert rate == 16000
        def write(self, d): got.append(d)
        def close(self): pass
    player = voice.Player('x', speaker=Speaker); n = lost = hurt = 0
    for p in packets:
        good = True
        if p[0] >> 4 != voice.K_CFG and not (len(p) < 20):          # a speech packet
            n += 1; r = rnd.random()
            if r < loss: lost += 1; continue
            if r < loss + damage:
                hurt += 1; good = False; b = bytearray(p)
                for i in range(len(b) * 8):
                    if rnd.random() < 0.01: b[i // 8] ^= 1 << (i % 8)
                p = bytes(b)
                if len(p) and voicefec.unpack_any(p) is None and p[0] != (voice.K_VOICE << 4 | voice.NEURAL): continue
        player.packet(p, good)
    player.stop()
    return np.frombuffer(b''.join(got), '<i2'), n, lost, hurt

def save(name, x):
    with wave.open(f'{base}/out/ec/{name}.wav', 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(x.astype('<i2').tobytes())

sent = {'plain': send('neural'), 'ec': send('neural-ec')}
everything = []
for tag, loss, damage in (('1-clean', 0, 0), ('2-lost05', .05, 0), ('3-lost10', .10, 0), ('4-lost20', .20, 0), ('5-weak', .10, .10)):
    for kind in ('plain', 'ec'):
        x, n, lost, hurt = play(sent[kind], loss, damage, 7)
        save(f'{tag}-{kind}', x); everything += [x, np.zeros(12800, np.int16)]
        print(f'{tag:9} {kind:5}: {n} packets, {lost} lost, {hurt} damaged; {len(x) / 16000:.1f} s of audio')
save('all', np.concatenate(everything))

def spec(x):
    f = np.array([np.abs(np.fft.rfft(x[i:i + 320] * np.hanning(320))) for i in range(0, len(x) - 320, 160)])
    return 20 * np.log10(f + 100)
def read(n):
    with wave.open(f'{base}/out/ec/{n}.wav') as w: return np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(float)
print('share of 10 ms slices that differ strongly from the same codec with nothing lost:')
for kind in ('plain', 'ec'):
    ref = spec(read(f'1-clean-{kind}')); loud = ref.mean(1) > np.percentile(ref.mean(1), 40)
    for tag in ('2-lost05', '3-lost10', '4-lost20', '5-weak'):
        a = spec(read(f'{tag}-{kind}')); n = min(len(a), len(ref))
        d = np.abs(a[:n] - ref[:n]).mean(1)[loud[:n]]
        print(f'  {tag:9} {kind:5}: {100 * (d > 8).mean():.0f}%')
rnd = random.Random(7); tried = taken = right = 0
rx = voicefec.Receiver()
for p in sent['ec']:
    if len(p) < 53: continue
    r = rnd.random()
    if r < .10: continue
    b = bytearray(p)
    if r < .20:
        for i in range(len(b) * 8):
            if rnd.random() < 0.01: b[i // 8] ^= 1 << (i % 8)
        tried += 1; u = voicefec.unpack(bytes(b), 6); clean = voicefec.unpack(p, 6)
        if u and rx.store(u, False):
            taken += 1; right += sum(x == y for x, y in zip(u['frames'], clean['frames']))
    else:
        rx.store(voicefec.unpack(p, 6))
print(f'damaged EC packets (1% of bits flipped): {taken} of {tried} used; {right} of {6 * taken} of their frames came out bit for bit as sent')

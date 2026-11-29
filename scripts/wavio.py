"""Minimal WAV and MIDI file helpers, standard library only.

Reads the float WAVs written by `cmaj render` (WAVE_FORMAT_EXTENSIBLE,
float32) and by faustprobe (float32/float64), and PCM16; writes PCM16 for
listening copies and type-0 MIDI files for `cmaj render --midi`.
"""

import array
import struct


def read_wav(path):
    """Returns (sample_rate, channels) with one array of floats per channel."""
    data = open(path, "rb").read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a WAV file")
    pos, fmt, frames = 12, None, None
    while pos + 8 <= len(data):
        cid = data[pos:pos + 4]
        size = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, nch, rate = struct.unpack("<HHI", body[:8])
            bits = struct.unpack("<H", body[14:16])[0]
            if tag == 0xFFFE:  # extensible: the sub-format GUID starts with the tag
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, nch, rate, bits)
        elif cid == b"data":
            frames = body
        pos += 8 + size + (size & 1)
    if fmt is None or frames is None:
        raise ValueError(f"{path}: missing fmt or data chunk")
    tag, nch, rate, bits = fmt
    if tag == 3 and bits == 32:
        samples = array.array("f")
    elif tag == 3 and bits == 64:
        samples = array.array("d")
    elif tag == 1 and bits == 16:
        samples = array.array("h")
    else:
        raise ValueError(f"{path}: unsupported format tag {tag}, {bits} bits")
    samples.frombytes(frames[:len(frames) - len(frames) % samples.itemsize])
    scale = 1.0 / 32768.0 if tag == 1 else 1.0
    channels = [array.array("d", (x * scale for x in samples[c::nch])) for c in range(nch)]
    return rate, channels


def write_wav16(path, rate, channels, normalize_dbfs=None):
    """Writes PCM16; optionally normalizes the peak to normalize_dbfs."""
    peak = max((max((abs(x) for x in ch), default=0.0) for ch in channels), default=0.0)
    gain = 1.0
    if normalize_dbfs is not None and peak > 0:
        gain = 10 ** (normalize_dbfs / 20) / peak
    nch, n = len(channels), min(len(ch) for ch in channels)
    pcm = array.array("h", (
        max(-32768, min(32767, int(round(channels[c][i] * gain * 32767))))
        for i in range(n) for c in range(nch)))
    body = pcm.tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(body)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<IHHIIHH", 16, 1, nch, rate, rate * nch * 2, nch * 2, 16))
        f.write(b"data" + struct.pack("<I", len(body)) + body)


def _vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append(0x80 | (n & 0x7F))
        n >>= 7
    return bytes(reversed(out))


def write_midi(path, events, ticks_per_quarter=480, tempo_us=500000):
    """events: list of (tick, bytes) — absolute ticks, raw MIDI messages."""
    track = b"\x00\xff\x51\x03" + tempo_us.to_bytes(3, "big")
    last = 0
    for tick, msg in sorted(events, key=lambda e: e[0]):
        track += _vlq(tick - last) + bytes(msg)
        last = tick
    track += b"\x00\xff\x2f\x00"
    with open(path, "wb") as f:
        f.write(b"MThd" + struct.pack(">IHHH", 6, 0, 1, ticks_per_quarter))
        f.write(b"MTrk" + struct.pack(">I", len(track)) + track)

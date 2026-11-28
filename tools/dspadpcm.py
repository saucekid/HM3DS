"""Nintendo DSP-ADPCM encoder/decoder (the format the 3DS DSP decodes for free via NDSP).

Frame = 8 bytes: header (predictor index << 4 | scale) + 14 signed 4-bit samples.
Decode:  s = clamp16(((n << scale) << 11) + c1 * h1 + c2 * h2 + 1024) >> 11)
The encoder uses a fixed set of 8 second-order predictors (Q11) and, per frame, picks the
predictor/scale pair with the smallest squared error, evaluating all 8 x 13 candidates at once.
"""
import numpy as np

# Q11 coefficient pairs (c1, c2): silence, 1st order, and a spread of 2nd-order predictors.
COEFS = np.array([
    (0, 0), (2048, 0), (4096, -2048), (3840, -1792),
    (3072, -1024), (3584, -1536), (1536, 0), (2560, -512),
], dtype=np.int64)

SCALES = np.arange(13, dtype=np.int64)


def _clamp16(v):
    return np.clip(v, -32768, 32767)


def encode(pcm):
    """pcm: 1-D int16 array (mono). Returns (bytes, coefs list of 16 ints, first header byte)."""
    x = np.asarray(pcm, dtype=np.int64)
    nframes = (len(x) + 13) // 14
    x = np.concatenate([x, np.zeros(nframes * 14 - len(x), dtype=np.int64)])
    c1 = np.repeat(COEFS[:, 0], len(SCALES))        # candidates = predictor x scale
    c2 = np.repeat(COEFS[:, 1], len(SCALES))
    sc = np.tile(SCALES, len(COEFS))
    step = np.left_shift(1, sc) << 11               # (1 << scale) << 11
    out = bytearray(nframes * 8)
    h1 = h2 = 0
    for f in range(nframes):
        frame = x[f * 14:(f + 1) * 14]
        ch1 = np.full(c1.shape, h1, dtype=np.int64)
        ch2 = np.full(c1.shape, h2, dtype=np.int64)
        err = np.zeros(c1.shape, dtype=np.int64)
        nibs = np.zeros((14, c1.size), dtype=np.int64)
        for k in range(14):
            pred = c1 * ch1 + c2 * ch2
            n = np.clip(np.rint((frame[k] * 2048 - pred) / step), -8, 7).astype(np.int64)
            dec = _clamp16((n * step + pred + 1024) >> 11)
            d = frame[k] - dec
            err += d * d
            nibs[k] = n
            ch2 = ch1
            ch1 = dec
        best = int(np.argmin(err))
        h1, h2 = int(ch1[best]), int(ch2[best])
        header = (best // len(SCALES)) << 4 | int(sc[best])
        o = f * 8
        out[o] = header
        nb = nibs[:, best] & 0xF
        for k in range(0, 14, 2):
            out[o + 1 + k // 2] = int(nb[k] << 4 | nb[k + 1])
    coefs = [int(v) for pair in COEFS for v in pair]
    return bytes(out), coefs, out[0] if nframes else 0


def decode(data, coefs, nsamples):
    """Reference decoder (for round-trip tests)."""
    c = np.array(coefs, dtype=np.int64).reshape(8, 2)
    out = np.zeros(((len(data) // 8) * 14,), dtype=np.int64)
    h1 = h2 = 0
    for f in range(len(data) // 8):
        hdr = data[f * 8]
        p, s = hdr >> 4, hdr & 0xF
        for k in range(14):
            b = data[f * 8 + 1 + k // 2]
            n = (b >> 4) if k % 2 == 0 else (b & 0xF)
            if n >= 8:
                n -= 16
            v = int(_clamp16((((n << s) << 11) + c[p, 0] * h1 + c[p, 1] * h2 + 1024) >> 11))
            out[f * 14 + k] = v
            h2, h1 = h1, v
    return out[:nsamples].astype(np.int16)


def snr_db(ref, test):
    ref = np.asarray(ref, dtype=np.float64)
    test = np.asarray(test[:len(ref)], dtype=np.float64)
    noise = np.sum((ref - test) ** 2)
    sig = np.sum(ref ** 2)
    return float("inf") if noise == 0 else 10 * np.log10(sig / noise) if sig > 0 else 0.0

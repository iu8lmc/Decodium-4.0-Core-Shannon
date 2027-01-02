"""Experimental (80, 40) nonbinary LDPC for 30-byte radio frames.

The first forty symbols carry six bits each, most significant bit first.
A valid syndrome checks the codeword only. Check the frame CRC separately.
"""
import numpy as np


def _multiplication():
    """Polynomial basis over GF(2) with x^6 + x + 1."""
    values = np.arange(64, dtype=np.uint8)
    a = values[:, None]
    b = values[None, :]
    product = np.zeros((64, 64), dtype=np.uint8)
    for _ in range(6):
        product ^= a * (b & 1)
        a = (a << 1) ^ ((a >> 5) * 0x43)
        b = b >> 1
    return product


_MUL = _multiplication()

# A column joins a left and a right check. Scaling each column makes the
# left coefficient 1. The right labels were refined from a seeded random set to eliminate
# unit products around all 6- and 8-edge cycles of the check graph.
_LABEL = np.array([
    54, 30, 38, 16, 14, 16, 24, 34, 38, 34, 45, 62, 41, 36, 40, 37,
    22, 7, 34, 19, 47, 63, 2, 36, 11, 32, 6, 42, 46, 34, 58, 1,
    14, 23, 48, 19, 9, 20, 36, 31, 27, 3, 32, 35, 48, 13, 32, 47,
    58, 5, 53, 27, 44, 51, 2, 30, 29, 2, 15, 27, 35, 51, 26, 10,
    62, 2, 23, 18, 27, 41, 44, 58, 55, 35, 54, 48, 26, 8, 11, 3,
], dtype=np.uint8)


def _graph():
    # Lift K4,4 by cyclic shifts i*j modulo 5. A four-cycle would require
    # (i1-i2)*(j1-j2) = 0 modulo 5 for distinct rows and columns. The
    # shortest check cycles have length six (Tanner girth twelve).
    columns = np.arange(80)
    i, k = divmod(columns % 20, 5)
    j = (i + (columns // 20 + 2)) % 4
    left = i * 5 + k
    right = j * 5 + (k + i * j) % 5
    return np.stack((left, right))


_CHECK = _graph()


def _generator():
    """Solve the parity equations once for a systematic encoder."""
    h = np.zeros((40, 80), dtype=np.uint8)
    h[_CHECK[0], np.arange(80)] = 1
    h[_CHECK[1] + 20, np.arange(80)] = _LABEL
    for row in range(40):
        column = row + 40
        pivot = row + np.flatnonzero(h[row:, column])[0]
        h[[row, pivot]] = h[[pivot, row]]
        inverse = np.flatnonzero(_MUL[h[row, column]] == 1)[0]
        h[row] = _MUL[inverse, h[row]]
        factors = h[:, column].copy()
        factors[row] = 0
        h ^= _MUL[factors[:, None], h[row]]
    return h[:, :40]


_G = _generator()
_BITS = np.arange(5, -1, -1, dtype=np.uint8)
_GROUP = _CHECK.argsort(axis=1, kind='stable').reshape(2, 20, 4)
_COEFF = np.stack((np.ones_like(_LABEL), _LABEL))
# Maps between rows in the check domain and columns in the symbol domain.
_MAP = _MUL[_COEFF].argsort(axis=2) + 64 * np.arange(80)[None, :, None]
_TO_SYMBOL = _MAP[np.arange(2)[:, None, None], _GROUP]
_TO_CHECK = _TO_SYMBOL.reshape(2, -1).argsort(axis=1).reshape(2, 80, 64)
_SIDE = np.arange(2)[:, None, None, None]


def encode(data: bytes) -> np.ndarray:
    """Encode exactly 30 bytes as 80 indices of a 64-way alphabet."""
    if len(data) != 30:
        raise ValueError("expected 30 bytes")
    bits = np.unpackbits(np.frombuffer(data, np.uint8))
    info = bits.reshape(40, 6) @ (1 << _BITS)
    parity = np.bitwise_xor.reduce(_MUL[_G, info], axis=1)
    return np.concatenate((info, parity))


def _valid(word):
    terms = _MUL[_COEFF, word]
    return not np.bitwise_xor.reduce(terms[np.arange(2)[:, None, None], _GROUP], axis=2).any()


def _unpack(word):
    return np.packbits((word[:40, None] >> _BITS) & 1).tobytes()


def _walsh(values):
    """Unnormalised 64-point Walsh transform over the additive group."""
    for stride in (1, 2, 4, 8, 16, 32):
        pairs = values.reshape(-1, 2, stride)
        saved = pairs[:, 0].copy()
        pairs[:, 0] += pairs[:, 1]
        np.subtract(saved, pairs[:, 1], out=pairs[:, 1])


def decode(scores: np.ndarray, max_iter=25):
    """Decode natural log likelihoods [symbol, hypothesis], largest first."""
    logp = np.asarray(scores, dtype=np.float64)
    if logp.shape != (80, 64):
        raise ValueError("expected likelihoods with shape (80, 64)")
    if not np.isfinite(logp).all() or not np.ptp(logp, axis=1).any():
        return None
    word = logp.argmax(axis=1)
    if _valid(word):
        return _unpack(word)
    channel = np.exp(np.maximum(logp - logp.max(axis=1, keepdims=True), -100))
    incoming = np.stack((channel, channel))
    for _ in range(max_iter):
        # Reindex each edge as the contribution to the parity check.
        values = incoming.reshape(2, -1)[_SIDE, _TO_SYMBOL]
        _walsh(values)
        # Exclude the outgoing edge without dividing by zero coefficients.
        first = values[:, :, 0] * values[:, :, 1]
        last = values[:, :, 2] * values[:, :, 3]
        values[:, :, :2] = values[:, :, 1::-1] * last[:, :, None]
        values[:, :, 2:] = values[:, :, 3:1:-1] * first[:, :, None]
        _walsh(values)
        extrinsic = values.reshape(2, -1)[_SIDE[:, 0], _TO_CHECK]
        extrinsic /= extrinsic.max(axis=2, keepdims=True)
        np.maximum(extrinsic, 1e-14, out=extrinsic)
        incoming = channel * extrinsic[::-1]
        word = (incoming[0] * extrinsic[0]).argmax(axis=1)
        if _valid(word):
            return _unpack(word)
        incoming /= incoming.sum(axis=2, keepdims=True)
    return None


def _orthogonal_benchmark():
    """Ideal symbol synchronisation. This experiment excludes the CRC."""
    from time import perf_counter

    rng = np.random.default_rng(20261222)
    print("es_n0_linear,correct,rejected,wrong,trials,p50_ms,p95_ms")
    trials = 1000
    for ratio in (3, 4, 5, 6, 7):
        correct = wrong = 0
        costs = []
        for _ in range(trials):
            data = rng.bytes(30)
            word = encode(data)
            # Independent projections onto orthonormal waveforms with
            # per-axis noise variance N0/2. Scale to log likelihoods.
            scores = np.sqrt(2 * ratio) * rng.standard_normal((80, 64))
            scores[np.arange(80), word] += 2 * ratio
            start = perf_counter()
            result = decode(scores)
            costs.append((perf_counter() - start) * 1000)
            correct += result == data
            wrong += result is not None and result != data
        p50, p95 = np.percentile(costs, [50, 95])
        rejected = trials - correct - wrong
        print(f"{ratio},{correct},{rejected},{wrong},{trials},{p50:.3f},{p95:.3f}")


if __name__ == "__main__":
    _orthogonal_benchmark()

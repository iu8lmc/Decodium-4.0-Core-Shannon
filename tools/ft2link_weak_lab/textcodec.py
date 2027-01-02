"""Lossless optional byte packing for the FT2-Link lab.

Frame metadata must protect kind, payload, sequence, and original length.
The bitstream terminator and DEFLATE end marker are not integrity checks.
Both peers must use this exact static dictionary for kinds 2 and 3.
"""
import re
import zlib

# Most frequent characters in the two target languages first. All operations
# are on bytes, including case selection. The input is never normalised.
_FREQUENT = b" eaiostn"                    # 0xxx
_OTHER = b"bcdfghjklmpqruvwxyz."           # 10xx xx or 1100 xx
_EXTRA = b"0123456789,?+-/!"               # 1101 xxxx
# 1110 + seven bits selects an entire word, syllable or abbreviation.
_RADIO = (
    b"CQ ", b" DE ", b" DX ", b" 73", b" 88", b"599", b" 59", b" 5NN",
    b"QRM", b"QRN", b"QRZ", b"QSB", b"QSL", b"QSO", b"QSY", b"QTH",
    b"RST", b"TNX", b"TKS", b"AGN", b"PSE", b"BK ", b" R ", b" K ",
    b" SNR", b" dB", b" W ", b" MHz", b" kHz", b" UTC", b" SSB", b" FT8",
)
_WORDS = (
    b" the ", b" and ", b" for ", b" you", b" are ", b" have ", b" with ", b" from ",
    b" here", b" this ", b" is ", b" that ", b" on ", b" in ", b" your ", b" to ",
    b" please", b" can ", b" will ", b" now", b" thanks", b" good", b" again", b" copy",
    b"station", b"antenna", b"signal", b"radio", b"report", b"power", b"test", b"band",
    b" il ", b" un ", b" che ", b" con ", b" per ", b" la ", b" di ", b" una ",
    b" del ", b" ho ", b" da ", b" si ", b" non ", b" su ", b" ma ", b" mi ",
    b" qui", b" sono ", b" ciao", b" grazie", b" bene", b" come ", b" anche ", b" molto ",
    b"segnale", b"prova", b"stazione", b"potenza", b"collegamento", b"frequenza",
    b"ing", b"tion", b"ers", b"ith", b"est", b"ate", b"all", b"ould", b"igh",
    b"ent", b"are", b"ato", b"ere", b"ale", b"oni", b"and", b"ment", b"chi", b"che",
    b"tti", b"sto", b"one", b"ire", b"ora", b"nti", b"iamo", b"per", b"gli", b"gli ",
)


def _tables(uppercase):
    tokens = _RADIO + tuple(w.upper() if uppercase else w for w in _WORDS)
    assert len(tokens) <= 128 and len(set(tokens)) == len(tokens)
    # 1111 + five bits is the opposite case or an escape for any octet.
    tables = (_FREQUENT, _OTHER, _EXTRA, b"ABCDEFGHIJKLMNOPQRSTUVWXYZ:;'\n\r")
    if uppercase:
        tables = tuple(s.swapcase() for s in tables)
    direct = {b: (0x1ff00 | b, 17) for b in range(256)}
    for chars, offset, width in zip(tables, (0, 32, 208, 480), (4, 6, 8, 9)):
        for i, char in enumerate(chars):
            direct[char] = offset+i, width
    pattern = re.compile(b"|".join(map(re.escape, sorted(tokens, key=len, reverse=True))))
    return tables, tokens, direct, {t: 1792+i for i,t in enumerate(tokens)}, pattern


_BOOKS = (_tables(False), _tables(True))


def _pack(data, book):
    _, _, direct, words, pattern = book
    packed = bytearray()
    acc = used = pos = 0
    while pos < len(data):
        match = pattern.match(data, pos)
        if match:
            value, width = words[match[0]], 11
            pos = match.end()
        else:
            value, width = direct[data[pos]]
            pos += 1
        acc = (acc << width) | value
        used += width
        while used >= 8:
            used -= 8
            packed.append(acc >> used)
            acc &= (1 << used)-1
    packed.append((2*acc + 1) << (7-used))
    return bytes(packed)


def _unpack(data, book, limit):
    if not data or data[-1] == 0:
        raise ValueError("missing end marker")
    tables, words = book[:2]
    bits = 8*len(data) - (data[-1] & -data[-1]).bit_length()
    if not bits:
        raise ValueError("empty packed stream")
    out = bytearray()
    acc = used = pos = 0

    def take(n):
        nonlocal bits, acc, used, pos
        if bits < n:
            raise ValueError("truncated symbol")
        bits -= n
        while used < n:
            acc = (acc << 8) | data[pos]
            pos += 1
            used += 8
        used -= n
        value = acc >> used
        acc &= (1 << used) - 1
        return value

    while bits:
        if len(out) >= limit:
            raise ValueError("output exceeds limit")
        prefix = take(4)
        if prefix < 8:
            out.append(tables[0][prefix])
        elif prefix < 13:
            out.append(tables[1][4*(prefix-8) + take(2)])
        elif prefix == 13:
            out.append(tables[2][take(4)])
        elif prefix == 14:
            idx = take(7)
            if idx >= len(words) or len(out)+len(words[idx]) > limit:
                raise ValueError("invalid or oversized token")
            out.extend(words[idx])
        else:
            idx = take(5)
            out.append(tables[3][idx] if idx < 31 else take(8))
    return bytes(out)


def encode(data: bytes):
    """Choose the shortest payload. A tie favours verbatim transmission."""
    if not isinstance(data, bytes) or len(data) > 65535:
        raise ValueError("expected at most 65535 bytes")
    compressor = zlib.compressobj(level=6, wbits=-15)
    candidates = (data, compressor.compress(data) + compressor.flush(),
                  _pack(data, _BOOKS[0]), _pack(data, _BOOKS[1]))
    return min(enumerate(candidates), key=lambda pair: len(pair[1]))


def decode(kind: int, encoded: bytes, limit=65535):
    """Expand within an explicit output budget. Validate outer length and CRC separately."""
    if (type(kind) is not int or kind not in range(4) or type(limit) is not int
            or not 0 <= limit <= 65535 or not isinstance(encoded, bytes)
            or len(encoded) > limit):
        raise ValueError("invalid kind, size or output budget")
    if kind == 0:
        return encoded
    if kind == 1:
        stream = zlib.decompressobj(wbits=-15)
        try:
            data = stream.decompress(encoded, limit+1)
        except zlib.error as exc:
            raise ValueError("invalid DEFLATE payload") from exc
        if not stream.eof or stream.unused_data or stream.unconsumed_tail or len(data) > limit:
            raise ValueError("truncated, trailing or oversized DEFLATE payload")
        return data
    return _unpack(encoded, _BOOKS[kind-2], limit)


def benchmark():
    """Illustrative messages, grouped by use. No transport header or ACK costs."""
    import csv
    import random
    import sys

    rng = random.Random(334719)
    samples = {
        "radio": (
            "CQ DX DE M0XYZ K",
            "CQ 80M CQ 80M IZ4ABC IZ4ABC",
            "W1AW I0ABC JN61",
            "G4TST/P DE IW3XYZ/P 5NN 012 BK",
            "DL1ABC K7XYZ R-11",
            "EA8/ON4XYZ G0ABC RR73",
            "QRL? QRL? DE 9H1XX",
            "ZL1AA VK2BBB TNX FER QSO 73",
        ),
        "it": (
            "Mi ricevi?",
            "Sì, adesso ti sento.",
            "Il tuo rapporto è 57, modulazione ottima.",
            "Sono vicino al porto di Genova, 10 W e dipolo sul balcone.",
            "Passiamo a 7.112 tra cinque minuti? C'è parecchio rumore qui.",
            "Ti ho perso a metà frase. Puoi ripetere da dove sei partito?",
            "Ciao Marco, ho finito il turno e sono appena rientrato a casa. La banda sembra aperta verso sud, proviamo ancora?",
            "L'antenna è alta otto metri, orientata est-ovest. Domani porto la batteria nuova sul monte, se non piove ci sentiamo alle 8 locali. Ti mando poi le foto.",
        ),
        "en": (
            "Still there?",
            "Yes, loud and clear!",
            "Running five watts into a vertical.",
            "You peaked at minus twelve but faded out over the last minute.",
            "Sorry, I missed your name. Was that Mike or Mick?",
            "Cloudy and cool this morning. It was down to 4 C at sunrise.",
            "I'll be back at the club around 18:30. If this frequency is busy, let's try a few kilohertz higher.",
            "The wind has dropped enough for us to put up the second mast. We should be ready before sunset. Can you listen on forty metres then and send a short report?",
        ),
        "other": (
            "¿Cuándo vuelves a la isla?",
            "こんにちは、こちらは東京です。",
            "https://example.org/log?ref=AB-0031",
            "UTC=00:21;SNR=-19.3;DF=1427;DT=+0.12;RX=R2",
            "73 👋 À bientôt sur 20 m !",
        ),
        "random_binary": tuple(rng.randbytes(n) for n in (10, 23, 24, 25, 45, 80, 120, 200)),
    }
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(("group", "case", "input_bytes", "kind", "payload_bytes",
                  "raw_blocks_24", "packed_blocks_24"))
    for name, items in samples.items():
        for i, item in enumerate(items, 1):
            raw = item.encode("utf-8") if isinstance(item, str) else item
            kind, packed = encode(raw)
            if decode(kind, packed, len(raw)) != raw:
                raise RuntimeError("benchmark round trip failed")
            out.writerow((name, i, len(raw), kind, len(packed),
                          (len(raw)+23)//24, (len(packed)+23)//24))


if __name__ == "__main__":
    benchmark()

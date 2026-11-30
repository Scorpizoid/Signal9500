"""ChaCha20 and ChaCha20-Poly1305 (RFC 8439) in pure Python.

Matches phone/signalcrypto.c. Pure Python so the bridge needs no extra
packages; chat traffic is small enough for it.
"""

import struct

_MASK = 0xFFFFFFFF


def _rotl(v, n):
    return ((v << n) & _MASK) | (v >> (32 - n))


def _qr(x, a, b, c, d):
    x[a] = (x[a] + x[b]) & _MASK; x[d] = _rotl(x[d] ^ x[a], 16)
    x[c] = (x[c] + x[d]) & _MASK; x[b] = _rotl(x[b] ^ x[c], 12)
    x[a] = (x[a] + x[b]) & _MASK; x[d] = _rotl(x[d] ^ x[a], 8)
    x[c] = (x[c] + x[d]) & _MASK; x[b] = _rotl(x[b] ^ x[c], 7)


def chacha20_block(key, counter, nonce):
    s = [0x61707865, 0x3320646e, 0x79622d32, 0x6b206574]
    s += list(struct.unpack('<8I', key))
    s.append(counter & _MASK)
    s += list(struct.unpack('<3I', nonce))
    x = list(s)
    for _ in range(10):
        _qr(x, 0, 4, 8, 12); _qr(x, 1, 5, 9, 13)
        _qr(x, 2, 6, 10, 14); _qr(x, 3, 7, 11, 15)
        _qr(x, 0, 5, 10, 15); _qr(x, 1, 6, 11, 12)
        _qr(x, 2, 7, 8, 13); _qr(x, 3, 4, 9, 14)
    return struct.pack('<16I', *[(x[i] + s[i]) & _MASK for i in range(16)])


def _chacha20_xor(key, nonce, data):
    out = bytearray(len(data))
    for blk in range(0, len(data), 64):
        ks = chacha20_block(key, 1 + blk // 64, nonce)
        chunk = data[blk:blk + 64]
        for i, b in enumerate(chunk):
            out[blk + i] = b ^ ks[i]
    return bytes(out)


def _pad16(b):
    return b + b'\0' * (-len(b) % 16)


def _poly1305(key, msg):
    r = int.from_bytes(key[:16], 'little') & 0x0ffffffc0ffffffc0ffffffc0fffffff
    s = int.from_bytes(key[16:], 'little')
    p = (1 << 130) - 5
    h = 0
    for i in range(0, len(msg), 16):
        n = int.from_bytes(msg[i:i + 16] + b'\x01', 'little')
        h = (h + n) * r % p
    return ((h + s) & ((1 << 128) - 1)).to_bytes(16, 'little')


def _tag(key, nonce, aad, ct):
    otk = chacha20_block(key, 0, nonce)[:32]
    mac = _pad16(aad) + _pad16(ct) + struct.pack('<QQ', len(aad), len(ct))
    return _poly1305(otk, mac)


def aead_seal(key, nonce, plaintext, aad=b''):
    """Returns ciphertext + 16-byte tag."""
    ct = _chacha20_xor(key, nonce, plaintext)
    return ct + _tag(key, nonce, aad, ct)


def aead_open(key, nonce, data, aad=b''):
    """Returns the plaintext, or None if the tag doesn't match."""
    ct, tag = data[:-16], data[-16:]
    calc = _tag(key, nonce, aad, ct)
    diff = 0
    for a, b in zip(calc, tag):
        diff |= a ^ b
    if len(tag) != 16 or diff:
        return None
    return _chacha20_xor(key, nonce, ct)


def session_key(psk, np_, nb):
    """Ks from the handshake (PROTOCOL.txt section 1)."""
    k1 = chacha20_block(psk, 0, np_)[:32]
    return chacha20_block(k1, 0, nb)[:32]


def frame_nonce(direction, counter):
    return struct.pack('>IQ', direction, counter)

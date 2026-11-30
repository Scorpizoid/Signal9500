"""RFC 8439 vectors for bridge/signalcrypto.py, and cross-check against the C code.

Usage: python crypto_test.py [frames.bin written by crypto_test.c]
"""

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'bridge'))
import signalcrypto as sc  # noqa: E402

fails = 0


def check(name, ok):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name)
    fails += not ok


key = bytes(range(32))
nonce = bytes.fromhex('000000090000004a00000000')
check('chacha20 block', sc.chacha20_block(key, 1, nonce)[:32].hex() ==
      '10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e')

key = bytes(range(0x80, 0xa0))
nonce = bytes.fromhex('070000004041424344454647')
aad = bytes.fromhex('50515253c0c1c2c3c4c5c6c7')
sun = (b"Ladies and Gentlemen of the class of '99: If I could offer you "
       b"only one tip for the future, sunscreen would be it.")
sealed = sc.aead_seal(key, nonce, sun, aad)
check('aead ciphertext', sealed[:32].hex() ==
      'd31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6')
check('aead tag', sealed[-16:].hex() == '1ae10b594f09e26a7e902ecbd0600691')
check('aead open', sc.aead_open(key, nonce, sealed, aad) == sun)
bad = bytearray(sealed); bad[5] ^= 1
check('aead rejects tampering', sc.aead_open(key, nonce, bytes(bad), aad) is None)

if len(sys.argv) > 1:
    data = open(sys.argv[1], 'rb').read()
    key = bytes((i * 7 + 3) & 255 for i in range(32))
    pt = bytes((i * 13 + 1) & 255 for i in range(200))
    pos, good = 0, True
    for n in range(81):
        frame = data[pos:pos + n + 16]
        pos += n + 16
        nonce = bytes(11) + bytes([n])
        good &= sc.aead_open(key, nonce, frame) == pt[:n]
        good &= sc.aead_seal(key, nonce, pt[:n]) == frame
    check('C frames of length 0..80 match Python', good and pos == len(data))

print('%d FAILED' % fails if fails else 'all ok')
sys.exit(fails != 0)

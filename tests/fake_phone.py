"""A PC stand-in for the 9500 app: speaks the Signal protocol to the bridge.

  python fake_phone.py <signal.ini>      interactive: type protocol lines,
                                          fields separated by "|", e.g.
                                          CHATS   HIST|1|20   SEND|1|7|Moi!
"""

import asyncio
import os
import struct
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'bridge'))
import signalcrypto as sc  # noqa: E402
from signal_bridge import esc, unesc  # noqa: E402


class FakePhone:
    async def connect(self, host, port, psk):
        self.reader, self.writer = await asyncio.open_connection(host, port)
        np_ = struct.pack('>QI', time.time_ns() & (2 ** 64 - 1), os.getpid())
        self.writer.write(b'SIG1' + np_)
        reply = await self.reader.readexactly(16)
        assert reply[:4] == b'SIG1'
        self.key = sc.session_key(psk, np_, reply[4:])
        self.tx = self.rx = 0

    def send(self, *fields):
        payload = '\t'.join(esc(f) for f in fields).encode('utf-8')
        sealed = sc.aead_seal(self.key, sc.frame_nonce(0, self.tx), payload)
        self.tx += 1
        self.writer.write(len(sealed).to_bytes(2, 'big') + sealed)

    async def recv(self, timeout=10):
        n = int.from_bytes(await asyncio.wait_for(self.reader.readexactly(2), timeout), 'big')
        body = await self.reader.readexactly(n)
        plain = sc.aead_open(self.key, sc.frame_nonce(1, self.rx), body)
        assert plain is not None, 'bad tag from bridge'
        self.rx += 1
        return [unesc(f) for f in plain.decode('utf-8').split('\t')]

    async def until(self, *first, timeout=10):
        """Reads lines until one starts with the given fields; returns all read."""
        got = []
        while True:
            line = await self.recv(timeout)
            got.append(line)
            if line[:len(first)] == list(first):
                return got


def read_ini(path):
    conf = {}
    for line in open(path):
        if '=' in line:
            k, v = line.strip().split('=', 1)
            conf[k] = v
    return conf['host'], int(conf.get('port', 7700)), bytes.fromhex(conf['key'])


async def interactive(ini):
    host, port, psk = read_ini(ini)
    p = FakePhone()
    await p.connect(host, port, psk)
    p.send('HELLO', 1, 'fake_phone')

    async def printer():
        while True:
            print(' < ' + ' | '.join(await p.recv(timeout=None)))

    asyncio.ensure_future(printer())
    loop = asyncio.get_running_loop()
    while True:
        line = await loop.run_in_executor(None, sys.stdin.readline)
        if not line:
            break
        if line.strip():
            p.send(*line.rstrip('\n').split('|'))


if __name__ == '__main__':
    asyncio.run(interactive(sys.argv[1]))

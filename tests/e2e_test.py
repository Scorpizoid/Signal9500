"""End-to-end test of the bridge: a fake signal-cli daemon + FakePhone.

Runs everything in one process on localhost ports; no Signal account needed.
"""

import asyncio
import base64
import io
import json
import os
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'bridge'))
sys.path.insert(0, HERE)
import signal_bridge  # noqa: E402
from fake_phone import FakePhone  # noqa: E402

SIG_PORT, PHONE_PORT = 17583, 17700
PSK = bytes(range(32))
ALICE = 'aaaaaaaa-1111-2222-3333-444444444444'
GROUP = 'R3JvdXBJZA=='

fails = 0


def check(name, ok, detail=''):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name + ('' if ok else '  ' + repr(detail)))
    fails += not ok


class FakeSignal:
    """Just enough of signal-cli's JSON-RPC daemon."""

    def __init__(self):
        self.calls = []
        self.clients = []
        self.files = {}         # attachments only reachable over JSON-RPC

    async def handle(self, reader, writer):
        self.clients.append(writer)
        while True:
            line = await reader.readline()
            if not line:
                break
            req = json.loads(line)
            self.calls.append(req)
            m = req['method']
            if m == 'listContacts':
                res = [{'number': '+358401111111', 'uuid': ALICE, 'name': 'Liisa'}]
            elif m == 'listGroups':
                res = [{'id': GROUP, 'name': 'Perhe \U0001F3E0'}]
            elif m == 'send':
                res = {'timestamp': 1761800000000, 'results': []}
            elif m == 'getAttachment':
                res = {'data': base64.b64encode(self.files[req['params']['id']]).decode()}
            else:
                res = {}
            writer.write(json.dumps({'jsonrpc': '2.0', 'id': req['id'], 'result': res}).encode() + b'\n')

    def push(self, envelope):
        msg = {'jsonrpc': '2.0', 'method': 'receive',
               'params': {'envelope': envelope, 'account': '+358409999999'}}
        for w in self.clients:
            w.write(json.dumps(msg).encode() + b'\n')


async def main():
    tmp = tempfile.mkdtemp()
    keyfile = os.path.join(tmp, 'key.txt')
    open(keyfile, 'w').write(PSK.hex())
    sig = FakeSignal()
    await asyncio.start_server(sig.handle, '127.0.0.1', SIG_PORT)
    attdir = os.path.join(tmp, 'attachments')
    os.mkdir(attdir)
    args = types.SimpleNamespace(key=keyfile, db=os.path.join(tmp, 'v.db'), account='+358409999999',
                                 signal=('127.0.0.1', SIG_PORT), listen=('127.0.0.1', PHONE_PORT),
                                 attachments=attdir)
    bridge = signal_bridge.Bridge(args)
    asyncio.ensure_future(bridge.run())
    await asyncio.sleep(0.5)

    # A message arrives before the phone connects
    sig.push({'sourceUuid': ALICE, 'sourceNumber': '+358401111111', 'sourceName': 'Liisa',
              'timestamp': 1761790000000,
              'dataMessage': {'timestamp': 1761790000000,
                              'message': 'Moi! \U0001F600\U0001F44D\U0001F3FD Mitä kuuluu?'}})
    await asyncio.sleep(0.2)

    p = FakePhone()
    await p.connect('127.0.0.1', PHONE_PORT, PSK)
    p.send('HELLO', 1, 'test')
    welcome = await p.recv()
    check('WELCOME', welcome == ['WELCOME', '1', '+358409999999'], welcome)

    p.send('CHATS')
    lines = await p.until('END', 'CHATS')
    check('chat with a message first, then the group', len(lines) == 3 and lines[0][4] == 'Liisa'
          and lines[1][4] == 'Perhe [house building]' and lines[1][6] == '0', lines)
    chat = lines[0][1]
    check('chat named from contacts, 1 unread', lines[0][2] == '1' and lines[0][4] == 'Liisa', lines[0])
    check('emoji turned into text', lines[0][5] == 'Moi! :D(y) Mitä kuuluu?', lines[0][5])

    p.send('HIST', chat, 20)
    lines = await p.until('END', 'HIST')
    check('history has the message', len(lines) == 2 and lines[0][4] == 'i' and lines[0][5] == 'Liisa', lines)

    p.send('READ', chat)
    lines = await p.until('CHAT')
    check('READ clears unread', lines[-1][2] == '0', lines)
    await asyncio.sleep(0.2)
    rc = [c for c in sig.calls if c['method'] == 'sendReceipt']
    check('read receipt sent', rc and rc[0]['params'] == {
        'recipient': [ALICE], 'targetTimestamp': [1761790000000], 'type': 'read'}, rc)

    p.send('SEND', chat, 7, 'Hyvää!\nRivi kaksi\tsarkain')
    lines = await p.until('SENT')
    check('own message pushed before SENT', [l[0] for l in lines] == ['MSG', 'CHAT', 'SENT'], lines)
    check('multi-line text survives', lines[0][6] == 'Hyvää!\nRivi kaksi\tsarkain', lines[0])
    sc = [c for c in sig.calls if c['method'] == 'send'][-1]
    check('send goes to the uuid', sc['params'] == {
        'message': 'Hyvää!\nRivi kaksi\tsarkain', 'recipient': [ALICE]}, sc)

    # Group message with a photo, pushed live
    sig.push({'sourceUuid': ALICE, 'sourceName': 'Liisa', 'timestamp': 1761800001000,
              'dataMessage': {'timestamp': 1761800001000, 'message': 'Katso',
                              'attachments': [{'contentType': 'image/jpeg'}],
                              'groupInfo': {'groupId': GROUP, 'type': 'DELIVER'}}})
    lines = await p.until('CHAT')
    check('group msg pushed', lines[0][0] == 'MSG' and lines[0][6] == '[kuva] Katso', lines)
    check('group name made safe', lines[-1][4] == 'Perhe [house building]', lines[-1])

    # Sent from the main phone (sync), then deleted
    sig.push({'sourceUuid': 'me', 'timestamp': 1761800002000,
              'syncMessage': {'sentMessage': {'destinationUuid': ALICE, 'timestamp': 1761800002000,
                                              'message': 'Toiselta laitteelta'}}})
    lines = await p.until('CHAT')
    check('sync sent message is outgoing in the same chat',
          lines[0][1] == chat and lines[0][4] == 'o', lines)
    mid = lines[0][2]
    sig.push({'sourceUuid': 'me', 'timestamp': 1761800003000,
              'syncMessage': {'sentMessage': {'destinationUuid': ALICE, 'timestamp': 1761800003000,
                                              'remoteDelete': {'timestamp': 1761800002000}}}})
    lines = await p.until('CHAT')
    check('remote delete replaces text', lines[0][2] == mid and lines[0][6] == '[poistettu]', lines)

    # Photos: a 4000x3000 camera JPEG turned upright by its EXIF tag, sitting in
    # signal-cli's folder, and a transparent PNG that only JSON-RPC can give
    from PIL import Image
    cam = Image.new('RGB', (4000, 3000), (200, 30, 30))
    exif = Image.Exif()
    exif[0x0112] = 6        # rotate 90: the photo is really portrait
    buf = io.BytesIO()
    cam.save(buf, 'JPEG', quality=90, exif=exif)
    open(os.path.join(attdir, 'cam1.jpg'), 'wb').write(buf.getvalue())
    buf = io.BytesIO()
    Image.new('RGBA', (300, 300), (0, 0, 255, 0)).save(buf, 'PNG')
    sig.files['png2.png'] = buf.getvalue()
    sig.push({'sourceUuid': ALICE, 'sourceName': 'Liisa', 'timestamp': 1761800004000,
              'dataMessage': {'timestamp': 1761800004000, 'message': 'Kaksi kuvaa',
                              'attachments': [{'id': 'cam1.jpg', 'contentType': 'image/jpeg'},
                                              {'id': 'png2.png', 'contentType': 'image/png'},
                                              {'id': 'v.mp4', 'contentType': 'video/mp4'}]}})
    lines = await p.until('CHAT')
    ids = lines[0][7].split(',') if len(lines[0]) > 7 else []
    check('MSG lists the two photos, not the video', len(ids) == 2
          and lines[0][6] == '[kuva] [kuva] [video] Kaksi kuvaa', lines[0])

    async def fetch(att, w, h):
        p.send('IMG', att, w, h)
        lines = await p.until('END', 'IMG')
        info = lines[0]
        data = b''
        for l in lines[1:-1]:
            if l[0] != 'IMGDATA' or int(l[2]) != len(data):
                return info, None, lines
            data += base64.b64decode(l[3])
        return info, data, lines

    info, data, lines = await fetch(ids[0], 528, 600)
    img = Image.open(io.BytesIO(data)) if data else None
    check('photo shrunk upright to fit 528x600', info[0] == 'IMGINFO' and img is not None
          and img.size == (450, 600) and info[2:4] == ['450', '600']
          and int(info[4]) == len(data), info)
    check('photo is a baseline JPEG in several frames', img.format == 'JPEG'
          and not img.info.get('progressive') and len(lines) >= 3
          and img.getpixel((225, 300))[0] > 150, (img.info, len(lines)))
    info, data, lines = await fetch(ids[1], 528, 600)
    img = Image.open(io.BytesIO(data)) if data else None
    check('PNG over JSON-RPC, never enlarged, white behind transparency',
          img is not None and img.size == (300, 300) and img.getpixel((10, 10))[2] > 240
          and img.getpixel((10, 10))[0] > 240, info)
    p.send('IMG', 9999, 528, 600)
    check('unknown photo gives IMGFAIL', (await p.recv())[0] == 'IMGFAIL')

    p.send('PING')
    check('PONG', (await p.recv()) == ['PONG'])

    # Wrong key is dropped
    bad = FakePhone()
    await bad.connect('127.0.0.1', PHONE_PORT, bytes(32))
    bad.send('HELLO', 1, 'bad')
    try:
        await bad.recv(timeout=3)
        check('wrong key rejected', False)
    except (asyncio.IncompleteReadError, ConnectionError):
        check('wrong key rejected', True)

    print('%d FAILED' % fails if fails else 'all ok')


asyncio.run(main())
sys.exit(fails != 0)

"""Signal bridge: signal-cli <-> Nokia 9500.

Talks JSON-RPC to a signal-cli daemon, keeps the message history in SQLite and
serves the phone over the encrypted protocol in ../PROTOCOL.txt.

  python signal_bridge.py newkey --host 192.168.1.10   (once: key + signal.ini)
  python signal_bridge.py run                           (the bridge itself)

Needs only the Python standard library (3.8+). Sending photos to the phone
also needs Pillow (pip install pillow, or apt install python3-pil).
"""

import argparse
import asyncio
import base64
import datetime
import io
import json
import os
import secrets
import sqlite3
import sys
import time
import unicodedata

import signalcrypto as sc

PROTO = 1
MAX_PAYLOAD = 16000
TO_BRIDGE, TO_PHONE = 0, 1
PHONE_IDLE_TIMEOUT = 300
IMG_CHUNK = 9000            # raw bytes per IMGDATA frame (12000 in base64)
IMG_QUALITY = 60
IMG_MAX_SIDE = 1024
HERE = os.path.dirname(os.path.abspath(__file__))


def log(*args):
    line = ' '.join(str(a) for a in args).replace('\n', ' / ')
    print(time.strftime('%H:%M:%S'), line, flush=True)


# ---------------------------------------------------------------------------
# Text for the 9500: plain Latin text, emoji as text
# ---------------------------------------------------------------------------

EMOJI = {
    '\U0001F600': ':D', '\U0001F603': ':D', '\U0001F604': ':D', '\U0001F601': ':D',
    '\U0001F606': 'XD', '\U0001F602': 'XD', '\U0001F923': 'XD', '\U0001F642': ':)',
    '\U0001F60A': ':)', '\u263A': ':)', '\U0001F609': ';)', '\U0001F61B': ':P',
    '\U0001F61C': ';P', '\U0001F641': ':(', '\u2639': ':(', '\U0001F61E': ':(',
    '\U0001F622': ":'(", '\U0001F62D': ":'(", '\U0001F62E': ':O', '\U0001F632': ':O',
    '\U0001F610': ':|', '\U0001F611': ':|', '\U0001F615': ':/', '\U0001F620': '>:(',
    '\U0001F621': '>:(', '\U0001F618': ':*', '\U0001F617': ':*', '\U0001F60D': '<3',
    '\u2764': '<3', '\U0001F495': '<3', '\U0001F496': '<3', '\U0001F497': '<3',
    '\U0001F499': '<3', '\U0001F49A': '<3', '\U0001F49B': '<3', '\U0001F49C': '<3',
    '\U0001F5A4': '<3', '\U0001F9E1': '<3', '\U0001F494': '</3', '\U0001F60E': 'B)',
    '\U0001F607': 'O:)', '\U0001F608': '>:)', '\U0001F633': ':$', '\U0001F644': '[pyorittaa silmia]',
    '\U0001F914': '[miettii]', '\U0001F44D': '(y)', '\U0001F44E': '(n)', '\U0001F44C': '(ok)',
    '\U0001F44F': '[taputtaa]', '\U0001F64F': '[kiitos]', '\U0001F4AA': '[voimaa]',
    '\U0001F44B': '[heippa]', '\U0001F389': '[juhla]', '\U0001F382': '[kakku]',
    '\U0001F525': '[tuli]', '\u2705': '[ok]', '\u274C': '[x]', '\u2B50': '*',
    '\U0001F31F': '*', '\u2728': '*', '\U0001F436': '[koira]', '\U0001F431': '[kissa]',
    '\u2600': '[aurinko]', '\U0001F37A': '[kalja]', '\U0001F377': '[viini]', '\u2615': '[kahvi]',
    '\U0001F648': '[apina]', '\U0001F605': '^^;', '\U0001F60F': ';)', '\U0001F92A': ':P',
    '\U0001F973': '[juhla]', '\U0001F97A': ':(', '\U0001F634': '[zzz]', '\U0001F4A9': '[kakka]',
}
INVISIBLE = {'\uFE0F', '\uFE0E', '\u200D', '\u200B', '\u200C', '\u200E', '\u200F'}


def phone_text(s):
    """Turns any text into something the 9500's fonts can show."""
    out = []
    for ch in s:
        o = ord(ch)
        if ch in INVISIBLE or 0x1F3FB <= o <= 0x1F3FF:
            continue
        if o <= 0x24F or 0x2010 <= o <= 0x2026 or o == 0x20AC:
            out.append(ch)
        elif ch in EMOJI:
            out.append(EMOJI[ch])
        else:
            plain = unicodedata.normalize('NFKD', ch)
            plain = ''.join(c for c in plain if ord(c) <= 0x24F and not unicodedata.combining(c))
            if plain:
                out.append(plain)
            elif unicodedata.category(ch).startswith('S'):
                out.append('[%s]' % unicodedata.name(ch, '?').lower())
            else:
                out.append('?')
    return ''.join(out)


def esc(s):
    return str(s).replace('\\', '\\\\').replace('\t', '\\t').replace('\r', '').replace('\n', '\\n')


def unesc(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == '\\' and i + 1 < len(s):
            out.append({'t': '\t', 'n': '\n'}.get(s[i + 1], s[i + 1]))
            i += 2
        else:
            out.append(s[i])
            i += 1
    return ''.join(out)


def when(ms):
    t = datetime.datetime.fromtimestamp(ms / 1000.0)
    if t.date() == datetime.date.today():
        return t.strftime('%H:%M')
    return '%d.%d. %s' % (t.day, t.month, t.strftime('%H:%M'))


# ---------------------------------------------------------------------------
# Message store
# ---------------------------------------------------------------------------

class Store:
    def __init__(self, path):
        self.db = sqlite3.connect(path)
        self.db.executescript('''
            CREATE TABLE IF NOT EXISTS chats(
                id INTEGER PRIMARY KEY, kind TEXT, key TEXT UNIQUE, name TEXT,
                last_ts INTEGER DEFAULT 0);
            CREATE TABLE IF NOT EXISTS msgs(
                id INTEGER PRIMARY KEY, chat INTEGER, ts INTEGER, out INTEGER,
                sender TEXT, sender_key TEXT, text TEXT, sig_ts INTEGER,
                seen INTEGER DEFAULT 0);
            CREATE INDEX IF NOT EXISTS msgs_chat ON msgs(chat, ts);
            CREATE INDEX IF NOT EXISTS msgs_sig ON msgs(sig_ts);
            CREATE TABLE IF NOT EXISTS atts(
                id INTEGER PRIMARY KEY, msg INTEGER, sig_id TEXT, ctype TEXT);
            CREATE INDEX IF NOT EXISTS atts_msg ON atts(msg);
        ''')
        self.db.commit()

    def chat(self, kind, key, name=None):
        """Returns the chat id for a person/group key, creating it if needed."""
        row = self.db.execute('SELECT id, name FROM chats WHERE key=?', (key,)).fetchone()
        if row:
            if name and name != row[1]:
                self.db.execute('UPDATE chats SET name=? WHERE id=?', (name, row[0]))
                self.db.commit()
            return row[0]
        cur = self.db.execute('INSERT INTO chats(kind, key, name) VALUES(?,?,?)',
                              (kind, key, name or key))
        self.db.commit()
        return cur.lastrowid

    def chat_row(self, chat):
        return self.db.execute('SELECT id, kind, key, name FROM chats WHERE id=?', (chat,)).fetchone()

    def add(self, chat, ts, out, sender, sender_key, text, sig_ts):
        cur = self.db.execute(
            'INSERT INTO msgs(chat, ts, out, sender, sender_key, text, sig_ts, seen)'
            ' VALUES(?,?,?,?,?,?,?,?)',
            (chat, ts, out, sender, sender_key, text, sig_ts, 1 if out else 0))
        self.db.execute('UPDATE chats SET last_ts=MAX(last_ts, ?) WHERE id=?', (ts, chat))
        self.db.commit()
        return cur.lastrowid

    def add_att(self, msg_id, sig_id, ctype):
        self.db.execute('INSERT INTO atts(msg, sig_id, ctype) VALUES(?,?,?)', (msg_id, sig_id, ctype))
        self.db.commit()

    def images(self, msg_id):
        """Ids of a message's photos, for the MSG line."""
        return [r[0] for r in self.db.execute(
            "SELECT id FROM atts WHERE msg=? AND ctype LIKE 'image/%' ORDER BY id", (msg_id,))]

    def att(self, att_id):
        """(signal-cli attachment id, chat kind, chat key) of a photo, or None."""
        return self.db.execute(
            'SELECT a.sig_id, c.kind, c.key FROM atts a JOIN msgs m ON m.id = a.msg'
            ' JOIN chats c ON c.id = m.chat WHERE a.id=?', (att_id,)).fetchone()

    def find(self, sig_ts, sender_key=None):
        q = 'SELECT id, chat FROM msgs WHERE sig_ts=?'
        args = [sig_ts]
        if sender_key:
            q += ' AND (sender_key=? OR out=1)'
            args.append(sender_key)
        return self.db.execute(q, args).fetchone()

    def set_text(self, msg_id, text):
        self.db.execute('UPDATE msgs SET text=? WHERE id=?', (text, msg_id))
        self.db.commit()

    def msg(self, msg_id):
        return self.db.execute(
            'SELECT id, chat, ts, out, sender, text FROM msgs WHERE id=?', (msg_id,)).fetchone()

    def history(self, chat, n):
        rows = self.db.execute(
            'SELECT id, chat, ts, out, sender, text FROM msgs WHERE chat=?'
            ' ORDER BY ts DESC, id DESC LIMIT ?', (chat, n)).fetchall()
        return rows[::-1]

    def summary(self, chat):
        """(unread, last ts, preview) for a CHAT line."""
        unread = self.db.execute('SELECT COUNT(*) FROM msgs WHERE chat=? AND seen=0',
                                 (chat,)).fetchone()[0]
        last = self.db.execute('SELECT ts, out, text FROM msgs WHERE chat=?'
                               ' ORDER BY ts DESC, id DESC LIMIT 1', (chat,)).fetchone()
        if not last:
            return unread, 0, ''
        preview = ('Sin\u00e4: ' if last[1] else '') + last[2].replace('\n', ' ')
        return unread, last[0], preview[:60]

    def chats(self, n=200):
        """Chats with messages, newest first, then the rest of the contacts and groups by name."""
        return self.db.execute('SELECT id, name FROM chats'
                               ' ORDER BY last_ts DESC, name COLLATE NOCASE LIMIT ?', (n,)).fetchall()

    def mark_seen(self, chat):
        """Marks a chat read; returns {sender_key: [sig_ts...]} for read receipts."""
        rows = self.db.execute('SELECT sender_key, sig_ts FROM msgs WHERE chat=? AND seen=0',
                               (chat,)).fetchall()
        self.db.execute('UPDATE msgs SET seen=1 WHERE chat=?', (chat,))
        self.db.commit()
        receipts = {}
        for key, ts in rows:
            if key and ts:
                receipts.setdefault(key, []).append(ts)
        return receipts

    def mark_seen_one(self, sig_ts, sender_key):
        row = self.find(sig_ts, sender_key)
        if row:
            self.db.execute('UPDATE msgs SET seen=1 WHERE id=?', (row[0],))
            self.db.commit()
            return row[1]
        return None


# ---------------------------------------------------------------------------
# signal-cli JSON-RPC client
# ---------------------------------------------------------------------------

class SignalCli:
    def __init__(self, bridge, host, port):
        self.bridge, self.host, self.port = bridge, host, port
        self.writer = None
        self.pending = {}
        self.next_id = 1

    @property
    def connected(self):
        return self.writer is not None

    async def run(self):
        delay = 2
        while True:
            try:
                reader, writer = await asyncio.open_connection(self.host, self.port, limit=1 << 24)
            except OSError as e:
                log('signal-cli: no connection to %s:%d (%s), retrying' % (self.host, self.port, e))
                await asyncio.sleep(delay)
                delay = min(delay * 2, 60)
                continue
            log('signal-cli: connected')
            self.writer, delay = writer, 2
            asyncio.ensure_future(self.bridge.refresh_names())
            try:
                while True:
                    line = await reader.readline()
                    if not line:
                        break
                    try:
                        obj = json.loads(line)
                    except ValueError:
                        log('signal-cli: bad JSON', line[:200])
                        continue
                    self.dispatch(obj)
            except (OSError, asyncio.IncompleteReadError) as e:
                log('signal-cli: read error', e)
            log('signal-cli: disconnected')
            self.writer = None
            for fut in self.pending.values():
                if not fut.done():
                    fut.set_exception(ConnectionError('signal-cli disconnected'))
            self.pending.clear()
            await asyncio.sleep(delay)

    def dispatch(self, obj):
        if 'id' in obj and obj['id'] in self.pending:
            fut = self.pending.pop(obj['id'])
            if 'error' in obj:
                fut.set_exception(RuntimeError(obj['error'].get('message', 'error')))
            else:
                fut.set_result(obj.get('result'))
        elif obj.get('method') == 'receive':
            params = obj.get('params') or {}
            env = params.get('envelope')
            if env:
                try:
                    self.bridge.on_envelope(env)
                except Exception as e:  # one bad envelope mustn't stop the bridge
                    log('envelope error:', repr(e), json.dumps(env)[:300])

    async def call(self, method, params=None, timeout=60):
        if not self.writer:
            raise ConnectionError('signal-cli ei yhteydess\u00e4')
        rid = self.next_id
        self.next_id += 1
        msg = {'jsonrpc': '2.0', 'method': method, 'id': rid}
        if params:
            msg['params'] = params
        fut = asyncio.get_running_loop().create_future()
        self.pending[rid] = fut
        self.writer.write(json.dumps(msg).encode() + b'\n')
        await self.writer.drain()
        return await asyncio.wait_for(fut, timeout)


# ---------------------------------------------------------------------------
# Phone connection
# ---------------------------------------------------------------------------

class PhoneSession:
    def __init__(self, bridge, reader, writer):
        self.bridge, self.reader, self.writer = bridge, reader, writer
        self.key = None
        self.tx = self.rx = 0
        self.ready = False
        self.peer = writer.get_extra_info('peername')

    def send(self, *fields):
        payload = '\t'.join(esc(f) for f in fields).encode('utf-8')
        if len(payload) > MAX_PAYLOAD:
            payload = payload[:MAX_PAYLOAD].decode('utf-8', 'ignore').encode('utf-8')
        sealed = sc.aead_seal(self.key, sc.frame_nonce(TO_PHONE, self.tx), payload)
        self.tx += 1
        self.writer.write(len(sealed).to_bytes(2, 'big') + sealed)

    async def run(self):
        log('phone: connection from', self.peer)
        try:
            hello = await asyncio.wait_for(self.reader.readexactly(16), 20)
            if hello[:4] != b'SIG1':
                raise ValueError('not a Signal client')
            nb = secrets.token_bytes(12)
            self.writer.write(b'SIG1' + nb)
            self.key = sc.session_key(self.bridge.psk, hello[4:], nb)
            while True:
                head = await asyncio.wait_for(self.reader.readexactly(2), PHONE_IDLE_TIMEOUT)
                n = int.from_bytes(head, 'big')
                if n < 16 or n > MAX_PAYLOAD + 16:
                    raise ValueError('bad frame length %d' % n)
                body = await asyncio.wait_for(self.reader.readexactly(n), 60)
                plain = sc.aead_open(self.key, sc.frame_nonce(TO_BRIDGE, self.rx), body)
                if plain is None:
                    raise ValueError('bad tag (wrong key?)')
                self.rx += 1
                fields = [unesc(f) for f in plain.decode('utf-8', 'replace').split('\t')]
                if not self.ready and fields[0] != 'HELLO':
                    raise ValueError('expected HELLO')
                await self.command(fields)
                await self.writer.drain()
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, ConnectionError, OSError):
            pass
        except ValueError as e:
            log('phone: dropping', self.peer, e)
        finally:
            self.bridge.phones.discard(self)
            self.writer.close()
            log('phone: closed', self.peer)

    async def command(self, f):
        cmd, b, st = f[0], self.bridge, self.bridge.store
        if cmd == 'HELLO':
            self.ready = True
            b.phones.add(self)
            log('phone: hello from %s (%s)' % (f[2] if len(f) > 2 else '?', self.peer[0]))
            self.send('WELCOME', PROTO, b.account or '')
        elif cmd == 'PING':
            self.send('PONG')
        elif cmd == 'CHATS':
            for chat, _ in st.chats():
                self.send(*b.chat_fields(chat))
            self.send('END', 'CHATS')
        elif cmd == 'HIST' and len(f) >= 3:
            chat, n = int(f[1]), max(1, min(int(f[2]), 100))
            for row in st.history(chat, n):
                self.send(*b.msg_fields(row))
            self.send('END', 'HIST', chat)
        elif cmd == 'SEND' and len(f) >= 4:
            await b.send_text(self, int(f[1]), f[2], f[3])
        elif cmd == 'READ' and len(f) >= 2:
            await b.mark_read(int(f[1]))
        elif cmd == 'IMG' and len(f) >= 4:
            await b.send_image(self, int(f[1]), int(f[2]), int(f[3]))
        else:
            self.send('ERR', 'tuntematon komento ' + cmd)


# ---------------------------------------------------------------------------
# The bridge
# ---------------------------------------------------------------------------

class Bridge:
    def __init__(self, args):
        self.args = args
        self.psk = load_key(args.key)
        self.store = Store(args.db)
        self.signal = SignalCli(self, *args.signal)
        self.phones = set()
        self.account = args.account
        self.names = {}         # person key -> contact name
        self.uuid_of = {}       # number -> uuid
        self.group_names = {}

    # -- names ---------------------------------------------------------------

    async def refresh_names(self):
        try:
            for c in await self.signal.call('listContacts') or []:
                uuid, number = c.get('uuid'), c.get('number')
                if uuid and number:
                    self.uuid_of[number] = uuid
                name = contact_name(c)
                if name and (uuid or number):
                    self.names[uuid or number] = name
                    self.person_chat(uuid or number)     # listed even before any message
            for g in await self.signal.call('listGroups') or []:
                if g.get('id'):
                    self.group_names[g['id']] = g.get('name') or 'Ryhm\u00e4'
                    self.group_chat(g['id'])
            log('signal-cli: %d contacts, %d groups' % (len(self.names), len(self.group_names)))
        except Exception as e:
            log('signal-cli: name refresh failed:', e)

    def person_key(self, uuid, number):
        return uuid or self.uuid_of.get(number) or number

    def person_chat(self, key, fallback_name=None):
        name = self.names.get(key) or fallback_name
        return self.store.chat('u', key, phone_text(name) if name else None)

    def group_chat(self, gid):
        return self.store.chat('g', gid, phone_text(self.group_names.get(gid, 'Ryhm\u00e4')))

    # -- lines for the phone -------------------------------------------------

    def chat_fields(self, chat):
        row = self.store.chat_row(chat)
        unread, ts, preview = self.store.summary(chat)
        return ('CHAT', chat, unread, when(ts) if ts else '', row[3], preview, ts // 1000)

    def msg_fields(self, row):
        mid, chat, ts, out, sender, text = row
        images = ','.join(str(i) for i in self.store.images(mid))
        return ('MSG', chat, mid, when(ts), 'o' if out else 'i', sender, text, images)

    def push_msg(self, mid):
        row = self.store.msg(mid)
        for p in list(self.phones):
            p.send(*self.msg_fields(row))
            p.send(*self.chat_fields(row[1]))

    def push_chat(self, chat):
        for p in list(self.phones):
            p.send(*self.chat_fields(chat))

    # -- incoming from Signal ------------------------------------------------

    def on_envelope(self, env):
        src = self.person_key(env.get('sourceUuid'), env.get('sourceNumber') or env.get('source'))
        src_name = env.get('sourceName')
        if src and src_name and src not in self.names:
            self.names[src] = src_name

        if env.get('dataMessage'):
            self.on_data(env['dataMessage'], src, out=False)
        elif env.get('editMessage'):
            em = env['editMessage']
            self.on_edit(em.get('targetSentTimestamp'), src, em.get('dataMessage') or {})
        elif env.get('syncMessage'):
            sync = env['syncMessage']
            sent = sync.get('sentMessage')
            if sent:
                dest = self.person_key(sent.get('destinationUuid'),
                                       sent.get('destinationNumber') or sent.get('destination'))
                self.on_data(sent, dest, out=True)
            for r in sync.get('readMessages') or []:
                key = self.person_key(r.get('senderUuid'), r.get('senderNumber') or r.get('sender'))
                chat = self.store.mark_seen_one(r.get('timestamp'), key)
                if chat:
                    self.push_chat(chat)

    def on_data(self, dm, peer, out):
        """dm is a dataMessage or a sync sentMessage; peer is the other person's key."""
        sig_ts = dm.get('timestamp')
        group = (dm.get('groupInfo') or {}).get('groupId') or (dm.get('groupV2') or {}).get('id')
        chat = self.group_chat(group) if group else self.person_chat(peer)
        if out:
            sender, sender_key = 'Sin\u00e4', None
        else:
            sender_key = peer
            sender = phone_text(self.names.get(peer, '?'))

        if dm.get('remoteDelete'):
            row = self.store.find(dm['remoteDelete'].get('timestamp'), None if out else peer)
            if row:
                self.store.set_text(row[0], '[poistettu]')
                self.push_msg(row[0])
            return

        parts, atts = [], []
        reaction = dm.get('reaction')
        if reaction:
            if reaction.get('isRemove'):
                return
            parts.append('(reaktio %s)' % phone_text(reaction.get('emoji', '')))
        for a in dm.get('attachments') or []:
            ct = a.get('contentType') or ''
            if a.get('id'):
                atts.append((a['id'], ct))
            if ct.startswith('image/'):
                parts.append('[kuva]')
            elif ct.startswith('audio/'):
                parts.append('[\u00e4\u00e4niviesti]')
            elif ct.startswith('video/'):
                parts.append('[video]')
            else:
                parts.append('[liite: %s]' % phone_text(a.get('filename') or ct))
        if dm.get('sticker'):
            parts.append('[tarra]')
        if dm.get('message'):
            parts.append(phone_text(dm['message']))
        if not parts:
            return      # group updates, profile key messages etc.

        ts = sig_ts or int(time.time() * 1000)
        mid = self.store.add(chat, ts, 1 if out else 0, sender, sender_key, ' '.join(parts), sig_ts)
        for sig_id, ct in atts:
            self.store.add_att(mid, sig_id, ct)
        log('%s %s: %s' % ('->' if out else '<-', self.store.chat_row(chat)[3], ' '.join(parts)[:60]))
        self.push_msg(mid)

    def on_edit(self, target_ts, peer, dm):
        row = self.store.find(target_ts, peer)
        if row and dm.get('message'):
            self.store.set_text(row[0], phone_text(dm['message']) + ' (muokattu)')
            self.push_msg(row[0])

    # -- commands from the phone ---------------------------------------------

    async def send_text(self, phone, chat, ref, text):
        row = self.store.chat_row(chat)
        if not row:
            phone.send('FAIL', ref, 'ei keskustelua')
            return
        _, kind, key, _ = row
        params = {'message': text}
        if kind == 'g':
            params['groupId'] = key
        else:
            params['recipient'] = [key]
        try:
            res = await self.signal.call('send', params)
        except Exception as e:
            log('send failed:', e)
            phone.send('FAIL', ref, phone_text(str(e))[:100])
            return
        sig_ts = (res or {}).get('timestamp') or int(time.time() * 1000)
        mid = self.store.add(chat, sig_ts, 1, 'Sin\u00e4', None, phone_text(text), sig_ts)
        log('-> %s: %s' % (row[3], text[:60]))
        self.push_msg(mid)
        phone.send('SENT', ref, mid, when(sig_ts))

    async def send_image(self, phone, att, maxw, maxh):
        """IMG: the photo shrunk to fit maxw x maxh, as a baseline JPEG in IMGDATA chunks."""
        row = self.store.att(att)
        if not row:
            phone.send('IMGFAIL', att, 'kuvaa ei l\u00f6ydy')
            return
        try:
            data = await self.attachment_bytes(*row)
            jpeg, w, h = await asyncio.get_running_loop().run_in_executor(
                None, shrink_image, data, maxw, maxh)
        except Exception as e:
            log('photo %d failed: %r' % (att, e))
            phone.send('IMGFAIL', att, phone_text(str(e) or e.__class__.__name__)[:100])
            return
        log('photo %d: %dx%d, %d bytes' % (att, w, h, len(jpeg)))
        phone.send('IMGINFO', att, w, h, len(jpeg))
        for off in range(0, len(jpeg), IMG_CHUNK):
            phone.send('IMGDATA', att, off, base64.b64encode(jpeg[off:off + IMG_CHUNK]).decode())
            await phone.writer.drain()
        phone.send('END', 'IMG', att)

    async def attachment_bytes(self, sig_id, kind, key):
        """The original file: from signal-cli's attachment folder, or over JSON-RPC."""
        path = os.path.join(self.args.attachments, os.path.basename(sig_id))
        if os.path.isfile(path):
            with open(path, 'rb') as f:
                return f.read()
        params = {'id': sig_id}
        if kind == 'g':
            params['groupId'] = key
        else:
            params['recipient'] = key
        res = await self.signal.call('getAttachment', params)
        if isinstance(res, dict):
            res = res.get('data')
        if not res:
            raise RuntimeError('liite puuttuu')
        return base64.b64decode(res)

    async def mark_read(self, chat):
        receipts = self.store.mark_seen(chat)
        self.push_chat(chat)
        for key, stamps in receipts.items():
            try:
                await self.signal.call('sendReceipt', {
                    'recipient': [key], 'targetTimestamp': stamps, 'type': 'read'})
            except Exception as e:
                log('read receipt failed:', e)

    # -- main ------------------------------------------------------------------

    async def run(self):
        host, port = self.args.listen
        server = await asyncio.start_server(
            lambda r, w: PhoneSession(self, r, w).run(), host, port)
        log('listening for the phone on %s:%d' % (host, port))
        asyncio.ensure_future(self.signal.run())
        async with server:
            await server.serve_forever()


def shrink_image(data, maxw, maxh):
    """Any photo -> (baseline JPEG bytes, width, height) within maxw x maxh, never enlarged."""
    try:
        from PIL import Image, ImageOps
    except ImportError:
        raise RuntimeError('sillalta puuttuu Pillow (python3-pil)')
    maxw = max(16, min(int(maxw), IMG_MAX_SIDE))
    maxh = max(16, min(int(maxh), IMG_MAX_SIDE))
    img = Image.open(io.BytesIO(data))
    img = ImageOps.exif_transpose(img)
    if img.mode != 'RGB':
        if 'A' in img.getbands() or img.mode == 'P':
            img = img.convert('RGBA')
            back = Image.new('RGB', img.size, (255, 255, 255))
            back.paste(img, mask=img.getchannel('A'))
            img = back
        else:
            img = img.convert('RGB')
    img.thumbnail((maxw, maxh), Image.LANCZOS)
    out = io.BytesIO()
    img.save(out, 'JPEG', quality=IMG_QUALITY, optimize=True, progressive=False)
    return out.getvalue(), img.width, img.height


def contact_name(c):
    for k in ('name', 'contactName', 'nickName'):
        if c.get(k):
            return c[k]
    for src in (c, c.get('profile') or {}):
        full = ' '.join(x for x in (src.get('givenName'), src.get('familyName')) if x)
        if full:
            return full
    return None


def load_key(path):
    try:
        key = bytes.fromhex(open(path).read().strip())
    except (OSError, ValueError):
        sys.exit('No key in %s - run "python signal_bridge.py newkey" first.' % path)
    if len(key) != 32:
        sys.exit('%s must hold 64 hex digits.' % path)
    return key


def host_port(s, default_host):
    host, _, port = s.rpartition(':')
    return (host or default_host, int(port))


def newkey(args):
    if os.path.exists(args.key) and not args.force:
        sys.exit('%s already exists (use --force to replace it; the phone needs the new '
                 'signal.ini then).' % args.key)
    key = secrets.token_hex(32)
    with open(args.key, 'w') as f:
        f.write(key + '\n')
    ini = os.path.join(os.path.dirname(args.key) or '.', 'signal.ini')
    with open(ini, 'w', newline='\r\n') as f:
        f.write('host=%s\nport=%d\nkey=%s\n' % (args.host, args.port, key))
    print('Wrote %s and %s.' % (args.key, ini))
    print('Copy signal.ini to the phone as D:\\Signal\\signal.ini (or C:\\Signal\\signal.ini).')


def main():
    try:
        sys.stdout.reconfigure(errors='replace')   # consoles that can't show every character
    except AttributeError:
        pass
    ap = argparse.ArgumentParser(description='Signal bridge: signal-cli <-> Nokia 9500')
    ap.add_argument('--key', default=os.path.join(HERE, 'signal_key.txt'))
    sub = ap.add_subparsers(dest='cmd')
    r = sub.add_parser('run', help='run the bridge')
    r.add_argument('--signal', default='127.0.0.1:7583', help='signal-cli daemon --tcp address')
    r.add_argument('--listen', default='0.0.0.0:7700', help='address the phone connects to')
    r.add_argument('--db', default=os.path.join(HERE, 'signal.db'))
    r.add_argument('--account', default='', help='your number, shown on the phone')
    r.add_argument('--attachments', default=os.path.expanduser('~/.local/share/signal-cli/attachments'),
                   help="signal-cli's attachment folder (photos are fetched over JSON-RPC if not found)")
    k = sub.add_parser('newkey', help='make a new key and signal.ini for the phone')
    k.add_argument('--host', required=True, help="this machine's address as the phone sees it")
    k.add_argument('--port', type=int, default=7700)
    k.add_argument('--force', action='store_true')
    args = ap.parse_args()
    if args.cmd == 'newkey':
        newkey(args)
    elif args.cmd == 'run':
        args.signal = host_port(args.signal, '127.0.0.1')
        args.listen = host_port(args.listen, '0.0.0.0')
        try:
            asyncio.run(Bridge(args).run())
        except KeyboardInterrupt:
            pass
    else:
        ap.print_help()


if __name__ == '__main__':
    main()

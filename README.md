# Signal9500

<img src="docs/icon.png" alt="The app's Desk icon, a blue speech bubble" align="right">

[Signal](https://signal.org) messaging on the **Nokia 9500 / 9300 Communicator** (Symbian 7.0s, Series 80 v2.0), through a small bridge running on your own PC.

```
Signal servers <-> signal-cli <-> signal_bridge.py <-> (WLAN / GPRS / EDGE) <-> Signal app on the 9500
```

The 9500 can't run Signal's crypto itself, so [signal-cli](https://github.com/AsamK/signal-cli) does that part: it's a real Signal client, linked to your account as an extra device, the same way Signal Desktop is. The bridge keeps the message history, turns emoji into text the 9500's fonts can show, and talks to the phone over its own small encrypted protocol.

It works: the 9500 lists your chats, sends and receives messages. The user interface is in Finnish.

> [!IMPORTANT]
> This is an unofficial hobby project. It isn't made, endorsed or supported by Signal Messenger LLC or the Signal Technology Foundation.

> [!WARNING]
> End-to-end encryption ends at the bridge: your Signal keys and your message history are stored on the machine that runs it. Run it on a computer you trust, such as your own PC or a Raspberry Pi at home, not on a rented server.

## Features

- **Chat list** on the left: your chats newest first with unread counts, then the rest of your contacts and groups by name. A linked device doesn't get your old history, so chats fill up from the moment the bridge runs.
- **Conversation** on the right in IRC style, to fit the 9500's 200-pixel-high screen, and an edit line under it. Typing in the chat list opens the highlighted chat.
- **Push:** the phone keeps one connection open to the bridge, so new messages arrive at once. A new message in another chat gives a beep and a note.
- **Read receipts** go out when you open a chat, and messages you read on your main phone are marked read here too.
- **Photos:** press Enter on an empty edit line to open the photos of the chat. The bridge sends each one only when you open it, shrunk to the screen's width (20–30 KB). Enter switches between full width and the whole photo, the arrows scroll and move to the next or previous photo, Esc goes back.
- **Voice messages and stickers** show as `[ääniviesti]` and `[tarra]`, reactions as `(reaktio <3)`. Edits and deletions update the message.
- **Emoji** become text: `:D`, `(y)`, `<3`, or a name like `[house building]`.
- **Reconnects by itself** if the link drops (15 s, 30 s, 1 min, then every 2 min).

## How the link is protected

The phone and the bridge share a 32-byte key, made once by the bridge. Each connection does a short handshake with a fresh random value from both sides, then every frame is encrypted and authenticated with ChaCha20-Poly1305 (RFC 8439). A connection with the wrong key is dropped after its first frame. The details are in [PROTOCOL.txt](PROTOCOL.txt).

## What's in it

| Path | What |
|---|---|
| `phone/` | The Series 80 v2.0 app (UID 0x01000A1F): `SignalView.cpp` (the UI and photo viewer), `SignalConn.cpp` (connection and frames), `SignalImage.cpp` (JPEG decoding), `SignalApp.cpp`, `signalcrypto.c` (ChaCha20-Poly1305 in C89), SDK project files, `make_icon.py` |
| `bridge/signal_bridge.py` | The bridge: signal-cli JSON-RPC client, SQLite history, the phone protocol. Python 3.8+, standard library only, plus Pillow for photos |
| `bridge/signalcrypto.py` | The same crypto in pure Python |
| `bridge/link.py` | Links signal-cli to your account and shows the QR code |
| `tests/` | RFC 8439 test vectors for both crypto versions, an end-to-end bridge test against a fake signal-cli, and `fake_phone.py`, a PC stand-in for the phone |
| `tools/signal-cli.bat` | Runs signal-cli with a Java runtime unpacked next to it |
| `tools/cppcheck.sh` | Syntax-checks the phone app against the real SDK headers with the host g++ on Linux, before a build |
| `start.bat` | Starts signal-cli and the bridge in their own windows (Windows) |
| `server/` | `install.sh` and two systemd services, for running it all on a Linux server |
| `PROTOCOL.txt` | The phone ↔ bridge protocol |

## Setting up

### 1. signal-cli

signal-cli 0.14 needs Java 25. Unpack the [signal-cli release](https://github.com/AsamK/signal-cli/releases) into `tools\`, and if your system Java is older, a Java 25 runtime too (for example [Eclipse Temurin](https://adoptium.net)). `tools\signal-cli.bat` expects `tools\signal-cli-0.14.9\` and `tools\jdk-25.0.5+8-jre\`; edit the two paths in it for other versions.

Link it to your account. In Signal on your main phone, open Settings → Linked devices → +, and scan the code that this shows:

```bash
python bridge/link.py --signal-cli tools/signal-cli.bat
```

`pip install qrcode` makes it draw the QR code in the terminal. Without it the link is printed as text. Don't paste it into an online QR generator: whoever has the link can link a device to your account.

Signal stops accepting old client versions after about three months, so update signal-cli now and then. The phone app doesn't need to change.

### 2. The bridge

Make the key and the phone's settings file. `--host` is this machine's address as the 9500 sees it:

```bash
python bridge/signal_bridge.py newkey --host 192.168.1.10
```

That writes `bridge\signal_key.txt` and `bridge\signal.ini`. Put your Signal number in `account.txt` and run `start.bat`, or start the two by hand:

```bash
tools/signal-cli.bat -a +358401234567 daemon --tcp 127.0.0.1:7583
```

```bash
python bridge/signal_bridge.py run --account +358401234567
```

Allow Python through the Windows firewall for incoming connections. A phone hotspot counts as a Public network, so tick Public too, or the phone hangs at "Yhdistetään…".

`pip install pillow` lets the bridge send photos to the phone; without it they stay `[kuva]`.

### Or on a Linux server

A small always-on machine at home is the best place for the bridge. `server/install.sh` sets it up on Debian or Ubuntu as two systemd services run by their own user `_signal`, with the key, history and signal-cli's data in `/var/lib/signal9500`. Put the repo on the server, then add:

- `dl/signal-cli-<version>.tar.gz`, the Java build from the signal-cli releases. The native build needs a newer CPU (x86-64-v3).
- A Java 25 runtime for Linux in `dl/`, for example Temurin's `OpenJDK25U-jre_x64_linux_hotspot_*.tar.gz`.
- `account.txt` with your number.
- Optionally your existing `bridge/signal_key.txt` and `bridge/signal.db`, so the phone keeps its key and history.

Then run `sudo server/install.sh`. It shows the QR code to link it, starts the services and turns them on at boot. Run it again with newer tarballs in `dl/` to update signal-cli; the link, key and history stay. Logs: `sudo journalctl -u signal-cli -u signal-bridge -f`.

### 3. The phone

Build in `phone\` on a machine with the Series 80 v2.0 SDK:

```
bldmake bldfiles
abld build armi urel
makesis Signal.pkg
```

Install `Signal.SIS`, copy `bridge\signal.ini` to `D:\Signal\signal.ini` (memory card) or `C:\Signal\signal.ini`, start Signal from the Desk and press **Yhdistä**. It asks for an access point.

### The network

The 9500 has to reach the bridge's address:

- **Same network:** the 9500's WLAN only does WEP or no encryption, so it often can't join a modern home network. Putting both the PC and the 9500 on an open hotspot (for example another phone's) works.
- **Over GPRS/EDGE or any network:** forward TCP port 7700 on your router to the PC and use your public address in `signal.ini`. This needs a public IPv4 address, which some providers don't give (CGNAT). In Finland 2G, and with it GPRS/EDGE, is guaranteed until the end of 2029.

## Using it

| Key | |
|---|---|
| Up / Down, Enter | pick a chat and open it (or just start typing) |
| Enter | send |
| Up / Down in a chat | scroll |
| Esc, or Left in an empty edit line | back to the chat list |
| Enter in an empty edit line | open the photos of the chat |
| In a photo: Enter / Up, Down / Left, Right / Esc | whole photo or full width / scroll / previous, next photo / back |

The buttons are **Lähetä** (send), **Keskustelut** (chats), **Yhdistä** (connect again, asks for the access point) and **Sulje** (close).

## Tests

Build the C crypto test with any C89 compiler, then run:

```bash
gcc -std=c89 -I phone tests/crypto_test.c phone/signalcrypto.c -o crypto_test
```

```bash
./crypto_test frames.bin
```

```bash
python tests/crypto_test.py frames.bin
```

```bash
python tests/e2e_test.py
```

The first two check the C code against the RFC 8439 vectors and write frames for the Python side to open. `e2e_test.py` runs the bridge against a fake signal-cli and a fake phone, with no Signal account needed.

## Licence

GNU General Public License v2 or later, see [LICENSE](LICENSE).

Sami Vuori, written together with Claude (Anthropic).

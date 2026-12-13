#!/bin/sh
# cppcheck.sh - syntax-checks the phone app's C++ against the real Series 80
# v2.0 SDK headers with the host g++, before a VM build. Nothing is built for
# the phone; typos, missing members and API mismatches show up.
# The SDK's file names don't match the case of its #include lines (and some use
# backslashes), so it first makes a folder of links named exactly as included.
#
#   SDK=/path/to/epoc32/include sh tools/cppcheck.sh [file.cpp ...]
#   (default SDK: ../S80v2/7.0s/S80_DP2_0_SDK/epoc32/include next to this repo)

TOOLS=$(cd "$(dirname "$0")" && pwd)
PHONE="$TOOLS/../phone"
SDK=${SDK:-"$TOOLS/../../S80v2/7.0s/S80_DP2_0_SDK/epoc32/include"}
[ -d "$SDK" ] || { echo "No SDK headers in $SDK (set SDK=...)"; exit 2; }
SDK=$(cd "$SDK" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
python3 - "$SDK" "$WORK/inc" "$PHONE" <<'EOP'
import os, re, sys
sdk, inc, phone = sys.argv[1:]
files = {}
for d, _, fs in os.walk(sdk):
    for f in fs:
        p = os.path.join(d, f)
        files[os.path.relpath(p, sdk).replace(os.sep, '/').lower()] = p
names = set()
pat = re.compile(rb'#\s*include\s*[<"]([^>"]+)[>"]')
for src in list(files.values()) + [os.path.join(phone, f) for f in os.listdir(phone)]:
    try:
        names.update(m.decode('latin-1') for m in pat.findall(open(src, 'rb').read()))
    except OSError:
        pass
for n in names:
    target = files.get(n.replace('\\', '/').lower())
    link = os.path.join(inc, n)
    if target and not os.path.lexists(link):
        os.makedirs(os.path.dirname(link), exist_ok=True)
        os.symlink(target, link)
EOP
mkdir "$WORK/rsg"
for r in "$PHONE"/*.rss; do : > "$WORK/rsg/$(basename "$r" .rss).rsg"; done
cat > "$WORK/compat.h" <<'EOS'
#define __wchar_t wchar_t
class TCleanupStackItem;
class RDir;
#define __declspec(x)
EOS

cd "$PHONE" || exit 1
[ $# -gt 0 ] && FILES="$*" || FILES=$(ls *.cpp)
fail=0
for f in $FILES; do
    out=$(g++ -fsyntax-only -fpermissive -w -std=gnu++98 -m32 -fshort-wchar \
          -D__CW32__ -D__WINS__ -D__SYMBIAN32__ -D_UNICODE -include "$WORK/compat.h" \
          -I. -I"$WORK/inc" -I"$WORK/rsg" "$f" 2>&1 | grep -E "^[^/: ]+:[0-9]+:[0-9]+: error|fatal error")
    if [ -n "$out" ]; then echo "$out" | head -20; fail=1; else echo "$f: ok"; fi
done
[ $fail = 0 ] && echo "cppcheck: OK" || { echo "cppcheck: ERRORS"; exit 1; }

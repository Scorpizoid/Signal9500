#!/bin/sh
# install.sh - installs the Signal9500 bridge on a Debian/Ubuntu server as two
# systemd services, run by the system user _signal:
#   signal-cli.service     signal-cli daemon, JSON-RPC on 127.0.0.1:7583
#   signal-bridge.service  signal_bridge.py, the phone connects to TCP 7700
#
# Lay it out like this (the repo, plus a dl folder), then: sudo server/install.sh
#   bridge/*.py  server/  account.txt (your number, +358...)
#   dl/signal-cli-<version>.tar.gz   (the JVM build; the native one needs an
#                                     x86-64-v3 CPU)
#   dl/<Java 25 runtime>.tar.gz      (e.g. Temurin 25 JRE for Linux x64)
#   bridge/signal_key.txt, bridge/signal.db  (optional: an earlier key and history)
#
# Run it again with newer tarballs in dl/ to update signal-cli or Java: the
# key, history and the linked account in /var/lib/signal9500 are kept.
set -e
ROOT=$(dirname "$(dirname "$(readlink -f "$0")")")
OPT=/opt/signal9500
VAR=/var/lib/signal9500
CONF=/etc/signal9500.conf
[ "$(id -u)" = 0 ] || { echo "Run it with sudo."; exit 1; }

newest() { ls -1 $1 2>/dev/null | sort -V | tail -n 1; }
CLI_TAR=$(newest "$ROOT/dl/signal-cli-[0-9]*[0-9].tar.gz")
JRE_TAR=$(newest "$ROOT/dl/*jre*.tar.gz")
[ -n "$CLI_TAR" ] || { echo "No dl/signal-cli-<version>.tar.gz"; exit 1; }
[ -n "$JRE_TAR" ] || { echo "No Java 25 runtime (*jre*.tar.gz) in dl/"; exit 1; }

if [ ! -f $CONF ]; then
    ACCOUNT=$(tr -d ' \r\n' < "$ROOT/account.txt" 2>/dev/null || true)
    case "$ACCOUNT" in +[0-9]*) ;; *) echo "Put your Signal number (+358...) in account.txt"; exit 1;; esac
    printf 'ACCOUNT=%s\n' "$ACCOUNT" > $CONF
fi
. $CONF

echo "== Packages"
apt-get install -y python3 python3-qrcode python3-pil >/dev/null

echo "== User _signal and folders"
id _signal >/dev/null 2>&1 || useradd --system --home-dir $VAR --no-create-home --shell /usr/sbin/nologin _signal
install -d -m 755 $OPT $OPT/bridge
install -d -m 700 -o _signal -g _signal $VAR

echo "== signal-cli $(basename "$CLI_TAR") and $(basename "$JRE_TAR")"
systemctl stop signal-bridge signal-cli 2>/dev/null || true
rm -rf $OPT/signal-cli $OPT/jre $OPT/tmp
mkdir $OPT/tmp
tar -xzf "$CLI_TAR" -C $OPT/tmp && mv $OPT/tmp/signal-cli-* $OPT/signal-cli
tar -xzf "$JRE_TAR" -C $OPT/tmp && mv $OPT/tmp/jdk* $OPT/jre
rmdir $OPT/tmp
cat > $OPT/signal-cli.sh <<EOS
#!/bin/sh
# signal-cli with its own Java 25 and data folder
JAVA_HOME=$OPT/jre exec $OPT/signal-cli/bin/signal-cli --config $VAR/signal-cli "\$@"
EOS
chmod 755 $OPT/signal-cli.sh
install -m 644 "$ROOT"/bridge/*.py $OPT/bridge/

echo "== Key and history"
for f in signal_key.txt signal.db; do
    if [ ! -f $VAR/$f ] && [ -f "$ROOT/bridge/$f" ]; then
        install -m 600 -o _signal -g _signal "$ROOT/bridge/$f" $VAR/$f
        echo "   copied $f"
    fi
done
if [ ! -f $VAR/signal_key.txt ]; then
    HOST=$(hostname -I | cut -d' ' -f1)
    runuser -u _signal -- python3 $OPT/bridge/signal_bridge.py --key $VAR/signal_key.txt newkey --host "$HOST"
    echo "   the phone's settings are in $VAR/signal.ini"
fi

echo "== systemd services"
install -m 644 "$ROOT"/server/signal-cli.service "$ROOT"/server/signal-bridge.service /etc/systemd/system/
systemctl daemon-reload

if runuser -u _signal -- $OPT/signal-cli.sh listAccounts 2>/dev/null | grep -q -- "$ACCOUNT"; then
    echo "== $ACCOUNT is already linked"
else
    echo "== Linking to $ACCOUNT: in Signal on your phone, Settings > Linked devices > +, scan this"
    runuser -u _signal -- python3 $OPT/bridge/link.py --signal-cli $OPT/signal-cli.sh --config $VAR/signal-cli --name "Nokia 9500"
fi

systemctl enable --now signal-cli signal-bridge
sleep 5
systemctl --no-pager --lines=0 status signal-cli signal-bridge | grep -E "●|Active"
echo "Logs: journalctl -u signal-cli -u signal-bridge -f"

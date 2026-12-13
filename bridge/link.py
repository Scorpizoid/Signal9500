r"""Links signal-cli to your Signal account as a new device (like Signal Desktop).

Runs "signal-cli link", shows the link as a QR code in the terminal, and waits
until you've scanned it with Signal on your main phone
(Settings > Linked devices > +).

  python link.py [--signal-cli path\to\signal-cli.bat] [--name "Nokia 9500"]
                 [--config signal-cli's data folder]

The QR code needs the qrcode package (pip install qrcode); without it the link
is printed as text and any QR generator will do.
"""

import argparse
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--signal-cli', default='signal-cli')
ap.add_argument('--name', default='Nokia 9500')
ap.add_argument('--config', help="signal-cli's data folder (default: its own)")
args = ap.parse_args()

cmd = [args.signal_cli] + (['--config', args.config] if args.config else [])
proc = subprocess.Popen(cmd + ['link', '-n', args.name],
                        stdout=subprocess.PIPE, text=True, shell=sys.platform == 'win32')
uri = proc.stdout.readline().strip()
if not uri.startswith('sgnl://'):
    sys.exit('signal-cli said: %s' % uri)
try:
    import qrcode
    qr = qrcode.QRCode(border=2)
    qr.add_data(uri)
    qr.print_ascii(invert=True)
except ImportError:
    print('(pip install qrcode to see a QR code here)')
print(uri)
print('\nScan this in Signal on your phone: Settings > Linked devices > +')
for line in proc.stdout:
    print(line.rstrip())
sys.exit(proc.wait())

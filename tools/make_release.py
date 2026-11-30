# make_release.py - packs a Signal9500 release into ..\release\:
#   Signal9500-<version>-src.zip   the source (only files tracked by git, so
#                                  your key, signal.ini, history and logs
#                                  can't end up in it)
#   Signal9500-<version>.zip       Signal.sis + the bridge + start.bat,
#                                  README.md, PROTOCOL.txt, LICENSE: what a
#                                  user needs besides signal-cli and Java
# Signal.sis is built on the VM (see README.md) and put in the repo root.
#
#   py tools/make_release.py [version]      (default 1.0)

import os, subprocess, sys, zipfile

version = sys.argv[1] if len(sys.argv) > 1 else '1.0'
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
out = os.path.join(root, 'release')

tracked = subprocess.run(['git', 'ls-files'], cwd=root, check=True,
                         capture_output=True, text=True).stdout.split('\n')
tracked = sorted(f for f in tracked if f)
if subprocess.run(['git', 'status', '--porcelain', '--untracked-files=no'],
                  cwd=root, capture_output=True, text=True).stdout.strip():
    sys.exit('Uncommitted changes: commit first, so the release matches a commit.')

# the user zip: everything a user runs, not the phone source, tests or docs
USER_DIRS = ('bridge/',)
USER_FILES = {'start.bat', 'README.md', 'PROTOCOL.txt', 'LICENSE', 'tools/signal-cli.bat'}
for f in USER_FILES:
    if f not in tracked:
        sys.exit('%s is not in the repo: the release must carry it' % f)

sis = [f for f in os.listdir(root) if f.lower() == 'signal.sis']
if not sis:
    sys.exit('No Signal.sis in %s: build it on the VM and copy it there.' % root)
sis = os.path.join(root, sis[0])

os.makedirs(out, exist_ok=True)

name = 'Signal9500-%s-src' % version
spath = os.path.join(out, name + '.zip')
with zipfile.ZipFile(spath, 'w', zipfile.ZIP_DEFLATED) as z:
    for f in tracked:
        z.write(os.path.join(root, f), name + '/' + f)
print('%s: %d files, %d KB' % (spath, len(tracked), os.path.getsize(spath) // 1024))

name = 'Signal9500-%s' % version
upath = os.path.join(out, name + '.zip')
user = [f for f in tracked if f in USER_FILES or f.startswith(USER_DIRS)]
with zipfile.ZipFile(upath, 'w', zipfile.ZIP_DEFLATED) as z:
    z.write(sis, name + '/Signal.sis')
    for f in user:
        z.write(os.path.join(root, f), name + '/' + f)
print('%s: Signal.sis (%d KB) + %d files, %d KB' % (
    upath, os.path.getsize(sis) // 1024, len(user), os.path.getsize(upath) // 1024))
for f in user:
    print('  ' + f)

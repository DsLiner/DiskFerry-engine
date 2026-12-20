#!/usr/bin/env python3
"""Independent check with The Sleuth Kit: every expected file must be found by
fls and its icat content must match byte-for-byte; no extra user files."""
import hashlib, os, subprocess, sys
img, offset_sectors, sector, expected = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
prefix = (sys.argv[5].rstrip('/') + '/') if len(sys.argv) > 5 else ''
base = ['-o', offset_sectors, '-b', sector] if sector != '512' else ['-o', offset_sectors]
fs = subprocess.run(['fsstat'] + base + [img], capture_output=True, text=True)
if fs.returncode:
    print('fsstat failed', fs.stderr); sys.exit(1)
out = subprocess.run(['fls', '-r', '-p', '-u'] + base + [img], capture_output=True, text=True)
if out.returncode:
    print('fls failed', out.stderr); sys.exit(1)
seen = {}
for line in out.stdout.splitlines():
    meta, _, path = line.partition('\t')
    kind, inode = meta.split()[0], meta.split()[-1].rstrip(':')
    if prefix:
        if not path.startswith(prefix):
            continue
        path = path[len(prefix):]
    if path.startswith('$') or path.startswith('System Volume'):
        continue
    if ':' in path.split('/')[-1]:      # alternate data streams
        print('unexpected stream', path); sys.exit(1)
    seen[path] = (kind, inode)
exp = {}
for root, dirs, files in os.walk(expected):
    for d in dirs:
        exp[os.path.relpath(os.path.join(root, d), expected)] = 'd'
    for f in files:
        exp[os.path.relpath(os.path.join(root, f), expected)] = 'r'
bad = 0
for p, k in exp.items():
    if p not in seen:
        print('missing in TSK:', p); bad += 1; continue
    if seen[p][0][0] != k and not (k == 'r' and seen[p][0].startswith('r')):
        print('type mismatch', p, seen[p]); bad += 1; continue
    if k == 'r':
        data = subprocess.run(['icat'] + base + [img, seen[p][1].split('-')[0]], capture_output=True).stdout
        with open(os.path.join(expected, p), 'rb') as fh:
            if hashlib.sha256(fh.read()).digest() != hashlib.sha256(data).digest():
                print('content mismatch', p, len(data)); bad += 1
for p in seen:
    if p not in exp:
        print('extra in TSK:', p, seen[p]); bad += 1
print('TSK: %d entries checked, %d problems' % (len(exp), bad))
sys.exit(1 if bad else 0)

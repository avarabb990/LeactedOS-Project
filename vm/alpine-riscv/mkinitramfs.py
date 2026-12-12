#!/usr/bin/env python3
"""Turn an Alpine minirootfs tarball into a gzip'd newc cpio initramfs with a small /init."""
import sys, tarfile, gzip, io, os, time
src, out = sys.argv[1], sys.argv[2]
ino = [1]
def rec(name, mode, data=b'', uid=0, gid=0, nlink=1, mtime=0, major=0, minor=0):
    ino[0] += 1
    n = name.encode() + b'\0'
    h = b'070701' + b''.join(b'%08X' % v for v in (ino[0], mode, uid, gid, nlink, mtime, len(data), 0, 0, major, minor, len(n), 0))
    r = h + n
    r += b'\0' * ((4 - len(r) % 4) % 4)
    r += data
    r += b'\0' * ((4 - len(data) % 4) % 4)
    return r
INIT = b"""#!/bin/sh
export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root TERM=vt100
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev 2>/dev/null
mkdir -p /dev/pts /run /tmp
mount -t tmpfs tmpfs /run
mount -t tmpfs tmpfs /tmp
hostname leacted
echo
echo "LeactedOS Linux VM: Alpine $(cat /etc/alpine-release) ($(uname -m))"
echo "Type 'apk --version' to try the package manager."
echo
exec setsid cttyhack /bin/sh
"""
buf = io.BytesIO()
seen = set()
with tarfile.open(src) as t:
    for m in t:
        name = m.name.lstrip('./')
        if not name or name in seen: continue
        seen.add(name)
        if m.isdir(): mode = 0o040000 | m.mode; data = b''
        elif m.issym(): mode = 0o120000 | m.mode; data = m.linkname.encode()
        elif m.isreg(): mode = 0o100000 | m.mode; data = t.extractfile(m).read()
        elif m.isdev():
            mode = (0o020000 if m.ischr() else 0o060000) | m.mode; data = b''
        elif m.islnk():   # hard link: copy the data of its target
            tgt = t.getmember(m.linkname); mode = 0o100000 | m.mode; data = t.extractfile(tgt).read()
        else: continue
        buf.write(rec(name, mode, data, m.uid, m.gid, 1, int(m.mtime), getattr(m,'devmajor',0), getattr(m,'devminor',0)))
for d in ('proc','sys','dev','run','tmp','root'):
    if d not in seen: buf.write(rec(d, 0o040755))
if 'init' in seen: pass
buf.write(rec('init', 0o100755, INIT))
buf.write(rec('TRAILER!!!', 0))
data = buf.getvalue()
with gzip.GzipFile(out, 'wb', 9, mtime=0) as g: g.write(data)
print(len(data), '->', os.path.getsize(out))

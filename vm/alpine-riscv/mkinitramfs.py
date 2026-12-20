#!/usr/bin/env python3
"""Turn an Alpine minirootfs tarball into a gzip'd newc cpio initramfs with a small /init."""
import sys, tarfile, gzip, io, os, time
args = [a for a in sys.argv[1:] if not a.startswith("--")]
src, out = args[0], args[1]
RAW = "--raw" in sys.argv                                   # write the cpio without gzip (the VM boots faster)
MODDIR = next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--modules=")), None)   # dir with the virtio-net .ko.gz files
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
[ -d /lib/modules/net ] && echo "Network: type  net-up  to switch on the virtual network card (takes a little while)."
echo
echo "LeactedOS Linux VM: Alpine $(cat /etc/alpine-release) ($(uname -m))"
echo "Type 'apk --version' to try the package manager."
echo
exec setsid cttyhack /bin/sh
"""
NETUP = b"""#!/bin/sh
# loads the virtio-net driver and gives eth0 the address the LeactedOS gateway expects
[ -d /lib/modules/net ] || { echo "this VM has no network modules"; exit 1; }
for m in failover net_failover virtio_ring virtio virtio_mmio virtio_net; do insmod /lib/modules/net/$m.ko 2>/dev/null; done
[ -e /sys/class/net/eth0 ] || { echo "no network card found (is the network enabled for this VM?)"; exit 1; }
echo 1 > /proc/sys/net/ipv6/conf/all/disable_ipv6 2>/dev/null
ip link set lo up; ip link set eth0 up
ip addr add 10.0.2.15/24 dev eth0 2>/dev/null; ip route add default via 10.0.2.2 2>/dev/null
echo "nameserver 10.0.2.3" > /etc/resolv.conf
sed -i 's|https://|http://|' /etc/apk/repositories 2>/dev/null
echo "network is up: 10.0.2.15, gateway 10.0.2.2"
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
if MODDIR:
    if 'lib/modules' not in seen: buf.write(rec('lib/modules', 0o040755))
    buf.write(rec('lib/modules/net', 0o040755))
    for m in ('failover', 'net_failover', 'virtio_ring', 'virtio', 'virtio_mmio', 'virtio_net'):
        buf.write(rec('lib/modules/net/' + m + '.ko', 0o100644, gzip.open(os.path.join(MODDIR, m + '.ko.gz')).read()))
    buf.write(rec('usr/sbin/net-up', 0o100755, NETUP))
if 'init' in seen: pass
buf.write(rec('init', 0o100755, INIT))
buf.write(rec('TRAILER!!!', 0))
data = buf.getvalue()
if RAW: open(out, 'wb').write(data)
else:
    with gzip.GzipFile(out, 'wb', 9, mtime=0) as g: g.write(data)
print(len(data), '->', os.path.getsize(out))

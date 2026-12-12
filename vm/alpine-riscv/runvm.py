#!/usr/bin/env python3
"""Run the emulator with a pty-less pipe, timestamp console output, type commands when the prompt appears."""
import subprocess, sys, time, os, select, re
cfg = sys.argv[1]; maxs = int(sys.argv[2]); cmds = sys.argv[3:]
p = subprocess.Popen(['tinyemu/temu', cfg], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
t0 = time.time(); buf = b''; sent = 0; last_cmd_t = 0
os.set_blocking(p.stdout.fileno(), False)
log = open('run.log', 'w')
while time.time() - t0 < maxs and p.poll() is None:
    r, _, _ = select.select([p.stdout], [], [], 0.5)
    if r:
        try: d = os.read(p.stdout.fileno(), 65536)
        except BlockingIOError: d = b''
        if d:
            buf += d
            s = d.decode('latin1').replace('\r', '')
            log.write('[%6.1fs] %s' % (time.time() - t0, s) if s.strip() else s); log.flush()
    if sent < len(cmds) and (b'# ' in buf[-12:]) and time.time() - last_cmd_t > 3:
        time.sleep(0.5)
        p.stdin.write((cmds[sent] + '\n').encode()); p.stdin.flush(); sent += 1; last_cmd_t = time.time(); buf = b''
p.kill()
print('done in %.0fs, sent %d of %d commands' % (time.time() - t0, sent, len(cmds)))

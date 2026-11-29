#!/usr/bin/env python3
"""Makes RSA / ECDSA test vectors (valid and tampered) for tests/crypto_test.c, and checks the hash/PRF files it wrote."""
import hashlib, hmac, os, sys
from cryptography.hazmat.primitives.asymmetric import rsa, ec, padding, utils
from cryptography.hazmat.primitives import hashes, serialization
out = []
H = {1: hashes.SHA256(), 2: hashes.SHA384(), 3: hashes.SHA512()}
HL = {1: hashlib.sha256, 2: hashlib.sha384, 3: hashlib.sha512}
def i2b(i): return i.to_bytes((i.bit_length() + 7) // 8 or 1, "big")
for bits in (2048, 3072, 4096):
    k = rsa.generate_private_key(65537, bits)
    n = k.public_key().public_numbers()
    for kind in (1, 2, 3):
        msg = os.urandom(50)
        sig = k.sign(msg, padding.PKCS1v15(), H[kind])
        h = HL[kind](msg).digest()
        out.append("rsa %d %s %s %s %s 1" % (kind, i2b(n.n).hex(), i2b(n.e).hex(), h.hex(), sig.hex()))
        bad = bytearray(sig); bad[-1] ^= 4
        out.append("rsa %d %s %s %s %s 0" % (kind, i2b(n.n).hex(), i2b(n.e).hex(), h.hex(), bytes(bad).hex()))
        out.append("rsa %d %s %s %s %s 0" % (kind, i2b(n.n).hex(), i2b(n.e).hex(), HL[kind](b"other").digest().hex(), sig.hex()))
for cid, curve in ((2, ec.SECP256R1()), (3, ec.SECP384R1())):
    for _ in range(6):
        k = ec.generate_private_key(curve)
        pn = k.public_key().public_numbers(); L = 32 if cid == 2 else 48
        pub = pn.x.to_bytes(L, "big") + pn.y.to_bytes(L, "big")
        for kind in (1, 2, 3):
            msg = os.urandom(70)
            sig = k.sign(msg, ec.ECDSA(H[kind]))
            r, s = utils.decode_dss_signature(sig)
            h = HL[kind](msg).digest()
            out.append("ec %d %s %s %s %s 1" % (cid, pub.hex(), h.hex(), i2b(r).hex(), i2b(s).hex()))
            out.append("ec %d %s %s %s %s 0" % (cid, pub.hex(), HL[kind](b"x" + msg).digest().hex(), i2b(r).hex(), i2b(s).hex()))
            out.append("ec %d %s %s %s %s 0" % (cid, pub.hex(), h.hex(), i2b(r ^ 1).hex(), i2b(s).hex()))
        badpub = bytearray(pub); badpub[-1] ^= 1
        out.append("ec %d %s %s %s %s 0" % (cid, bytes(badpub).hex(), h.hex(), i2b(r).hex(), i2b(s).hex()))
open("tests/out/vectors.txt", "w").write("\n".join(out) + "\n")
print(len(out), "vectors")
if len(sys.argv) > 1:
    b = bytes(range(256)) * 4
    assert open("tests/out/v_sha256_1000").read() == hashlib.sha256(bytes(i & 255 for i in range(1000))).hexdigest()
    assert open("tests/out/v_sha512_1000").read() == hashlib.sha512(bytes(i & 255 for i in range(1000))).hexdigest()
    def prf(sec, label, seed, n):
        a = label + seed; o = b""
        a = hmac.new(sec, a, "sha256").digest()
        while len(o) < n:
            o += hmac.new(sec, a + label + seed, "sha256").digest(); a = hmac.new(sec, a, "sha256").digest()
        return o[:n]
    assert open("tests/out/v_prf").read() == prf(b"secret", b"label", b"seed", 100).hex()
    print("python cross-checks OK")

# ---- vectors for the freestanding 32-bit build (tests/crypto32.c): a subset + ECDH
import random
random.seed(7)
lines = [l for l in out if l.startswith("rsa 2048") or True]
pick = [l for i, l in enumerate(out) if i % 5 == 0] + [l for l in out if l.startswith("ec ")][:40]
extra = []
for cid, curve, L in ((2, ec.SECP256R1(), 32), (3, ec.SECP384R1(), 48)):
    for _ in range(3):
        a = ec.generate_private_key(curve); b = ec.generate_private_key(curve)
        ap = a.private_numbers().private_value; bp = b.public_key().public_numbers(); ap_pub = a.public_key().public_numbers()
        shared = a.exchange(ec.ECDH(), b.public_key())
        extra.append("ecdh %d %s %s %s %s" % (cid, ap.to_bytes(L, "big").hex(), (bp.x.to_bytes(L, "big") + bp.y.to_bytes(L, "big")).hex(), shared.hex(), (ap_pub.x.to_bytes(L, "big") + ap_pub.y.to_bytes(L, "big")).hex()))
body = "\n".join(pick + extra)
open("tests/out/vec32.h", "w").write("static const char vecs[] =\n" + "".join('"%s\\n"\n' % l for l in (pick + extra)) + ";\n")
print("vec32.h:", len(pick + extra), "lines")

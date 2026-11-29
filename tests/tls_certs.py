#!/usr/bin/env python3
"""Makes test certificate chains in tests/out/tls/ for tests/tls_interop.sh"""
import datetime, os, ipaddress
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa, ec
D = "tests/out/tls"; os.makedirs(D, exist_ok=True)
now = datetime.datetime.now(datetime.timezone.utc)
def key(kind):
    if kind == "rsa2048": return rsa.generate_private_key(65537, 2048)
    if kind == "rsa4096": return rsa.generate_private_key(65537, 4096)
    if kind == "p256": return ec.generate_private_key(ec.SECP256R1())
    if kind == "p384": return ec.generate_private_key(ec.SECP384R1())
def name(cn): return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])
def make(subj, k, issuer_name, issuer_key, h, ca, sans=None, days=(-1, 365)):
    b = (x509.CertificateBuilder().subject_name(name(subj)).issuer_name(issuer_name).public_key(k.public_key())
         .serial_number(x509.random_serial_number())
         .not_valid_before(now + datetime.timedelta(days=days[0])).not_valid_after(now + datetime.timedelta(days=days[1]))
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if sans: b = b.add_extension(x509.SubjectAlternativeName(sans), critical=False)
    return b.sign(issuer_key, h)
def pem(c): return c.public_bytes(serialization.Encoding.PEM)
def der(c): return c.public_bytes(serialization.Encoding.DER)
def keypem(k): return k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())
SANS = [x509.DNSName("localhost"), x509.DNSName("*.wild.test"), x509.IPAddress(ipaddress.ip_address("127.0.0.1"))]
def scenario(tag, rootk, rooth, intk, inth, leafk, leafh, sans=SANS, days=(-1, 365), root=None):
    rk = key(rootk); rn = name("Test Root " + tag)
    rc = make("Test Root " + tag, rk, rn, rk, rooth, True)
    ik = key(intk); ic = make("Test Intermediate " + tag, ik, rn, rk, inth, True) if True else None
    lk = key(leafk); lc = make("leaf " + tag, lk, ic.subject, ik, leafh, False, sans, days)
    open(f"{D}/{tag}.root.der", "wb").write(der(rc))
    open(f"{D}/{tag}.leaf.pem", "wb").write(pem(lc)); open(f"{D}/{tag}.chain.pem", "wb").write(pem(ic))
    open(f"{D}/{tag}.key", "wb").write(keypem(lk))
    open(f"{D}/{tag}.chainroot.pem", "wb").write(pem(ic) + pem(rc))
    return rc
S, H3, H4 = hashes.SHA256(), hashes.SHA384(), hashes.SHA512()
scenario("rsa", "rsa2048", S, "rsa2048", S, "rsa2048", S)
scenario("ec", "p256", S, "p256", S, "p256", S)
scenario("mixed", "rsa4096", H3, "p384", H3, "p256", S)
scenario("mixed2", "p384", H3, "rsa2048", H4, "rsa2048", H3)
scenario("expired", "rsa2048", S, "rsa2048", S, "rsa2048", S, days=(-400, -10))
scenario("wronghost", "rsa2048", S, "rsa2048", S, "rsa2048", S, sans=[x509.DNSName("other.example")])
scenario("untrusted", "rsa2048", S, "rsa2048", S, "rsa2048", S)
os.replace(f"{D}/rsa.root.der", f"{D}/rsa.root.der")
open(f"{D}/mid.bin", "wb").write(bytes((i * 13 + (i >> 7)) & 255 for i in range(100000)))
open(f"{D}/big.bin", "wb").write(bytes((i * 7 + (i >> 8)) & 255 for i in range(300000)))
print("certs ok")

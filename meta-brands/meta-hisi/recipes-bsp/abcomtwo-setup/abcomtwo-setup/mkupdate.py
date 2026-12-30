#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Signed update.zip for the Android recovery of the AB-COM Two.

  mkupdate.py build OUT.zip [FILE=NAME ...] --binary UPDATE-BINARY --cert CERT.pem --key KEY
  mkupdate.py verify FILE.zip --cert CERT.pem | --keys res/keys

The signature is the one of signapk ("whole file", SHA-1 and RSA with e=3): a
PKCS#7 block in the comment of the ZIP file. verify() follows verifier.cpp of
Android 8.0. It does not use the certificate in the package, but the one of --cert
or the keys of the recovery.
"""
import argparse
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

BINARY = "META-INF/com/google/android/update-binary"
# The recovery checks files of these names against the signatures of the vendor.
RESERVED = {"fastboot.img", "bootargs.img", "boot.img", "recovery.img", "trustedcore.img", "compatibility.zip"}
EOCD = b"PK\x05\x06"
SHA1_INFO = bytes.fromhex("3021300906052b0e03021a05000414")


def build(out, binary, cert, key, files):
    entries = [(BINARY, Path(binary).read_bytes(), 0o755)]
    for item in files:
        source, name = item.split("=", 1)
        if Path(name).name in RESERVED:
            raise SystemExit(f"{name}: the recovery uses this name itself")
        entries.append((name, Path(source).read_bytes(), 0o644))
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data, mode in entries:
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.external_attr = mode << 16
            # the program reads the images directly from the package
            info.compress_type = zipfile.ZIP_STORED if name.endswith(".img") else zipfile.ZIP_DEFLATED
            archive.writestr(info, data)
    data = Path(out).read_bytes()
    assert data[-22:-18] == EOCD and data[-2:] == b"\0\0"
    with tempfile.TemporaryDirectory() as work:
        signed = Path(work, "signed")
        signed.write_bytes(data[:-2])  # everything before the length of the comment
        pem = Path(work, "key.pem")
        form = "PEM" if Path(key).read_bytes().startswith(b"-----") else "DER"
        subprocess.run(["openssl", "pkcs8" if form == "DER" else "pkey", "-in", key, "-out", pem]
                       + (["-inform", "DER", "-nocrypt"] if form == "DER" else []), check=True)
        block = subprocess.run(["openssl", "smime", "-sign", "-binary", "-noattr", "-md", "sha1", "-outform", "DER",
                                "-signer", cert, "-inkey", pem, "-in", signed], check=True, capture_output=True).stdout
    message = b"signed by SignApk\0"
    size = len(message) + len(block) + 6
    comment = message + block + struct.pack("<HHH", len(block) + 6, 0xFFFF, size)
    if EOCD in comment:
        raise SystemExit("The signature happens to contain the mark of a ZIP file, please change the package")
    Path(out).write_bytes(data[:-2] + struct.pack("<H", size) + comment)


def load_keys(path):
    """res/keys: [v2 ]{64,0xN0INV,{n...},{rr...}}, little-endian words; v1 is e=3 with SHA-1."""
    keys = []
    for version, words in re.findall(r"(v\d )?\{(\d+,0x[0-9a-f]+,\{[\d,]+\},\{[\d,]+\})\}", Path(path).read_text()):
        n = [int(x) for x in re.findall(r"\{([\d,]+)\}", words)[0].split(",")]
        keys.append((version.strip() or "v1", sum(x << 32 * i for i, x in enumerate(n))))
    return keys


def load_cert(path):
    text = subprocess.run(["openssl", "x509", "-in", path, "-noout", "-modulus"], check=True, capture_output=True,
                          text=True).stdout
    return [("v1", int(text.strip().partition("=")[2], 16))]


def der(data, at):
    tag, size, at = data[at], data[at + 1], at + 2
    if size & 0x80:
        count = size & 0x7F
        size, at = int.from_bytes(data[at:at + count], "big"), at + count
    return tag, at, at + size


def signature_of(block):
    """read_pkcs7() of the recovery: the octet string at the end of the first SignerInfo."""
    _, at, _ = der(block, 0)
    _, _, at = der(block, at)               # contentType
    _, at, _ = der(block, at)               # [0]
    _, at, _ = der(block, at)               # SignedData
    for _ in range(3):
        _, _, at = der(block, at)           # version, digestAlgorithms, contentInfo
    while der(block, at)[0] in (0xA0, 0xA1):
        _, _, at = der(block, at)           # certificates, crls
    _, at, _ = der(block, at)               # signerInfos
    _, at, _ = der(block, at)
    for _ in range(4):
        _, _, at = der(block, at)           # version, issuer, digestAlgorithm, encryptionAlgorithm
    tag, start, end = der(block, at)
    assert tag == 4
    return block[start:end]


def verify(path, keys):
    data = Path(path).read_bytes()
    start, marker, size = struct.unpack("<HHH", data[-6:])
    if marker != 0xFFFF:
        return "wrong footer"
    eocd = data[-(size + 22):]
    if eocd[:4] != EOCD or EOCD in eocd[4:]:
        return "the length of the comment does not fit"
    digest = hashlib.sha1(data[:-(size + 2)]).digest()
    value = signature_of(data[-start:-6])
    for number, (version, n) in enumerate(keys):
        length = (n.bit_length() + 7) // 8
        wanted = b"\0\1" + b"\xff" * (length - 3 - 35) + b"\0" + SHA1_INFO + digest
        if version == "v1" and len(value) == length and pow(int.from_bytes(value, "big"), 3, n).to_bytes(length, "big") == wanted:
            return f"valid, key {number} ({version})"
    return "no key for this signature"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    command = commands.add_parser("build")
    command.add_argument("out")
    command.add_argument("--binary", required=True)
    command.add_argument("--cert", required=True)
    command.add_argument("--key", required=True)
    command.add_argument("files", nargs="*", metavar="FILE=NAME")
    command = commands.add_parser("verify")
    command.add_argument("zip")
    source = command.add_mutually_exclusive_group(required=True)
    source.add_argument("--cert")
    source.add_argument("--keys")
    args = parser.parse_args()
    if args.command == "build":
        build(args.out, args.binary, args.cert, args.key, args.files)
        return 0
    result = verify(args.zip, load_cert(args.cert) if args.cert else load_keys(args.keys))
    print(f"{args.zip}: {result}")
    return 0 if result.startswith("valid") else 1


if __name__ == "__main__":
    sys.exit(main())

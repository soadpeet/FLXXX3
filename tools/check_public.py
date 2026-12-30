#!/usr/bin/env python3
# AI disclaimer: this file was written autonomously by an AI agent (Claude).
"""Says whether a build of FLXXX3 contains the weights of Keysh (CC BY-NC-SA 4.0).

Usage: check_public.py [--private] <FLXXX3.exe | FLXXX3.apk | folder of the program> ...
Without --private it fails if the weights are in one of the files (a version for others must
not have them), with --private if they are missing.
"""
import os
import re
import sys
import zipfile

WEIGHTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "res", "keymodel", "keysh.bin")


# The entry of a file in the resources of Qt: length of the name, hash, name in UTF-16 big
# endian. (The name alone is also in the program code, with and without the weights.)
def entry(name):
    return re.compile(len(name).to_bytes(2, "big") + b".{4}" + re.escape(name.encode("utf-16-be")), re.S)


def has_keysh(data):
    if entry("keysh.bin").search(data):
        return True
    # The weights themselves (this computer has them): pieces from all over the file.
    if not os.path.isfile(WEIGHTS):
        return False
    with open(WEIGHTS, "rb") as f:
        weights = f.read()
    step = len(weights) // 16
    return any(weights[i:i + 64] in data for i in range(step, len(weights) - 64, step))


def contents(path):
    if os.path.isdir(path):
        names = [n for _d, _s, files in os.walk(path) for n in files]
        with open(os.path.join(path, "FLXXX3.exe"), "rb") as f:
            return f.read(), any("keysh" in n.lower() for n in names)
    if zipfile.is_zipfile(path) and path.endswith(".apk"):
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            data = b"".join(z.read(n) for n in names if "libmixxx" in n)
            return data, any("keysh" in n.lower() for n in names)
    with open(path, "rb") as f:
        return f.read(), False


def main():
    private = "--private" in sys.argv
    bad = False
    for path in [a for a in sys.argv[1:] if a != "--private"]:
        data, named = contents(path)
        if not entry("own.bin").search(data):
            sys.exit(path + ": no key model at all found, the check does not work on this file")
        has = has_keysh(data) or named
        print(path + ": " + ("WITH Keysh (private)" if has else "without Keysh (public)"))
        bad = bad or has != private
    if bad:
        sys.exit("not the wanted kind of build")


main()

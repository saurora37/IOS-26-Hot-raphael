#!/usr/bin/env python3
"""Append extra boot-args to an already packed SWEETXNU shim image (the one
produced by pack_sweetxnu.py).

usage: make_shim.py <packed_shim.img> <out_shim.img> [arg1 arg2 ...]
example: make_shim.py shim-packed.img shim-raphael.img sweetpanelh=2340

Why: the 1024-byte cmdline lives in the shim header right after the string
"sweetfb_noconsole"; the template leaves zero padding after the existing
cmdline, so we can append " key=value" strings there without rebuilding.
"""
import sys, hashlib

def add_bootargs(img: bytes, args) -> bytes:
    img = bytearray(img)
    i = img.find(b'sweetfb_noconsole')
    if i < 0:
        raise SystemExit('sweetfb_noconsole not found in image')
    j = img.find(b'\0', i)
    add = (' ' + ' '.join(args)).encode() + b'\0'
    if img[j:j + len(add)] != b'\0' * len(add):
        raise SystemExit('no zero padding left in cmdline')
    img[j:j + len(add)] = add
    return bytes(img)

if __name__ == '__main__':
    if len(sys.argv) < 4:
        print('usage: make_shim.py <packed_shim.img> <out_shim.img> [arg1 arg2 ...]'); sys.exit(2)
    out = add_bootargs(open(sys.argv[1], 'rb').read(), sys.argv[3:])
    open(sys.argv[2], 'wb').write(out)
    print(f'wrote {sys.argv[2]} size={len(out)} md5={hashlib.md5(out).hexdigest()}')

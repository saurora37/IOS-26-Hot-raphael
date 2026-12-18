#!/usr/bin/env python3
"""Pack a raw XNU Mach-O kernel into an existing Android boot v1 shim image's SWEETXNU ramdisk."""
import struct, sys, hashlib, os

def align(v, a=16): return (v + a - 1) & ~(a - 1)

def parse_macho(k):
    magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags = struct.unpack_from('<7I', k, 0)
    if magic != 0xfeedfacf: raise ValueError(f'not Mach-O 64: {magic:#x}')
    segs = []; entry = None; off = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<2I', k, off)
        if cmd == 0x19:  # LC_SEGMENT_64
            name = k[off+8:off+24].split(b'\0')[0].decode('ascii', 'replace')
            vmaddr, vmsize, fileoff, filesize, maxprot, initprot, nsects, sflags = struct.unpack_from('<4Q4I', k, off+24)
            if filesize:
                segs.append(dict(name=name, vmaddr=vmaddr, vmsize=vmsize, fileoff=fileoff, filesize=filesize,
                                 data=k[fileoff:fileoff+filesize]))
        elif cmd in (4, 5):  # LC_THREAD / LC_UNIXTHREAD
            # flavor, count then arm_thread_state64 x[29], fp, lr, sp, pc, cpsr
            vals = struct.unpack_from('<34Q', k, off+16)
            entry = vals[32]
        off += cmdsize
    if entry is None: raise ValueError('no thread state/entry in kernel')
    return segs, entry

def build_ramdisk(template_img, kernel, verbose=True):
    ksize = struct.unpack_from('<I', template_img, 8)[0]
    rsize = struct.unpack_from('<I', template_img, 16)[0]
    ps = struct.unpack_from('<I', template_img, 36)[0]
    assert ps == 4096, ps
    ram_off = ps + align(ksize, ps)
    ram = template_img[ram_off:ram_off+rsize]
    assert ram[:8] == b'SWEETXNU'
    ver, nsegs_old = struct.unpack_from('<II', ram, 8)
    assert ver == 2
    old_hdr_size = 0x448 + nsegs_old*32
    tail_off, tail_sz, tail_va = struct.unpack_from('<3Q', ram, 0x20)
    tail = ram[tail_off:tail_off+tail_sz]
    const = bytearray(ram[:0x448])  # magic..cmdline/consts, 0x48..0x448 is cmdline[1024]

    segs, entry = parse_macho(kernel)
    n = len(segs)
    hdr_size = 0x448 + n*32
    cur = hdr_size
    desc = bytearray()
    out = bytearray(const)
    # fixed header scalar fields
    struct.pack_into('<I', out, 0x0c, n)
    struct.pack_into('<Q', out, 0x18, entry)
    tm = max(s['vmaddr'] + s['vmsize'] for s in segs)
    cur_off = hdr_size
    for i, s in enumerate(segs):
        if i: cur_off = align(cur_off, 16)
        s['stored_off'] = cur_off
        desc += struct.pack('<4Q', s['vmaddr'], s['vmsize'], cur_off, s['filesize'])
        cur_off += s['filesize']
    tail_offset = align(cur_off, 16)
    out += desc
    assert len(out) == hdr_size
    # segment payloads with 16-byte alignment (first at hdr_size)
    for i, s in enumerate(segs):
        if len(out) < s['stored_off']: out += b'\0' * (s['stored_off'] - len(out))
        out += s['data']
    if len(out) < tail_offset: out += b'\0' * (tail_offset - len(out))
    out += tail
    # update variable header fields now that offsets known
    struct.pack_into('<Q', out, 0x20, tail_offset)
    struct.pack_into('<Q', out, 0x28, len(tail))
    struct.pack_into('<Q', out, 0x30, tm)
    if verbose:
        print(f'kernel segs={n} entry={entry:#x} tail_off={tail_offset:#x} tail_sz={tail_sz:#x} tail_va={tm:#x} ramdisk_len={len(out):#x} ({len(out)} B)')
        for s in segs:
            print(f"  {s['name']:16s} vm={s['vmaddr']:#x} vmsz={s['vmsize']:#x} off={s['stored_off']:#x} fsz={s['filesize']:#x}")
    return bytes(out), segs, entry

def build_shim(template_img, kernel):
    new_ram, segs, entry = build_ramdisk(template_img, kernel)
    ps = 4096
    ksize = struct.unpack_from('<I', template_img, 8)[0]
    kblob = template_img[ps:ps+ksize]
    ram_final = new_ram
    hdr = bytearray(template_img[:ps])
    # keep existing id (known-flashable); only update exact ramdisk size
    struct.pack_into('<I', hdr, 16, len(ram_final))
    img = bytes(hdr) + kblob + b'\0' * (align(ksize, ps) - ksize) + ram_final
    total_pad = align(len(img), ps) - len(img)
    img += b'\0' * total_pad
    return img, len(new_ram), total_pad

if __name__ == '__main__':
    if len(sys.argv) < 4:
        print('usage: pack_sweetxnu.py <template_shim.img> <kernel.bin> <out_shim.img>'); sys.exit(2)
    tpl = open(sys.argv[1], 'rb').read(); k = open(sys.argv[2], 'rb').read()
    img, raw_len, pad_len = build_shim(tpl, k)
    open(sys.argv[3], 'wb').write(img)
    print(f'wrote {sys.argv[3]} size={len(img)} ({len(img):#x}) md5={hashlib.md5(img).hexdigest()} kernel={len(k)} md5={hashlib.md5(k).hexdigest()}')

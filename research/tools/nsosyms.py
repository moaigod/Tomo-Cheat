"""Print exported (defined) dynamic symbols of an NSO: nsosyms.py file.nso [filter]"""
import struct, sys, lz4.block

def load(src):
    d = open(src, 'rb').read()
    flags = struct.unpack_from('<I', d, 0xC)[0]
    segs = [struct.unpack_from('<III', d, o) for o in (0x10, 0x20, 0x30)]
    cs = struct.unpack_from('<III', d, 0x60)
    img = bytearray(segs[2][1] + segs[2][2])
    for i, ((fo, mo, sz), c) in enumerate(zip(segs, cs)):
        raw = d[fo:fo + c]
        if flags & (1 << i):
            raw = lz4.block.decompress(raw, uncompressed_size=sz)
        img[mo:mo + sz] = raw
    ro = segs[1][1]
    dynstr_off, dynstr_sz = struct.unpack_from('<II', d, 0x90)
    dynsym_off, dynsym_sz = struct.unpack_from('<II', d, 0x98)
    strs = img[ro + dynstr_off: ro + dynstr_off + dynstr_sz]
    out = []
    for i in range(dynsym_sz // 24):
        name, info, other, shndx, value, size = struct.unpack_from('<IBBHQQ', img, ro + dynsym_off + i * 24)
        n = strs[name:strs.find(b'\0', name)].decode()
        out.append((n, shndx, value))
    return out

if __name__ == '__main__':
    syms = load(sys.argv[1])
    f = sys.argv[2] if len(sys.argv) > 2 else None
    defined = [s for s in syms if s[1] != 0]
    print('defined', len(defined), 'undefined', len(syms) - len(defined), file=sys.stderr)
    for n, sh, v in defined:
        if not f or f in n:
            print(hex(v), n)

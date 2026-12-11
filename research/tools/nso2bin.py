"""Decompress a Switch NSO into a flat memory image (base 0)."""
import struct, sys, lz4.block

def main(src, dst):
    d = open(src, 'rb').read()
    assert d[:4] == b'NSO0'
    flags = struct.unpack_from('<I', d, 0xC)[0]
    segs = []
    for i, off in enumerate((0x10, 0x20, 0x30)):
        foff, moff, size = struct.unpack_from('<III', d, off)
        segs.append((foff, moff, size))
    bss = struct.unpack_from('<I', d, 0x3C)[0]
    csizes = struct.unpack_from('<III', d, 0x60)
    total = segs[2][1] + segs[2][2]
    img = bytearray(total)
    for i, ((foff, moff, size), cs) in enumerate(zip(segs, csizes)):
        raw = d[foff:foff + cs]
        if flags & (1 << i):
            raw = lz4.block.decompress(raw, uncompressed_size=size)
        assert len(raw) == size
        img[moff:moff + size] = raw
    open(dst, 'wb').write(img)
    names = ('text', 'rodata', 'data')
    for n, (foff, moff, size) in zip(names, segs):
        print(f'{n:7s} 0x{moff:08x}-0x{moff+size:08x}')
    print(f'bss     size 0x{bss:x}')
    print('build id', d[0x40:0x60].hex())

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])

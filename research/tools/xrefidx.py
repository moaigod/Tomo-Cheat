"""Build ADRP+ADD / ADRP+LDR/STR xref index for a flat AArch64 image (base 0).
Writes xrefs.npz with arrays: target (u64), pc (u64), kind (u8: 0=add,1=ldr/str)."""
import sys
import numpy as np

TEXT_END = 0x025ce6a0

def main(path, out):
    img = open(path, 'rb').read()
    w = np.frombuffer(img[:TEXT_END], dtype='<u4').astype(np.uint64)
    n = len(w)
    pcs = np.arange(n, dtype=np.uint64) * 4
    is_adrp = (w & 0x9f000000) == 0x90000000
    idx = np.nonzero(is_adrp)[0]
    aw = w[idx]
    immlo = (aw >> 29) & 3
    immhi = (aw >> 5) & 0x7ffff
    imm = (immhi << 2) | immlo
    imm = imm.astype(np.int64)
    imm = np.where(imm & (1 << 20), imm - (1 << 21), imm)
    page = ((pcs[idx].astype(np.int64) & ~0xfff) + (imm << 12)).astype(np.uint64)
    rd = (aw & 31)
    T, P, K = [], [], []
    for d in range(1, 9):
        j = idx + d
        ok = j < n
        j2, i2, pg, r = j[ok], idx[ok], page[ok], rd[ok]
        nw = w[j2]
        rn = (nw >> 5) & 31
        # ADD (immediate) 64-bit: 1 0 0 100010 sh imm12 Rn Rd  -> mask 0xff800000 == 0x91000000
        add = ((nw & 0xff800000) == 0x91000000) & (rn == r)
        sh = (nw >> 22) & 1
        aimm = ((nw >> 10) & 0xfff) << (sh * 12)
        T.append(pg[add] + aimm[add]); P.append(pcs[j2[add]]); K.append(np.zeros(add.sum(), np.uint8))
        # LDR/STR unsigned offset: size 111 V 01 opc imm12 Rn Rt  mask 0x3b000000 == 0x39000000
        ls = ((nw & 0x3b000000) == 0x39000000) & (rn == r)
        size = (nw >> 30) & 3
        v = (nw >> 26) & 1
        opc = (nw >> 22) & 3
        scale = np.where((v == 1) & (opc >= 2), 4, size)
        limm = ((nw >> 10) & 0xfff) << scale
        T.append(pg[ls] + limm[ls]); P.append(pcs[j2[ls]]); K.append(np.ones(ls.sum(), np.uint8))
    t = np.concatenate(T); p = np.concatenate(P); k = np.concatenate(K)
    o = np.argsort(t, kind='stable')
    np.savez(out, target=t[o], pc=p[o], kind=k[o])
    print('adrp', len(idx), 'xrefs', len(t))

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])

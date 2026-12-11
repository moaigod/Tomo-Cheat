"""Find AArch64 MOVZ/MOVK pairs (32-bit regs or 64-bit) that build given 32-bit constants,
plus raw 4-byte occurrences in rodata/data. Usage: findconst.py main.bin HEX [HEX...]"""
import struct, sys
import numpy as np

TEXT_END = 0x025ce6a0
RO_START = 0x025cf000

def main(path, consts):
    img = open(path, 'rb').read()
    words = np.frombuffer(img[:TEXT_END - TEXT_END % 4], dtype='<u4')
    # MOVZ: sf x 10100101 hw imm16 Rd  -> mask 0x7f800000 == 0x52800000
    # MOVK: sf 11 100101 hw imm16 Rd   -> mask 0x7f800000 == 0x72800000
    op = words & 0x7f800000
    hw = (words >> 21) & 3
    imm = (words >> 5) & 0xffff
    rd = words & 31
    movz = np.nonzero(op == 0x52800000)[0]
    for c in consts:
        lo, hi = c & 0xffff, c >> 16
        hits = []
        cand = movz[(imm[movz] == lo) & (hw[movz] == 0)]
        for i in cand:
            r = rd[i]
            for j in range(i + 1, min(i + 8, len(words))):
                if op[j] == 0x72800000 and rd[j] == r and hw[j] == 1 and imm[j] == hi:
                    hits.append(int(i) * 4)
                    break
        # also hi-first ordering: MOVZ hw=1 then MOVK hw=0
        cand2 = movz[(imm[movz] == hi) & (hw[movz] == 1)]
        for i in cand2:
            r = rd[i]
            for j in range(i + 1, min(i + 8, len(words))):
                if op[j] == 0x72800000 and rd[j] == r and hw[j] == 0 and imm[j] == lo:
                    hits.append(int(i) * 4)
                    break
        raw = []
        needle = struct.pack('<I', c)
        p = img.find(needle, RO_START)
        while p != -1 and len(raw) < 20:
            raw.append(p)
            p = img.find(needle, p + 1)
        print(f'0x{c:08x}: code {[hex(h) for h in sorted(hits)]}  data {[hex(x) for x in raw]}')

if __name__ == '__main__':
    main(sys.argv[1], [int(x, 16) for x in sys.argv[2:]])

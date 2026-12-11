"""Query helpers: find string addresses, xrefs to them, and enclosing function starts.
Usage:
  q.py str <exact string>          -> address(es) of NUL-terminated string
  q.py x <hexaddr>                 -> code xrefs to address
  q.py xs <exact string>           -> xrefs to string (with enclosing func guess)
  q.py fn <hexaddr>                -> guess function start (scan back for prologue)
"""
import os, sys, re
import numpy as np

IMG = open(os.environ.get('LTD_MAIN', 'main.bin'), 'rb').read()
X = np.load(os.environ.get('LTD_XREFS', 'xrefs.npz'))
TEXT_END = 0x025ce6a0


def find_str(s):
    b = s.encode() + b'\0'
    out, p = [], IMG.find(b, TEXT_END)
    while p != -1:
        if IMG[p - 1] == 0:
            out.append(p)
        p = IMG.find(b, p + 1)
    return out


def xrefs(a):
    t = X['target']
    lo = np.searchsorted(t, a, 'left'); hi = np.searchsorted(t, a, 'right')
    return [int(v) for v in X['pc'][lo:hi]]


def u32(a):
    return int.from_bytes(IMG[a:a + 4], 'little')


def func_start(pc):
    """Walk back to find likely function start: instruction after a RET/B or a known prologue."""
    a = pc
    for _ in range(20000):
        a -= 4
        w = u32(a)
        # stp x29, x30, [sp, #-N]! or sub sp, sp, #N  or  pacibsp
        if w == 0xd65f03c0 or (w & 0xfc000000) == 0x14000000:  # ret or b
            nxt = a + 4
            while u32(nxt) == 0xd503201f:  # nop padding
                nxt += 4
            return nxt
    return None


if __name__ == '__main__':
    cmd, arg = sys.argv[1], ' '.join(sys.argv[2:])
    if cmd == 'str':
        print([hex(a) for a in find_str(arg)])
    elif cmd == 'x':
        for p in xrefs(int(arg, 16)):
            print(hex(p), 'fn', hex(func_start(p) or 0))
    elif cmd == 'xs':
        for a in find_str(arg):
            print('str', hex(a))
            for p in xrefs(a):
                print('  ', hex(p), 'fn', hex(func_start(p) or 0))
    elif cmd == 'fn':
        print(hex(func_start(int(arg, 16))))

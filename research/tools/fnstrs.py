"""List strings referenced in [start, start+len) : fnstrs.py <hexstart> [hexlen]"""
import os, sys, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from q import X, IMG
s=int(sys.argv[1],16); n=int(sys.argv[2],16) if len(sys.argv)>2 else 0x400
pc=X['pc']; t=X['target']
m=(pc>=s)&(pc<s+n)
for p,a in sorted(zip(pc[m],t[m])):
    a=int(a)
    if 0x25cf000<=a<0x301a478:
        e=IMG.find(b'\0',a); txt=IMG[a:e]
        if 2<len(txt)<120 and all(32<=c<127 for c in txt):
            print(hex(int(p)), txt.decode())
            continue
    print(hex(int(p)), '->', hex(a))

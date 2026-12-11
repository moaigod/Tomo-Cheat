"""callers.py <hexaddr> : find BL/B to address"""
import os, sys, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from q import IMG, func_start
TEXT_END=0x025ce6a0
w=np.frombuffer(IMG[:TEXT_END],dtype='<u4').astype(np.int64)
pcs=np.arange(len(w))*4
isbl=((w>>26)==0x25)|((w>>26)==0x05)
imm=w&0x3ffffff; imm=np.where(imm&(1<<25),imm-(1<<26),imm)
dst=pcs+imm*4
for a in sys.argv[1:]:
    a=int(a,16); hits=pcs[isbl&(dst==a)]
    print(hex(a), len(hits))
    for h in hits[:40]: print('  ',hex(int(h)),'fn',hex(func_start(int(h)) or 0))

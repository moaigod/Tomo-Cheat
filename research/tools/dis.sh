#!/bin/sh
# dis.sh <hexaddr> [ninstr]  -> disassemble from address
r2 -q -2 -a arm -b 64 -e asm.bytes=false -e asm.comments=false -e scr.color=0 -c "pd ${2:-80} @ $1" "${LTD_MAIN:-main.bin}"

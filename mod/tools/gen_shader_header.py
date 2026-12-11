"""Embed the precompiled ImGui NVN shader (romfs/ShaderData/imgui.bin) as a C header.
Usage: gen_shader_header.py <imgui.bin> <out.h>"""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, 'rb').read()
with open(dst, 'w') as o:
    o.write('#pragma once\n#include <stddef.h>\n')
    o.write('alignas(0x100) static const unsigned char imgui_bin[] = {')
    o.write(','.join(str(b) for b in data))
    o.write('};\nstatic const size_t imgui_bin_size = sizeof(imgui_bin);\n')

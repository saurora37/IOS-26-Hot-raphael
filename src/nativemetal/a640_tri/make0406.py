#!/usr/bin/env python3
# Stage 17 (0406): A640 GMEM LOAD/STORE resolve bin geometry fixed-offset diagnostics cs85-cs88.
import hashlib, re
src_path = '/home/user/nmwork/kpatch/post0405_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0406_sweet_gpu.c'
ibs_path = '/home/user/nmwork/a640_pm4/out/kernel_ibs_0406.txt'
src = open(src_path, encoding='utf-8').read()
old = '#define A640_SMOKE_FDST5_OFF	0x1CD0000ULL\n'
assert old in src
new = old + '''#define A640_SMOKE_S17_SRC0_OFF	0x1D00000ULL
#define A640_SMOKE_S17_DST0_OFF	0x1D04000ULL
#define A640_SMOKE_S17_SRC1_OFF	0x1D08000ULL
#define A640_SMOKE_S17_DST1_OFF	0x1D0C000ULL
#define A640_SMOKE_S17_SRC2_OFF	0x1D10000ULL
#define A640_SMOKE_S17_DST2_OFF	0x1D14000ULL
#define A640_SMOKE_S17_SRC3_OFF	0x1D18000ULL
#define A640_SMOKE_S17_DST3_OFF	0x1D1C000ULL
'''
src = src.replace(old, new, 1)
lines = open(ibs_path, encoding='utf-8').read().splitlines()
first = next(i for i, l in enumerate(lines) if l.startswith('static const uint32_t '))
arrays = '\n'.join(lines[first:]) + '\n'
anchor = '\nstatic void\na640_smoke_run(void)\n'
assert anchor in src
src = src.replace(anchor, '\n' + arrays + anchor, 1)
start = src.index('\t\t/* ---- 0405: Stage 16 cs81')
end = src.index('\n\n\t}\n}\n\nstatic void\ngpu_thread', start)
block = open('/home/user/nmwork/kpatch/stage17_block.c', encoding='utf-8').read()
src = src[:start] + block + src[end:]
open(out_path, 'w', encoding='utf-8').write(src)
print('post0406 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

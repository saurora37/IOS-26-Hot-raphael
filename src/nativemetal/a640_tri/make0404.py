#!/usr/bin/env python3
# Stage 15 (0404): A640 GMEM load/store diagnostic matrix cs77-cs80.
import hashlib, re
src_path = '/home/user/nmwork/kpatch/post0403_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0404_sweet_gpu.c'
ibs_path = '/home/user/nmwork/a640_pm4/out/kernel_ibs_0404.txt'
src = open(src_path, encoding='utf-8').read()
old = '#define A640_SMOKE_IB_OFF\t0x1C30000ULL\n'
assert old in src
new = old + '''#define A640_SMOKE_FSRC1_OFF	0x1C40000ULL
#define A640_SMOKE_FDST1_OFF	0x1C50000ULL
#define A640_SMOKE_FSRC2_OFF	0x1C60000ULL
#define A640_SMOKE_FDST2_OFF	0x1C70000ULL
#define A640_SMOKE_FDST3_OFF	0x1C80000ULL
'''
src = src.replace(old, new, 1)
arrays = open(ibs_path, encoding='utf-8').read()
arrays = '\n'.join(arrays.splitlines()[1:]) + '\n'
m = re.search(r'static const uint32_t a640_gmem_load_store_ib\[\] = \{.*?\n\};\n', src, re.S)
assert m
src = src[:m.start()] + arrays + src[m.end():]
start = src.index('\t\t/* ---- 0403: Stage 14 cs77')
end = src.index('\n\n\t}\n}\n\nstatic void\ngpu_thread', start)
block = open('/home/user/nmwork/kpatch/stage15_block.c', encoding='utf-8').read()
src = src[:start] + block + src[end:]
open(out_path, 'w', encoding='utf-8').write(src)
print('post0404 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

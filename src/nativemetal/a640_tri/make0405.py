#!/usr/bin/env python3
# Stage 16 (0405): A640 GMEM LOAD/STORE resolve BINW/BINH diagnostics cs81-cs84.
import hashlib, re
src_path = '/home/user/nmwork/kpatch/post0404_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0405_sweet_gpu.c'
ibs_path = '/home/user/nmwork/a640_pm4/out/kernel_ibs_0405.txt'
src = open(src_path, encoding='utf-8').read()
old = '#define A640_SMOKE_FDST3_OFF	0x1C80000ULL\n'
assert old in src
new = old + '''#define A640_SMOKE_FSRC3_OFF	0x1C90000ULL
#define A640_SMOKE_FSRC4_OFF	0x1CA0000ULL
#define A640_SMOKE_FDST4_OFF	0x1CB0000ULL
#define A640_SMOKE_FSRC5_OFF	0x1CC0000ULL
#define A640_SMOKE_FDST5_OFF	0x1CD0000ULL
'''
src = src.replace(old, new, 1)
arrays = open(ibs_path, encoding='utf-8').read()
arrays = '\n'.join(arrays.splitlines()[1:]) + '\n'
# Replace the Stage 15 four-array block with the Stage 16 seven-array block
# (same first 3 routines updated to emit explicit RB_RESOLVE_CNTL_3=0).
m = re.search(r'static const uint32_t a640_gmem_load_store_ib\[\] = \{.*?static const uint32_t a640_gmem_clear_store_o4000_ib\[\] = \{.*?\n\};\n', src, re.S)
assert m
src = src[:m.start()] + arrays + src[m.end():]
start = src.index('\t\t/* ---- 0404: Stage 15 cs77')
end = src.index('\n\n\t}\n}\n\nstatic void\ngpu_thread', start)
block = open('/home/user/nmwork/kpatch/stage16_block.c', encoding='utf-8').read()
src = src[:start] + block + src[end:]
open(out_path, 'w', encoding='utf-8').write(src)
print('post0405 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

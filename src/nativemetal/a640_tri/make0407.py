#!/usr/bin/env python3
# Stage 18 (0407): A640 GMEM render-to-texture triangle smoke cs89.
import hashlib
src_path='/home/user/nmwork/kpatch/post0406_sweet_gpu.c'
out_path='/home/user/nmwork/kpatch/post0407_sweet_gpu.c'
ibs_path='/home/user/nmwork/a640_pm4/out/kernel_ibs_0407.txt'
src=open(src_path,encoding='utf-8').read()
old='#define A640_SMOKE_S17_DST3_OFF	0x1D1C000ULL\n'
assert old in src
new=old+'''#define A640_SMOKE_S18_SRC_OFF	0x1D20000ULL
#define A640_SMOKE_S18_DST_OFF	0x1D24000ULL
'''
src=src.replace(old,new,1)
lines=open(ibs_path,encoding='utf-8').read().splitlines()
first=next(i for i,l in enumerate(lines) if l.startswith('static const uint32_t '))
arrays='\n'.join(lines[first:])+'\n'
anchor='\nstatic void\na640_smoke_run(void)\n'
assert anchor in src
src=src.replace(anchor,'\n'+arrays+anchor,1)
block17=open('/home/user/nmwork/repo_sync/src/nativemetal/a640_tri/stage17_block.c',encoding='utf-8').read()
assert block17 in src
block18=open('/home/user/nmwork/kpatch/stage18_block.c',encoding='utf-8').read()
src=src.replace(block17,block17+'\n'+block18,1)
open(out_path,'w',encoding='utf-8').write(src)
print('post0407 bytes',len(src.encode()),hashlib.sha256(src.encode()).hexdigest())

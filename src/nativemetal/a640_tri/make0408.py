#!/usr/bin/env python3
# Stage 19 (0408): A640 GMEM 4x MSAA render-to-texture triangle smoke cs90.
import hashlib
src_path='/home/user/nmwork/kpatch/post0407_sweet_gpu.c'
out_path='/home/user/nmwork/kpatch/post0408_sweet_gpu.c'
ibs_path='/home/user/nmwork/a640_pm4/out/kernel_ibs_0408.txt'
src=open(src_path,encoding='utf-8').read()
old='#define A640_SMOKE_S18_DST_OFF\t0x1D24000ULL\n'
assert old in src
new=old+'#define A640_SMOKE_S19_DST_OFF\t0x1D28000ULL\n'
src=src.replace(old,new,1)
lines=open(ibs_path,encoding='utf-8').read().splitlines()
first=next(i for i,l in enumerate(lines) if l.startswith('static const uint32_t '))
arrays='\n'.join(lines[first:])+'\n'
anchor='\nstatic void\na640_smoke_run(void)\n'
assert anchor in src
src=src.replace(anchor,'\n'+arrays+anchor,1)
block18=open('/home/user/nmwork/repo_sync/src/nativemetal/a640_tri/stage18_block.c',encoding='utf-8').read()
assert block18 in src
block19=open('/home/user/nmwork/kpatch/stage19_block.c',encoding='utf-8').read()
src=src.replace(block18,block18+'\n'+block19,1)
open(out_path,'w',encoding='utf-8').write(src)
print('post0408 bytes',len(src.encode()),hashlib.sha256(src.encode()).hexdigest())

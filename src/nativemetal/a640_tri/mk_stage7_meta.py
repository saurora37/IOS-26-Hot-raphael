# -*- coding: utf-8 -*-
import re, os, struct
base='/home/user/nmwork/a640_tri'
items=[('ib4u','e7a','nm_ib_e7a',1,1),('ib4v','e7b','nm_ib_e7b',1,1),('ib4w','e7c','nm_ib_e7c',1,1),('ib4x','e7d','nm_ib_e7d',1,1)]
for tag,src,name,tex,samp in items:
    pfx='A640_'+tag.upper()
    out=open(os.path.join(base,name+'_gen_out.txt')).read()
    m=re.search(r'refl2 sizedwords=(\d+) binary_bytes=(\d+) constlen_vec4s=(\d+) instrlen=(\d+) max_full_reg=(-?\d+) max_half_reg=(-?\d+) .*?branchstack=(\d+) shared=(\d+)', out)
    assert m, out[:500]
    sizedwords,binary_bytes,constlen,instrlen,maxreg,maxhalf,branchstack,shared=m.groups()
    im=re.search(r'imm_words=(\d+):([^\n]*)', out)
    imm_n=int(im.group(1)); imm_vals=[int(x,16) for x in re.findall(r'0x[0-9a-fA-F]+', im.group(2))]
    assert len(imm_vals)==imm_n
    data=open(os.path.join(base,name+'.ir3'),'rb').read()
    assert len(data)==int(binary_bytes), (name,len(data),binary_bytes)
    words=list(struct.unpack('<%dI'%(len(data)//4), data))
    h=[]
    h.append('/* generated from %s.ir3 (Stage 7) */'%name)
    h.append('#pragma once\n#include <stdint.h>')
    h.append('#define %s_BIN_DWORDS %du'%(pfx,len(words)))
    h.append('static const uint32_t a640_%s_bin[] = {'%tag)
    for i in range(0,len(words),8):
        h.append('    '+','.join('0x%08xu'%w for w in words[i:i+8])+',')
    h.append('};')
    h.append('#define %s_INSTRLEN %du'%(pfx,int(instrlen)))
    h.append('#define %s_CONSTLEN %du'%(pfx,int(constlen)))
    h.append('#define %s_MAX_REG %d'%(pfx,int(maxreg)))
    h.append('#define %s_MAX_HALF_REG %d'%(pfx,int(maxhalf)))
    h.append('#define %s_BRANCHSTACK %du'%(pfx,int(branchstack)))
    h.append('#define %s_EARLY_PREAMBLE 0'%pfx)
    h.append('#define %s_MERGEDREGS 1'%pfx)
    h.append('#define %s_DOUBLE_THREADSIZE 1'%pfx)
    h.append('#define %s_SHARED_SIZE 4352u'%pfx)
    h.append('#define %s_LOCAL_ID_REGID 0x00u'%pfx)
    h.append('#define %s_WGID_REGID 0xfcu'%pfx)
    h.append('#define %s_NUAV 1u'%pfx)
    h.append('#define %s_NUM_SAMP 0'%pfx)
    h.append('#define %s_BINDLESS_TEX %d'%(pfx,tex))
    h.append('#define %s_BINDLESS_SAMP %d'%(pfx,samp))
    h.append('#define %s_BINDLESS_IBO 1'%pfx)
    h.append('#define %s_BINDLESS_UBO 0'%pfx)
    h.append('#define %s_IMM_BASE_VEC4 0u'%pfx)
    h.append('#define %s_IMM_COUNT %du'%(pfx,len(imm_vals)))
    h.append('static const uint32_t a640_%s_imm[] = {%s};'%(tag,','.join('0x%08xu'%v for v in imm_vals) if imm_vals else '0u'))
    open(os.path.join(base,'a640_%s_meta.h'%tag),'w').write('\n'.join(h)+'\n')
    print(tag,'words',len(words),'constlen',constlen,'instrlen',instrlen,'maxreg',maxreg,'imm',imm_vals)

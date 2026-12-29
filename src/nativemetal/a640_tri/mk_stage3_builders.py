# -*- coding: utf-8 -*-
import re, os
base='/home/user/nmwork/a640_tri'
c_tpl=open(os.path.join(base,'ib4c.cpp')).read()
f_tpl=open(os.path.join(base,'ib4f.cpp')).read()

def common_replace(s, oldtag, newtag):
    s=s.replace('a640_'+oldtag+'_meta.h', 'a640_'+newtag+'_meta.h')
    s=s.replace('a640_'+oldtag+'_ib_data.h', 'a640_'+newtag+'_ib_data.h')
    s=s.replace('/home/user/nmwork/a640_tri/'+oldtag+'.ib', '/home/user/nmwork/a640_tri/'+newtag+'.ib')
    s=s.replace(oldtag.upper(), newtag.upper())
    s=s.replace(oldtag, newtag)
    s=s.replace('0x1C88000ull','0x1C98000ull')
    s=s.replace('0x1C90000ull','0x1CA0000ull')
    s=s.replace('0x1C91000ull','0x1CA1000ull')
    s=s.replace('0x1C92000ull','0x1CA2000ull')
    return s

def replace_desc(s, desc_code):
    start=s.index('    uint32_t desc[32 * 16] = {0};')
    end=s.index('    FILE *h = fopen(', start)
    return s[:start]+desc_code+s[end:]

def out_p2():
    return '''    // slot 2: 16x16x1 RGBA32F 2D output texture descriptor
    uint32_t *p2 = &desc[2 * 16];
    p2[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p2[1] = A6XX_TEX_MEMOBJ_1_WIDTH(16) | A6XX_TEX_MEMOBJ_1_HEIGHT(16);
    p2[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(256) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p2[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p2[4] = (uint32_t)IBX_OUT_IOVA;
    p2[5] = (uint32_t)(IBX_OUT_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p2[6] = 0;
'''

# ib4g: trilinear mip, sampler word0 0x0006092b, word1 0x00040000; 8x8 RGBA32F mips1
desc_g = '''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler linear mag/min + MIPFILTER_LINEAR_NEAR (bit0), clamp; max_lod=4.0, far-linear bit clear (mipmap on)
    desc[0] = 0x0006092bu;
    desc[1] = 0x00040000u;
    // slot 1: 8x8 RGBA32F 2D input with 2 mip levels (level1 4x4 at +1024)
    uint32_t *p1 = &desc[1 * 16];
    p1[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(1);
    p1[1] = A6XX_TEX_MEMOBJ_1_WIDTH(8) | A6XX_TEX_MEMOBJ_1_HEIGHT(8);
    p1[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(128) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p1[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p1[4] = (uint32_t)IBX_IN_IOVA;
    p1[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p1[6] = 0;
''' + out_p2()

# ib4j: compare depth EQUAL, sampler word0 nearest clamp 0x00060920, word1 max_lod 4.0 | COMPARE_FUNC(EQUAL=2)<<1 = 0x00040004
desc_j = '''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler nearest/clamp + COMPARE_FUNC(EQUAL=2) at word1 bits1..3, max_lod=4.0
    desc[0] = 0x00060920u;
    desc[1] = 0x00040004u;
    // slot 1: 8x8 FMT6_32_FLOAT depth texture (Z32_FLOAT), pitch=64 bytes (linear pitch must be 64B aligned; rows padded 8 floats)
    uint32_t *p1 = &desc[1 * 16];
    p1[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p1[1] = A6XX_TEX_MEMOBJ_1_WIDTH(8) | A6XX_TEX_MEMOBJ_1_HEIGHT(8);
    p1[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(64) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p1[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p1[4] = (uint32_t)IBX_IN_IOVA;
    p1[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p1[6] = 0;
''' + out_p2()

# ib4h / ib4i: single FMT6_32_FLOAT SSBO slot0, 256 x f32 = 1024B
desc_ssbo = '''    uint32_t desc[32 * 16] = {0};
    // slot 0: FMT6_32_FLOAT bindless SSBO (ldib/stib/atomic untyped word path), 1024 bytes = 256 x f32
    uint32_t *d = &desc[0 * 16];
    d[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
           A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
           A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_FLOAT) |
           A6XX_TEX_MEMOBJ_0_MIPLVLS(0) |
           A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
           A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W);
    d[1] = A6XX_TEX_MEMOBJ_1_WIDTH(256u) | A6XX_TEX_MEMOBJ_1_HEIGHT(0u);
    d[2] = A6XX_TEX_MEMOBJ_2_STRUCTSIZETEXELS(1) |
           A6XX_TEX_MEMOBJ_2_STARTOFFSETTEXELS(0) |
           A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_BUFFER);
    d[4] = (uint32_t)IBX_IN_IOVA;
    d[5] = (uint32_t)(IBX_IN_IOVA >> 32);
'''

for newtag, oldtag, tpl, desc in [
    ('ib4g','ib4c',c_tpl,desc_g),
    ('ib4h','ib4f',f_tpl,desc_ssbo),
    ('ib4i','ib4f',f_tpl,desc_ssbo),
    ('ib4j','ib4c',c_tpl,desc_j),
]:
    s = common_replace(tpl, oldtag, newtag)
    s = replace_desc(s, desc)
    # adjust printf for SSBO builders where desc[16..] etc zero fine; keep format
    open(os.path.join(base,newtag+'.cpp'),'w').write(s)
    print('wrote', newtag+'.cpp')

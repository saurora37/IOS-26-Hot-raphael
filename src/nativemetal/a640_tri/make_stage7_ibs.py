# -*- coding: utf-8 -*-
import os
base='/home/user/nmwork/a640_tri'

def make_from_q(tag):
    s=open(os.path.join(base,'ib4q.cpp')).read()
    s=s.replace('ib4q',tag).replace('IB4Q',tag.upper().replace('IB','IB'))
    # replace meta include already a640_<tag>_meta.h due replace
    open(os.path.join(base,tag+'.cpp'),'w').write(s)
    b=open(os.path.join(base,'build_ib4q.sh')).read().replace('ib4q',tag)
    open(os.path.join(base,'build_'+tag+'.sh'),'w').write(b)
    os.chmod(os.path.join(base,'build_'+tag+'.sh'),0o755)

def make_from_s(tag, desc_block, printf_args):
    s=open(os.path.join(base,'ib4s.cpp')).read()
    s=s.replace('a640_ib4s_meta.h','a640_%s_meta.h'%tag)
    s=s.replace('A640_IB4S','A640_'+tag.upper()).replace('ib4s',tag)
    start=s.index('    uint32_t desc[32 * 16] = {0};')
    end=s.index('    FILE *h = fopen(', start)
    s=s[:start]+desc_block+s[end:]
    # update final printf descriptor indices? keep printf but it accesses desc[0],desc[1],desc[16]... valid
    open(os.path.join(base,tag+'.cpp'),'w').write(s)
    b=open(os.path.join(base,'build_ib4s.sh')).read().replace('ib4s',tag)
    open(os.path.join(base,'build_'+tag+'.sh'),'w').write(b)
    os.chmod(os.path.join(base,'build_'+tag+'.sh'),0o755)

# ib4u: Selected compare samplers (slot0 GREATER, slot1 LESS, slot2 depth, slot3 out)
desc_u = '''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler nearest/clamp + compare GREATER (word1 bits1..3=4 -> 0x8), max_lod=4.0
    desc[0] = 0x00060920u;
    desc[1] = 0x00040008u;
    // slot 1: bindless sampler nearest/clamp + compare LESS (func=1 -> 0x2), max_lod=4.0
    desc[1 * 16] = 0x00060920u;
    desc[1 * 16 + 1] = 0x00040002u;
    // slot 2: 8x8 FMT6_32_FLOAT depth texture (pitch 64 B, rows padded 8 floats)
    uint32_t *p2 = &desc[2 * 16];
    p2[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p2[1] = A6XX_TEX_MEMOBJ_1_WIDTH(8) | A6XX_TEX_MEMOBJ_1_HEIGHT(8);
    p2[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(64) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p2[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p2[4] = (uint32_t)IBX_IN_IOVA;
    p2[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p2[6] = 0;
    // slot 3: 16x16x1 RGBA32F 2D output texture descriptor
    uint32_t *p3 = &desc[3 * 16];
    p3[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p3[1] = A6XX_TEX_MEMOBJ_1_WIDTH(16) | A6XX_TEX_MEMOBJ_1_HEIGHT(16);
    p3[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(256) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p3[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p3[4] = (uint32_t)IBX_OUT_IOVA;
    p3[5] = (uint32_t)(IBX_OUT_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p3[6] = 0;
'''
make_from_s('ib4u', desc_u, None)

# ib4v: compare-depth 2d array slice=1 (slot0 sampler GREATER, slot1 depth 8x8x2 FMT6_32_FLOAT pitch64 DEPTH2, slot2 out)
desc_v = '''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler nearest/clamp + compare GREATER (func=4 -> 0x8), max_lod=4.0
    desc[0] = 0x00060920u;
    desc[1] = 0x00040008u;
    // slot 1: 8x8x2 FMT6_32_FLOAT depth 2D array (layer pitch 4096, pitch 64 B)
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
    p1[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(2);
    p1[6] = 0;
    // slot 2: 16x16x1 RGBA32F 2D output texture descriptor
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
make_from_s('ib4v', desc_v, None)

# ib4w (dynamic LOD) and ib4x (gradient) reuse ib4q descriptor layout (slot0 sampler, slot1 2-level mip, slot2 out)
make_from_q('ib4w')
make_from_q('ib4x')
print('wrote ib4u ib4v ib4w ib4x + build scripts')

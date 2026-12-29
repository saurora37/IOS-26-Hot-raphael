# -*- coding: utf-8 -*-
import os, re
base='/home/user/nmwork/a640_tri'
tpl=open(os.path.join(base,'ib3_e3a.cpp')).read()

# Stage 2b shared pool offsets
tpl=tpl.replace('IBX_IN_OFF     = 0x1C80000ull','IBX_IN_OFF     = 0x1C88000ull')
tpl=tpl.replace('IBX_OUT_OFF    = 0x1C82000ull','IBX_OUT_OFF    = 0x1C90000ull')
tpl=tpl.replace('IBX_DESC_OFF   = 0x1C83000ull','IBX_DESC_OFF   = 0x1C91000ull')
tpl=tpl.replace('IBX_BIN_OFF    = 0x1C84000ull','IBX_BIN_OFF    = 0x1C92000ull')
assert '0x1C88000ull' in tpl and '0x1C91000ull' in tpl

def emit_desc_code(desc_expr, out_arr):
    return desc_expr

cube_desc = r'''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler (nearest, clamp, max_lod=4.0)
    desc[0] = 0x00060920u;
    desc[1] = 0x00000040u;
    // slot 1: 8x8 RGBA32F cube map (TYPE=CUBE, DEPTH=1, layer pitch 4096, 6 faces)
    uint32_t *p1 = &desc[1 * 16];
    p1[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p1[1] = A6XX_TEX_MEMOBJ_1_WIDTH(8) | A6XX_TEX_MEMOBJ_1_HEIGHT(8);
    p1[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(128) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_CUBE);
    p1[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p1[4] = (uint32_t)IBX_IN_IOVA;
    p1[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p1[6] = 0;
    // slot 2: 16x16x1 RGBA32F 2D output texture descriptor
    uint32_t *p2 = &desc[2 * 16];
    for (int i = 0; i < 16; i++) p2[i] = p1[i];
    p2[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(256) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p2[4] = (uint32_t)IBX_OUT_IOVA;
    p2[5] = (uint32_t)(IBX_OUT_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
'''

wrap_desc = r'''    uint32_t desc[32 * 16] = {0};
    // slot 0: bindless sampler, nearest, WRAP S/T/R = REPEAT (bits 5..13 clear), max_lod=4.0
    desc[0] = 0x00060000u;
    desc[1] = 0x00000040u;
    // slot 1: 8x8 RGBA32F 2D input texture descriptor
    uint32_t *p1 = &desc[1 * 16];
    p1[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
            A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
            A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
            A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
            A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
            A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
            A6XX_TEX_MEMOBJ_0_MIPLVLS(0);
    p1[1] = A6XX_TEX_MEMOBJ_1_WIDTH(8) | A6XX_TEX_MEMOBJ_1_HEIGHT(8);
    p1[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
            A6XX_TEX_MEMOBJ_2_PITCH(128) |
            A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p1[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
    p1[4] = (uint32_t)IBX_IN_IOVA;
    p1[5] = (uint32_t)(IBX_IN_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    p1[6] = 0;
    // slot 2: 16x16x1 RGBA32F 2D output texture descriptor
    uint32_t *p2 = &desc[2 * 16];
    for (int i = 0; i < 16; i++) p2[i] = p1[i];
    p2[4] = (uint32_t)IBX_OUT_IOVA;
    p2[5] = (uint32_t)(IBX_OUT_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    uint32_t desc_mir[32 * 16];
    memcpy(desc_mir, desc, sizeof(desc));
    // mirror-repeat: WRAP S/T/R = MIRROR_REPEAT(2): (2<<5)|(2<<8)|(2<<11) = 0x1240
    desc_mir[0] = 0x00061240u;
'''

buf_desc = r'''    uint32_t desc[32 * 16] = {0};
    // slot 0: FMT6_16_UINT bindless SSBO (TP isam.v path), 1024 bytes = 512 x u16 elements
    auto fill_ssbo = [&](int slot, uint64_t iova) {
        uint32_t *d = &desc[slot * 16];
        d[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
               A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
               A6XX_TEX_MEMOBJ_0_FMT(FMT6_16_UINT) |
               A6XX_TEX_MEMOBJ_0_MIPLVLS(0) |
               A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
               A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W);
        d[1] = A6XX_TEX_MEMOBJ_1_WIDTH(512u) | A6XX_TEX_MEMOBJ_1_HEIGHT(0u);
        d[2] = A6XX_TEX_MEMOBJ_2_STRUCTSIZETEXELS(1) |
               A6XX_TEX_MEMOBJ_2_STARTOFFSETTEXELS(0) |
               A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_BUFFER);
        d[4] = (uint32_t)iova;
        d[5] = (uint32_t)(iova >> 32);
    };
    fill_ssbo(0, IBX_IN_IOVA);
    fill_ssbo(1, IBX_IN_IOVA + 0x400ull);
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

def make(tag, src_name, desc_code, extra_emit=''):
    t=tpl.replace('ib3a', tag).replace('IB3A', tag.upper())
    t=t.replace('ib3_e3a.cpp', tag+'.cpp')  # not present in source
    # replace desc block
    a=t.index('    uint32_t desc[32 * 16] = {0};')
    b=t.index('    FILE *h = fopen(', a)
    t=t[:a]+desc_code+t[b:]
    # output file paths
    t=t.replace('fopen("/home/user/nmwork/a640_tri/'+tag+'.ib", "w")','fopen("/home/user/nmwork/a640_tri/'+tag+'.ib", "w")')
    # insert extra emit before fclose(h)
    if extra_emit:
        idx=t.rindex('    fclose(h);')
        t=t[:idx]+extra_emit+t[idx:]
    open(os.path.join(base,tag+'.cpp'),'w').write(t)

make('ib4c','ib4_cube',cube_desc)
mir_emit = r'''    fprintf(h, "static const uint32_t a640_ib4e_desc_mirror[] = {\n");
    for (int i = 0; i < 512; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", desc_mir[i]);
        if (i % 8 == 7 || i == 511) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
'''
make('ib4e','ib4_wrap',wrap_desc,mir_emit)
make('ib4f','ib4_buf',buf_desc)
print('generated ib4c/ib4e/ib4f builders')

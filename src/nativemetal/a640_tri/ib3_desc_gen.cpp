// Stage 2a descriptor generator: sample_texture_2d LOD / 2d_array / 3d / Selected sampler.
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"

static constexpr uint64_t POOL = 0x10000000ull;
static constexpr uint64_t IN_OFF = 0x1C80000ull, OUT_OFF = 0x1C82000ull;
static constexpr uint64_t IN_IOVA = POOL + IN_OFF, OUT_IOVA = POOL + OUT_OFF;

static void tex2d(uint32_t *p, uint64_t addr, uint32_t w, uint32_t h, uint32_t pitch,
                  enum a6xx_tex_type type, uint32_t depth, uint32_t mips, uint32_t layer = 4096)
{
    p[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
           A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
           A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
           A6XX_TEX_MEMOBJ_0_FMT(FMT6_32_32_32_32_FLOAT) |
           A6XX_TEX_MEMOBJ_0_SWAP(WZYX) |
           A6XX_TEX_MEMOBJ_0_MIPLVLS(mips);
    p[1] = A6XX_TEX_MEMOBJ_1_WIDTH(w) | A6XX_TEX_MEMOBJ_1_HEIGHT(h);
    p[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) | A6XX_TEX_MEMOBJ_2_PITCH(pitch) |
           A6XX_TEX_MEMOBJ_2_TYPE(type);
    p[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(layer);
    p[4] = (uint32_t)addr;
    p[5] = (uint32_t)(addr >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(depth);
    p[6] = 0;
}
static void fill(uint32_t d[512], uint32_t s0, uint32_t s1) {
    memset(d, 0, 512 * 4);
    d[0] = s0; d[1] = s1;
}
static void out16(uint32_t *p) { tex2d(p, OUT_IOVA, 16, 16, 256, A6XX_TEX_2D, 1, 0); }
static void emit(FILE *h, const char *name, const uint32_t d[512]) {
    fprintf(h, "static const uint32_t %s[] = {\n", name);
    for (int i = 0; i < 512; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", d[i]);
        if (i % 8 == 7 || i == 511) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
}
int main() {
    uint32_t dl[512], da[512], d3[512], ds[512];
    // cs26: 8x8 RGBA32F with 2 mip levels; sampler max_lod=4, mipfilter disabled(far)=0, nearest/clamp
    fill(dl, 0x00060920u, A6XX_TEX_SAMP_1_MAX_LOD(4.0f));
    tex2d(&dl[1*16], IN_IOVA, 8, 8, 128, A6XX_TEX_2D, 1, 1, 4096);
    out16(&dl[2*16]);
    // cs27: 8x8x2 RGBA32F 2D array, layer1 at +4096
    fill(da, 0x00060920u, 0x00000040u);
    tex2d(&da[1*16], IN_IOVA, 8, 8, 128, A6XX_TEX_2D, 2, 0, 4096);
    out16(&da[2*16]);
    // cs28: 8x8x2 RGBA32F 3D volume, z1 slice at +4096
    fill(d3, 0x00060920u, 0x00000040u);
    tex2d(&d3[1*16], IN_IOVA, 8, 8, 128, A6XX_TEX_3D, 2, 0, 4096);
    out16(&d3[2*16]);
    // cs29: Selected sampler, slot0 nearest, slot1 linear, slot2 8x8 in, slot3 16x16 out
    fill(ds, 0x00060920u, 0x00000040u);
    ds[1*16] = 0x0006092au; ds[1*16+1] = 0x00000040u;
    tex2d(&ds[2*16], IN_IOVA, 8, 8, 128, A6XX_TEX_2D, 1, 0, 4096);
    out16(&ds[3*16]);
    FILE *h = fopen("a640_ib3_data.h", "w");
    fprintf(h, "#pragma once\n#include <stdint.h>\n/* Stage 2a descriptors: IN=0x1c80000 OUT=0x1c82000. */\n");
    emit(h, "a640_ib3z_desc_lod", dl);
    emit(h, "a640_ib3a_desc_array", da);
    emit(h, "a640_ib3b_desc_3d", d3);
    emit(h, "a640_ib3c_desc_selsamp", ds);
    fclose(h);
    printf("lod  s0=%08x,%08x s1=%08x,%08x,%08x,%08x,%08x,%08x\n", dl[0],dl[1], dl[16],dl[17],dl[18],dl[19],dl[20],dl[21]);
    printf("arr  s0=%08x,%08x s1=%08x,%08x,%08x,%08x,%08x,%08x\n", da[0],da[1], da[16],da[17],da[18],da[19],da[20],da[21]);
    printf("3d   s0=%08x,%08x s1=%08x,%08x,%08x,%08x,%08x,%08x\n", d3[0],d3[1], d3[16],d3[17],d3[18],d3[19],d3[20],d3[21]);
    printf("sel  s0=%08x,%08x s1=%08x,%08x s2=%08x,%08x,%08x,%08x,%08x\n", ds[0],ds[1],ds[16],ds[17],ds[32],ds[33],ds[34],ds[36],ds[37]);
    return 0;
}

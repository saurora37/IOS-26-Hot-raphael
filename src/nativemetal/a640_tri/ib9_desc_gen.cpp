// Stage 9 descriptor generator: sampler sRGB decode, border color, swizzle.
// e2y: sample_texture_2d nearest clamp 8x8 in -> 16x16 RGBA32F out.
// e6b: sample_texture_2d nearest + const offset (1,0), 8x8 -> 16x16.
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;

static constexpr uint64_t E2Y_IN_OFF = 0x1c6c000ull;
static constexpr uint64_t E2Y_OUT_OFF = 0x1c6d000ull;
static constexpr uint64_t IB5_IN_OFF = 0x1c98000ull;
static constexpr uint64_t IB5_OUT_OFF = 0x1ca0000ull;

static void set_slot(uint32_t *desc, int slot, uint64_t addr, uint32_t w, uint32_t h,
                     uint32_t pitch, uint32_t array_pitch, uint32_t depth,
                     enum a6xx_format fmt, bool srgb,
                     enum a6xx_tex_swiz sx, enum a6xx_tex_swiz sy, enum a6xx_tex_swiz sz, enum a6xx_tex_swiz sw)
{
    uint32_t *p = &desc[slot * 16];
    p[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
           (srgb ? A6XX_TEX_MEMOBJ_0_SRGB : 0u) |
           A6XX_TEX_MEMOBJ_0_SWIZ_X(sx) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Y(sy) |
           A6XX_TEX_MEMOBJ_0_SWIZ_Z(sz) |
           A6XX_TEX_MEMOBJ_0_SWIZ_W(sw) |
           A6XX_TEX_MEMOBJ_0_FMT(fmt) |
           A6XX_TEX_MEMOBJ_0_SWAP(WZYX);
    p[1] = A6XX_TEX_MEMOBJ_1_WIDTH(w) | A6XX_TEX_MEMOBJ_1_HEIGHT(h);
    p[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
           A6XX_TEX_MEMOBJ_2_PITCH(pitch) |
           A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    p[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(array_pitch);
    p[4] = (uint32_t)addr;
    p[5] = (uint32_t)(addr >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(depth);
    p[6] = 0;
}

static void fill_e2y(uint32_t desc[512], uint32_t samp0, uint32_t samp1, uint32_t samp2,
                     bool in_srgb, bool in_swz_rev)
{
    std::memset(desc, 0, 512 * sizeof(uint32_t));
    desc[0] = samp0;
    desc[1] = samp1;
    desc[2] = samp2;
    if (in_srgb) {
        set_slot(desc, 1, POOL_IOVA_BASE + E2Y_IN_OFF, 8, 8, 64, 4096, 1,
                 FMT6_8_8_8_8_UNORM, true, A6XX_TEX_X, A6XX_TEX_Y, A6XX_TEX_Z, A6XX_TEX_W);
    } else if (in_swz_rev) {
        set_slot(desc, 1, POOL_IOVA_BASE + E2Y_IN_OFF, 8, 8, 128, 4096, 1,
                 FMT6_32_32_32_32_FLOAT, false, A6XX_TEX_W, A6XX_TEX_Z, A6XX_TEX_Y, A6XX_TEX_X);
    } else {
        set_slot(desc, 1, POOL_IOVA_BASE + E2Y_IN_OFF, 8, 8, 128, 4096, 1,
                 FMT6_32_32_32_32_FLOAT, false, A6XX_TEX_X, A6XX_TEX_Y, A6XX_TEX_Z, A6XX_TEX_W);
    }
    set_slot(desc, 2, POOL_IOVA_BASE + E2Y_OUT_OFF, 16, 16, 256, 4096, 1,
             FMT6_32_32_32_32_FLOAT, false, A6XX_TEX_X, A6XX_TEX_Y, A6XX_TEX_Z, A6XX_TEX_W);
}

static void fill_e6b(uint32_t desc[512], uint32_t samp0, uint32_t samp1, uint32_t samp2)
{
    std::memset(desc, 0, 512 * sizeof(uint32_t));
    desc[0] = samp0;
    desc[1] = samp1;
    desc[2] = samp2;
    set_slot(desc, 1, POOL_IOVA_BASE + IB5_IN_OFF, 8, 8, 128, 4096, 1,
             FMT6_32_32_32_32_FLOAT, false, A6XX_TEX_X, A6XX_TEX_Y, A6XX_TEX_Z, A6XX_TEX_W);
    set_slot(desc, 2, POOL_IOVA_BASE + IB5_OUT_OFF, 16, 16, 256, 4096, 1,
             FMT6_32_32_32_32_FLOAT, false, A6XX_TEX_X, A6XX_TEX_Y, A6XX_TEX_Z, A6XX_TEX_W);
}

static void emit_desc(FILE *h, const char *name, const uint32_t desc[512])
{
    fprintf(h, "static const uint32_t %s[] = {\n", name);
    for (int i = 0; i < 512; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", desc[i]);
        if (i % 8 == 7) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
}

int main()
{
    uint32_t d_srgb[512], d_swz[512], d_bwhite[512], d_bblack[512];
    fill_e2y(d_srgb, 0x00060920u, 0x00000040u, 0x0u, true, false);
    fill_e2y(d_swz, 0x00060920u, 0x00000040u, 0x0u, false, true);
    /* CLAMP_TO_BORDER wrap S/T/R = 3: 0x00060000 | (3<<5)|(3<<8)|(3<<11) = 0x00061B60 */
    fill_e6b(d_bwhite, 0x00061B60u, 0x00000040u, 0x0000001Cu); /* fast border 1,1,1,1 */
    fill_e6b(d_bblack, 0x00061B60u, 0x00000040u, 0x00000010u); /* fast border 0,0,0,0 */

    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_ib9_data.h", "w");
    if (!h) return 1;
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "/* Stage 9 descriptors: sRGB sample, swizzle WZYX, border white/black. */\n");
    emit_desc(h, "a640_ib9_desc_srgb", d_srgb);
    emit_desc(h, "a640_ib9_desc_swz", d_swz);
    emit_desc(h, "a640_ib9_desc_bwhite", d_bwhite);
    emit_desc(h, "a640_ib9_desc_bblack", d_bblack);
    fclose(h);

    printf("srgb   s1=%08x,%08x,%08x,%08x,%08x,%08x\n", d_srgb[16], d_srgb[17], d_srgb[18], d_srgb[19], d_srgb[20], d_srgb[21]);
    printf("swz    s1=%08x,%08x,%08x,%08x,%08x,%08x\n", d_swz[16], d_swz[17], d_swz[18], d_swz[19], d_swz[20], d_swz[21]);
    printf("bwhite s0=%08x,%08x,%08x\n", d_bwhite[0], d_bwhite[1], d_bwhite[2]);
    printf("bblack s0=%08x,%08x,%08x\n", d_bblack[0], d_bblack[1], d_bblack[2]);
    return 0;
}
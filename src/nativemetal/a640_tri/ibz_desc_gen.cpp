// Stage 1z descriptor generator: sample_texture_2d path, 8x8 RGBA32F in -> 16x16 RGBA32F out.
// Two sampler variants: nearest/clamp (0x00060920) and linear/clamp (mag=min=LINEAR => +0xA).
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t IN_OFF   = 0x1C6C000ull;
static constexpr uint64_t OUT_OFF  = 0x1C6D000ull;
static constexpr uint64_t IN_IOVA  = POOL_IOVA_BASE + IN_OFF;
static constexpr uint64_t OUT_IOVA = POOL_IOVA_BASE + OUT_OFF;

static void fill_desc(uint32_t desc[512], uint32_t samp0, uint32_t w_in, uint32_t h_in,
                      enum a6xx_format fmt_in, uint32_t pitch_in,
                      enum a6xx_format fmt_out, uint32_t pitch_out) {
    std::memset(desc, 0, 512 * sizeof(uint32_t));
    desc[0] = samp0;
    desc[1] = 0x00000040u;
    struct { enum a6xx_format fmt; uint32_t pitch; uint64_t addr; uint32_t w, h; } s[2] = {
        {fmt_in, pitch_in, IN_IOVA, w_in, h_in},
        {fmt_out, pitch_out, OUT_IOVA, 16, 16},
    };
    for (int slot = 1; slot <= 2; slot++) {
        uint32_t *p = &desc[slot * 16];
        p[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
               A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
               A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
               A6XX_TEX_MEMOBJ_0_FMT(s[slot-1].fmt) |
               A6XX_TEX_MEMOBJ_0_SWAP(WZYX);
        p[1] = A6XX_TEX_MEMOBJ_1_WIDTH(s[slot-1].w) | A6XX_TEX_MEMOBJ_1_HEIGHT(s[slot-1].h);
        p[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
               A6XX_TEX_MEMOBJ_2_PITCH(s[slot-1].pitch) |
               A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
        p[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
        p[4] = (uint32_t)s[slot-1].addr;
        p[5] = (uint32_t)(s[slot-1].addr >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
        p[6] = 0;
    }
}
static void emit_desc(FILE *h, const char *name, const uint32_t desc[512]) {
    fprintf(h, "static const uint32_t %s[] = {\n", name);
    for (int i = 0; i < 512; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", desc[i]);
        if (i % 8 == 7 || i == 511) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
}
int main() {
    uint32_t d_near[512], d_linear[512];
    fill_desc(d_near,   0x00060920u, 8, 8, FMT6_32_32_32_32_FLOAT, 128, FMT6_32_32_32_32_FLOAT, 256);
    fill_desc(d_linear, 0x0006092au, 8, 8, FMT6_32_32_32_32_FLOAT, 128, FMT6_32_32_32_32_FLOAT, 256);
    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_ibz_data.h", "w");
    if (!h) return 1;
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "/* Stage 1z descriptor variants for e2y sample_texture_2d binary: 8x8 in, 16x16 out. */\n");
    emit_desc(h, "a640_ibz_desc_near", d_near);
    emit_desc(h, "a640_ibz_desc_linear", d_linear);
    fclose(h);
    printf("near   s0=%08x %08x s1=%08x %08x %08x s2=%08x %08x %08x\n", d_near[0], d_near[1], d_near[16], d_near[17], d_near[18], d_near[32], d_near[33], d_near[34]);
    printf("linear s0=%08x %08x s1=%08x %08x %08x s2=%08x %08x %08x\n", d_linear[0], d_linear[1], d_linear[16], d_linear[17], d_linear[18], d_linear[32], d_linear[33], d_linear[34]);
    return 0;
}

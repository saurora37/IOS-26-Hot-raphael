// Stage 1y descriptor generator: same 1-instr e2x f32 image sample/store pipeline,
// different slot1/slot2 texture formats (RGBA16F / RGBA8_UNORM / RGBA32F).
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t IBX_IN_OFF     = 0x1C6C000ull;
static constexpr uint64_t IBX_OUT_OFF    = 0x1C6D000ull;
static constexpr uint64_t IBX_IN_IOVA    = POOL_IOVA_BASE + IBX_IN_OFF;
static constexpr uint64_t IBX_OUT_IOVA   = POOL_IOVA_BASE + IBX_OUT_OFF;

static void fill_desc(uint32_t desc[512], enum a6xx_format fmt_in, uint32_t pitch_in,
                      enum a6xx_format fmt_out, uint32_t pitch_out) {
    std::memset(desc, 0, 512 * sizeof(uint32_t));
    // slot 0: 16B bindless sampler descriptor (nearest/clamp) identical to 0386.
    desc[0] = 0x00060920u;
    desc[1] = 0x00000040u;
    for (int slot = 1; slot <= 2; slot++) {
        enum a6xx_format fmt = (slot == 1) ? fmt_in : fmt_out;
        uint32_t pitch = (slot == 1) ? pitch_in : pitch_out;
        uint64_t addr = (slot == 1) ? IBX_IN_IOVA : IBX_OUT_IOVA;
        uint32_t *p = &desc[slot * 16];
        p[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
               A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
               A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
               A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
               A6XX_TEX_MEMOBJ_0_FMT(fmt) |
               A6XX_TEX_MEMOBJ_0_SWAP(WZYX);
        p[1] = A6XX_TEX_MEMOBJ_1_WIDTH(16) | A6XX_TEX_MEMOBJ_1_HEIGHT(16);
        p[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(0) |
               A6XX_TEX_MEMOBJ_2_PITCH(pitch) |
               A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
        p[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(4096);
        p[4] = (uint32_t)addr;
        p[5] = (uint32_t)(addr >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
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
    uint32_t d_f16in[512], d_f16out[512], d_u8in[512];
    fill_desc(d_f16in, FMT6_16_16_16_16_FLOAT, 128, FMT6_32_32_32_32_FLOAT, 256);
    fill_desc(d_f16out, FMT6_32_32_32_32_FLOAT, 256, FMT6_16_16_16_16_FLOAT, 128);
    fill_desc(d_u8in, FMT6_8_8_8_8_UNORM, 64, FMT6_32_32_32_32_FLOAT, 256);
    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_iby_data.h", "w");
    if (!h) return 1;
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "/* Stage 1y descriptor variants for e2x binary: 16x16, slot0 sampler, slot1 in, slot2 out. */\n");
    emit_desc(h, "a640_iby_desc_f16in", d_f16in);
    emit_desc(h, "a640_iby_desc_f16out", d_f16out);
    emit_desc(h, "a640_iby_desc_u8in", d_u8in);
    fclose(h);
    printf("f16in  s1=%08x %08x %08x %08x s2=%08x %08x %08x %08x\n", d_f16in[16], d_f16in[17], d_f16in[18], d_f16in[19], d_f16in[32], d_f16in[33], d_f16in[34], d_f16in[35]);
    printf("f16out s1=%08x %08x %08x %08x s2=%08x %08x %08x %08x\n", d_f16out[16], d_f16out[17], d_f16out[18], d_f16out[19], d_f16out[32], d_f16out[33], d_f16out[34], d_f16out[35]);
    printf("u8in   s1=%08x %08x %08x %08x s2=%08x %08x %08x %08x\n", d_u8in[16], d_u8in[17], d_u8in[18], d_u8in[19], d_u8in[32], d_u8in[33], d_u8in[34], d_u8in[35]);
    return 0;
}

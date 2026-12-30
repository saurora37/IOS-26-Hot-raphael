// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "a640_pm4.h"

#include <cstdio>
#include <cstring>

#include "pm4_a740/mesa_a740_regs.hpp"

namespace a640 {

static inline uint32_t pm4_parity(uint32_t v) {
    return (0x9669u >> (0xfu & (v ^ (v >> 4) ^ (v >> 8) ^ (v >> 12) ^ (v >> 16) ^ (v >> 20) ^
                                 (v >> 24) ^ (v >> 28)))) & 1u;
}

uint32_t pkt4_header(uint32_t reg, uint32_t count) {
    return 0x40000000u | count | (pm4_parity(count) << 7) | ((reg & 0x3ffffu) << 8) |
           (pm4_parity(reg) << 27);
}

uint32_t pkt7_header(uint32_t op, uint32_t count) {
    return 0x70000000u | count | (pm4_parity(count) << 15) | ((op & 0x7fu) << 16) |
           (pm4_parity(op) << 23);
}

void Ib::pkt4(uint32_t reg, uint32_t value) {
    words.push_back(pkt4_header(reg, 1));
    words.push_back(value);
}

void Ib::pkt4_multi(uint32_t reg, std::initializer_list<uint32_t> values) {
    words.push_back(pkt4_header(reg, static_cast<uint32_t>(values.size())));
    for (uint32_t v : values) words.push_back(v);
}

void Ib::pkt7(uint32_t op, std::initializer_list<uint32_t> values) {
    words.push_back(pkt7_header(op, static_cast<uint32_t>(values.size())));
    for (uint32_t v : values) words.push_back(v);
}

// The A640 state Turnip writes before any 2D work (tu6_init_hw + device magic
// registers), captured verbatim from sweet_a6xx.c blit_init[] (a6_blit_ib).
static const uint32_t kBlitInit[][2] = {
    {0x9804, 0x1f}, {0x9805, 1}, {0xa0f8, 1}, {0xb600, 0x8000}, {0x8600, 0},
    {0xae03, 0x420}, {0xae00, 0}, {0xbe04, 0}, {0x9600, 0x2000000}, {0x0e12, 1},
    {0x8e01, 1}, {0x8e04, 0x4100000}, {0xae04, 0}, {0xae0f, 0x3f}, {0xb605, 0x44},
    {0xbe00, 0x80}, {0xbe01, 0}, {0xab20, 0}, {0xb182, 0}, {0xbb11, 0}, {0xa9a8, 0},
    {0xab00, 5}, {0xa009, 3}, {0x8811, 0x10}, {0x8110, 0}, {0x8818, 0}, {0x8819, 0},
    {0x881a, 0}, {0x881b, 0}, {0x881c, 0}, {0x881d, 0}, {0x881e, 0}, {0x88f0, 0},
    {0x9236, 0}, {0x9300, 0}, {0x9306, 1}, {0xb183, 0}, {0x80af, 0}, {0x8099, 0},
    {0x980a, 0}, {0x9210, 0}, {0x9211, 0}, {0x9602, 0}, {0x9e72, 0}, {0xb309, 0xa2},
    {0xb986, 0xfc}, {0xa007, 0}, {0x8864, 0}, {0xb800, 0x102},
    {0x8e07, 0x10000000}, // RB_CCU_CNTL: sysmem, full CCU
};

static constexpr uint32_t kEvCacheFlushTs = 0x04;
static constexpr uint32_t kEvPcCcuInvalidateDepth = 0x18;
static constexpr uint32_t kEvPcCcuInvalidateColor = 0x19;
static constexpr uint32_t kEvPcCcuFlushDepthTs = 0x1c;
static constexpr uint32_t kEvPcCcuFlushColorTs = 0x1d;
static constexpr uint32_t kEvCacheInvalidate = 0x31;
static constexpr uint32_t kEvPcCcuResolveTs = 0x1a; // PC_CCU_RESOLVE_TS
static constexpr uint32_t kEvCcuResolve = 0x1e;     // CCU_RESOLVE

static void emit_ev(Ib &ib, uint32_t ev) {
    ib.words.push_back(pkt7_header(CP_EVENT_WRITE, 1));
    ib.words.push_back(ev);
}

static void emit_ev_ts(Ib &ib, uint32_t ev, uint64_t ts_iova) {
    ib.words.push_back(pkt7_header(CP_EVENT_WRITE, 4));
    ib.words.push_back(ev);
    ib.words.push_back(static_cast<uint32_t>(ts_iova));
    ib.words.push_back(static_cast<uint32_t>(ts_iova >> 32));
    ib.words.push_back(0);
}

static void emit_reg_raw(Ib &ib, uint32_t reg, uint32_t value) {
    ib.words.push_back(pkt4_header(reg, 1));
    ib.words.push_back(value);
}

void emit_r2d_init(Ib &ib, uint64_t scratch_iova) {
    const uint64_t border = scratch_iova + 0x800;
    const uint64_t ts = scratch_iova + 0x900;

    emit_ev(ib, kEvCacheInvalidate);
    emit_reg_raw(ib, 0xbb08, 0xfffff); // SP_UPDATE_CNTL
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    for (const auto &r : kBlitInit) emit_reg_raw(ib, r[0], r[1]);
    ib.pkt4_multi(REG_A6XX_TPL1_GFX_BORDER_COLOR_BASE,
                  {static_cast<uint32_t>(border), static_cast<uint32_t>(border >> 32)});
    ib.pkt4_multi(REG_A6XX_TPL1_CS_BORDER_COLOR_BASE,
                  {static_cast<uint32_t>(border), static_cast<uint32_t>(border >> 32)});
    emit_ev_ts(ib, kEvPcCcuFlushColorTs, ts);
    emit_ev(ib, kEvPcCcuInvalidateColor);
    emit_ev(ib, kEvCacheInvalidate);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
}

static bool valid_r2d_buffer(const Buffer &b, uint32_t width, uint32_t height) {
    if (!b.iova || b.iova & 0x3f) return false;
    if (b.pitch < width * 4 || (b.pitch & 0x3f)) return false;
    if (static_cast<uint64_t>(b.pitch) * height > b.bytes) return false;
    return true;
}

static void emit_r2d_finish(Ib &ib, uint64_t scratch_iova) {
    const uint64_t ts = scratch_iova + 0x900;
    emit_ev_ts(ib, kEvPcCcuFlushColorTs, ts);
    emit_ev_ts(ib, kEvPcCcuFlushDepthTs, ts);
    emit_ev_ts(ib, kEvCacheFlushTs, ts);
}

void emit_blit(Ib &ib, const BlitDesc &d) {
    if (!valid_r2d_buffer(d.src, d.src_w, d.src_h) || !valid_r2d_buffer(d.dst, d.dst_w, d.dst_h)) return;

    const uint32_t cntl = 0x00f03000u; // FMT6_8_8_8_8_UNORM, MASK=0xf, R2D_UNORM8
    ib.pkt4(REG_A6XX_RB_A2D_PIXEL_CNTL, d.blend ? 0x3809c181u : 0u);
    ib.pkt4(REG_A6XX_RB_A2D_BLT_CNTL, cntl);
    ib.pkt4(REG_A6XX_GRAS_A2D_BLT_CNTL, cntl);
    ib.pkt4(REG_A6XX_SP_A2D_OUTPUT_INFO, 0xf180u);
    ib.pkt4_multi(REG_A6XX_GRAS_A2D_DEST_TL,
                  {d.dst_w ? 0u | (0u << 16) : 0u, ((d.dst_w - 1) & 0xffffu) | (((d.dst_h - 1) & 0xffffu) << 16)});
    ib.pkt4_multi(REG_A6XX_GRAS_A2D_SRC_XMIN,
                  {0u, ((d.src_w - 1) & 0xffffffu) << 8, 0u, ((d.src_h - 1) & 0xffffffu) << 8});
    ib.pkt4_multi(REG_A6XX_TPL1_A2D_SRC_TEXTURE_INFO,
                  {0x00500430u | (d.filter ? 0x10000u : 0u),
                   d.src_w | (d.src_h << 15),
                   static_cast<uint32_t>(d.src.iova),
                   static_cast<uint32_t>(d.src.iova >> 32),
                   d.src.pitch << 3});
    ib.pkt4_multi(REG_A6XX_TPL1_A2D_SRC_TEXTURE_FLAG_BASE,
                  {static_cast<uint32_t>(d.src.iova), static_cast<uint32_t>(d.src.iova >> 32), 0u});
    ib.pkt4_multi(REG_A6XX_RB_A2D_DEST_BUFFER_INFO,
                  {0x430u, static_cast<uint32_t>(d.dst.iova), static_cast<uint32_t>(d.dst.iova >> 32),
                   d.dst.pitch >> 6});
    ib.pkt4_multi(REG_A6XX_RB_A2D_DEST_FLAG_BUFFER_BASE,
                  {static_cast<uint32_t>(d.dst.iova), static_cast<uint32_t>(d.dst.iova >> 32), 0u});
    ib.pkt7(CP_BLIT, {3u}); // BLIT_OP_SCALE
    emit_r2d_finish(ib, d.scratch_iova);
}

uint32_t a640_rb_ccu_cntl(bool to_gmem) {
    return to_gmem ? 0x7c400000u : 0x10000000u;
}

void emit_ccu_transition(Ib &ib, bool to_gmem, uint64_t ts_iova) {
    // Clean before invalidate is mandatory on A6XX; RB_CCU_CNTL is not pipelined,
    // so WFI is required after invalidate and before the register write.
    emit_ev_ts(ib, kEvPcCcuFlushColorTs, ts_iova);
    emit_ev_ts(ib, kEvPcCcuFlushDepthTs, ts_iova);
    emit_ev(ib, kEvPcCcuInvalidateColor);
    emit_ev(ib, kEvPcCcuInvalidateDepth);
    ib.pkt7(CP_WAIT_MEM_WRITES, {});
    ib.pkt7(CP_WAIT_FOR_IDLE, {});
    emit_reg_raw(ib, 0x8e07u, a640_rb_ccu_cntl(to_gmem));
    ib.pkt7(CP_WAIT_FOR_IDLE, {});
}

std::vector<uint32_t> build_ccu_toggle_ib(uint64_t ts_iova) {
    Ib ib;
    emit_ccu_transition(ib, true, ts_iova);
    emit_ccu_transition(ib, false, ts_iova);
    return ib.words;
}

static void emit_resolve_drain(Ib &ib, uint64_t ts_iova) {
    // PC_CCU_RESOLVE_TS carries a seqno write; CACHE_FLUSH_TS + WMW + WFI make
    // the CCU->memory stores visible before the next engine/CPU observes them.
    emit_ev_ts(ib, kEvPcCcuResolveTs, ts_iova);
    emit_ev_ts(ib, kEvCacheFlushTs, ts_iova);
    ib.pkt7(CP_WAIT_MEM_WRITES, {});
    ib.pkt7(CP_WAIT_FOR_IDLE, {});
}

// Validate a GMEM resolve rectangle (32x16 alignment / 0x1000 offset alignment).
static bool valid_gmem_range(uint32_t width, uint32_t height, uint32_t gmem_offset,
                             uint32_t samples = 1u) {
    if (samples != 1u && samples != 2u && samples != 4u) return false;
    if (width == 0 || height == 0 || width > 16384 || height > 16384) return false;
    if ((width % kA640TileAlignW) != 0 || (height % kA640TileAlignH) != 0) return false;
    if (gmem_offset & (kA640GmemAlignBytes - 1)) return false;
    uint64_t bytes = static_cast<uint64_t>(width) * height * 4u * samples;
    return static_cast<uint64_t>(gmem_offset) + bytes <= kA640GmemUsableBytes;
}

bool emit_gmem_clear_store(Ib &ib, const GmemClearStoreDesc &d) {
    if (!valid_r2d_buffer(d.dst, d.width, d.height)) return false;
    if (d.width == 0 || d.height == 0 || d.width > 16384 || d.height > 16384) return false;
    if ((d.width % kA640TileAlignW) != 0 || (d.height % kA640TileAlignH) != 0) return false;
    if (!valid_gmem_range(d.width, d.height, d.gmem_offset)) return false;

    const uint32_t x1 = 0, y1 = 0, x2 = d.width - 1, y2 = d.height - 1;
    const uint32_t cntl12[2] = {
        x1 | (y1 << 16),
        x2 | (y2 << 16),
    };
    // Clear in GMEM at d.gmem_offset. RB_RESOLVE_GMEM_BUFFER_BASE takes the
    // GMEM offset (Mesa A6XX passes tu_attachment_gmem_offset directly, no gmem_base).
    ib.pkt4(REG_A6XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CNTL_1, {cntl12[0], cntl12[1]});
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_GMEM_BUFFER_INFO(.samples = MSAA_ONE).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO(
                .tile_mode = TILE6_LINEAR, .samples = MSAA_ONE, .color_swap = WZYX,
                .color_format = FMT6_8_8_8_8_UNORM).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_OPERATION,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_OPERATION(
                .type = BLIT_EVENT_CLEAR, .clear_mask = 0xFu, .buffer_id = 0u).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_BASE, d.gmem_offset);
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_0, 0u);
    // FMT6_8_8_8_8_UNORM clear value is packed RGBA8 in DW0; DW1..3 are zero.
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CLEAR_COLOR_DW0,
                  {d.clear_rgba, 0u, 0u, 0u});
    emit_ev(ib, kEvCcuResolve);
    emit_resolve_drain(ib, d.scratch_iova);

    // Store GMEM -> linear RGBA8 sysmem.
    ib.pkt4(REG_A6XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CNTL_1, {cntl12[0], cntl12[1]});
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_GMEM_BUFFER_INFO(.samples = MSAA_ONE).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_0, 0u);
    ib.pkt4(REG_A6XX_RB_RESOLVE_OPERATION,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_OPERATION(
                .type = BLIT_EVENT_STORE, .sample_0 = false, .depth = false,
                .clear_mask = 0u, .buffer_id = 0u).value));
    const uint32_t sys_info =
        static_cast<uint32_t>(A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO(
            .tile_mode = TILE6_LINEAR, .flags = false, .samples = MSAA_ONE,
            .color_swap = WZYX, .color_format = FMT6_8_8_8_8_UNORM).value);
    const uint32_t pitch = static_cast<uint32_t>(
        A6XX_RB_RESOLVE_SYSTEM_BUFFER_PITCH(
            .rb_resolve_system_buffer_pitch = d.dst.pitch).value);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO,
                  {sys_info,
                   static_cast<uint32_t>(d.dst.iova),
                   static_cast<uint32_t>(d.dst.iova >> 32),
                   pitch});
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_SYSTEM_FLAG_BUFFER_BASE, {0u, 0u, 0u});
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_BASE, d.gmem_offset);
    emit_ev(ib, kEvCcuResolve);
    emit_resolve_drain(ib, d.scratch_iova);
    return true;
}

std::vector<uint32_t> build_gmem_clear_store_ib(const GmemClearStoreDesc &d) {
    Ib ib;
    emit_r2d_init(ib, d.scratch_iova);
    emit_ccu_transition(ib, true, d.scratch_iova);
    if (!emit_gmem_clear_store(ib, d)) return {};
    emit_ccu_transition(ib, false, d.scratch_iova);
    return ib.words;
}

// ---- Stage 14: GMEM sysmem->gmem LOAD + store roundtrip ----
static void emit_gmem_sys_buffer(Ib &ib, const Buffer &buf) {
    const uint32_t sys_info =
        static_cast<uint32_t>(A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO(
            .tile_mode = TILE6_LINEAR, .flags = false, .samples = MSAA_ONE,
            .color_swap = WZYX, .color_format = FMT6_8_8_8_8_UNORM).value);
    const uint32_t pitch = static_cast<uint32_t>(
        A6XX_RB_RESOLVE_SYSTEM_BUFFER_PITCH(
            .rb_resolve_system_buffer_pitch = buf.pitch).value);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO,
                  {sys_info,
                   static_cast<uint32_t>(buf.iova),
                   static_cast<uint32_t>(buf.iova >> 32),
                   pitch});
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_SYSTEM_FLAG_BUFFER_BASE, {0u, 0u, 0u});
}

// Stage 16: encode RB_RESOLVE_CNTL_3 / GRAS_SC_BIN_CNTL / RB_CNTL bin geometry.
// A6XX field packing: BINW = (px >> 5) & 0x3f, BINH = ((px >> 4) & 0x7f) << 8.
// RENDERING_PASS=0, BUFFERS_IN_GMEM=0, LRZ_FEEDBACK_EARLY_Z_LATE_Z=2 (0x02000000).
static uint32_t a640_bin_cntl_raw(uint32_t bin_w, uint32_t bin_h, uint32_t lrz_feedback) {
    return ((bin_w >> 5) & 0x3fu) | (((bin_h >> 4) & 0x7fu) << 8) |
           ((lrz_feedback & 0x7u) << 24);
}

static void emit_gmem_resolve_bin(Ib &ib, const GmemLoadStoreDesc &d) {
    if (d.full_bin_size) {
        const uint32_t v = a640_bin_cntl_raw(d.bin_w, d.bin_h, d.bin_lrz_feedback);
        ib.pkt4(0x80a1u, v); // GRAS_SC_BIN_CNTL
        ib.pkt4(0x8800u, v); // RB_CNTL
    }
    const uint32_t rc3 = ((d.bin_w >> 5) & 0x3fu) | (((d.bin_h >> 4) & 0x7fu) << 8);
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_3, rc3);
}

static bool emit_gmem_load_resolve(Ib &ib, const GmemLoadStoreDesc &d) {
    if (!valid_r2d_buffer(d.src, d.width, d.height)) return false;
    if (!valid_gmem_range(d.width, d.height, d.gmem_offset)) return false;
    const uint32_t cntl12[2] = {
        0u | (0u << 16),
        (d.width - 1) | ((d.height - 1) << 16),
    };
    emit_gmem_resolve_bin(ib, d);
    ib.pkt4(REG_A6XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CNTL_1, {cntl12[0], cntl12[1]});
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_GMEM_BUFFER_INFO(.samples = MSAA_ONE).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_0, 0u);
    ib.pkt4(REG_A6XX_RB_RESOLVE_OPERATION,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_OPERATION(
                .type = BLIT_EVENT_LOAD, .sample_0 = false, .depth = false,
                .clear_mask = 0u, .buffer_id = 0u).value));
    emit_gmem_sys_buffer(ib, d.src);
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_BASE, d.gmem_offset);
    emit_ev(ib, kEvCcuResolve);
    return true;
}

static bool emit_gmem_store_resolve(Ib &ib, const GmemLoadStoreDesc &d) {
    if (!valid_r2d_buffer(d.dst, d.width, d.height)) return false;
    if (!valid_gmem_range(d.width, d.height, d.gmem_offset, d.gmem_samples)) return false;
    const uint32_t cntl12[2] = {
        0u | (0u << 16),
        (d.width - 1) | ((d.height - 1) << 16),
    };
    emit_gmem_resolve_bin(ib, d);
    ib.pkt4(REG_A6XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CNTL_1, {cntl12[0], cntl12[1]});
    const enum a3xx_msaa_samples gsamp = d.gmem_samples == 4u ? MSAA_FOUR :
                                       d.gmem_samples == 2u ? MSAA_TWO : MSAA_ONE;
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_GMEM_BUFFER_INFO(.samples = gsamp).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_0, 0u);
    ib.pkt4(REG_A6XX_RB_RESOLVE_OPERATION,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_OPERATION(
                .type = BLIT_EVENT_STORE, .sample_0 = false, .depth = false,
                .clear_mask = 0u, .buffer_id = 0u).value));
    emit_gmem_sys_buffer(ib, d.dst);
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_BASE, d.gmem_offset);
    emit_ev(ib, kEvCcuResolve);
    return true;
}

bool emit_gmem_load_store(Ib &ib, const GmemLoadStoreDesc &d) {
    if (!emit_gmem_load_resolve(ib, d)) return false;
    emit_resolve_drain(ib, d.scratch_iova);
    if (!emit_gmem_store_resolve(ib, d)) return false;
    emit_resolve_drain(ib, d.scratch_iova);
    return true;
}

std::vector<uint32_t> build_gmem_load_store_ib(const GmemLoadStoreDesc &d) {
    Ib ib;
    emit_r2d_init(ib, d.scratch_iova);
    emit_ccu_transition(ib, true, d.scratch_iova);
    if (!emit_gmem_load_store(ib, d)) return {};
    emit_ccu_transition(ib, false, d.scratch_iova);
    return ib.words;
}

bool emit_solid_clear(Ib &ib, const ClearDesc &d) {
    if (!valid_r2d_buffer(d.dst, d.width, d.height)) return false;
    if (d.width == 0 || d.height == 0 || d.width > 16384 || d.height > 16384) return false;

    const uint32_t cntl = 0x00f03080u; // same as r2d 8888 + SOLID_COLOR (bit7)
    ib.pkt4(REG_A6XX_RB_A2D_PIXEL_CNTL, 0u);
    ib.pkt4(REG_A6XX_RB_A2D_BLT_CNTL, cntl);
    ib.pkt4(REG_A6XX_GRAS_A2D_BLT_CNTL, cntl);
    ib.pkt4(REG_A6XX_SP_A2D_OUTPUT_INFO, 0xf180u);
    ib.pkt4_multi(REG_A6XX_GRAS_A2D_DEST_TL,
                  {0u, ((d.width - 1) & 0xffffu) | (((d.height - 1) & 0xffffu) << 16)});
    ib.pkt4_multi(REG_A6XX_RB_A2D_DEST_BUFFER_INFO,
                  {0x430u, static_cast<uint32_t>(d.dst.iova), static_cast<uint32_t>(d.dst.iova >> 32),
                   d.dst.pitch >> 6});
    ib.pkt4_multi(REG_A6XX_RB_A2D_DEST_FLAG_BUFFER_BASE,
                  {static_cast<uint32_t>(d.dst.iova), static_cast<uint32_t>(d.dst.iova >> 32), 0u});
    // For FMT6_8_8_8_8_UNORM the A2D clear color is four scalar dwords R,G,B,A.
    ib.pkt4_multi(REG_A6XX_RB_A2D_CLEAR_COLOR_DW0,
                  {d.rgba & 0xffu, (d.rgba >> 8) & 0xffu, (d.rgba >> 16) & 0xffu, (d.rgba >> 24) & 0xffu});
    ib.pkt7(CP_BLIT, {3u}); // BLIT_OP_SCALE + SOLID_COLOR (A640 hangs on op=0 FILL)
    emit_r2d_finish(ib, d.scratch_iova);
    return true;
}

std::vector<uint32_t> build_copy_ib(const BlitDesc &d) {
    Ib ib;
    emit_r2d_init(ib, d.scratch_iova);
    emit_blit(ib, d);
    return ib.words;
}

std::vector<uint32_t> build_clear_ib(const ClearDesc &d) {
    Ib ib;
    emit_r2d_init(ib, d.scratch_iova);
    emit_solid_clear(ib, d);
    return ib.words;
}

// ---- Stage 18/19: GMEM render-to-texture triangle ----
static bool emit_tri_gmem_prefix(Ib &ib, const GmemTriDesc &d,
                                 const uint32_t *&draw_pkt, uint32_t &draw_len) {
    if (d.msaa_samples != 1u && d.msaa_samples != 4u) return false;
    const uint32_t samp = d.msaa_samples == 4u ? 2u : 0u;       // MSAA_FOUR=2, MSAA_ONE=0
    const uint32_t samp_disable = d.msaa_samples == 4u ? 0u : 4u; // MSAA_DISABLE bit2
    bool seen_msaa_gras_ras = false, seen_msaa_gras_dst = false;
    bool seen_msaa_rb_ras = false, seen_msaa_rb_dst = false;
    const uint32_t bin = a640_bin_cntl_raw(d.bin_w, d.bin_h, d.bin_lrz_feedback);
    const uint32_t rc3 = d.emit_rc3
        ? (((d.bin_w >> 5) & 0x3fu) | (((d.bin_h >> 4) & 0x7fu) << 8))
        : 0u;
    bool seen_gras = false, seen_rb = false, seen_rc3 = false;
    bool seen_mrt = false, seen_gmem = false;
    size_t i = 0;
    while (i < d.tri_word_count) {
        const uint32_t h = d.tri_template[i];
        const uint32_t type = h >> 28;
        if (type != 4 && type != 7) return false;
        const uint32_t cnt = (type == 7) ? (h & 0x3fffu) : (h & 0x7fu);
        const size_t total = 1u + cnt;
        if (i + total > d.tri_word_count) return false;
        if (type == 7 && ((h >> 16) & 0x7fu) == 0x38u) {
            if (!seen_msaa_gras_ras) ib.pkt4(0x80a2u, samp);
            if (!seen_msaa_gras_dst) ib.pkt4(0x80a3u, samp | samp_disable);
            if (!seen_msaa_rb_ras) ib.pkt4(0x8802u, samp);
            if (!seen_msaa_rb_dst) ib.pkt4(0x8803u, samp | samp_disable);
            if (d.msaa_samples == 4u) {
                ib.pkt4(0xb300u, samp); // TPL1_RAS_MSAA_CNTL
                ib.pkt4(0xb301u, samp); // TPL1_DEST_MSAA_CNTL
                ib.pkt4(0x80a4u, 0u);   // GRAS_SC_MSAA_SAMPLE_POS_CNTL
                ib.pkt4(0x8804u, 0u);   // RB_MSAA_SAMPLE_POS_CNTL
                ib.pkt4(0xb304u, 0u);   // TPL1_MSAA_SAMPLE_POS_CNTL
            }
            draw_pkt = d.tri_template + i;
            draw_len = static_cast<uint32_t>(total);
            return seen_gras && seen_rb && seen_rc3 && seen_mrt && seen_gmem;
        }
        if (type == 4) {
            const uint32_t reg = (h >> 8) & 0x3ffffu;
            if (reg == 0x80a1u && cnt == 1) {
                ib.words.push_back(h);
                ib.words.push_back(d.full_bin ? bin : 0u);
                seen_gras = true; i += total; continue;
            }
            if (reg == 0x8800u && cnt == 1) {
                ib.words.push_back(h);
                ib.words.push_back(d.full_bin ? bin : 0u);
                seen_rb = true; i += total; continue;
            }
            if (reg == 0x88d3u && cnt == 1) {
                ib.words.push_back(h);
                ib.words.push_back(rc3);
                seen_rc3 = true; i += total; continue;
            }
            if (reg == 0x8825u && cnt == 2) {
                ib.words.push_back(h);
                ib.words.push_back(static_cast<uint32_t>(d.dst.iova));
                ib.words.push_back(static_cast<uint32_t>(d.dst.iova >> 32));
                seen_mrt = true; i += total; continue;
            }
            if (reg == 0x8827u && cnt == 1) {
                ib.words.push_back(h);
                ib.words.push_back(d.gmem_offset);
                seen_gmem = true; i += total; continue;
            }
            if (reg == 0x80a2u && cnt == 1) {
                ib.words.push_back(h); ib.words.push_back(samp);
                seen_msaa_gras_ras = true; i += total; continue;
            }
            if (reg == 0x80a3u && cnt == 1) {
                ib.words.push_back(h); ib.words.push_back(samp | samp_disable);
                seen_msaa_gras_dst = true; i += total; continue;
            }
            if (reg == 0x8802u && cnt == 1) {
                ib.words.push_back(h); ib.words.push_back(samp);
                seen_msaa_rb_ras = true; i += total; continue;
            }
            if (reg == 0x8803u && cnt == 1) {
                ib.words.push_back(h); ib.words.push_back(samp | samp_disable);
                seen_msaa_rb_dst = true; i += total; continue;
            }
        }
        for (size_t k = 0; k < total; k++) ib.words.push_back(d.tri_template[i + k]);
        i += total;
    }
    return false;
}

static bool emit_gmem_clear_resolve(Ib &ib, const GmemTriDesc &d,
                                    const GmemLoadStoreDesc &gld) {
    const uint32_t cntl12[2] = {
        0u | (0u << 16),
        (d.width - 1) | ((d.height - 1) << 16),
    };
    const enum a3xx_msaa_samples gsamp = d.msaa_samples == 4u ? MSAA_FOUR : MSAA_ONE;
    emit_gmem_resolve_bin(ib, gld);
    ib.pkt4(REG_A6XX_RB_RESOLVE_WINDOW_OFFSET, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CNTL_1, {cntl12[0], cntl12[1]});
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_GMEM_BUFFER_INFO(.samples = gsamp).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_SYSTEM_BUFFER_INFO(
                .tile_mode = TILE6_LINEAR, .samples = MSAA_ONE, .color_swap = WZYX,
                .color_format = FMT6_8_8_8_8_UNORM).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_OPERATION,
            static_cast<uint32_t>(A6XX_RB_RESOLVE_OPERATION(
                .type = BLIT_EVENT_CLEAR, .clear_mask = 0xFu, .buffer_id = 0u).value));
    ib.pkt4(REG_A6XX_RB_RESOLVE_GMEM_BUFFER_BASE, d.gmem_offset);
    ib.pkt4(REG_A6XX_RB_RESOLVE_CNTL_0, 0u);
    ib.pkt4_multi(REG_A6XX_RB_RESOLVE_CLEAR_COLOR_DW0, {d.clear_rgba, 0u, 0u, 0u});
    emit_ev(ib, kEvCcuResolve);
    return true;
}

std::vector<uint32_t> build_gmem_tri_ib(const GmemTriDesc &d) {
    if (!d.tri_template || d.tri_word_count == 0) return {};
    if (d.msaa_samples != 1u && d.msaa_samples != 4u) return {};
    if (!d.clear_before_draw && !valid_r2d_buffer(d.src, d.width, d.height)) return {};
    if (!valid_r2d_buffer(d.dst, d.width, d.height)) return {};
    if (!valid_gmem_range(d.width, d.height, d.gmem_offset, d.msaa_samples)) return {};
    Ib ib;
    const uint32_t *draw_pkt = nullptr;
    uint32_t draw_len = 0;
    if (!emit_tri_gmem_prefix(ib, d, draw_pkt, draw_len)) return {};
    emit_ccu_transition(ib, true, d.scratch_iova);
    GmemLoadStoreDesc gld{};
    gld.src = d.src; gld.dst = d.dst; gld.scratch_iova = d.scratch_iova;
    gld.width = d.width; gld.height = d.height; gld.gmem_offset = d.gmem_offset;
    gld.bin_w = d.bin_w; gld.bin_h = d.bin_h; gld.full_bin_size = d.full_bin;
    gld.bin_lrz_feedback = d.bin_lrz_feedback;
    gld.gmem_samples = d.msaa_samples;
    // Mesa tu6_emit_tile_select A6XX: RM6_BIN_RENDER_START | USES_GMEM(1<<4)
    // brackets clear/load/draw; RM6_BIN_RESOLVE | USES_GMEM brackets the tile
    // store; RM6_BIN_RENDER_END closes the tile.
    ib.pkt7(0x65u, {0x14u});
    if (d.clear_before_draw) {
        if (!emit_gmem_clear_resolve(ib, d, gld)) return {};
        emit_resolve_drain(ib, d.scratch_iova);
    } else {
        if (!emit_gmem_load_resolve(ib, gld)) return {};
        emit_resolve_drain(ib, d.scratch_iova);
    }
    for (uint32_t k = 0; k < draw_len; k++) ib.words.push_back(draw_pkt[k]);
    ib.pkt7(0x65u, {0x16u});
    if (!emit_gmem_store_resolve(ib, gld)) return {};
    emit_resolve_drain(ib, d.scratch_iova);
    ib.pkt7(0x65u, {0x7u});
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    emit_ccu_transition(ib, false, d.scratch_iova);
    return ib.words;
}

bool validate_ib(const std::vector<uint32_t> &w, std::string &err) {
    size_t i = 0;
    uint32_t pkts = 0;
    while (i < w.size()) {
        const uint32_t h = w[i];
        const uint32_t type = h >> 28; // 4 = pkt4, 7 = pkt7
        if (type != 4 && type != 7) { err = "non-pkt4/7 packet in smoke IB at " + std::to_string(i); return false; }
        uint32_t count = 0;
        if (type == 7) {
            count = h & 0x7fffu; // bits 0..14, bit15 = count parity
        } else { // type 4
            count = h & 0x7fu;   // bits 0..6, bit7 = count parity
        }
        size_t total = 1u + count;
        if (i + total > w.size()) { err = "truncated packet at " + std::to_string(i); return false; }
        if (type == 7) {
            // pkt7: count parity at bit 15, op at 16..22, op parity at bit 23
            uint32_t want_c = pm4_parity(count);
            if (((h >> 15) & 1u) != want_c) { err = "pkt7 count parity bad at " + std::to_string(i); return false; }
            uint32_t op = (h >> 16) & 0x7fu;
            if (((h >> 23) & 1u) != pm4_parity(op)) { err = "pkt7 op parity bad at " + std::to_string(i); return false; }
        } else {
            // pkt4: count parity at bit 7, reg at 8..25, reg parity at bit 27
            if (((h >> 7) & 1u) != pm4_parity(count)) { err = "pkt4 count parity bad at " + std::to_string(i); return false; }
            uint32_t reg = (h >> 8) & 0x3ffffu;
            if (((h >> 27) & 1u) != pm4_parity(reg)) { err = "pkt4 reg parity bad at " + std::to_string(i); return false; }
        }
        i += total;
        ++pkts;
    }
    if (i != w.size()) { err = "packet walk did not land on end"; return false; }
    if (pkts == 0) { err = "empty IB"; return false; }
    return true;
}

} // namespace a640
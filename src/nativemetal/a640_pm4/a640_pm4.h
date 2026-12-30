// SPDX-License-Identifier: BSD-2-Clause-Patent
// A640 (Adreno 640) minimal PM4 smoke emitter — Stage 1 of NativeMetal A640 port.
//
// This is deliberately independent from the A740 CommandBatch emitter: it emits a
// single self-contained IB exercising the proven A640 Turnip r2d (2D blit) state
// sequence captured in sweet_a6xx.c (a6_blit_ib) and adds a solid-color clear
// variant based on the same 2D engine registers.
#ifndef A640_PM4_H
#define A640_PM4_H

#include <cstdint>
#include <string>
#include <vector>

namespace a640 {

struct Buffer {
    uint64_t iova = 0;
    uint32_t bytes = 0;
    uint32_t pitch = 0; // bytes per row (must be 64B multiple for r2d)
};

struct ClearDesc {
    Buffer dst;              // RGBA8888 linear, pitch multiple of 64
    uint64_t scratch_iova = 0; // >= 0x1000 bytes: border scratch (+0x800) and event TS (+0x900)
    uint32_t width = 64;
    uint32_t height = 64;
    uint32_t rgba = 0xFF0000FFu; // raw RB_A2D_CLEAR_COLOR_DW0.. order (RGBA8 little-endian: R|G<<8|B<<16|A<<24)
};

struct BlitDesc {
    Buffer src; // RGBA8888 linear, pitch multiple of 64
    Buffer dst; // RGBA8888 linear, pitch multiple of 64
    uint64_t scratch_iova = 0;
    uint32_t src_w = 64, src_h = 64;
    uint32_t dst_w = 64, dst_h = 64;
    bool filter = false;
    bool blend = false;
};

class Ib {
public:
    std::vector<uint32_t> words;
    void pkt4(uint32_t reg, uint32_t value);
    void pkt4_multi(uint32_t reg, std::initializer_list<uint32_t> values);
    void pkt7(uint32_t op, std::initializer_list<uint32_t> values);
};

// PM4 packet header helpers (same parity encoding as sweet_a6xx.c).
uint32_t pkt4_header(uint32_t reg, uint32_t count);
uint32_t pkt7_header(uint32_t op, uint32_t count);

// Emit the fixed A640 Turnip r2d prologue (blit_init[] from sweet_a6xx.c) plus
// the GPU cache/CCU invalidation events. This is the state proven on raphael A640.
void emit_r2d_init(Ib &ib, uint64_t scratch_iova);

// Emit a CP_BLIT copy/scale using the A640 r2d source/destination state.
void emit_blit(Ib &ib, const BlitDesc &d);

// Emit a solid-color CP_BLIT (FILL) using RB_A2D_BLT_CNTL.SOLID_COLOR and
// RB_A2D_CLEAR_COLOR_DW0..3. Returns false if dst pitch/geometry invalid.
bool emit_solid_clear(Ib &ib, const ClearDesc &d);

// Convenience: complete IB for a 64x64 RGBA8 copy from src to dst.
std::vector<uint32_t> build_copy_ib(const BlitDesc &d);
// Convenience: complete IB for a solid-color clear.
std::vector<uint32_t> build_clear_ib(const ClearDesc &d);

// ---- Stage 12: A640 GMEM / CCU transition primitives (Mesa 85fda3b3 A640 values) ----
// A640 (Adreno 640 / SM8150) device geometry from freedreno_devices.py + fd6_gmem_cache.h:
//   gmem_size = 1 MiB, num_ccu = 2, sysmem color CCU = 2*64 KiB = 128 KiB,
//   sysmem depth CCU = 128 KiB; gmem CCU color fraction = QUARTER -> 32 KiB carveout.
constexpr uint32_t kA640GmemTotalBytes       = 0x100000u; // 1 MiB
constexpr uint32_t kA640GmemColorCcuOffset   = 0xF8000u;  // 0x100000 - 2*64KiB/4
constexpr uint32_t kA640GmemUsableBytes      = 0xF8000u;
constexpr uint32_t kA640SysmemDepthCcuOffset = 0x00000u;  // 2*64 KiB at 0
constexpr uint32_t kA640SysmemColorCcuOffset = 0x20000u;  // 2*64 KiB at +128 KiB
constexpr uint32_t kA640NumCcu               = 2u;
constexpr uint32_t kA640TileAlignW           = 32u;
constexpr uint32_t kA640TileAlignH           = 16u;
constexpr uint32_t kA640GmemAlignBytes       = 0x1000u;   // 8 * 32 * 16 (64x64 RGBA8 tile block)

// RB_CCU_CNTL (0x8e07): FULL/DEPTH=0, color FULL in sysmem (0x10000000),
// QUARTER+gmem color offset 0x0f8000 in gmem (0x7c400000).
uint32_t a640_rb_ccu_cntl(bool to_gmem);

// A6XX clean+invalidate CCU transition followed by RB_CCU_CNTL and WFI.
// Follows Mesa tu_emit_cache_flush_ccu<A6XX>: FLUSH_COLOR_TS, FLUSH_DEPTH_TS,
// INVALIDATE_COLOR, INVALIDATE_DEPTH, WAIT_MEM_WRITES, WAIT_FOR_IDLE, RB_CCU_CNTL.
void emit_ccu_transition(Ib &ib, bool to_gmem, uint64_t ts_iova);

// Complete host-verifiable IB: sysmem -> gmem -> sysmem transition round trip.
std::vector<uint32_t> build_ccu_toggle_ib(uint64_t ts_iova);

// ---- Stage 13: A640 GMEM clear + store resolve smoke ----
// Clears a 32x16-aligned RGBA8 rect into GMEM offset 0 (GMEM window base 0x100000
// is implicit in RB_RESOLVE_GMEM_BUFFER_BASE, matching Mesa A6XX), stores it back
// to a linear RGBA8 sysmem buffer via RB_RESOLVE_OPERATION/CCU_RESOLVE, then
// returns the CCU to sysmem mode. All register layouts/pack values come from the
// pinned Mesa 85fda3b3 generated headers (same as A650 reference gmem_a650.cpp).
struct GmemClearStoreDesc {
    Buffer dst;                 // RGBA8 linear sysmem, pitch multiple of 64
    uint64_t scratch_iova = 0;  // >= 0x1000 bytes: border@+0x800, event TS@+0x900
    uint32_t width = 64;        // must be multiple of 32 (gmem_align_w)
    uint32_t height = 64;       // must be multiple of 16 (gmem_align_h)
    // Packed RB_RESOLVE_CLEAR_COLOR_DW0 for FMT6_8_8_8_8_UNORM (RGBA8):
    // R | G<<8 | B<<16 | A<<24. Default 0x44332211 -> memory bytes 11 22 33 44.
    uint32_t clear_rgba = 0x44332211u;
    uint32_t gmem_offset = 0u;  // byte offset in GMEM, multiple of 0x1000
};

// Emit clear+store resolve sequence only (assumes CCU already in gmem mode).
bool emit_gmem_clear_store(Ib &ib, const GmemClearStoreDesc &d);

// Complete IB: r2d/sysmem init -> CCU to gmem -> clear GMEM -> store to sysmem
// -> CCU back to sysmem.
std::vector<uint32_t> build_gmem_clear_store_ib(const GmemClearStoreDesc &d);

// ---- Stage 14: A640 GMEM sysmem->gmem LOAD + store roundtrip smoke ----
// Loads a 32x16-aligned linear RGBA8 sysmem buffer into GMEM at gmem_offset via
// RB_RESOLVE_OPERATION TYPE=BLIT_EVENT_LOAD(3), drains the CCU, then stores the
// same GMEM range back to linear RGBA8 sysmem via BLIT_EVENT_STORE(0). Verifies
// the load side of the GMEM path and a non-zero attachment offset.
struct GmemLoadStoreDesc {
    Buffer src;                 // RGBA8 linear sysmem source, pitch multiple of 64
    Buffer dst;                 // RGBA8 linear sysmem destination, pitch multiple of 64
    uint64_t scratch_iova = 0;  // >= 0x1000 bytes: border@+0x800, event TS@+0x900
    uint32_t width = 64;        // must be multiple of 32 (gmem_align_w)
    uint32_t height = 64;       // must be multiple of 16 (gmem_align_h)
    uint32_t gmem_offset = 0x4000u; // byte offset in GMEM, multiple of 0x1000
    // Stage 16: resolve bin geometry. RB_RESOLVE_CNTL_3.BINW/BINH is the
    // render-pass tile (bin) size in pixels (0 = sysmem/no-binning, matching
    // Mesa sysmem passes; 64x64 = single-tile RGBA8 64x64 GMEM render pass).
    uint32_t bin_w = 0u;
    uint32_t bin_h = 0u;
    // Also emit GRAS_SC_BIN_CNTL and RB_CNTL with the same bin geometry
    // (matching yf/A650 emit_a650_bin_size RENDERING_PASS + BUFFERS_IN_GMEM).
    bool full_bin_size = false;
    // Stage 17: LRZ_FEEDBACK_ZMODE_MASK value (bits 24..26 of GRAS/RB_CNTL
    // and bits 21..23 of GRAS_SC_BIN_CNTL in packed form; helper shifts <<24).
    // A6XX has_lrz_feedback=true uses 2 (EARLY_Z_LATE_Z); 0 disables.
    uint32_t bin_lrz_feedback = 2u;
    // Stage 19: GMEM sample count (1 or 4) used by the STORE resolve.
    uint32_t gmem_samples = 1u;
};

// Emit sysmem->gmem LOAD + drain + gmem->sysmem STORE + drain (assumes CCU
// already in gmem mode).
bool emit_gmem_load_store(Ib &ib, const GmemLoadStoreDesc &d);

// Complete IB: r2d/sysmem init -> CCU to gmem -> load/store roundtrip -> CCU
// back to sysmem.
std::vector<uint32_t> build_gmem_load_store_ib(const GmemLoadStoreDesc &d);

// ---- Stage 18/19: A640 GMEM render-to-texture triangle smoke ----
// Reuses a verified sysmem 3D triangle IB as a state template. It rewrites
// RB_CNTL/GRAS_SC_BIN_CNTL/RB_RESOLVE_CNTL_3/MRT_BASE_GMEM, loads a 64x64 RGBA8
// sentinel buffer into GMEM, issues the template's draw into GMEM, then resolves
// the GMEM attachment back to a sysmem destination.
struct GmemTriDesc {
    Buffer src;
    Buffer dst;
    uint64_t scratch_iova = 0;
    uint32_t width = 64;
    uint32_t height = 64;
    uint32_t gmem_offset = 0x4000u;
    uint32_t bin_w = 64;
    uint32_t bin_h = 64;
    bool emit_rc3 = true;
    bool full_bin = true;
    uint32_t bin_lrz_feedback = 2u;
    const uint32_t *tri_template = nullptr;
    uint32_t tri_word_count = 0;

    // Stage 19: GMEM MSAA render-to-texture. samples is 1 or 4; when
    // clear_before_draw is set the GMEM attachment is initialized with a
    // color clear (instead of LOAD from src), which is simpler for MSAA
    // coverage/resolve tests. Store resolves GMEM samples -> 1x sysmem.
    uint32_t msaa_samples = 1;
    bool clear_before_draw = false;
    uint32_t clear_rgba = 0xFF000000u;
};

std::vector<uint32_t> build_gmem_tri_ib(const GmemTriDesc &d);

// Host-side structural validation of an IB stream: walks pkt4/pkt7 packets,
// checks header parity and bounds, returns false and sets err on corruption.
bool validate_ib(const std::vector<uint32_t> &words, std::string &err);

} // namespace a640

#endif
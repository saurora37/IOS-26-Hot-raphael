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

// Host-side structural validation of an IB stream: walks pkt4/pkt7 packets,
// checks header parity and bounds, returns false and sets err on corruption.
bool validate_ib(const std::vector<uint32_t> &words, std::string &err);

} // namespace a640

#endif
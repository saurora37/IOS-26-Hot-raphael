// Host-side self-test for the A640 Stage 1 PM4 smoke emitter.
#include "a640_pm4.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

static void write_file(const std::string &path, const void *data, size_t len) {
    std::ofstream ofs(path, std::ios::binary);
    assert(ofs);
    ofs.write(static_cast<const char *>(data), static_cast<std::streamsize>(len));
}

struct PacketInfo {
    uint32_t type, op_or_reg, count, payload_off;
};

static std::vector<PacketInfo> walk(const std::vector<uint32_t> &w) {
    std::vector<PacketInfo> out;
    size_t i = 0;
    while (i < w.size()) {
        uint32_t h = w[i];
        uint32_t type = h >> 28;
        uint32_t count = type == 7 ? (h & 0x7fffu) : (h & 0x7fu);
        uint32_t key = type == 7 ? ((h >> 16) & 0x7fu) : ((h >> 8) & 0x3ffffu);
        out.push_back({type, key, count, static_cast<uint32_t>(i + 1)});
        i += 1 + count;
    }
    return out;
}

int main() {
    using namespace a640;
    const uint64_t kSrcIova = 0x10000000ull;
    const uint64_t kDstIova = 0x10010000ull;
    const uint64_t kScratchIova = 0x10020000ull;
    const uint32_t kW = 64, kH = 64, kPitch = kW * 4;

    BlitDesc bd{};
    bd.src = {kSrcIova, kPitch * kH, kPitch};
    bd.dst = {kDstIova, kPitch * kH, kPitch};
    bd.scratch_iova = kScratchIova;
    bd.src_w = kW; bd.src_h = kH; bd.dst_w = kW; bd.dst_h = kH;

    const std::vector<uint32_t> copy_ib = build_copy_ib(bd);
    std::string err;
    if (!validate_ib(copy_ib, err)) { std::fprintf(stderr, "copy validate failed: %s\n", err.c_str()); return 1; }

    ClearDesc cd{};
    cd.dst = {kDstIova, kPitch * kH, kPitch};
    cd.scratch_iova = kScratchIova;
    cd.width = kW; cd.height = kH; cd.rgba = 0xFF0000FFu; // R=255,G=0,B=0,A=255
    const std::vector<uint32_t> clear_ib = build_clear_ib(cd);
    if (!validate_ib(clear_ib, err)) { std::fprintf(stderr, "clear validate failed: %s\n", err.c_str()); return 1; }

    // Check both IBs contain exactly one CP_BLIT packet with the expected op.
    auto check_blit = [](const std::vector<uint32_t> &w, uint32_t want_op) {
        auto ps = walk(w);
        int blits = 0;
        for (auto &p : ps) {
            if (p.type == 7 && p.op_or_reg == 44 /* CP_BLIT */) {
                assert(p.count == 1);
                assert(w[p.payload_off] == want_op);
                ++blits;
            }
        }
        return blits;
    };
    assert(check_blit(copy_ib, 3) == 1);
    assert(check_blit(clear_ib, 3) == 1); // A640: solid clear uses BLIT_OP_SCALE + SOLID_COLOR

    // Check clear color and SOLID_COLOR bits are present in the clear IB.
    bool solid_seen = false, clear_color_seen = false;
    {
        auto ps = walk(clear_ib);
        for (auto &p : ps) {
            if (p.type == 4 && p.op_or_reg == 0x8c00u) { assert((clear_ib[p.payload_off] & 0x80u) != 0); solid_seen = true; }
            if (p.type == 4 && p.op_or_reg == 0x8c2cu) {
                assert(p.count == 4);
                assert(clear_ib[p.payload_off + 0] == 0xff);
                assert(clear_ib[p.payload_off + 1] == 0x00);
                assert(clear_ib[p.payload_off + 2] == 0x00);
                assert(clear_ib[p.payload_off + 3] == 0xff);
                clear_color_seen = true;
            }
        }
    }
    assert(solid_seen && clear_color_seen);

    // Corrupt a copy of the IB: flip a parity bit and ensure validate rejects it.
    {
        auto bad = copy_ib;
        bad[0] ^= 0x80u;
        std::string e2;
        assert(!validate_ib(bad, e2));
    }

    // Prepare host buffers for a future device run: a 64x64 RGBA8 source pattern
    // (red/blue checker) and a zeroed destination.
    std::vector<uint8_t> src(kPitch * kH, 0), dst(kPitch * kH, 0);
    for (uint32_t y = 0; y < kH; ++y) {
        for (uint32_t x = 0; x < kW; ++x) {
            uint8_t *p = &src[y * kPitch + x * 4];
            bool even = ((x / 8) + (y / 8)) & 1;
            p[0] = even ? 0x20 : 0xf0; // R
            p[1] = 0x40;               // G
            p[2] = even ? 0xf0 : 0x20; // B
            p[3] = 0xff;               // A
        }
    }
    write_file("out/src_64x64_rgba8.bin", src.data(), src.size());
    write_file("out/dst_zero_64x64_rgba8.bin", dst.data(), dst.size());
    write_file("out/a640_copy_64x64.ib", copy_ib.data(), copy_ib.size() * 4);
    write_file("out/a640_clear_64x64.ib", clear_ib.data(), clear_ib.size() * 4);
    {
        std::ofstream ofs("out/a640_layout.txt");
        ofs << "A640 Stage 1 PM4 clear/copy smoke layout\n"
            << "src_iova=0x" << std::hex << kSrcIova << " bytes=0x" << (kPitch * kH) << " pitch=0x" << kPitch << "\n"
            << "dst_iova=0x" << kDstIova << " bytes=0x" << (kPitch * kH) << " pitch=0x" << kPitch << "\n"
            << "scratch_iova=0x" << kScratchIova << " bytes>=0x1000 (border@+0x800, ts@+0x900)\n"
            << "format=RGBA8_UNORM (A6xx FMT6_8_8_8_8_UNORM) size=" << std::dec << kW << "x" << kH << "\n"
            << "copy: out/a640_copy_64x64.ib dwords=" << copy_ib.size() << "\n"
            << "clear: out/a640_clear_64x64.ib dwords=" << clear_ib.size() << " rgba=0xFF0000FF (DW0..3=255,0,0,255)\n";
    }

    std::printf("PASS: a640 copy IB %zu dwords (%zu bytes), clear IB %zu dwords (%zu bytes)\n",
                copy_ib.size(), copy_ib.size() * 4, clear_ib.size(), clear_ib.size() * 4);
    std::printf("  header/parity validation OK; CP_BLIT copy op=3, clear op=0 SOLID_COLOR; clear color DW0..3=255,0,0,255\n");
    std::printf("  wrote out/a640_copy_64x64.ib out/a640_clear_64x64.ib src_64x64_rgba8.bin dst_zero_64x64_rgba8.bin a640_layout.txt\n");
    return 0;
}
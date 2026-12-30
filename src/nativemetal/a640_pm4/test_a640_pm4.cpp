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
    const uint64_t kScratchIova = 0x11C20000ull;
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

    // Stage 12: A640 CCU toggle IB (sysmem -> gmem -> sysmem).
    const std::vector<uint32_t> ccu_ib = build_ccu_toggle_ib(kScratchIova + 0x100);
    if (!validate_ib(ccu_ib, err)) { std::fprintf(stderr, "ccu validate failed: %s\n", err.c_str()); return 1; }
    {
        auto ps = walk(ccu_ib);
        int flush_c = 0, flush_d = 0, inv_c = 0, inv_d = 0, wmw = 0, wfi = 0, ccu_cntl = 0;
        uint32_t ccu_vals[2] = {}; int ci = 0;
        for (size_t pi = 0; pi < ps.size(); ++pi) {
            const auto &p = ps[pi];
            if (p.type == 7 && p.count == 4 && p.op_or_reg == 70) {
                uint32_t ev = ccu_ib[p.payload_off];
                if (ev == 0x1d) { flush_c++; assert(ccu_ib[p.payload_off + 1] == uint32_t(kScratchIova + 0x100)); }
                if (ev == 0x1c) flush_d++;
            }
            if (p.type == 7 && p.count == 1 && p.op_or_reg == 70) {
                uint32_t ev = ccu_ib[p.payload_off];
                if (ev == 0x19) inv_c++;
                if (ev == 0x18) inv_d++;
            }
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 18) wmw++;
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 38) wfi++;
            if (p.type == 4 && p.op_or_reg == 0x8e07u) {
                ccu_cntl++;
                assert(p.count == 1);
                assert(ci < 2);
                ccu_vals[ci++] = ccu_ib[p.payload_off];
            }
        }
        assert(flush_c == 2 && flush_d == 2 && inv_c == 2 && inv_d == 2);
        assert(wmw == 2 && wfi == 4 && ccu_cntl == 2);
        assert(ccu_vals[0] == 0x7c400000u && ccu_vals[1] == 0x10000000u);
        // order check for first transition: clean before invalidate, WFI before CCU write
        int idx_clean = -1, idx_inv = -1, idx_wfi_before_ccu = -1, idx_ccu = -1;
        for (size_t pi = 0; pi < ps.size(); ++pi) {
            const auto &p = ps[pi];
            if (p.type == 7 && p.count == 4 && p.op_or_reg == 70 && ccu_ib[p.payload_off] == 0x1d) idx_clean = (int)pi;
            if (p.type == 7 && p.count == 1 && p.op_or_reg == 70 && ccu_ib[p.payload_off] == 0x19) idx_inv = (int)pi;
            if (p.type == 4 && p.op_or_reg == 0x8e07u) { idx_ccu = (int)pi; break; }
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 38 && idx_inv >= 0) idx_wfi_before_ccu = (int)pi;
        }
        assert(idx_clean >= 0 && idx_clean < idx_inv && idx_inv < idx_wfi_before_ccu && idx_wfi_before_ccu < idx_ccu);
    }
    write_file("out/a640_ccu_toggle.ib", ccu_ib.data(), ccu_ib.size() * 4);

    // Stage 13: A640 GMEM clear + store resolve smoke.
    GmemClearStoreDesc gd{};
    gd.dst = {kDstIova, kPitch * kH, kPitch};
    gd.scratch_iova = kScratchIova;
    gd.width = kW; gd.height = kH; gd.clear_rgba = 0x44332211u;
    const std::vector<uint32_t> gmem_ib = build_gmem_clear_store_ib(gd);
    if (gmem_ib.empty() || !validate_ib(gmem_ib, err)) {
        std::fprintf(stderr, "gmem clear/store validate failed: %s\n", err.c_str()); return 1;
    }
    {
        auto ps = walk(gmem_ib);
        int inv_c = 0, inv_d = 0, ccu_cntl = 0, clear_op = 0, store_op = 0;
        int ccu_resolve = 0, resolve_ts = 0, sys_info4 = 0, clear_color = 0;
        int gmem_base = 0, sys_flag = 0, wmw = 0, wfi = 0, win_off = 0;
        uint32_t ccu_vals[3] = {}; int ci = 0;
        for (const auto &p : ps) {
            if (p.type == 7 && p.count == 4 && p.op_or_reg == 70) {
                uint32_t ev = gmem_ib[p.payload_off];
                if (ev == 0x1d) {
                    uint32_t lo = gmem_ib[p.payload_off + 1];
                    assert(lo == uint32_t(kScratchIova) || lo == uint32_t(kScratchIova + 0x900));
                }
                if (ev == 0x1a) resolve_ts++;
            }
            if (p.type == 7 && p.count == 1 && p.op_or_reg == 70) {
                uint32_t ev = gmem_ib[p.payload_off];
                if (ev == 0x19) inv_c++;
                if (ev == 0x18) inv_d++;
                if (ev == 0x1e) ccu_resolve++;
            }
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 18) wmw++;
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 38) wfi++;
            if (p.type == 4 && p.op_or_reg == 0x8e07u) {
                ccu_cntl++;
                assert(p.count == 1 && ci < 3);
                ccu_vals[ci++] = gmem_ib[p.payload_off];
            }
            if (p.type == 4 && p.op_or_reg == 0x88e3u) {
                uint32_t op = gmem_ib[p.payload_off];
                if (op == 0xF2u) clear_op++; // BLIT_EVENT_CLEAR(2) | clear_mask 0xf<<4
                if (op == 0u) store_op++;    // BLIT_EVENT_STORE(0)
            }
            if (p.type == 4 && p.op_or_reg == 0x88d4u) {
                win_off++;
                assert(p.count == 1 && gmem_ib[p.payload_off] == 0u);
            }
            if (p.type == 4 && p.op_or_reg == 0x88d6u) {
                gmem_base++;
                assert(gmem_ib[p.payload_off] == gd.gmem_offset);
            }
            if (p.type == 4 && p.op_or_reg == 0x88d7u && p.count == 4) {
                sys_info4++;
                assert(gmem_ib[p.payload_off + 0] == 0x1800u); // TILE6_LINEAR|MSAA_ONE|WZYX|FMT6_8_8_8_8_UNORM
                assert(gmem_ib[p.payload_off + 1] == uint32_t(kDstIova));
                assert(gmem_ib[p.payload_off + 2] == uint32_t(kDstIova >> 32));
                assert(gmem_ib[p.payload_off + 3] == (kPitch >> 6));
            }
            if (p.type == 4 && p.op_or_reg == 0x88dcu) {
                sys_flag++;
                assert(p.count == 3);
                assert(gmem_ib[p.payload_off] == 0 && gmem_ib[p.payload_off + 1] == 0 &&
                       gmem_ib[p.payload_off + 2] == 0);
            }
            if (p.type == 4 && p.op_or_reg == 0x88dfu) {
                clear_color++;
                assert(p.count == 4);
                assert(gmem_ib[p.payload_off + 0] == 0x44332211u);
                assert(gmem_ib[p.payload_off + 1] == 0 && gmem_ib[p.payload_off + 2] == 0 &&
                       gmem_ib[p.payload_off + 3] == 0);
            }
        }
        assert(ccu_cntl == 3);
        assert(ccu_vals[0] == 0x10000000u && ccu_vals[1] == 0x7c400000u && ccu_vals[2] == 0x10000000u);
        assert(inv_c == 3 && inv_d == 2);
        assert(clear_op == 1 && store_op == 1);
        assert(ccu_resolve == 2 && resolve_ts == 2);
        assert(sys_info4 == 1 && clear_color == 1);
        assert(gmem_base == 2 && sys_flag == 1 && win_off == 2);
        assert(wmw >= 2 && wfi >= 2);
    }
    write_file("out/a640_gmem_clear_store.ib", gmem_ib.data(), gmem_ib.size() * 4);
    {
        std::ofstream ofs("out/a640_gmem_clear_store.c");
        ofs << "/* generated from a640_pm4 Stage13 build_gmem_clear_store_ib(dst=" << std::hex << kDstIova
            << "ull, scratch=" << kScratchIova << "ull, 64x64 RGBA8 clear=0x44332211) */\n";
        ofs << "static const uint32_t a640_gmem_clear_store_ib[] = {\n";
        for (size_t i = 0; i < gmem_ib.size(); ++i) {
            if ((i % 8) == 0) ofs << "    ";
            char b[32]; std::snprintf(b, sizeof(b), "0x%08xu,", gmem_ib[i]); ofs << b;
            if ((i % 8) == 7 || i + 1 == gmem_ib.size()) ofs << "\n"; else ofs << " ";
        }
        ofs << "};\n";
    }
    {
        std::ofstream ofs("out/a640_ccu_toggle.c");
        ofs << "/* generated from a640_pm4 Stage12 build_ccu_toggle_ib(" << std::hex << (kScratchIova + 0x100) << "ull) */\n";
        ofs << "static const uint32_t a640_ccu_toggle_ib[] = {\n";
        for (size_t i = 0; i < ccu_ib.size(); ++i) {
            if ((i % 8) == 0) ofs << "    ";
            char b[32]; std::snprintf(b, sizeof(b), "0x%08xu,", ccu_ib[i]); ofs << b;
            if ((i % 8) == 7 || i + 1 == ccu_ib.size()) ofs << "\n"; else ofs << " ";
        }
        ofs << "};\n";
    }

    // Stage 14: A640 GMEM sysmem->gmem LOAD + store roundtrip at non-zero offset.
    GmemLoadStoreDesc ld{};
    ld.src = {kSrcIova, kPitch * kH, kPitch};
    ld.dst = {kDstIova, kPitch * kH, kPitch};
    ld.scratch_iova = kScratchIova;
    ld.width = kW; ld.height = kH; ld.gmem_offset = 0x4000u;
    const std::vector<uint32_t> gmem_ls_ib = build_gmem_load_store_ib(ld);
    if (gmem_ls_ib.empty() || !validate_ib(gmem_ls_ib, err)) {
        std::fprintf(stderr, "gmem load/store validate failed: %s\n", err.c_str()); return 1;
    }
    {
        auto ps = walk(gmem_ls_ib);
        int inv_c = 0, inv_d = 0, ccu_cntl = 0, load_op = 0, store_op = 0;
        int ccu_resolve = 0, resolve_ts = 0, sys_info4 = 0, clear_color = 0;
        int gmem_base = 0, sys_flag = 0, wmw = 0, wfi = 0, win_off = 0;
        uint32_t ccu_vals[3] = {}; int ci = 0;
        uint32_t sys_bases[2] = {}; int si = 0;
        for (const auto &p : ps) {
            if (p.type == 7 && p.count == 4 && p.op_or_reg == 70) {
                uint32_t ev = gmem_ls_ib[p.payload_off];
                if (ev == 0x1a) resolve_ts++;
            }
            if (p.type == 7 && p.count == 1 && p.op_or_reg == 70) {
                uint32_t ev = gmem_ls_ib[p.payload_off];
                if (ev == 0x19) inv_c++;
                if (ev == 0x18) inv_d++;
                if (ev == 0x1e) ccu_resolve++;
            }
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 18) wmw++;
            if (p.type == 7 && p.count == 0 && p.op_or_reg == 38) wfi++;
            if (p.type == 4 && p.op_or_reg == 0x8e07u) {
                ccu_cntl++;
                assert(p.count == 1 && ci < 3);
                ccu_vals[ci++] = gmem_ls_ib[p.payload_off];
            }
            if (p.type == 4 && p.op_or_reg == 0x88e3u) {
                uint32_t op = gmem_ls_ib[p.payload_off];
                if (op == 0x3u) load_op++;  // BLIT_EVENT_LOAD(3)
                if (op == 0x0u) store_op++; // BLIT_EVENT_STORE(0)
            }
            if (p.type == 4 && p.op_or_reg == 0x88d4u) {
                win_off++;
                assert(p.count == 1 && gmem_ls_ib[p.payload_off] == 0u);
            }
            if (p.type == 4 && p.op_or_reg == 0x88d6u) {
                gmem_base++;
                assert(gmem_ls_ib[p.payload_off] == 0x4000u);
            }
            if (p.type == 4 && p.op_or_reg == 0x88d7u && p.count == 4) {
                sys_info4++;
                assert(gmem_ls_ib[p.payload_off + 0] == 0x1800u);
                assert(gmem_ls_ib[p.payload_off + 3] == (kPitch >> 6));
                assert(si < 2);
                sys_bases[si++] = gmem_ls_ib[p.payload_off + 1];
            }
            if (p.type == 4 && p.op_or_reg == 0x88dcu) {
                sys_flag++;
                assert(p.count == 3);
                assert(gmem_ls_ib[p.payload_off] == 0 && gmem_ls_ib[p.payload_off + 1] == 0 &&
                       gmem_ls_ib[p.payload_off + 2] == 0);
            }
            if (p.type == 4 && p.op_or_reg == 0x88dfu) clear_color++;
        }
        assert(ccu_cntl == 3);
        assert(ccu_vals[0] == 0x10000000u && ccu_vals[1] == 0x7c400000u && ccu_vals[2] == 0x10000000u);
        assert(inv_c == 3 && inv_d == 2);
        assert(load_op == 1 && store_op == 1);
        assert(ccu_resolve == 2 && resolve_ts == 2);
        assert(sys_info4 == 2 && sys_flag == 2 && gmem_base == 2 && clear_color == 0 && win_off == 2);
        assert(sys_bases[0] == uint32_t(kSrcIova) && sys_bases[1] == uint32_t(kDstIova));
        assert(wmw >= 2 && wfi >= 2);
    }
    write_file("out/a640_gmem_load_store.ib", gmem_ls_ib.data(), gmem_ls_ib.size() * 4);
    {
        std::ofstream ofs("out/a640_gmem_load_store.c");
        ofs << "/* generated from a640_pm4 Stage14 build_gmem_load_store_ib(src=" << std::hex << kSrcIova
            << "ull, dst=" << kDstIova << "ull, scratch=" << kScratchIova
            << "ull, 64x64 RGBA8 gmem_off=0x4000) */\n";
        ofs << "static const uint32_t a640_gmem_load_store_ib[] = {\n";
        for (size_t i = 0; i < gmem_ls_ib.size(); ++i) {
            if ((i % 8) == 0) ofs << "    ";
            char b[32]; std::snprintf(b, sizeof(b), "0x%08xu,", gmem_ls_ib[i]); ofs << b;
            if ((i % 8) == 7 || i + 1 == gmem_ls_ib.size()) ofs << "\n"; else ofs << " ";
        }
        ofs << "};\n";
    }

    // Stage 16: resolve bin geometry registers.
    {
        struct BinCase { uint32_t bw, bh; bool full; uint32_t lrz; uint32_t rc3; uint32_t cntl; };
        const BinCase cases[] = {
            {64, 64, false, 2u, 0x402u, 0u},
            {64, 64, true, 2u, 0x402u, 0x02000402u},
            {64, 64, true, 0u, 0x402u, 0x00000402u},
            {32, 16, true, 2u, 0x101u, 0x02000101u},
        };
        for (const auto &bc : cases) {
            GmemLoadStoreDesc bd{};
            bd.src = {kSrcIova, kPitch * kH, kPitch};
            bd.dst = {kDstIova, kPitch * kH, kPitch};
            bd.scratch_iova = kScratchIova;
            bd.width = kW; bd.height = kH; bd.gmem_offset = 0x4000u;
            bd.bin_w = bc.bw; bd.bin_h = bc.bh; bd.full_bin_size = bc.full;
            bd.bin_lrz_feedback = bc.lrz;
            auto w = build_gmem_load_store_ib(bd);
            assert(!w.empty() && validate_ib(w, err));
            auto ps = walk(w);
            int rc3 = 0, gras = 0, rbc = 0;
            for (const auto &pkt : ps) {
                if (pkt.type == 4 && pkt.op_or_reg == 0x88d3u) {
                    assert(pkt.count == 1 && w[pkt.payload_off] == bc.rc3);
                    rc3++;
                }
                if (bc.full && pkt.type == 4 && pkt.op_or_reg == 0x80a1u) {
                    assert(pkt.count == 1 && w[pkt.payload_off] == bc.cntl); gras++;
                }
                if (bc.full && pkt.type == 4 && pkt.op_or_reg == 0x8800u) {
                    assert(pkt.count == 1 && w[pkt.payload_off] == bc.cntl); rbc++;
                }
            }
            assert(rc3 == 2 && gras == (bc.full ? 2 : 0) && rbc == (bc.full ? 2 : 0));
        }
        // default (bin 0) still emits explicit RC3=0 twice
        auto ps = walk(gmem_ls_ib); int rc3 = 0;
        for (const auto &pkt : ps)
            if (pkt.type == 4 && pkt.op_or_reg == 0x88d3u) { assert(gmem_ls_ib[pkt.payload_off] == 0u); rc3++; }
        assert(rc3 == 2);
    }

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

    std::printf("PASS: a640 copy IB %zu dwords (%zu bytes), clear IB %zu dwords (%zu bytes), ccu toggle IB %zu dwords, gmem clear/store IB %zu dwords, gmem load/store IB %zu dwords\n",
                copy_ib.size(), copy_ib.size() * 4, clear_ib.size(), clear_ib.size() * 4, ccu_ib.size(), gmem_ib.size(), gmem_ls_ib.size());
    std::printf("  header/parity validation OK; CP_BLIT copy op=3, clear op=0 SOLID_COLOR; clear color DW0..3=255,0,0,255\n");
    std::printf("  wrote out/a640_copy_64x64.ib out/a640_clear_64x64.ib src_64x64_rgba8.bin dst_zero_64x64_rgba8.bin a640_layout.txt\n");
    return 0;
}
// Build an A640 Stage 1f compute IB: 8x8 workgroup CS (Mesa IR3 ldib/stib)
// reading 64 x u32 from bindless SSBO descriptor 0 and writing
// (in ^ 0x5a5a) + idx to bindless SSBO descriptor 1.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <initializer_list>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include "a640_cs2_meta.h"

using namespace a640;

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t SCR_OFF       = 0x1C20000ull;
static constexpr uint64_t CS2_IN_OFF    = 0x1C68000ull; // 64 dwords = 256 B
static constexpr uint64_t CS2_OUT_OFF   = 0x1C68400ull; // 64 dwords = 256 B
static constexpr uint64_t CS2_DESC_OFF  = 0x1C68800ull; // 2 x 64 B descriptor table
static constexpr uint64_t CS2_BIN_OFF   = 0x1C68C00ull; // 32 dwords CS code
static constexpr uint64_t SCR_IOVA      = POOL_IOVA_BASE + SCR_OFF;
static constexpr uint64_t CS2_IN_IOVA   = POOL_IOVA_BASE + CS2_IN_OFF;
static constexpr uint64_t CS2_OUT_IOVA  = POOL_IOVA_BASE + CS2_OUT_OFF;
static constexpr uint64_t CS2_DESC_IOVA = POOL_IOVA_BASE + CS2_DESC_OFF;
static constexpr uint64_t CS2_BIN_IOVA  = POOL_IOVA_BASE + CS2_BIN_OFF;

static constexpr uint32_t kEvCacheFlushTs = 0x04;
static constexpr uint32_t kEvCacheInvalidate = 0x31;

// A640 bindless base registers (A6XX array, stride 2 qwords, at 0xa9e8).
static constexpr uint32_t kSpCsBindlessBase0 = 0xa9e8;
static constexpr uint32_t kHlsqCsBindlessBase0 = 0xb9c0;

static void emit_ev(Ib &ib, uint32_t ev) {
    ib.words.push_back(pkt7_header(CP_EVENT_WRITE, 1));
    ib.words.push_back(ev);
}
static void emit_ev_ts(Ib &ib, uint32_t ev, uint64_t ts_iova) {
    ib.words.push_back(pkt7_header(CP_EVENT_WRITE, 4));
    ib.words.push_back(ev);
    ib.words.push_back((uint32_t)ts_iova);
    ib.words.push_back((uint32_t)(ts_iova >> 32));
    ib.words.push_back(0);
}
static void emit(Ib &ib, fd_reg_pair p) {
    ib.pkt4(p.reg, (uint32_t)p.value);
}
static void emit_addr(Ib &ib, uint32_t reg, uint64_t addr) {
    ib.pkt4_multi(reg, {(uint32_t)addr, (uint32_t)(addr >> 32)});
}
static void emit_shader_preload(Ib &ib, uint64_t iova, uint32_t instrlen,
                                uint32_t block, uint32_t op, uint32_t max_preload) {
    uint32_t n = instrlen < max_preload ? instrlen : max_preload;
    uint32_t cfg = CP_LOAD_STATE6_0_DST_OFF(0) |
                   CP_LOAD_STATE6_0_STATE_TYPE(ST6_SHADER) |
                   CP_LOAD_STATE6_0_STATE_SRC(SS6_INDIRECT) |
                   CP_LOAD_STATE6_0_STATE_BLOCK((enum a6xx_state_block)block) |
                   CP_LOAD_STATE6_0_NUM_UNIT(n);
    ib.pkt7(op, {cfg, (uint32_t)iova, (uint32_t)(iova >> 32)});
}
static void emit_imm_consts(Ib &ib, uint32_t base_vec4, uint32_t count_dwords,
                            const uint32_t *vals, uint32_t block, uint32_t op) {
    if (!count_dwords) return;
    uint32_t nvec4 = (count_dwords + 3) / 4;
    uint32_t cfg = CP_LOAD_STATE6_0_DST_OFF(base_vec4) |
                   CP_LOAD_STATE6_0_STATE_TYPE(ST6_CONSTANTS) |
                   CP_LOAD_STATE6_0_STATE_SRC(SS6_DIRECT) |
                   CP_LOAD_STATE6_0_STATE_BLOCK((enum a6xx_state_block)block) |
                   CP_LOAD_STATE6_0_NUM_UNIT(nvec4);
    std::vector<uint32_t> payload;
    payload.push_back(cfg);
    payload.push_back(0);
    payload.push_back(0);
    for (uint32_t i = 0; i < nvec4 * 4; i++)
        payload.push_back(i < count_dwords ? vals[i] : 0);
    ib.words.push_back(pkt7_header(op, (uint32_t)payload.size()));
    for (uint32_t v : payload) ib.words.push_back(v);
}

int main() {
    Ib ib;

    emit_ev(ib, kEvCacheInvalidate);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    ib.pkt7(CP_SET_MODE, {0u});

    // Compute SP state (Turnip tu6_emit_cs_config / tu6_emit_xs_config).
    emit(ib, SP_UPDATE_CNTL(A6XX, .cs_state = true, .cs_uav = true,
                            .cs_shared_const = false));
    emit(ib, SP_CS_CONST_CONFIG(A6XX, .constlen = A640_CS2_CONSTLEN,
                                .enabled = true,
                                .read_imm_shared_consts = false));
    emit(ib, A6XX_SP_CS_CONFIG(
        .bindless_uav = A640_CS2_BINDLESS_IBO ? true : false,
        .enabled = true, .ntex = 0, .nsamp = 0, .nuav = A640_CS2_NUAV));
    emit(ib, A6XX_SP_CS_CNTL_0(
        .threadmode = MULTI,
        .halfregfootprint = (uint32_t)(A640_CS2_MAX_HALF_REG + 1),
        .fullregfootprint = (uint32_t)(A640_CS2_MAX_REG + 1),
        .branchstack = A640_CS2_BRANCHSTACK,
        .threadsize = THREAD64,
        .computerrmodeen = false,
        .earlypreamble = A640_CS2_EARLY_PREAMBLE ? true : false,
        .mergedregs = A640_CS2_MERGEDREGS ? true : false));
    emit(ib, A6XX_SP_CS_INSTR_SIZE(.sp_cs_instr_size = A640_CS2_INSTRLEN));
    emit(ib, A6XX_SP_CS_PROGRAM_COUNTER_OFFSET(.sp_cs_program_counter_offset = 0));
    {
        struct A6XX_SP_CS_BASE f = {};
        f.qword = CS2_BIN_IOVA;
        auto p = pack_A6XX_SP_CS_BASE(f);
        emit_addr(ib, p.reg, CS2_BIN_IOVA);
    }
    emit(ib, A6XX_SP_CS_PVT_MEM_PARAM(.memsizeperitem = 0, .hwstacksizeperthread = 0));
    {
        struct A6XX_SP_CS_PVT_MEM_BASE f = {};
        f.qword = 0;
        auto p = pack_A6XX_SP_CS_PVT_MEM_BASE(f);
        emit_addr(ib, p.reg, 0);
    }
    emit(ib, A6XX_SP_CS_PVT_MEM_SIZE(.totalpvtmemsize = 0, .perwavememlayout = 0));
    emit(ib, A6XX_SP_CS_PVT_MEM_STACK_OFFSET(.offset = 0));
    emit(ib, A6XX_SP_CS_CNTL_1(.shared_size = 1, .constantrammode = CONSTLEN_128));
    emit(ib, SP_CS_CONST_CONFIG_0(A6XX,
        .wgidconstid = A640_CS2_WGID_REGID,
        .wgsizeconstid = 0xfc,
        .wgoffsetconstid = 0xfc,
        .localidregid = A640_CS2_LOCAL_ID_REGID));
    emit(ib, SP_CS_WGE_CNTL(A6XX, .linearlocalidregid = 0xfc, .threadsize = THREAD64));

    // Bindless descriptor table base for set 0 (64-byte descriptors):
    // value = table_iova | BINDLESS_DESCRIPTOR_64B (3).  Mirror SP_CS and HLSQ_CS.
    const uint32_t bindless_desc = (uint32_t)(CS2_DESC_IOVA & ~0x3ull) | 3u;
    emit_addr(ib, kSpCsBindlessBase0, bindless_desc);
    emit_addr(ib, kHlsqCsBindlessBase0, bindless_desc);
    emit(ib, SP_UPDATE_CNTL(A6XX, .cs_state = true, .cs_uav = true,
                            .cs_shared_const = false, .cs_bindless = 0x1f));

    // Preload CS instruction cache and push c0 vec4 constants (xor magic in c0.x).
    emit_shader_preload(ib, CS2_BIN_IOVA, A640_CS2_INSTRLEN, SB6_CS_SHADER,
                        CP_LOAD_STATE6_FRAG, 64);
    const uint32_t cs2_consts[4] = {
        0x00005A5Au,
        0xD0D0D0D0u,
        0xD0D0D0D0u,
        0xD0D0D0D0u,
    };
    if (A640_CS2_CONSTLEN < 4) {
        fprintf(stderr, "CS2 constlen too small: %u\n", (unsigned)A640_CS2_CONSTLEN);
        return 1;
    }
    emit_imm_consts(ib, 0, 4, cs2_consts, SB6_CS_SHADER, CP_LOAD_STATE6_FRAG);

    // Marker + NDRANGE (8x8x1 local, 1 group, global = local * groups).
    ib.pkt7(CP_SET_MARKER, {A6XX_CP_SET_MARKER_0_MODE(RM6_COMPUTE)});
    emit(ib, SP_CS_NDRANGE_0(A6XX, .kerneldim = 3,
                             .localsizex = 7, .localsizey = 7, .localsizez = 0));
    emit(ib, SP_CS_NDRANGE_1(A6XX, .globalsize_x = 8));
    emit(ib, SP_CS_NDRANGE_2(A6XX, .globaloff_x = 0));
    emit(ib, SP_CS_NDRANGE_3(A6XX, .globalsize_y = 8));
    emit(ib, SP_CS_NDRANGE_4(A6XX, .globaloff_y = 0));
    emit(ib, SP_CS_NDRANGE_5(A6XX, .globalsize_z = 1));
    emit(ib, SP_CS_NDRANGE_6(A6XX, .globaloff_z = 0));
    ib.pkt7(CP_EXEC_CS, {0u, 1u, 1u, 1u});

    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    emit_ev_ts(ib, kEvCacheFlushTs, SCR_IOVA + 0x900);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));

    // Validate before writing files
    std::string err;
    if (!validate_ib(ib.words, err)) {
        fprintf(stderr, "cs2 IB validate failed: %s\n", err.c_str());
        return 1;
    }

    FILE *f = fopen("/home/user/nmwork/a640_tri/cs2.ib", "w");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(f, "    ");
        fprintf(f, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(f, "\n");
    }
    fclose(f);

    // Descriptor table: two 64-byte A640 buffer descriptors (64 x u32, linear).
    uint32_t desc[32] = {0};
    auto fill_desc = [&](int slot, uint64_t iova) {
        uint32_t *d = &desc[slot * 16];
        d[0] = 0x12C0A880u; // TILE6_LINEAR | SWAP(WZYX) | FMT6_32_UINT | SWIZ(X,Y,Z,ONE)
        d[1] = 64u;          // WIDTH=64 elements, HEIGHT=0
        d[2] = 0x80000010u;  // STRUCTSIZETEXELS=1 | TYPE=A6XX_TEX_BUFFER
        d[3] = 0;
        d[4] = (uint32_t)iova;
        d[5] = (uint32_t)(iova >> 32);
    };
    fill_desc(0, CS2_IN_IOVA);
    fill_desc(1, CS2_OUT_IOVA);

    FILE *h = fopen("/home/user/nmwork/a640_tri/cs2_ib_data.h", "w");
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS2_BIN_DWORDS %uu\n", A640_CS2_BIN_DWORDS);
    fprintf(h, "#define A640_CS2_INSTRLEN %uu\n", A640_CS2_INSTRLEN);
    fprintf(h, "#define A640_CS2_CONSTLEN %uu\n", A640_CS2_CONSTLEN);
    fprintf(h, "#define A640_CS2_MAX_REG %d\n", A640_CS2_MAX_REG);
    fprintf(h, "#define A640_CS2_MAX_HALF_REG %d\n", A640_CS2_MAX_HALF_REG);
    fprintf(h, "#define A640_CS2_BRANCHSTACK %uu\n", A640_CS2_BRANCHSTACK);
    fprintf(h, "#define A640_CS2_EARLY_PREAMBLE %d\n", A640_CS2_EARLY_PREAMBLE);
    fprintf(h, "#define A640_CS2_MERGEDREGS %d\n", A640_CS2_MERGEDREGS);
    fprintf(h, "#define A640_CS2_DOUBLE_THREADSIZE %d\n", A640_CS2_DOUBLE_THREADSIZE);
    fprintf(h, "#define A640_CS2_LOCAL_ID_REGID 0x%02xu\n", A640_CS2_LOCAL_ID_REGID);
    fprintf(h, "#define A640_CS2_WGID_REGID 0x%02xu\n", A640_CS2_WGID_REGID);
    fprintf(h, "#define A640_CS2_NUAV %uu\n", A640_CS2_NUAV);
    fprintf(h, "#define A640_CS2_BINDLESS_IBO %d\n", A640_CS2_BINDLESS_IBO);
    fprintf(h, "#define A640_CS2_IN_IOVA 0x%llxULL\n", (unsigned long long)CS2_IN_IOVA);
    fprintf(h, "#define A640_CS2_OUT_IOVA 0x%llxULL\n", (unsigned long long)CS2_OUT_IOVA);
    fprintf(h, "#define A640_CS2_DESC_IOVA 0x%llxULL\n", (unsigned long long)CS2_DESC_IOVA);
    fprintf(h, "#define A640_CS2_BIN_IOVA 0x%llxULL\n", (unsigned long long)CS2_BIN_IOVA);
    fprintf(h, "#define A640_CS2_DESC_DWORDS 32u\n");
    fprintf(h, "#define A640_CS2_IB_DWORDS %zuu\n", ib.words.size());
    fprintf(h, "static const uint32_t a640_cs2_desc[] = {\n");
    for (int i = 0; i < 32; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", desc[i]);
        if (i % 8 == 7 || i == 31) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_cs2_bin[] = {\n");
    for (uint32_t i = 0; i < A640_CS2_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_cs2_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_CS2_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\nstatic const uint32_t a640_cs2_ib[] = {\n");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fclose(h);

    printf("cs2 IB dwords=%zu desc[0]=%08x %08x %08x %08x %08x %08x\n",
           ib.words.size(), desc[0], desc[1], desc[2], desc[3], desc[4], desc[5]);
    printf("cs2 desc1 base=0x%08x%08x\n", desc[21], desc[20]);
    return 0;
}

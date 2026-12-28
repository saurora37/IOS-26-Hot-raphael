// Build an A640 compute smoke IB: 8x8 workgroup CS (Mesa IR3 STG) writing
// 64 x uint32 (0xc0de0000 | local_idx) to A640_CS_OUT_IOVA.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <initializer_list>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include "a640_cs_meta.h"

using namespace a640;

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t SCR_OFF  = 0x1C20000ull; // scratch (zeroed by kernel)
static constexpr uint64_t CS_OUT_OFF = 0x1C66000ull; // 64 dwords output (256B)
static constexpr uint64_t CS_BIN_OFF = 0x1C67000ull; // 32 dwords CS code
static constexpr uint64_t SCR_IOVA   = POOL_IOVA_BASE + SCR_OFF;
static constexpr uint64_t CS_OUT_IOVA = POOL_IOVA_BASE + CS_OUT_OFF;
static constexpr uint64_t CS_BIN_IOVA = POOL_IOVA_BASE + CS_BIN_OFF;

static_assert(CS_OUT_IOVA == A640_CS_OUT_IOVA, "CS_OUT_IOVA must match compiled shader constant");

static constexpr uint32_t kEvCacheFlushTs = 0x04;   // CACHE_FLUSH_TS (needs seqno)
static constexpr uint32_t kEvCacheInvalidate = 0x31; // CACHE_INVALIDATE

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

    // Global clean state before compute (mirror Stage 1d prologue minimal subset).
    emit_ev(ib, kEvCacheInvalidate);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    ib.pkt7(CP_SET_MODE, {0u});

    // Compute SP state (Turnip tu6_emit_cs_config / tu6_emit_xs_config).
    emit(ib, SP_UPDATE_CNTL(A6XX, .cs_state = true, .cs_uav = true,
                            .cs_shared_const = false));
    emit(ib, SP_CS_CONST_CONFIG(A6XX, .constlen = A640_CS_CONSTLEN,
                                .enabled = true,
                                .read_imm_shared_consts = false));
    emit(ib, A6XX_SP_CS_CONFIG(.enabled = true, .ntex = 0, .nsamp = 0, .nuav = 0));
    emit(ib, A6XX_SP_CS_CNTL_0(
        .threadmode = MULTI,
        .halfregfootprint = (uint32_t)(A640_CS_MAX_HALF_REG + 1),
        .fullregfootprint = (uint32_t)(A640_CS_MAX_REG + 1),
        .branchstack = A640_CS_BRANCHSTACK,
        .threadsize = THREAD64,
        .computerrmodeen = false,
        .earlypreamble = A640_CS_EARLY_PREAMBLE ? true : false,
        .mergedregs = A640_CS_MERGEDREGS ? true : false));
    emit(ib, A6XX_SP_CS_INSTR_SIZE(.sp_cs_instr_size = A640_CS_INSTRLEN));
    emit(ib, A6XX_SP_CS_PROGRAM_COUNTER_OFFSET(.sp_cs_program_counter_offset = 0));
    {
        struct A6XX_SP_CS_BASE f = {};
        f.qword = CS_BIN_IOVA;
        auto p = pack_A6XX_SP_CS_BASE(f);
        emit_addr(ib, p.reg, CS_BIN_IOVA);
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
        .wgidconstid = A640_CS_WGID_REGID,
        .wgsizeconstid = 0xfc,
        .wgoffsetconstid = 0xfc,
        .localidregid = A640_CS_LOCAL_ID_REGID));
    emit(ib, SP_CS_WGE_CNTL(A6XX, .linearlocalidregid = 0xfc, .threadsize = THREAD64));

    // Preload CS instruction cache and push c0 vec4 constants.
    emit_shader_preload(ib, CS_BIN_IOVA, A640_CS_INSTRLEN, SB6_CS_SHADER,
                        CP_LOAD_STATE6_FRAG, 64);
    const uint32_t cs_consts[4] = {
        (uint32_t)CS_OUT_IOVA,
        0xC0DE0000u,
        0xD0D0D0D0u,
        0xD0D0D0D0u,
    };
    if (A640_CS_CONSTLEN < 4) {
        fprintf(stderr, "CS constlen too small: %u\n", (unsigned)A640_CS_CONSTLEN);
        return 1;
    }
    emit_imm_consts(ib, 0, 4, cs_consts, SB6_CS_SHADER, CP_LOAD_STATE6_FRAG);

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

    // Wait for completion and flush caches so CPU sees STG results.
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    emit_ev_ts(ib, kEvCacheFlushTs, SCR_IOVA + 0x900);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));

    std::string err;
    if (!validate_ib(ib.words, err)) {
        fprintf(stderr, "cs IB validate failed: %s\n", err.c_str());
        return 1;
    }

    FILE *f = fopen("/home/user/nmwork/a640_tri/cs.ib", "w");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(f, "    ");
        fprintf(f, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(f, "\n");
    }
    fclose(f);

    FILE *h = fopen("/home/user/nmwork/a640_tri/cs_ib_data.h", "w");
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS_BIN_DWORDS %uu\n", A640_CS_BIN_DWORDS);
    fprintf(h, "#define A640_CS_INSTRLEN %uu\n", A640_CS_INSTRLEN);
    fprintf(h, "#define A640_CS_CONSTLEN %uu\n", A640_CS_CONSTLEN);
    fprintf(h, "#define A640_CS_MAX_REG %d\n", A640_CS_MAX_REG);
    fprintf(h, "#define A640_CS_MAX_HALF_REG %d\n", A640_CS_MAX_HALF_REG);
    fprintf(h, "#define A640_CS_BRANCHSTACK %uu\n", A640_CS_BRANCHSTACK);
    fprintf(h, "#define A640_CS_EARLY_PREAMBLE %d\n", A640_CS_EARLY_PREAMBLE);
    fprintf(h, "#define A640_CS_MERGEDREGS %d\n", A640_CS_MERGEDREGS);
    fprintf(h, "#define A640_CS_DOUBLE_THREADSIZE %d\n", A640_CS_DOUBLE_THREADSIZE);
    fprintf(h, "#define A640_CS_LOCAL_ID_REGID 0x%02xu\n", A640_CS_LOCAL_ID_REGID);
    fprintf(h, "#define A640_CS_WGID_REGID 0x%02xu\n", A640_CS_WGID_REGID);
    fprintf(h, "#define A640_CS_OUT_IOVA 0x%llxULL\n", (unsigned long long)A640_CS_OUT_IOVA);
    fprintf(h, "#define A640_CS_IB_DWORDS %zuu\n", ib.words.size());
    fprintf(h, "static const uint32_t a640_cs_bin[] = {\n");
    for (uint32_t i = 0; i < A640_CS_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_cs_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_CS_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\nstatic const uint32_t a640_cs_ib[] = {\n");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fclose(h);

    printf("cs IB dwords=%zu\n", ib.words.size());
    printf("cs constants: out=0x%08x magic=0x%08x\n", cs_consts[0], cs_consts[1]);
    return 0;
}

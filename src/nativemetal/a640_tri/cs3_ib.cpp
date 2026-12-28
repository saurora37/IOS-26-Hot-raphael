// Build an A640 Stage 1g compute IB: 8x8 workgroup CS (Mesa IR3 ldc + ldib/stib)
// reading 64 x u32 from bindless SSBO descriptor 0, a uvec4 from bindless UBO
// descriptor 2 (64B UBO descriptor: BASE_LO + BASE_HI|SIZE in vec4 units), and
// writing ((in ^ u.x) + u.y*3 + u.z*5 + u.w*7 + idx) to SSBO descriptor 1.
// Descriptor table has 3 x 64B slots (0/1 SSBO, 2 UBO).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <initializer_list>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include "a640_cs3_meta.h"

using namespace a640;

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t SCR_OFF       = 0x1C20000ull;
static constexpr uint64_t CS3_IN_OFF    = 0x1C6A000ull; // 64 dwords = 256 B
static constexpr uint64_t CS3_OUT_OFF   = 0x1C6A400ull; // 128 dwords = 512 B
static constexpr uint64_t CS3_UBO_OFF   = 0x1C6A800ull; // 16 dwords = 64 B UBO
static constexpr uint64_t CS3_DESC_OFF  = 0x1C6AC00ull; // 3 x 64 B descriptor table
static constexpr uint64_t CS3_BIN_OFF   = 0x1C6B000ull; // 64 dwords CS code (256 B)
static constexpr uint64_t SCR_IOVA      = POOL_IOVA_BASE + SCR_OFF;
static constexpr uint64_t CS3_IN_IOVA   = POOL_IOVA_BASE + CS3_IN_OFF;
static constexpr uint64_t CS3_OUT_IOVA  = POOL_IOVA_BASE + CS3_OUT_OFF;
static constexpr uint64_t CS3_UBO_IOVA  = POOL_IOVA_BASE + CS3_UBO_OFF;
static constexpr uint64_t CS3_DESC_IOVA = POOL_IOVA_BASE + CS3_DESC_OFF;
static constexpr uint64_t CS3_BIN_IOVA  = POOL_IOVA_BASE + CS3_BIN_OFF;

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
    emit(ib, SP_CS_CONST_CONFIG(A6XX, .constlen = A640_CS3_CONSTLEN,
                                .enabled = true,
                                .read_imm_shared_consts = false));
    emit(ib, A6XX_SP_CS_CONFIG(
        .bindless_uav = A640_CS3_BINDLESS_IBO ? true : false,
        .bindless_ubo = A640_CS3_BINDLESS_UBO ? true : false,
        .enabled = true, .ntex = 0, .nsamp = 0, .nuav = A640_CS3_NUAV));
    emit(ib, A6XX_SP_CS_CNTL_0(
        .threadmode = MULTI,
        .halfregfootprint = (uint32_t)(A640_CS3_MAX_HALF_REG + 1),
        .fullregfootprint = (uint32_t)(A640_CS3_MAX_REG + 1),
        .branchstack = A640_CS3_BRANCHSTACK,
        .threadsize = THREAD64,
        .computerrmodeen = false,
        .earlypreamble = A640_CS3_EARLY_PREAMBLE ? true : false,
        .mergedregs = A640_CS3_MERGEDREGS ? true : false));
    emit(ib, A6XX_SP_CS_INSTR_SIZE(.sp_cs_instr_size = A640_CS3_INSTRLEN));
    emit(ib, A6XX_SP_CS_PROGRAM_COUNTER_OFFSET(.sp_cs_program_counter_offset = 0));
    {
        struct A6XX_SP_CS_BASE f = {};
        f.qword = CS3_BIN_IOVA;
        auto p = pack_A6XX_SP_CS_BASE(f);
        emit_addr(ib, p.reg, CS3_BIN_IOVA);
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
        .wgidconstid = A640_CS3_WGID_REGID,
        .wgsizeconstid = 0xfc,
        .wgoffsetconstid = 0xfc,
        .localidregid = A640_CS3_LOCAL_ID_REGID));
    emit(ib, SP_CS_WGE_CNTL(A6XX, .linearlocalidregid = 0xfc, .threadsize = THREAD64));

    // Bindless descriptor table base for set 0 (64-byte descriptors):
    // value = table_iova | BINDLESS_DESCRIPTOR_64B (3).  Mirror SP_CS and HLSQ_CS.
    const uint32_t bindless_desc = (uint32_t)(CS3_DESC_IOVA & ~0x3ull) | 3u;
    emit_addr(ib, kSpCsBindlessBase0, bindless_desc);
    emit_addr(ib, kHlsqCsBindlessBase0, bindless_desc);
    emit(ib, SP_UPDATE_CNTL(A6XX, .cs_state = true, .cs_uav = true,
                            .cs_shared_const = false, .cs_bindless = 0x1f));

    // Preload CS instruction cache and push immediate constants at the
    // compiler-assigned uniform const offset (c8 = vec4 8 for this shader).
    emit_shader_preload(ib, CS3_BIN_IOVA, A640_CS3_INSTRLEN, SB6_CS_SHADER,
                        CP_LOAD_STATE6_FRAG, 64);
    if (A640_CS3_CONSTLEN < A640_CS3_IMM_BASE_VEC4 + 1) {
        fprintf(stderr, "CS3 constlen too small: %u\n", (unsigned)A640_CS3_CONSTLEN);
        return 1;
    }
    emit_imm_consts(ib, A640_CS3_IMM_BASE_VEC4, A640_CS3_IMM_COUNT, a640_cs3_imm,
                    SB6_CS_SHADER, CP_LOAD_STATE6_FRAG);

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
        fprintf(stderr, "cs3 IB validate failed: %s\n", err.c_str());
        return 1;
    }

    FILE *f = fopen("/home/user/nmwork/a640_tri/cs3.ib", "w");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(f, "    ");
        fprintf(f, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(f, "\n");
    }
    fclose(f);

    // Descriptor table: three 64-byte slots: slot 0/1 = A640 buffer descriptors
    // (64 x u32, linear) for SSBO in/out; slot 2 = A640 UBO descriptor
    // (UBO_0_BASE_LO = va[31:0], UBO_1_BASE_HI|UBO_1_SIZE << 17; SIZE in vec4s = 4).
    uint32_t desc[48] = {0};
    auto fill_desc = [&](int slot, uint64_t iova) {
        uint32_t *d = &desc[slot * 16];
        d[0] = 0x12C0A880u; // TILE6_LINEAR | SWAP(WZYX) | FMT6_32_UINT | SWIZ(X,Y,Z,ONE)
        d[1] = 64u;          // WIDTH=64 elements, HEIGHT=0
        d[2] = 0x80000010u;  // STRUCTSIZETEXELS=1 | TYPE=A6XX_TEX_BUFFER
        d[3] = 0;
        d[4] = (uint32_t)iova;
        d[5] = (uint32_t)(iova >> 32);
    };
    fill_desc(0, CS3_IN_IOVA);
    fill_desc(1, CS3_OUT_IOVA);
    desc[32] = (uint32_t)CS3_UBO_IOVA;
    desc[33] = (uint32_t)(CS3_UBO_IOVA >> 32) | (4u << 17); // 64 B = 4 vec4

    FILE *h = fopen("/home/user/nmwork/a640_tri/cs3_ib_data.h", "w");
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS3_BIN_DWORDS %uu\n", A640_CS3_BIN_DWORDS);
    fprintf(h, "#define A640_CS3_INSTRLEN %uu\n", A640_CS3_INSTRLEN);
    fprintf(h, "#define A640_CS3_CONSTLEN %uu\n", A640_CS3_CONSTLEN);
    fprintf(h, "#define A640_CS3_MAX_REG %d\n", A640_CS3_MAX_REG);
    fprintf(h, "#define A640_CS3_MAX_HALF_REG %d\n", A640_CS3_MAX_HALF_REG);
    fprintf(h, "#define A640_CS3_BRANCHSTACK %uu\n", A640_CS3_BRANCHSTACK);
    fprintf(h, "#define A640_CS3_EARLY_PREAMBLE %d\n", A640_CS3_EARLY_PREAMBLE);
    fprintf(h, "#define A640_CS3_MERGEDREGS %d\n", A640_CS3_MERGEDREGS);
    fprintf(h, "#define A640_CS3_DOUBLE_THREADSIZE %d\n", A640_CS3_DOUBLE_THREADSIZE);
    fprintf(h, "#define A640_CS3_LOCAL_ID_REGID 0x%02xu\n", A640_CS3_LOCAL_ID_REGID);
    fprintf(h, "#define A640_CS3_WGID_REGID 0x%02xu\n", A640_CS3_WGID_REGID);
    fprintf(h, "#define A640_CS3_NUAV %uu\n", A640_CS3_NUAV);
    fprintf(h, "#define A640_CS3_BINDLESS_IBO %d\n", A640_CS3_BINDLESS_IBO);
    fprintf(h, "#define A640_CS3_BINDLESS_UBO %d\n", A640_CS3_BINDLESS_UBO);
    fprintf(h, "#define A640_CS3_IMM_BASE_VEC4 %uu\n", A640_CS3_IMM_BASE_VEC4);
    fprintf(h, "#define A640_CS3_IMM_COUNT %uu\n", A640_CS3_IMM_COUNT);
    fprintf(h, "static const uint32_t a640_cs3_imm[] = {");
    for (unsigned i = 0; i < A640_CS3_IMM_COUNT && i < 16; i++) fprintf(h, "0x%08xu%s", a640_cs3_imm[i], (i + 1 < A640_CS3_IMM_COUNT && i < 15) ? "," : "");
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS3_IN_OFF 0x%llxULL\n", (unsigned long long)CS3_IN_OFF);
    fprintf(h, "#define A640_CS3_OUT_OFF 0x%llxULL\n", (unsigned long long)CS3_OUT_OFF);
    fprintf(h, "#define A640_CS3_UBO_OFF 0x%llxULL\n", (unsigned long long)CS3_UBO_OFF);
    fprintf(h, "#define A640_CS3_DESC_OFF 0x%llxULL\n", (unsigned long long)CS3_DESC_OFF);
    fprintf(h, "#define A640_CS3_BIN_OFF 0x%llxULL\n", (unsigned long long)CS3_BIN_OFF);
    fprintf(h, "#define A640_CS3_IN_IOVA 0x%llxULL\n", (unsigned long long)CS3_IN_IOVA);
    fprintf(h, "#define A640_CS3_OUT_IOVA 0x%llxULL\n", (unsigned long long)CS3_OUT_IOVA);
    fprintf(h, "#define A640_CS3_UBO_IOVA 0x%llxULL\n", (unsigned long long)CS3_UBO_IOVA);
    fprintf(h, "#define A640_CS3_DESC_IOVA 0x%llxULL\n", (unsigned long long)CS3_DESC_IOVA);
    fprintf(h, "#define A640_CS3_BIN_IOVA 0x%llxULL\n", (unsigned long long)CS3_BIN_IOVA);
    fprintf(h, "#define A640_CS3_DESC_DWORDS 48u\n");
    fprintf(h, "#define A640_CS3_IB_DWORDS %zuu\n", ib.words.size());
    fprintf(h, "static const uint32_t a640_cs3_desc[] = {\n");
    for (int i = 0; i < 48; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", desc[i]);
        if (i % 8 == 7 || i == 47) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_cs3_bin[] = {\n");
    for (uint32_t i = 0; i < A640_CS3_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_cs3_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_CS3_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\nstatic const uint32_t a640_cs3_ib[] = {\n");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fclose(h);

    printf("cs3 IB dwords=%zu desc[0]=%08x %08x %08x %08x %08x %08x desc[2]=%08x %08x\n",
           ib.words.size(), desc[0], desc[1], desc[2], desc[3], desc[4], desc[5],
           desc[32], desc[33]);
    printf("cs3 desc1 base=0x%08x%08x\n", desc[21], desc[20]);
    return 0;
}

// Build an A640 sysmem 3D varying-color triangle IB (Mesa IR3 VS/FS) for Stage 1d texture sampling.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <initializer_list>
#include "a640_pm4.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include "a640_tex_meta.h"
#include "a640_tex2_meta.h"

using namespace a640;

static constexpr uint64_t POOL_IOVA_BASE = 0x10000000ull;
static constexpr uint64_t RT_OFF   = 0x1C10000ull; // reuse stage1 dst
static constexpr uint64_t SCR_OFF  = 0x1C20000ull; // scratch (zeroed by kernel)
static constexpr uint64_t VS_OFF   = 0x1C50000ull;
static constexpr uint64_t FS_OFF   = 0x1C58000ull;
static constexpr uint64_t RT_IOVA  = POOL_IOVA_BASE + RT_OFF;
static constexpr uint64_t SCR_IOVA = POOL_IOVA_BASE + SCR_OFF;
static constexpr uint64_t VS_IOVA  = POOL_IOVA_BASE + VS_OFF;
static constexpr uint64_t FS_IOVA  = POOL_IOVA_BASE + FS_OFF;
static constexpr uint64_t FS2_OFF  = 0x1C5D000ull;
static constexpr uint64_t FS2_IOVA = POOL_IOVA_BASE + FS2_OFF;
static constexpr uint64_t TEX_OFF     = 0x1C60000ull;
static constexpr uint64_t TEXDESC_OFF = 0x1C64000ull;
static constexpr uint64_t SAMP_OFF    = 0x1C64100ull;
static constexpr uint64_t TEX_IOVA     = POOL_IOVA_BASE + TEX_OFF;
static constexpr uint64_t TEXDESC_IOVA = POOL_IOVA_BASE + TEXDESC_OFF;
static constexpr uint64_t SAMP_IOVA    = POOL_IOVA_BASE + SAMP_OFF;

static constexpr uint32_t kEvCacheFlushTs = 0x04;
static constexpr uint32_t kEvPcCcuInvalidateColor = 0x19;
static constexpr uint32_t kEvPcCcuInvalidateDepth = 0x18;
static constexpr uint32_t kEvPcCcuFlushDepthTs = 0x1c;
static constexpr uint32_t kEvPcCcuFlushColorTs = 0x1d;
static constexpr uint32_t kEvCacheInvalidate = 0x31;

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
// CP_REG_WRITE packet (tracker, reg, value) as Turnip uses for tracked regs.
static void emit_cp_reg_write(Ib &ib, enum reg_tracker tracker, fd_reg_pair p) {
    ib.pkt7(CP_REG_WRITE, {CP_REG_WRITE_0_TRACKER(tracker), p.reg, (uint32_t)p.value});
}
// 64-bit register emitted as two consecutive register dwords via PKT4 count=2.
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
static void emit_imm_consts(Ib &ib, uint64_t dummy_iova, uint32_t base_vec4,
                            uint32_t count_dwords, const uint32_t *vals,
                            uint32_t block, uint32_t op) {
    if (!count_dwords) return;
    uint32_t nvec4 = (count_dwords + 3) / 4;
    uint32_t cfg = CP_LOAD_STATE6_0_DST_OFF(base_vec4) |
                   CP_LOAD_STATE6_0_STATE_TYPE(ST6_CONSTANTS) |
                   CP_LOAD_STATE6_0_STATE_SRC(SS6_DIRECT) |
                   CP_LOAD_STATE6_0_STATE_BLOCK((enum a6xx_state_block)block) |
                   CP_LOAD_STATE6_0_NUM_UNIT(nvec4);
    (void)dummy_iova;
    std::vector<uint32_t> payload;
    payload.push_back(cfg);
    payload.push_back(0);
    payload.push_back(0);
    for (uint32_t i = 0; i < nvec4 * 4; i++)
        payload.push_back(i < count_dwords ? vals[i] : 0);
    ib.words.push_back(pkt7_header(op, (uint32_t)payload.size()));
    for (uint32_t v : payload) ib.words.push_back(v);
}

static void emit_vs_state(Ib &ib) {
    // SP_VS setup (from Turnip tu6_emit_xs / tu6_emit_xs_config)
    uint32_t threadsz = THREAD64;
    emit(ib, A6XX_SP_VS_CONFIG(.enabled = true));
    emit(ib, SP_VS_CONST_CONFIG(A6XX, .constlen = A640_TEX_VS_CONSTLEN, .enabled = true,
                                     .read_imm_shared_consts = false));
    emit(ib, A6XX_SP_VS_CNTL_0(
        .halfregfootprint = (uint32_t)(A640_TEX_VS_MAX_HALF_REG + 1),
        .fullregfootprint = (uint32_t)(A640_TEX_VS_MAX_REG + 1),
        .branchstack = A640_TEX_VS_BRANCHSTACK,
        .mergedregs = A640_TEX_VS_MERGEDREGS ? true : false,
        .earlypreamble = A640_TEX_VS_EARLY_PREAMBLE ? true : false));
    emit(ib, A6XX_SP_VS_INSTR_SIZE(.sp_vs_instr_size = A640_TEX_VS_INSTRLEN));
    emit(ib, A6XX_SP_VS_PROGRAM_COUNTER_OFFSET(.sp_vs_program_counter_offset = 0));
    // SP_VS_BASE (64-bit)
    {
        struct A6XX_SP_VS_BASE f = {};
        f.qword = VS_IOVA;
        auto p = pack_A6XX_SP_VS_BASE(f);
        emit_addr(ib, p.reg, VS_IOVA);
    }
    emit(ib, A6XX_SP_VS_PVT_MEM_PARAM(.memsizeperitem = 0, .hwstacksizeperthread = 0));
    {
        struct A6XX_SP_VS_PVT_MEM_BASE f = {};
        emit_addr(ib, pack_A6XX_SP_VS_PVT_MEM_BASE(f).reg, 0);
    }
    emit(ib, A6XX_SP_VS_PVT_MEM_SIZE(.totalpvtmemsize = 0, .perwavememlayout = 0));
    emit(ib, A6XX_SP_VS_PVT_MEM_STACK_OFFSET(.offset = 0));
    (void)threadsz;

    // preload instruction cache, then immediates if any
    emit_shader_preload(ib, VS_IOVA, A640_TEX_VS_INSTRLEN, SB6_VS_SHADER, CP_LOAD_STATE6_GEOM, 64);
    if (A640_TEX_VS_IMM_VEC4)
        emit_imm_consts(ib, 0, A640_TEX_VS_IMM_BASE, A640_TEX_VS_IMM_COUNT,
                        a640_tex_vs_imm, SB6_VS_SHADER, CP_LOAD_STATE6_GEOM);
}

static fd_reg_pair pack_prefetch_cmd(uint32_t i, uint32_t src, uint32_t samp_id,
                                     uint32_t tex_id, uint32_t dst, uint32_t wrmask,
                                     bool half, bool bindless,
                                     enum a6xx_tex_prefetch_cmd cmd) {
    fd_reg_pair p = {};
    p.reg = REG_A6XX_SP_PS_INITIAL_TEX_LOAD(i);
    p.value = A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_SRC(src) |
              A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_SAMP_ID(samp_id) |
              A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_TEX_ID(tex_id) |
              A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_DST(dst) |
              A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_WRMASK(wrmask) |
              (half ? A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_HALF : 0u) |
              (bindless ? A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_BINDLESS : 0u) |
              A6XX_SP_PS_INITIAL_TEX_LOAD_CMD_CMD(cmd);
    return p;
}

static bool patch_pkt4_reg(std::vector<uint32_t> &w, uint32_t reg, uint32_t value) {
    uint32_t hdr = pkt4_header(reg, 1);
    for (size_t i = 0; i + 1 < w.size(); i++) {
        if (w[i] == hdr) {
            w[i + 1] = value;
            return true;
        }
    }
    return false;
}

static bool erase_pkt4_reg(std::vector<uint32_t> &w, uint32_t reg) {
    uint32_t hdr = pkt4_header(reg, 1);
    for (size_t i = 0; i + 1 < w.size(); i++) {
        if (w[i] == hdr) {
            w.erase(w.begin() + (long)i, w.begin() + (long)i + 2);
            return true;
        }
    }
    return false;
}

static void emit_fs_state(Ib &ib) {
    uint32_t threadsz = A640_TEX_FS_DOUBLE_THREADSIZE ? THREAD128 : THREAD64;
    const bool has_ij_persp = A640_TEX_FS_IJ_PERSP_PIXEL_REGID != 0xfc;
    const bool has_ij_linear = A640_TEX_FS_IJ_LINEAR_PIXEL_REGID != 0xfc;
    const bool has_ij_persp_centroid = A640_TEX_FS_IJ_PERSP_CENTROID_REGID != 0xfc;
    const bool has_ij_linear_centroid = A640_TEX_FS_IJ_LINEAR_CENTROID_REGID != 0xfc;
    const bool has_ij_persp_sample = A640_TEX_FS_IJ_PERSP_SAMPLE_REGID != 0xfc;
    const bool has_ij_linear_sample = A640_TEX_FS_IJ_LINEAR_SAMPLE_REGID != 0xfc;
    const bool has_faceness = A640_TEX_FS_FACE_REGID != 0xfc;
    const bool has_centerhw = A640_TEX_FS_IJ_CENTER_RHW_REGID != 0xfc;
    const bool enable_varyings = A640_TEX_FS_TOTAL_IN != 0;
    /* 0369: Turnip sp_xs_config() advertises NTEX/NSAMP = shader's sampler count.
     * With NTEX=NSAMP=0 the SP/TPL1 sampler unit is not enabled for this stage and
     * texture sampling (both prefetch and SAML) returns 0. Both FS variants sample
     * one texture with sampler 0. */
    emit(ib, A6XX_SP_PS_CONFIG(.enabled = true, .ntex = 1, .nsamp = 1));
    emit(ib, SP_PS_CONST_CONFIG(A6XX, .constlen = A640_TEX_FS_CONSTLEN, .enabled = true,
                                     .read_imm_shared_consts = false));
    emit(ib, A6XX_SP_PS_CNTL_0(
        .threadmode = MULTI,
        .halfregfootprint = (uint32_t)(A640_TEX_FS_MAX_HALF_REG + 1),
        .fullregfootprint = (uint32_t)(A640_TEX_FS_MAX_REG + 1),
        .branchstack = A640_TEX_FS_BRANCHSTACK,
        .threadsize = (enum a6xx_threadsize)threadsz,
        .varying = A640_TEX_FS_TOTAL_IN ? true : false,
        .lodpixmask = A640_TEX_FS_NEED_FULL_QUAD ? true : false,
        .inoutregoverlap = true,
        .pixlodenable = A640_TEX_FS_NEED_PIXLOD ? true : false,
        .earlypreamble = A640_TEX_FS_EARLY_PREAMBLE ? true : false,
        .mergedregs = A640_TEX_FS_MERGEDREGS ? true : false));
    emit(ib, A6XX_SP_PS_INSTR_SIZE(.sp_ps_instr_size = A640_TEX_FS_INSTRLEN));
    emit(ib, A6XX_SP_PS_PROGRAM_COUNTER_OFFSET(.sp_ps_program_counter_offset = 0));
    {
        struct A6XX_SP_PS_BASE f = {};
        f.qword = FS_IOVA;
        emit_addr(ib, pack_A6XX_SP_PS_BASE(f).reg, FS_IOVA);
    }
    emit(ib, A6XX_SP_PS_PVT_MEM_PARAM(.memsizeperitem = 0, .hwstacksizeperthread = 0));
    {
        struct A6XX_SP_PS_PVT_MEM_BASE f = {};
        emit_addr(ib, pack_A6XX_SP_PS_PVT_MEM_BASE(f).reg, 0);
    }
    emit(ib, A6XX_SP_PS_PVT_MEM_SIZE(.totalpvtmemsize = 0, .perwavememlayout = 0));
    emit(ib, A6XX_SP_PS_PVT_MEM_STACK_OFFSET(.offset = 0));

    emit_shader_preload(ib, FS_IOVA, A640_TEX_FS_INSTRLEN, SB6_FS_SHADER, CP_LOAD_STATE6_FRAG, 64);
    if (A640_TEX_FS_IMM_VEC4)
        emit_imm_consts(ib, 0, A640_TEX_FS_IMM_BASE, A640_TEX_FS_IMM_COUNT,
                        a640_tex_fs_imm, SB6_FS_SHADER, CP_LOAD_STATE6_FRAG);

    static_assert(A640_TEX_FS_NUM_PREFETCH <= 1, "only one prefetch wired");
    emit(ib, A6XX_SP_PS_INITIAL_TEX_LOAD_CNTL(.count = A640_TEX_FS_NUM_PREFETCH,
                                              .ij_write_disable = !has_ij_persp,
                                              .endofquad = A640_TEX_FS_PREFETCH_END_OF_QUAD ? true : false));
    if (A640_TEX_FS_NUM_PREFETCH) {
        // Turnip requires the prefetch barycentric sysval to be pinned at r0.x.
        static_assert(A640_TEX_FS_PREFETCH_BARY_TYPE == 0, "expect IJ_PERSP_PIXEL");
        static_assert(A640_TEX_FS_IJ_PERSP_PIXEL_REGID == 0x00u, "prefetch bary must be r0.x");
        emit(ib, pack_prefetch_cmd(0, A640_TEX_FS_PREFETCH_0_SRC,
             A640_TEX_FS_PREFETCH_0_SAMP_ID, A640_TEX_FS_PREFETCH_0_TEX_ID,
             A640_TEX_FS_PREFETCH_0_DST, A640_TEX_FS_PREFETCH_0_WRMASK,
             A640_TEX_FS_PREFETCH_0_HALF, A640_TEX_FS_PREFETCH_0_BINDLESS,
             TEX_PREFETCH_SAM));
        emit(ib, A6XX_SP_PS_INITIAL_TEX_INDEX_CMD(0,
             .samp_id = A640_TEX_FS_PREFETCH_0_SAMP_BINDLESS_ID,
             .tex_id = A640_TEX_FS_PREFETCH_0_TEX_BINDLESS_ID));
    }
    emit(ib, SP_LB_PARAM_LIMIT(A6XX, .primallocthreshold = 0x7));
    emit(ib, SP_PS_WAVE_CNTL(A6XX, .threadsize = (enum a6xx_threadsize)threadsz,
                                  .varyings = enable_varyings));
    emit(ib, SP_REG_PROG_ID_0(A6XX,
                                   .faceregid = A640_TEX_FS_FACE_REGID,
                                   .sampleid = A640_TEX_FS_SAMPLEID_REGID,
                                   .samplemask = A640_TEX_FS_SAMPLEMASK_REGID,
                                   .centerrhw = A640_TEX_FS_IJ_CENTER_RHW_REGID));
    emit(ib, SP_REG_PROG_ID_1(A6XX,
                                   .ij_persp_pixel = A640_TEX_FS_IJ_PERSP_PIXEL_REGID,
                                   .ij_linear_pixel = A640_TEX_FS_IJ_LINEAR_PIXEL_REGID,
                                   .ij_persp_centroid = A640_TEX_FS_IJ_PERSP_CENTROID_REGID,
                                   .ij_linear_centroid = A640_TEX_FS_IJ_LINEAR_CENTROID_REGID));
    emit(ib, SP_REG_PROG_ID_2(A6XX,
                                   .ij_persp_sample = A640_TEX_FS_IJ_PERSP_SAMPLE_REGID,
                                   .ij_linear_sample = A640_TEX_FS_IJ_LINEAR_SAMPLE_REGID,
                                   .xycoordregid = A640_TEX_FS_XYCOORD_REGID,
                                   .zwcoordregid = A640_TEX_FS_XYCOORD_REGID != 0xfc ?
                                       A640_TEX_FS_XYCOORD_REGID + 2 : 0xfc));
    emit(ib, SP_REG_PROG_ID_3(A6XX, .linelengthregid = 0xfc, .foveationqualityregid = 0xfc));
    emit(ib, GRAS_CL_INTERP_CNTL(A6XX,
                                      .ij_persp_pixel = has_ij_persp,
                                      .ij_persp_centroid = has_ij_persp_centroid,
                                      .ij_persp_sample = has_ij_persp_sample,
                                      .ij_linear_pixel = has_ij_linear,
                                      .ij_linear_centroid = has_ij_linear_centroid,
                                      .ij_linear_sample = has_ij_linear_sample,
                                      .coord_mask = A640_TEX_FS_FRAGCOORD_MASK,
                                      .faceness = has_faceness,
                                      .centerrhw = has_centerhw));
    emit(ib, A6XX_RB_INTERP_CNTL(.ij_persp_pixel = has_ij_persp,
                                 .ij_persp_centroid = has_ij_persp_centroid,
                                 .ij_persp_sample = has_ij_persp_sample,
                                 .ij_linear_pixel = has_ij_linear,
                                 .ij_linear_centroid = has_ij_linear_centroid,
                                 .ij_linear_sample = has_ij_linear_sample,
                                 .coord_mask = A640_TEX_FS_FRAGCOORD_MASK,
                                 .interp_en = enable_varyings));
    emit(ib, A6XX_RB_PS_INPUT_CNTL(.samplemask = A640_TEX_FS_SAMPLEMASK_REGID != 0xfc,
                                   .faceness = has_faceness,
                                   .sampleid = A640_TEX_FS_SAMPLEID_REGID != 0xfc,
                                   .fragcoordsamplemode = FRAGCOORD_CENTER,
                                   .centerrhw = has_centerhw));
    emit(ib, A6XX_RB_PS_SAMPLEFREQ_CNTL(.dword = 0));
    emit(ib, GRAS_LRZ_PS_INPUT_CNTL(A6XX, .dword = 0));
    emit(ib, A6XX_GRAS_LRZ_PS_SAMPLEFREQ_CNTL(.dword = 0));

    // VPC varying interpolation modes: color varying 4 components, default smooth (0).
    ib.pkt4(REG_A6XX_VPC_VARYING_INTERP_MODE(0), 0);
    ib.pkt4(REG_A6XX_VPC_VARYING_REPLACE_MODE(0), 0);
    const uint32_t varmask[4] = {
        A640_TEX_VARMASK_0, A640_TEX_VARMASK_1,
        A640_TEX_VARMASK_2, A640_TEX_VARMASK_3,
    };
    for (int i = 0; i < 4; i++)
        emit(ib, VPC_VARYING_LM_TRANSFER_CNTL_DISABLE(A6XX, i, .dword = ~varmask[i]));
    emit(ib, VPC_PS_CNTL(A6XX, .numnonposvar = A640_TEX_FS_TOTAL_IN,
                              .primidloc = 0xff, .varying = enable_varyings,
                              .viewidloc = 0xff));

    // FS outputs (single RT0)
    emit(ib, A6XX_SP_PS_OUTPUT_CNTL(.dual_color_in_enable = false,
                                    .depth_regid = 0xfc, .sampmask_regid = 0xfc,
                                    .stencilref_regid = 0xfc));
    emit(ib, A6XX_SP_PS_OUTPUT_REG(0, .regid = A640_TEX_FS_MRT_REGID, .half_precision = false));
    emit(ib, A6XX_SP_PS_OUTPUT_MASK(.rt0 = 0xf));
    emit(ib, A6XX_RB_PS_OUTPUT_CNTL(.dual_color_in_enable = false, .frag_writes_z = false,
                                    .frag_writes_sampmask = false, .frag_writes_stencilref = false));
    emit(ib, A6XX_RB_PS_OUTPUT_MASK(.rt0 = 0xf));
}

static void emit_tex_state(Ib &ib) {
    // 0368: Turnip tu_cs_emit_setup_state() global SP/TPL1 mode registers.
    // Stage1c never touched TPL1, so the IB left TPL1_MODE_CNTL/SP_MODE_CNTL at
    // reset values (ISAMMODE != GL, destdatatypeoverride off); on A640 texture
    // sampling then returns all-zero RGBA instead of rejecting the draw.
    emit(ib, A6XX_SP_NC_MODE_CNTL_2(.dword = 0));
    emit(ib, A6XX_SP_PERFCTR_SHADER_MASK(.vs = true, .hs = true, .ds = true,
                                           .gs = true, .fs = true, .cs = true));
    ib.pkt4(0xb605, 0x44); // TPL1_UNKNOWN_B605 (Turnip A6XX setup)
    emit(ib, A6XX_TPL1_PS_ROTATION_CNTL(.dword = 0));
    emit(ib, A6XX_SP_UNKNOWN_A9A8(.dword = 0));
    emit(ib, A6XX_SP_MODE_CNTL(.constant_demotion_enable = true,
                               .isammode = ISAMMODE_GL,
                               .shared_consts_enable = false));
    emit(ib, A6XX_TPL1_PS_SWIZZLE_CNTL(.dword = 0));
    // REG_A6XX_TPL1_MODE_CNTL = 0xb309: ISAMMODE_GL(2) | TEXCOORDROUNDMODE=0 |
    // ARRAYCOORDROUNDMODE=0 | NEARESTMIPSNAP=CLAMP_ROUND_TRUNCATE(1)<<5 |
    // DESTDATATYPEOVERRIDE(1)<<7 = 0xa2.
    ib.pkt4(0xb309, 0xa2);
    ib.pkt4(0xab20, 0); // REG_A6XX_SP_GFX_USIZE (Turnip setup default)

    // Mirror Turnip r3d_src_common(): upload sampler (4 dwords/16B) and
    // texture descriptor (16 dwords/64B) via CP_LOAD_STATE6_FRAG SB6_FS_TEX.
    uint32_t samp_cfg = CP_LOAD_STATE6_0_DST_OFF(0) |
                        CP_LOAD_STATE6_0_STATE_TYPE(ST6_SHADER) |
                        CP_LOAD_STATE6_0_STATE_SRC(SS6_INDIRECT) |
                        CP_LOAD_STATE6_0_STATE_BLOCK(SB6_FS_TEX) |
                        CP_LOAD_STATE6_0_NUM_UNIT(1);
    ib.pkt7(CP_LOAD_STATE6_FRAG, {samp_cfg, (uint32_t)SAMP_IOVA, (uint32_t)(SAMP_IOVA >> 32)});
    emit_addr(ib, REG_A6XX_SP_PS_SAMPLER_BASE, SAMP_IOVA);

    uint32_t tex_cfg = CP_LOAD_STATE6_0_DST_OFF(0) |
                       CP_LOAD_STATE6_0_STATE_TYPE(ST6_CONSTANTS) |
                       CP_LOAD_STATE6_0_STATE_SRC(SS6_INDIRECT) |
                       CP_LOAD_STATE6_0_STATE_BLOCK(SB6_FS_TEX) |
                       CP_LOAD_STATE6_0_NUM_UNIT(1);
    ib.pkt7(CP_LOAD_STATE6_FRAG, {tex_cfg, (uint32_t)TEXDESC_IOVA, (uint32_t)(TEXDESC_IOVA >> 32)});
    emit_addr(ib, REG_A6XX_SP_PS_TEXMEMOBJ_BASE, TEXDESC_IOVA);
    ib.pkt4(REG_A6XX_SP_PS_TSIZE, 1);
}

static void emit_vs_outputs_and_vpc(Ib &ib) {
    // Turnip linkage: VPC loc 0 = COLOR0 (regid COL), loc 4 = POSITION (regid POS)
    for (uint32_t i = 0; i < A640_TEX_SP_OUT_COUNT; i++)
        emit(ib, A6XX_SP_VS_OUTPUT_REG(i, .dword = a640_tex_sp_out[i]));
    for (uint32_t i = A640_TEX_SP_OUT_COUNT; i < 16; i++)
        emit(ib, A6XX_SP_VS_OUTPUT_REG(i, .dword = 0));
    for (uint32_t i = 0; i < A640_TEX_SP_VPC_COUNT; i++)
        emit(ib, A6XX_SP_VS_VPC_DEST_REG(i, .dword = a640_tex_sp_vpc_dst[i]));
    for (uint32_t i = A640_TEX_SP_VPC_COUNT; i < 8; i++)
        emit(ib, A6XX_SP_VS_VPC_DEST_REG(i, .dword = 0));

    emit(ib, VPC_VS_CNTL(A6XX, .stride_in_vpc = A640_TEX_MAX_LOC,
                              .positionloc = A640_TEX_POSITION_LOC,
                              .psizeloc = 0xff,
                              .extrapos = A640_TEX_EXTRA_POS));
    emit(ib, VPC_VS_CLIP_CULL_CNTL(A6XX, .clip_mask = 0, .clip_dist_03_loc = 0xff,
                                        .clip_dist_47_loc = 0xff));
    emit(ib, VPC_VS_CLIP_CULL_CNTL_V2(A6XX, .clip_mask = 0, .clip_dist_03_loc = 0xff,
                                           .clip_dist_47_loc = 0xff));
    emit(ib, GRAS_CL_VS_CLIP_CULL_DISTANCE(A6XX, .clip_mask = 0, .cull_mask = 0));
    emit(ib, PC_VS_CNTL(A6XX, .stride_in_vpc = A640_TEX_MAX_LOC, .psize = false, .layer = false,
                             .view = false, .primitive_id = false, .clip_mask = 0,
                             .shadingrate = false));
    emit(ib, A6XX_SP_VS_OUTPUT_CNTL(.out = A640_TEX_LINK_CNT));
    emit(ib, VPC_VS_SIV_CNTL(A6XX, .layerloc = 0xff, .viewloc = 0xff,
                                  .shadingrateloc = 0xff));
    emit(ib, VPC_VS_SIV_CNTL_V2(A6XX, .layerloc = 0xff, .viewloc = 0xff,
                                     .shadingrateloc = 0xff));
    emit(ib, GRAS_SU_VS_SIV_CNTL(A6XX, .writes_layer = false, .writes_view = false));
}

static void emit_3d_static(Ib &ib) {
    // Sysmem direct render setup from Turnip tu6_sysmem_render_begin
    emit(ib, GRAS_SC_WINDOW_SCISSOR_TL(A6XX, .x = 0, .y = 0));
    emit(ib, GRAS_SC_WINDOW_SCISSOR_BR(A6XX, .x = 63, .y = 63));
    emit(ib, GRAS_A2D_SCISSOR_TL(A6XX, .x = 0, .y = 0));
    emit(ib, GRAS_A2D_SCISSOR_BR(A6XX, .x = 63, .y = 63));
    emit(ib, A6XX_RB_WINDOW_OFFSET(.x = 0, .y = 0));
    emit(ib, A6XX_RB_RESOLVE_WINDOW_OFFSET(.x = 0, .y = 0));
    emit(ib, SP_WINDOW_OFFSET(A6XX, .x = 0, .y = 0));
    emit(ib, A6XX_TPL1_WINDOW_OFFSET(.x = 0, .y = 0));

    emit(ib, GRAS_SC_BIN_CNTL(A6XX, .binw = 0, .binh = 0, .render_mode = RENDERING_PASS,
                                   .force_lrz_write_dis = true, .buffers_location = BUFFERS_IN_SYSMEM,
                                   .lrz_feedback_zmode_mask = LRZ_FEEDBACK_NONE));
    emit(ib, RB_CNTL(A6XX, .binw = 0, .binh = 0, .render_mode = RENDERING_PASS,
                          .force_lrz_write_dis = true, .buffers_location = BUFFERS_IN_SYSMEM,
                          .lrz_feedback_zmode_mask = LRZ_FEEDBACK_NONE));
    emit(ib, RB_RESOLVE_CNTL_3(A6XX, .binw = 0, .binh = 0));

    ib.pkt7(CP_SET_MARKER, {A6XX_CP_SET_MARKER_0_MODE(RM6_DIRECT_RENDER)});
    ib.pkt7(CP_SKIP_IB2_ENABLE_GLOBAL, {0u});
    // CCU flush to sysmem (Turnip tu_emit_cache_flush_ccu)
    emit_ev_ts(ib, kEvPcCcuFlushColorTs, SCR_IOVA + 0x900);
    emit_ev_ts(ib, kEvPcCcuFlushDepthTs, SCR_IOVA + 0x910);
    emit_ev(ib, kEvPcCcuInvalidateColor);
    emit_ev(ib, kEvPcCcuInvalidateDepth);
    emit_ev(ib, kEvCacheInvalidate);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
    ib.pkt4(0x8e07, 0x10000000u); // RB_CCU_CNTL sysmem full CCU
    ib.pkt7(CP_SET_VISIBILITY_OVERRIDE, {1u});
    ib.pkt7(CP_SET_MODE, {0u});

    // Single-sample MSAA setup (match Turnip tu6_emit_msaa: samples=MSAA_ONE,
    // msaa_disable=true because samples == MSAA_ONE).
    emit(ib, A6XX_TPL1_RAS_MSAA_CNTL(.samples = MSAA_ONE));
    emit(ib, A6XX_TPL1_DEST_MSAA_CNTL(.samples = MSAA_ONE, .msaa_disable = true));
    emit(ib, GRAS_SC_RAS_MSAA_CNTL(A6XX, .samples = MSAA_ONE));
    emit(ib, GRAS_SC_DEST_MSAA_CNTL(A6XX, .samples = MSAA_ONE, .msaa_disable = true));
    emit(ib, A6XX_RB_RAS_MSAA_CNTL(.samples = MSAA_ONE));
    emit(ib, A6XX_RB_DEST_MSAA_CNTL(.samples = MSAA_ONE, .msaa_disable = true));
    emit(ib, PC_CNTL(A6XX));

    // VFD / PC state
    emit_cp_reg_write(ib, UNK_EVENT_WRITE,
                      PC_STEREO_RENDERING_CNTL(A6XX, .disablemultipos = true, .views = 1));
    emit(ib, A6XX_VFD_STEREO_RENDERING_CNTL(.disablemultipos = true, .views = 1));
    emit(ib, A6XX_VFD_CNTL_0(.fetch_cnt = 0, .decode_cnt = 0));
    emit(ib, A6XX_VFD_CNTL_1(.regid4vtx = A640_TEX_VS_VERTEX_ID_REGID, .regid4inst = 0xfc,
                             .regid4primid = 0xfc, .regid4viewid = 0xfc));
    emit(ib, A6XX_VFD_CNTL_2(.regid_hsrelpatchid = 0xfc, .regid_invocationid = 0xfc));
    emit(ib, A6XX_VFD_CNTL_3(.regid_dsprimid = 0xfc, .regid_dsrelpatchid = 0xfc,
                             .regid_tessx = 0xfc, .regid_tessy = 0xfc));
    emit(ib, A6XX_VFD_CNTL_4(.regid_dsviewid = 0xfc));
    emit(ib, A6XX_VFD_CNTL_5(.regid_gsheader = 0xfc, .regid_gsviewid = 0xfc));
    emit(ib, A6XX_VFD_CNTL_6(.primid4psen = false));
    emit(ib, PC_PS_CNTL(A6XX, .primitiveiden = false));

    // Raster / clipping / viewport
    emit(ib, GRAS_SU_CNTL(A6XX, .cull_front = false, .cull_back = false, .front_cw = false,
                               .linehalfwidth = 0.5f, .poly_offset = false,
                               .line_mode = RECTANGULAR, .multiview_enable = false));
    emit(ib, GRAS_CL_CNTL(A6XX, .clip_disable = false, .znear_clip_disable = false,
                               .zfar_clip_disable = false, .z_clamp_enable = false,
                               .zero_gb_scale_z = true, .vp_clip_code_ignore = true,
                               .vp_xform_disable = false, .persp_division_disable = false));
    emit(ib, VPC_RAST_CNTL(A6XX, .mode = POLYMODE6_TRIANGLES));
    emit(ib, PC_DGEN_RAST_CNTL(A6XX, .mode = POLYMODE6_TRIANGLES));
    emit(ib, VPC_RAST_STREAM_CNTL(A6XX, .stream = 0, .discard = false));
    emit(ib, VPC_UNKNOWN_9107(A6XX, .raster_discard = false));
    emit(ib, GRAS_SU_POINT_MINMAX(A6XX, .min = 1.0f / 16.0f, .max = 4092.0f));
    emit(ib, GRAS_SU_POINT_SIZE(A6XX, .gras_su_point_size = 1.0f));

    emit(ib, GRAS_CL_VIEWPORT_XOFFSET(A6XX, 0, .gras_cl_viewport_xoffset = 32.0f));
    emit(ib, GRAS_CL_VIEWPORT_XSCALE(A6XX, 0, .gras_cl_viewport_xscale = 32.0f));
    emit(ib, GRAS_CL_VIEWPORT_YOFFSET(A6XX, 0, .gras_cl_viewport_yoffset = 32.0f));
    emit(ib, GRAS_CL_VIEWPORT_YSCALE(A6XX, 0, .gras_cl_viewport_yscale = 32.0f));
    emit(ib, GRAS_CL_VIEWPORT_ZOFFSET(A6XX, 0, .gras_cl_viewport_zoffset = 0.0f));
    emit(ib, GRAS_CL_VIEWPORT_ZSCALE(A6XX, 0, .gras_cl_viewport_zscale = 1.0f));
    emit(ib, GRAS_CL_VIEWPORT_ZCLAMP_MIN(A6XX, 0, .gras_cl_viewport_zclamp_min = 0.0f));
    emit(ib, GRAS_CL_VIEWPORT_ZCLAMP_MAX(A6XX, 0, .gras_cl_viewport_zclamp_max = 1.0f));
    emit(ib, RB_VIEWPORT_ZCLAMP_MIN(A6XX, .rb_viewport_zclamp_min = 0.0f));
    emit(ib, RB_VIEWPORT_ZCLAMP_MAX(A6XX, .rb_viewport_zclamp_max = 1.0f));
    ib.pkt4(0x8006, 511u | (511u << 10)); // GRAS_CL_GUARDBAND_CLIP_ADJ horz/vert=511
    emit(ib, GRAS_SC_VIEWPORT_SCISSOR_TL(A6XX, 0, .x = 0, .y = 0));
    emit(ib, GRAS_SC_VIEWPORT_SCISSOR_BR(A6XX, 0, .x = 63, .y = 63));
    emit(ib, GRAS_SC_SCREEN_SCISSOR_TL(A6XX, 0, .x = 0, .y = 0));
    emit(ib, GRAS_SC_SCREEN_SCISSOR_BR(A6XX, 0, .x = 63, .y = 63));
    emit(ib, GRAS_SC_CNTL(A6XX, .single_prim_mode = NO_FLUSH, .raster_mode = TYPE_TILED,
                               .raster_direction = LR_TB, .ccusinglecachelinesize = 2));
    emit_cp_reg_write(ib, TRACK_RENDER_CNTL,
                      RB_RENDER_CNTL(A6XX, .ccusinglecachelinesize = 2, .raster_mode = TYPE_TILED,
                                     .raster_direction = LR_TB, .flag_mrts = 0));
    emit(ib, GRAS_CL_ARRAY_SIZE(A6XX, .gras_cl_array_size = 0));
}

static void emit_mrt(Ib &ib) {
    emit(ib, RB_MRT_BUF_INFO(A6XX, 0, .color_format = FMT6_8_8_8_8_UNORM,
                                  .color_tile_mode = TILE6_LINEAR, .color_swap = WZYX));
    emit(ib, A6XX_RB_MRT_PITCH(0, .rb_mrt_pitch = 64 * 4));
    emit(ib, A6XX_RB_MRT_ARRAY_PITCH(0, .rb_mrt_array_pitch = 0));
    {
        struct A6XX_RB_MRT_BASE f = {};
        f.qword = RT_IOVA;
        emit_addr(ib, pack_A6XX_RB_MRT_BASE(0, f).reg, RT_IOVA);
    }
    emit(ib, A6XX_RB_MRT_BASE_GMEM(0, .dword = 0));
    // Turnip tu6_emit_mrt also clears MRT0 flag buffer addr/pitch (linear, no UBWC).
    ib.pkt4(0x8903, 0); // RB_COLOR_FLAG_BUFFER_ADDR(0) lo
    ib.pkt4(0x8904, 0); // RB_COLOR_FLAG_BUFFER_ADDR(0) hi
    ib.pkt4(0x8905, 0); // RB_COLOR_FLAG_BUFFER_PITCH(0)
    // Zero unused MRT1..7 slots (RB_MRT_BUF_INFO/PITCH/ARRAY_PITCH/BASE/BASE_GMEM, SP_PS_MRT_REG).
    for (int i = 1; i < 8; i++) {
        ib.pkt4(0x8822 + 8 * i, 0);
        ib.pkt4(0x8823 + 8 * i, 0);
        ib.pkt4(0x8824 + 8 * i, 0);
        ib.pkt4(0x8825 + 8 * i, 0);
        ib.pkt4(0x8826 + 8 * i, 0);
        ib.pkt4(0x8827 + 8 * i, 0);
        ib.pkt4(0xa996 + i, 0);
    }
    emit(ib, GRAS_LRZ_MRT_BUFFER_INFO_0(A6XX, .color_format = FMT6_8_8_8_8_UNORM));
    emit(ib, A6XX_RB_DITHER_CNTL(.dither_mode_mrt0 = DITHER_DISABLE, .dither_mode_mrt1 = DITHER_DISABLE,
                                     .dither_mode_mrt2 = DITHER_DISABLE, .dither_mode_mrt3 = DITHER_DISABLE,
                                     .dither_mode_mrt4 = DITHER_DISABLE, .dither_mode_mrt5 = DITHER_DISABLE,
                                     .dither_mode_mrt6 = DITHER_DISABLE, .dither_mode_mrt7 = DITHER_DISABLE));
    emit(ib, A6XX_RB_SRGB_CNTL(.dword = 0));
    emit(ib, A6XX_SP_SRGB_CNTL(.dword = 0));
}

static void emit_fixed_state(Ib &ib) {
    // No depth/stencil
    emit(ib, RB_DEPTH_BUFFER_INFO(A6XX, .depth_format = DEPTH6_NONE));
    // Clear depth buffer address/pitch state like Turnip tu6_emit_zs no-depth path.
    ib.pkt4(0x8873, 0); // RB_DEPTH_BUFFER_PITCH
    ib.pkt4(0x8874, 0); // RB_DEPTH_BUFFER_ARRAY_PITCH
    ib.pkt4(0x8875, 0); // RB_DEPTH_BUFFER_BASE lo
    ib.pkt4(0x8876, 0); // RB_DEPTH_BUFFER_BASE hi
    ib.pkt4(0x8877, 0); // RB_DEPTH_GMEM_BASE
    emit(ib, GRAS_SU_DEPTH_BUFFER_INFO(A6XX, .depth_format = DEPTH6_NONE));
    emit(ib, RB_STENCIL_BUFFER_INFO(A6XX, .dword = 0));
    emit(ib, A6XX_RB_DEPTH_CNTL(.dword = 0));
    emit(ib, GRAS_SU_DEPTH_CNTL(A6XX, .z_test_enable = false));
    emit(ib, A6XX_RB_DEPTH_BOUND_MIN(.rb_depth_bound_min = 0.0f));
    emit(ib, A6XX_RB_DEPTH_BOUND_MAX(.rb_depth_bound_max = 1.0f));
    emit(ib, GRAS_LRZ_CNTL(A6XX, .dword = 0));
    emit(ib, A6XX_RB_LRZ_CNTL(.dword = 0));
    emit(ib, A6XX_RB_DEPTH_PLANE_CNTL(.dword = 0));
    emit(ib, GRAS_SU_DEPTH_PLANE_CNTL(A6XX, .dword = 0));
    emit(ib, A6XX_RB_STENCIL_CNTL(.dword = 0));
    emit(ib, GRAS_SU_STENCIL_CNTL(A6XX, .stencil_enable = false));
    emit(ib, A6XX_RB_STENCIL_MASK(.dword = 0xffffffffu));
    emit(ib, A6XX_RB_STENCIL_WRITE_MASK(.dword = 0xffffffffu));
    emit(ib, A6XX_RB_STENCIL_REF_CNTL(.dword = 0));
    emit(ib, GRAS_SU_STENCIL_CNTL(A6XX, .stencil_enable = false));

    // Blend off, single MRT colour write all components
    emit(ib, SP_BLEND_CNTL(A6XX, .enable_blend = 0, .independent_blend_en = true));
    emit(ib, A6XX_RB_BLEND_CNTL(.blend_reads_dest = 0, .independent_blend = true,
                                .sample_mask = 0xffff));
    emit(ib, A6XX_SP_PS_MRT_CNTL(.mrt = 1));
    emit(ib, A6XX_RB_PS_MRT_CNTL(.mrt = 1));
    emit(ib, A6XX_RB_MRT_CONTROL(0, .color_blend_en = false, .alpha_blend_en = false,
                                 .rop_enable = false, .component_enable = 0xf));
    emit(ib, A6XX_RB_MRT_BLEND_CONTROL(0, .dword = 0));
    emit(ib, A6XX_SP_PS_MRT_REG(0, .color_format = FMT6_8_8_8_8_UNORM,
                                .color_sint = false, .color_uint = false));
    emit(ib, A6XX_RB_SAMPLE_COUNTER_CNTL(.disable = true));
}

static void emit_draw_and_finish(Ib &ib) {
    emit(ib, A6XX_VFD_INDEX_OFFSET(0));
    emit(ib, A6XX_VFD_INSTANCE_START_OFFSET(0));
    uint32_t initiator = CP_DRAW_INDX_OFFSET_0_PRIM_TYPE(DI_PT_TRILIST) |
                         CP_DRAW_INDX_OFFSET_0_SOURCE_SELECT(DI_SRC_SEL_AUTO_INDEX) |
                         CP_DRAW_INDX_OFFSET_0_VIS_CULL(USE_VISIBILITY);
    ib.pkt7(CP_DRAW_INDX_OFFSET, {initiator, 1u, 3u});
    // Flush the 3D CCU/render cache to sysmem before CPU readback.
    emit_ev_ts(ib, kEvPcCcuFlushColorTs, SCR_IOVA + 0x900);
    emit_ev_ts(ib, kEvPcCcuFlushDepthTs, SCR_IOVA + 0x910);
    emit_ev_ts(ib, kEvCacheFlushTs, SCR_IOVA + 0x900);
    ib.words.push_back(pkt7_header(CP_WAIT_FOR_IDLE, 0));
}

int main() {
    if (sizeof(a640_tex_vs_bin) > 0x7000 || sizeof(a640_tex_fs_bin) > 0x7000) {
        fprintf(stderr, "shader binary too large\n");
        return 1;
    }
    Ib ib;
    emit_r2d_init(ib, SCR_IOVA); // proven device init + caches
    emit_3d_static(ib);
    emit_vs_state(ib);
    emit_fs_state(ib);
    emit_tex_state(ib);
    emit_vs_outputs_and_vpc(ib);
    emit_mrt(ib);
    emit_fixed_state(ib);
    emit_draw_and_finish(ib);

    std::string err;
    if (!validate_ib(ib.words, err)) {
        fprintf(stderr, "IB validate failed: %s\n", err.c_str());
        return 1;
    }

    // Second IB: same pipeline, but FS2 uses explicit-LOD SAML inside the shader
    // (prefetch disabled) so both the pre-dispatch prefetch and the normal
    // sampler-instruction paths are exercised in one device run.
    std::vector<uint32_t> ib2 = ib.words;
    {
        int repl = 0;
        for (uint32_t &w : ib2) {
            if (w == (uint32_t)FS_IOVA) {
                w = (uint32_t)FS2_IOVA;
                repl++;
            }
        }
        if (repl != 2) {
            fprintf(stderr, "FS2 IOVA patch expected 2 sites, got %d\n", repl);
            return 1;
        }
        fd_reg_pair cntl0 = A6XX_SP_PS_CNTL_0(
            .threadmode = MULTI,
            .halfregfootprint = (uint32_t)(A640_TEX2_FS_MAX_HALF_REG + 1),
            .fullregfootprint = (uint32_t)(A640_TEX2_FS_MAX_REG + 1),
            .branchstack = A640_TEX2_FS_BRANCHSTACK,
            .threadsize = (enum a6xx_threadsize)(A640_TEX2_FS_DOUBLE_THREADSIZE ? THREAD128 : THREAD64),
            .varying = A640_TEX2_FS_TOTAL_IN ? true : false,
            .lodpixmask = A640_TEX2_FS_NEED_FULL_QUAD ? true : false,
            .inoutregoverlap = true,
            .pixlodenable = A640_TEX2_FS_NEED_PIXLOD ? true : false,
            .earlypreamble = A640_TEX2_FS_EARLY_PREAMBLE ? true : false,
            .mergedregs = A640_TEX2_FS_MERGEDREGS ? true : false);
        fd_reg_pair out0 = A6XX_SP_PS_OUTPUT_REG(0,
            .regid = A640_TEX2_FS_MRT_REGID, .half_precision = false);
        fd_reg_pair load_cntl = A6XX_SP_PS_INITIAL_TEX_LOAD_CNTL(
            .count = A640_TEX2_FS_NUM_PREFETCH,
            .ij_write_disable = A640_TEX2_FS_IJ_PERSP_PIXEL_REGID == 0xfcu,
            .endofquad = A640_TEX2_FS_PREFETCH_END_OF_QUAD ? true : false);
        if (!patch_pkt4_reg(ib2, cntl0.reg, cntl0.value) ||
            !patch_pkt4_reg(ib2, out0.reg, out0.value) ||
            !patch_pkt4_reg(ib2, load_cntl.reg, load_cntl.value) ||
            !erase_pkt4_reg(ib2, REG_A6XX_SP_PS_INITIAL_TEX_LOAD(0)) ||
            !erase_pkt4_reg(ib2, REG_A6XX_SP_PS_INITIAL_TEX_INDEX_CMD(0))) {
            fprintf(stderr, "FS2 IB patch failed\n");
            return 1;
        }
        if (!validate_ib(ib2, err)) {
            fprintf(stderr, "IB2 validate failed: %s\n", err.c_str());
            return 1;
        }
        if (A640_TEX2_FS_INSTRLEN != A640_TEX_FS_INSTRLEN ||
            A640_TEX2_FS_IMM_VEC4 != 0 || A640_TEX2_FS_CONSTLEN != 0) {
            fprintf(stderr, "FS2 shader config assumptions changed\n");
            return 1;
        }
        if (A640_TEX2_FS_TOTAL_IN != A640_TEX_FS_TOTAL_IN ||
            A640_TEX2_FS_IJ_PERSP_PIXEL_REGID != A640_TEX_FS_IJ_PERSP_PIXEL_REGID) {
            fprintf(stderr, "FS2 varying config differs from FS1\n");
            return 1;
        }
    }
    fprintf(stdout, "tex IB dwords=%zu, tex2 IB dwords=%zu\n", ib.words.size(), ib2.size());
    FILE *f = fopen("/home/user/nmwork/a640_tri/tex.ib", "w");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(f, "    ");
        fprintf(f, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(f, "\n");
    }
    fclose(f);
    FILE *f2 = fopen("/home/user/nmwork/a640_tri/tex2.ib", "w");
    for (size_t i = 0; i < ib2.size(); i++) {
        if (i % 8 == 0) fprintf(f2, "    ");
        fprintf(f2, "0x%08xu,", ib2[i]);
        if (i % 8 == 7 || i + 1 == ib2.size()) fprintf(f2, "\n");
    }
    fclose(f2);

    // write C header with uint32_t array + metadata sizes
    FILE *h = fopen("/home/user/nmwork/a640_tri/tex_ib_data.h", "w");
    fprintf(h, "#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_TEX_IB_DWORDS %zuu\n", ib.words.size());
    fprintf(h, "#define A640_TEX_IB2_DWORDS %zuu\n", ib2.size());
    fprintf(h, "#define A640_TEX_VS_DWORDS %uu\n", A640_TEX_VS_BIN_DWORDS);
    fprintf(h, "#define A640_TEX_FS_DWORDS %uu\n", A640_TEX_FS_BIN_DWORDS);
    fprintf(h, "#define A640_TEX2_FS_DWORDS %uu\n", A640_TEX2_FS_BIN_DWORDS);
    fprintf(h, "static const uint32_t a640_tex_ib[] = {\n");
    for (size_t i = 0; i < ib.words.size(); i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", ib.words[i]);
        if (i % 8 == 7 || i + 1 == ib.words.size()) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_tex2_ib[] = {\n");
    for (size_t i = 0; i < ib2.size(); i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", ib2[i]);
        if (i % 8 == 7 || i + 1 == ib2.size()) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_tex_vs_bin[] = {\n");
    for (uint32_t i = 0; i < A640_TEX_VS_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_tex_vs_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_TEX_VS_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_tex_fs_bin[] = {\n");
    for (uint32_t i = 0; i < A640_TEX_FS_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_tex_fs_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_TEX_FS_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "static const uint32_t a640_tex2_fs_bin[] = {\n");
    for (uint32_t i = 0; i < A640_TEX2_FS_BIN_DWORDS; i++) {
        if (i % 8 == 0) fprintf(h, "    ");
        fprintf(h, "0x%08xu,", a640_tex2_fs_bin[i]);
        if (i % 8 == 7 || i + 1 == A640_TEX2_FS_BIN_DWORDS) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fclose(h);

    uint32_t texdesc[16] = {};
    texdesc[0] = A6XX_TEX_MEMOBJ_0_TILE_MODE(TILE6_LINEAR) |
                 A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_X) |
                 A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_Y) |
                 A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Z) |
                 A6XX_TEX_MEMOBJ_0_SWIZ_W(A6XX_TEX_W) |
                 A6XX_TEX_MEMOBJ_0_FMT(FMT6_8_8_8_8_UNORM) |
                 A6XX_TEX_MEMOBJ_0_SWAP(WZYX);
    texdesc[1] = A6XX_TEX_MEMOBJ_1_WIDTH(64) | A6XX_TEX_MEMOBJ_1_HEIGHT(64);
    texdesc[2] = A6XX_TEX_MEMOBJ_2_PITCHALIGN(2) |
                 A6XX_TEX_MEMOBJ_2_PITCH(256) |
                 A6XX_TEX_MEMOBJ_2_TYPE(A6XX_TEX_2D);
    texdesc[3] = A6XX_TEX_MEMOBJ_3_ARRAY_PITCH(16384);
    texdesc[4] = (uint32_t)TEX_IOVA;
    texdesc[5] = (uint32_t)(TEX_IOVA >> 32) | A6XX_TEX_MEMOBJ_5_DEPTH(1);
    texdesc[6] = 0;
    uint32_t sampdesc[4] = {
        A6XX_TEX_SAMP_0_XY_MAG(A6XX_TEX_NEAREST) |
        A6XX_TEX_SAMP_0_XY_MIN(A6XX_TEX_NEAREST) |
        A6XX_TEX_SAMP_0_WRAP_S(A6XX_TEX_CLAMP_TO_EDGE) |
        A6XX_TEX_SAMP_0_WRAP_T(A6XX_TEX_CLAMP_TO_EDGE) |
        A6XX_TEX_SAMP_0_WRAP_R(A6XX_TEX_CLAMP_TO_EDGE) | 0x60000u,
        A6XX_TEX_SAMP_1_MIPFILTER_LINEAR_FAR, 0, 0,
    };
    FILE *dh = fopen("/home/user/nmwork/a640_tri/tex_desc_data.h", "w");
    fprintf(dh, "/* generated by tex_ib.cpp: 64x64 RGBA8 linear texture + nearest/clamp sampler */\n#pragma once\n#include <stdint.h>\n");
    fprintf(dh, "static const uint32_t a640_tex_desc[16] = {");
    for (int i = 0; i < 16; i++) fprintf(dh, " 0x%08xu,", texdesc[i]);
    fprintf(dh, " };\nstatic const uint32_t a640_samp_desc[4] = {");
    for (int i = 0; i < 4; i++) fprintf(dh, " 0x%08xu,", sampdesc[i]);
    fprintf(dh, " };\n");
    fclose(dh);
    printf("tex_desc[0..7]:");
    for (int i = 0; i < 8; i++) printf(" 0x%08x", texdesc[i]);
    printf("\nsamp_desc:");
    for (int i = 0; i < 4; i++) printf(" 0x%08x", sampdesc[i]);
    printf("\nwrote tex.ib, tex_ib_data.h, tex_desc_data.h\n");
    return 0;
}

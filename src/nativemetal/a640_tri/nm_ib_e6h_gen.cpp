// SPDX-License-Identifier: BSD-2-Clause-Patent
// Targeted Pass B1 + B2 (v6) unit regression suite directly exercising AirModule -> NIR -> A740 IR3.
#include "air_to_nir/air_cache_cabi.h"
#include "air_to_nir/air_to_nir.hpp"
#include "air_to_nir/air_to_nir_cabi.h"
#include "air_to_nir/bitcode_reader.hpp"
#include "air_to_nir/mtlb_parser.hpp"
#include "cleanroom_sibling_mtlb_fixture.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>
#ifdef NM_AIR_HAS_MESA
#include "air_to_nir_internal.hpp"
#endif
using namespace nm::air;

struct ModBuilder {
    AirModule mod;

    ModBuilder() {
        mod.target_triple = "air64_v28-apple-macosx26.0.0";
    }

    uint32_t add_type(AirType t) {
        const uint32_t id = static_cast<uint32_t>(mod.types.size());
        mod.types.push_back(std::move(t));
        return id;
    }
    uint32_t t_void() { AirType t; t.kind = TypeKind::Void; return add_type(t); }
    uint32_t t_int(uint32_t bits) { AirType t; t.kind = TypeKind::Integer; t.bit_width = bits; return add_type(t); }
    uint32_t t_half() { AirType t; t.kind = TypeKind::Half; return add_type(t); }
    uint32_t t_float() { AirType t; t.kind = TypeKind::Float; return add_type(t); }
    uint32_t t_vec(uint32_t elem, uint64_t n) { AirType t; t.kind = TypeKind::Vector; t.elem_type = elem; t.count = n; return add_type(t); }
    uint32_t t_arr(uint32_t elem, uint64_t n) { AirType t; t.kind = TypeKind::Array; t.elem_type = elem; t.count = n; return add_type(t); }
    uint32_t t_ptr(uint32_t elem, uint32_t as = 0) { AirType t; t.kind = TypeKind::Pointer; t.elem_type = elem; t.addr_space = as; return add_type(t); }
    uint32_t t_struct(std::vector<uint32_t> fields, const std::string &name = "") {
        AirType t; t.kind = TypeKind::Struct; t.fields = std::move(fields); t.name = name; return add_type(t);
    }
    uint32_t t_opaque(const std::string &name) { AirType t; t.kind = TypeKind::Opaque; t.name = name; return add_type(t); }
    uint32_t t_fn(uint32_t ret, std::vector<uint32_t> params) {
        AirType t; t.kind = TypeKind::Function; t.elem_type = ret; t.fields = std::move(params); return add_type(t);
    }

    uint32_t add_const_int(uint32_t tid, uint64_t val) {
        AirConstant c;
        c.kind = ValueKind::ConstInt;
        c.type_id = tid;
        c.int_val = val;
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstInt, tid, cidx});
        return vid;
    }

    uint32_t add_const_float(uint32_t tid, float fval) {
        uint32_t bits = 0;
        std::memcpy(&bits, &fval, 4);
        AirConstant c;
        c.kind = ValueKind::ConstFloat;
        c.type_id = tid;
        c.int_val = bits;
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstFloat, tid, cidx});
        return vid;
    }

    uint32_t add_const_half_bits(uint32_t tid, uint16_t hbits) {
        AirConstant c;
        c.kind = ValueKind::ConstFloat;
        c.type_id = tid;
        c.int_val = hbits;
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstFloat, tid, cidx});
        return vid;
    }

    uint32_t add_const_null(uint32_t tid) {
        AirConstant c;
        c.kind = ValueKind::ConstNull;
        c.type_id = tid;
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstNull, tid, cidx});
        return vid;
    }

    uint32_t add_const_undef(uint32_t tid) {
        AirConstant c;
        c.kind = ValueKind::ConstUndef;
        c.type_id = tid;
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstUndef, tid, cidx});
        return vid;
    }

    uint32_t add_const_agg(uint32_t tid, std::vector<uint32_t> elem_vids) {
        AirConstant c;
        c.kind = ValueKind::ConstAggregate;
        c.type_id = tid;
        c.elems = std::move(elem_vids);
        const uint32_t cidx = static_cast<uint32_t>(mod.constants.size());
        mod.constants.push_back(std::move(c));
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        mod.values.push_back(AirValueRef{ValueKind::ConstAggregate, tid, cidx});
        return vid;
    }

    uint32_t add_global(const std::string &name, uint32_t val_tid, uint32_t addr_space, uint32_t init_vid_plus1 = 0) {
        const uint32_t p_tid = t_ptr(val_tid, addr_space);
        const uint32_t gidx = static_cast<uint32_t>(mod.globals.size());
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        AirGlobalVar gv;
        gv.name = name;
        gv.value_id = vid;
        gv.value_type_id = val_tid;
        gv.ptr_type_id = p_tid;
        gv.addr_space = addr_space;
        gv.is_const = (addr_space == 2);
        gv.init_val_id = init_vid_plus1;
        mod.globals.push_back(std::move(gv));
        mod.values.push_back(AirValueRef{ValueKind::GlobalVar, p_tid, gidx});
        return vid;
    }

    uint32_t add_func(const std::string &name, uint32_t fn_tid, bool is_decl) {
        const uint32_t p_tid = t_ptr(fn_tid, 0);
        const uint32_t fidx = static_cast<uint32_t>(mod.functions.size());
        const uint32_t vid = static_cast<uint32_t>(mod.values.size());
        AirFunction fn;
        fn.name = name;
        fn.value_id = vid;
        fn.func_type_id = fn_tid;
        fn.ptr_type_id = p_tid;
        fn.is_declaration = is_decl;
        mod.functions.push_back(std::move(fn));
        mod.values.push_back(AirValueRef{ValueKind::Function, p_tid, fidx});
        return fidx;
    }

    // Call AFTER all module-level functions & constants are added so local_value_base is fixed!
    void begin_func_body(uint32_t fidx, uint32_t num_blocks) {
        AirFunction &fn = mod.functions[fidx];
        fn.is_declaration = false;
        fn.local_value_base = static_cast<uint32_t>(mod.values.size());
        const auto &params = mod.types[fn.func_type_id].fields;
        for (size_t i = 0; i < params.size(); ++i) {
            const uint32_t vid = fn.local_value_base + static_cast<uint32_t>(fn.local_values.size());
            fn.local_values.push_back(AirValueRef{ValueKind::Argument, params[i], static_cast<uint32_t>(i)});
            fn.inst_locs.push_back({0, 0});
            fn.arg_value_ids.push_back(vid);
            fn.arg_type_ids.push_back(params[i]);
        }
        fn.blocks.resize(num_blocks);
        for (uint32_t bi = 0; bi < num_blocks; ++bi) fn.blocks[bi].index = bi;
    }

    uint32_t emit(uint32_t fidx, uint32_t bb, AirInst inst, bool has_result = true) {
        AirFunction &fn = mod.functions[fidx];
        const uint32_t inst_idx = static_cast<uint32_t>(fn.blocks[bb].insts.size());
        if (has_result) {
            const uint32_t loc_idx = static_cast<uint32_t>(fn.local_values.size());
            const uint32_t vid = fn.local_value_base + loc_idx;
            inst.value_id = vid;
            fn.local_values.push_back(AirValueRef{ValueKind::Instruction, inst.type_id, loc_idx});
            fn.inst_locs.push_back({bb, inst_idx});
        } else {
            inst.value_id = 0;
        }
        fn.blocks[bb].insts.push_back(std::move(inst));
        return fn.blocks[bb].insts.back().value_id;
    }
};

AirArgMeta make_buf_arg(uint32_t idx, uint32_t loc, uint32_t as, uint32_t buf_sz = 0, uint32_t elem_sz = 4) {
    AirArgMeta a;
    a.arg_index = idx; a.kind = AirArgKind::Buffer; a.location_index = loc;
    a.has_location_index = true; a.address_space = as; a.access = 3;
    a.type_size = elem_sz; a.buffer_size = buf_sz; return a;
}
AirArgMeta make_sys_arg(uint32_t idx, AirArgKind kind) {
    AirArgMeta a; a.arg_index = idx; a.kind = kind; return a;
}



int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t tv2f32 = mb.t_vec(tf32, 2);
    const uint32_t t_inner = mb.t_struct({tv2f32, tv4f32}, "Inner");
    const uint32_t t_outer = mb.t_struct({tv4f32, t_inner, tv4f32}, "Outer");
    const uint32_t tp_buf4 = mb.t_ptr(t_outer, 1);
    const uint32_t tp_f4 = mb.t_ptr(tv4f32, 1);
    const uint32_t tp_inner = mb.t_ptr(t_inner, 1);
    const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");
    const uint32_t tp_tex = mb.t_ptr(t_tex2d, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_buf4, tp_tex, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e6h", main_t, false);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c2_32 = mb.add_const_int(ti32, 2);
    const uint32_t c16_32 = mb.add_const_int(ti32, 16);

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[2], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[2], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst ml{}; ml.kind = InstKind::BinOp; ml.type_id = ti32; ml.opcode = 2; ml.operands = {vy, c16_32};
    const uint32_t row = mb.emit(fidx, 0, ml);
    AirInst ad{}; ad.kind = InstKind::BinOp; ad.type_id = ti32; ad.opcode = 0; ad.operands = {row, vx};
    const uint32_t idx = mb.emit(fidx, 0, ad);
    /* outer[k].head = GEP(base, idx, field=0) @ +0 */
    AirInst gepa{}; gepa.kind = InstKind::Gep; gepa.type_id = tp_f4; gepa.aux_type_id = t_outer;
    gepa.operands = {args[0], idx, c0_32};
    const uint32_t pa = mb.emit(fidx, 0, gepa);
    AirInst lda{}; lda.kind = InstKind::Load; lda.type_id = tv4f32; lda.operands = {pa}; lda.alignment = 16;
    const uint32_t va = mb.emit(fidx, 0, lda);
    /* outer[k].in = GEP(base, idx, field=1) @ +16 (Inner, 32B aligned 16) */
    AirInst gepi{}; gepi.kind = InstKind::Gep; gepi.type_id = tp_inner; gepi.aux_type_id = t_outer;
    gepi.operands = {args[0], idx, c1_32};
    const uint32_t pi = mb.emit(fidx, 0, gepi);
    /* outer[k].in.v = GEP(pi, 0, field=1) @ +16 inside Inner -> +32 total */
    AirInst gepv{}; gepv.kind = InstKind::Gep; gepv.type_id = tp_f4; gepv.aux_type_id = t_inner;
    gepv.operands = {pi, c0_32, c1_32};
    const uint32_t pv = mb.emit(fidx, 0, gepv);
    AirInst ldv{}; ldv.kind = InstKind::Load; ldv.type_id = tv4f32; ldv.operands = {pv}; ldv.alignment = 16;
    const uint32_t vv = mb.emit(fidx, 0, ldv);
    /* outer[k].tail = GEP(base, idx, field=2) @ +48 */
    AirInst gept{}; gept.kind = InstKind::Gep; gept.type_id = tp_f4; gept.aux_type_id = t_outer;
    gept.operands = {args[0], idx, c2_32};
    const uint32_t pt = mb.emit(fidx, 0, gept);
    AirInst ldt{}; ldt.kind = InstKind::Load; ldt.type_id = tv4f32; ldt.operands = {pt}; ldt.alignment = 16;
    const uint32_t vt = mb.emit(fidx, 0, ldt);
    AirInst s1{}; s1.kind = InstKind::BinOp; s1.type_id = tv4f32; s1.opcode = 0; s1.operands = {va, vv};
    const uint32_t vsum1 = mb.emit(fidx, 0, s1);
    AirInst s2{}; s2.kind = InstKind::BinOp; s2.type_id = tv4f32; s2.opcode = 0; s2.operands = {vsum1, vt};
    const uint32_t vsum = mb.emit(fidx, 0, s2);
    /* store sum back into outer[k].tail */
    AirInst stb{}; stb.kind = InstKind::Store; stb.type_id = tv; stb.operands = {pt, vsum}; stb.alignment = 16;
    mb.emit(fidx, 0, stb, false);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[1], args[2], vsum, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e6h";
    AirArgMeta a_b0{}; a_b0.arg_index = 0; a_b0.kind = AirArgKind::Buffer; a_b0.location_index = 0;
    a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 3; a_b0.type_size = 64; a_b0.buffer_size = 16384;
    AirArgMeta a_out{}; a_out.arg_index = 1; a_out.kind = AirArgKind::Texture; a_out.location_index = 1;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(2, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_b0, a_out, a_tid};

    struct fd_dev_id dev_id{}; dev_id.chip_id = NM_AIR_CHIP_ADRENO_640;
    const struct fd_dev_info *info = fd_dev_info_raw(&dev_id);
    if (!info) { fprintf(stderr, "no dev info\n"); return 1; }
    struct fd_dev_info di = *info;
    di.props.load_shader_consts_via_preamble = false;
    di.props.has_early_preamble = false;
    di.props.has_scalar_alu = false;
    struct ir3_compiler_options copts{};
    copts.disable_cache = true;
    copts.push_ubo_with_preamble = true;
    copts.bindless_fb_read_descriptor = -1;
    copts.bindless_fb_read_slot = -1;
    copts.storage_16bit = di.props.storage_16bit;
    copts.storage_8bit = false;
    copts.uche_trap_base = 0x0001fffffffff000ull;
    struct ir3_compiler *ir3 = ir3_compiler_create(nullptr, &dev_id, &di, &copts);
    if (!ir3) { printf("no ir3 compiler\n"); return 1; }
    glsl_type_singleton_init_or_ref();
    LoweringOptions opts{};
    opts.allow_fp16 = true; opts.bindless = true; opts.capture_nir = true; opts.capture_disasm = true;
    LoweringResult res = compile_air_entry_to_ir3(ir3, NM_AIR_CHIP_ADRENO_640, mb.mod, ep, opts);
    if (res.status != NM_AIR_OK || res.ir3_bytes.empty()) {
        fprintf(stderr, "FAIL st=%d err=%s\nNIR:\n%s\n", (int)res.status, res.error_detail.c_str(), res.nir_text.c_str());
        return 1;
    }
    printf("OK ir3_bytes=%zu has_imageblock_write=%d uses_bindless=%d uses_shared_mem=%d\n",
           res.ir3_bytes.size(), (int)res.meta.has_imageblock_write, (int)res.meta.uses_bindless, (int)res.meta.uses_shared_mem);
    printf("reflection flags=0x%x num_uavs=%u num_samp=%u bindings=%u local=%u,%u,%u wgid_constid=0x%x wgsize_constid=0x%x numwg_constid=0x%x max_waves=%u\n",
           res.reflection.flags, res.reflection.num_uavs, res.reflection.num_samp, res.reflection.binding_count,
           res.reflection.local_size[0], res.reflection.local_size[1], res.reflection.local_size[2],
           res.reflection.cs_wgid_constid, res.reflection.cs_wgsize_constid, res.reflection.cs_num_workgroups_constid, res.reflection.max_waves);
    printf("refl2 sizedwords=%u binary_bytes=%u constlen_vec4s=%u instrlen=%u max_full_reg=%d max_half_reg=%d full_fp=%u half_fp=%u branchstack=%u shared=%u pvt=%u subgroup=%u localid_regid=0x%x\n",
           res.reflection.sizedwords, res.reflection.binary_bytes, res.reflection.constlen_vec4s, res.reflection.instrlen_blocks,
           res.reflection.max_full_reg, res.reflection.max_half_reg, res.reflection.full_reg_footprint, res.reflection.half_reg_footprint,
           res.reflection.branchstack, res.reflection.shared_size_bytes, res.reflection.pvtmem_size_bytes, res.reflection.subgroup_size, res.reflection.cs_local_id_regid);
    for (const auto &b : res.meta.bindings) {
        printf("bind kind=%u metal_idx=%u slot=%u access=%u as=%u tex_dim=%u buf_size=%u type_size=%u name=%s\n",
               b.kind, b.metal_index, b.desc_slot, b.access, b.address_space, b.tex_dim, b.buffer_size, b.type_size, b.name);
    }
    printf("imm_words=%zu:", res.imm_words.size());
    for (auto w : res.imm_words) printf(" 0x%08x", w);
    printf("\n");
    FILE *f = fopen("/home/user/nmwork/a640_tri/nm_ib_e6h.ir3", "wb"); fwrite(res.ir3_bytes.data(), 1, res.ir3_bytes.size(), f); fclose(f);
    f = fopen("/home/user/nmwork/a640_tri/nm_ib_e6h.nir", "w"); fputs(res.nir_text.c_str(), f); fclose(f);
    f = fopen("/home/user/nmwork/a640_tri/nm_ib_e6h.disasm", "w"); fputs(res.disasm_text.c_str(), f); fclose(f);
    printf("wrote ir3/nir/disasm\n");
    glsl_type_singleton_decref();
    ir3_compiler_destroy(ir3);
    return 0;
}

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
    const uint32_t ti1 = mb.t_int(1);
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv2u32 = mb.t_vec(ti32, 2);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t t_ib4 = mb.t_ptr(tv4f32, 4);   // imageblock<float4, explicit> handle -> ptr <4 x float>, addrspace 4
    const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");
    const uint32_t tp_tex = mb.t_ptr(t_tex2d, 1);

    const uint32_t main_t = mb.t_fn(tv, {t_ib4, tp_tex, tv2u32});
    const uint32_t fidx = mb.add_func("nm_ib_e2q", main_t, false);
    const uint32_t fn_ib_data_t = mb.t_fn(t_ib4, {tv2u32, ti32, ti32});
    const uint32_t fn_ib_data = mb.add_func("air.imageblock_data", fn_ib_data_t, true);
    const uint32_t fn_slice_t = mb.t_fn(tv, {tp_tex, t_ib4, ti32, tv2i32, tv2i32, tv2i32, ti32, ti1, ti32});
    const uint32_t fn_slice = mb.add_func("air.write_imageblock_slice_to_texture_2d.v4f32", fn_slice_t, true);
    const uint32_t fn_bar_t = mb.t_fn(tv, {ti32, ti32});
    const uint32_t fn_bar = mb.add_func("air.wg.barrier", fn_bar_t, true);

    const uint32_t c0_1 = mb.add_const_int(ti1, 0);
    const uint32_t c1_1 = mb.add_const_int(ti1, 1);
    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c2_32 = mb.add_const_int(ti32, 2);
    const uint32_t c3_32 = mb.add_const_int(ti32, 3);
    const uint32_t c4_32 = mb.add_const_int(ti32, 4);
    const uint32_t c8_32 = mb.add_const_int(ti32, 8);
    const uint32_t c16_32 = mb.add_const_int(ti32, 16);
    const uint32_t c4v2 = mb.add_const_agg(tv2i32, {c4_32, c4_32});
    const uint32_t c16v2 = mb.add_const_agg(tv2i32, {c16_32, c0_32});
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cf8 = mb.add_const_float(tf32, 8.0f / 255.0f);
    const uint32_t cf16 = mb.add_const_float(tf32, 16.0f);
    const uint32_t cb = mb.add_const_float(tf32, 40.0f / 255.0f);
    const uint32_t ca = mb.add_const_float(tf32, 1.0f);
    const uint32_t c_zero_vec = mb.add_const_agg(tv4f32, {cf0, cf0, cf0, cf0});
    const uint32_t c0v2 = mb.add_const_agg(tv2i32, {c0_32, c0_32});

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    // x = tid.x, y = tid.y
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[2], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[2], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    // p_me = air.imageblock_data((x,y),0,0); p_hi = air.imageblock_data((x+16,y),0,0)
    AirInst cd{}; cd.kind = InstKind::Call; cd.type_id = t_ib4; cd.callee_val_id = mb.mod.functions[fn_ib_data].value_id;
    cd.operands = {args[2], c0_32, c0_32};
    const uint32_t p_me = mb.emit(fidx, 0, cd);
    AirInst tadd{}; tadd.kind = InstKind::BinOp; tadd.type_id = tv2u32; tadd.opcode = 0; tadd.operands = {args[2], c16v2};
    const uint32_t tid_hi = mb.emit(fidx, 0, tadd);
    AirInst cdh{}; cdh.kind = InstKind::Call; cdh.type_id = t_ib4; cdh.callee_val_id = mb.mod.functions[fn_ib_data].value_id;
    cdh.operands = {tid_hi, c0_32, c0_32};
    const uint32_t p_hi = mb.emit(fidx, 0, cdh);
    // fx = uitofp(x), fy = uitofp(y)
    AirInst cx{}; cx.kind = InstKind::Cast; cx.type_id = tf32; cx.opcode = 5; cx.operands = {vx};
    const uint32_t fx = mb.emit(fidx, 0, cx);
    AirInst cy{}; cy.kind = InstKind::Cast; cy.type_id = tf32; cy.opcode = 5; cy.operands = {vy};
    const uint32_t fy = mb.emit(fidx, 0, cy);
    // lo pixel color: R = x*8/255, G = y*8/255, B = 40/255, A = 1
    AirInst mg{}; mg.kind = InstKind::BinOp; mg.type_id = tf32; mg.opcode = 2; mg.operands = {fy, cf8};
    const uint32_t vg = mb.emit(fidx, 0, mg);
    AirInst mr{}; mr.kind = InstKind::BinOp; mr.type_id = tf32; mr.opcode = 2; mr.operands = {fx, cf8};
    const uint32_t vr = mb.emit(fidx, 0, mr);
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv4f32; i0.operands = {c_zero_vec, vr, c0_32};
    const uint32_t v0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv4f32; i1.operands = {v0, vg, c1_32};
    const uint32_t v1 = mb.emit(fidx, 0, i1);
    AirInst i2{}; i2.kind = InstKind::InsertElement; i2.type_id = tv4f32; i2.operands = {v1, cb, c2_32};
    const uint32_t v2 = mb.emit(fidx, 0, i2);
    AirInst i3{}; i3.kind = InstKind::InsertElement; i3.type_id = tv4f32; i3.operands = {v2, ca, c3_32};
    const uint32_t v3 = mb.emit(fidx, 0, i3);
    AirInst st{}; st.kind = InstKind::Store; st.type_id = tv; st.operands = {p_me, v3}; st.alignment = 4;
    mb.emit(fidx, 0, st, false);
    // hi pixel color: R = (x+16)*8/255, same G/B/A
    AirInst fxh{}; fxh.kind = InstKind::BinOp; fxh.type_id = tf32; fxh.opcode = 0; fxh.operands = {fx, cf16};
    const uint32_t fx16 = mb.emit(fidx, 0, fxh);
    AirInst mrh{}; mrh.kind = InstKind::BinOp; mrh.type_id = tf32; mrh.opcode = 2; mrh.operands = {fx16, cf8};
    const uint32_t vrh = mb.emit(fidx, 0, mrh);
    AirInst h0{}; h0.kind = InstKind::InsertElement; h0.type_id = tv4f32; h0.operands = {c_zero_vec, vrh, c0_32};
    const uint32_t w0 = mb.emit(fidx, 0, h0);
    AirInst h1{}; h1.kind = InstKind::InsertElement; h1.type_id = tv4f32; h1.operands = {w0, vg, c1_32};
    const uint32_t w1 = mb.emit(fidx, 0, h1);
    AirInst h2{}; h2.kind = InstKind::InsertElement; h2.type_id = tv4f32; h2.operands = {w1, cb, c2_32};
    const uint32_t w2 = mb.emit(fidx, 0, h2);
    AirInst h3{}; h3.kind = InstKind::InsertElement; h3.type_id = tv4f32; h3.operands = {w2, ca, c3_32};
    const uint32_t w3 = mb.emit(fidx, 0, h3);
    AirInst sth{}; sth.kind = InstKind::Store; sth.type_id = tv; sth.operands = {p_hi, w3}; sth.alignment = 4;
    mb.emit(fidx, 0, sth, false);
    // barrier
    AirInst bar{}; bar.kind = InstKind::Call; bar.type_id = tv; bar.callee_val_id = mb.mod.functions[fn_bar].value_id;
    bar.operands = {c2_32, c1_32};
    mb.emit(fidx, 0, bar, false);
    // dynamic 32-bit region value (non-i1): region = ((tid.y >> 3) ^ 1) << 1 -> 2 for y<8 (nonzero -> clamp extent (4,4)), 0 for y>=8 (full slice).
    // Using 2 (not 1) ensures lowering tests region != 0 rather than truncating to bit0/i1.
    const uint32_t c3r = c3_32, c1r = c1_32;
    AirInst rshr{}; rshr.kind = InstKind::BinOp; rshr.type_id = ti32; rshr.opcode = 8; rshr.operands = {vy, c3r};
    const uint32_t rshr_v = mb.emit(fidx, 0, rshr);
    AirInst rxr{}; rxr.kind = InstKind::BinOp; rxr.type_id = ti32; rxr.opcode = 12; rxr.operands = {rshr_v, c1r};
    const uint32_t rxr_v = mb.emit(fidx, 0, rxr);
    AirInst rshl{}; rshl.kind = InstKind::BinOp; rshl.type_id = ti32; rshl.opcode = 7; rshl.operands = {rxr_v, c1r};
    const uint32_t regflag = mb.emit(fidx, 0, rshl);
    // base pointer imageblock_data((0,0),0,0)
    AirInst cd0{}; cd0.kind = InstKind::Call; cd0.type_id = t_ib4; cd0.callee_val_id = mb.mod.functions[fn_ib_data].value_id;
    cd0.operands = {c0v2, c0_32, c0_32};
    const uint32_t p0 = mb.emit(fidx, 0, cd0);
    // slice write textureOut, p0, dynamic region=regflag, origin=tid, extent=(4,4), dst=tid, lod=0, has_size=0, sample=0
    AirInst sw{}; sw.kind = InstKind::Call; sw.type_id = tv; sw.callee_val_id = mb.mod.functions[fn_slice].value_id;
    sw.operands = {args[1], p0, regflag, args[2], c4v2, args[2], c0_32, c0_1, c0_32};
    mb.emit(fidx, 0, sw, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e2q";
    AirArgMeta a_ib{}; a_ib.arg_index = 0; a_ib.kind = AirArgKind::Imageblock; a_ib.address_space = 4;
    a_ib.type_size = 16; a_ib.type_name = "imageblock<float4, imageblock_layout_explicit>";
    AirArgMeta a_tex{}; a_tex.arg_index = 1; a_tex.kind = AirArgKind::Texture; a_tex.location_index = 0;
    a_tex.has_location_index = true; a_tex.access = 2; a_tex.tex_dim = 2; a_tex.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(2, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_ib, a_tex, a_tid};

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
    if (!ir3) { fprintf(stderr, "no ir3 compiler\n"); return 1; }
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
    FILE *f = fopen("/home/user/nmwork/a640_tri/nm_ib_e2q.ir3", "wb"); fwrite(res.ir3_bytes.data(), 1, res.ir3_bytes.size(), f); fclose(f);
    f = fopen("/home/user/nmwork/a640_tri/nm_ib_e2q.nir", "w"); fputs(res.nir_text.c_str(), f); fclose(f);
    f = fopen("/home/user/nmwork/a640_tri/nm_ib_e2q.disasm", "w"); fputs(res.disasm_text.c_str(), f); fclose(f);
    printf("wrote ir3/nir/disasm\n");
    glsl_type_singleton_decref();
    ir3_compiler_destroy(ir3);
    return 0;
}

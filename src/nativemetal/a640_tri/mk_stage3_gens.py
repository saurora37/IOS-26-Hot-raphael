# -*- coding: utf-8 -*-
import os
base = '/home/user/nmwork/a640_tri'
tpl = open(os.path.join(base, 'nm_ib_e3a_gen.cpp'), encoding='utf-8').read()
prefix = tpl[:tpl.index('int main() {')]
tail_tpl = tpl[tpl.index('    struct fd_dev_id dev_id{};'):]
def tail(name):
    return tail_tpl.replace('nm_ib_e3a', name)

# ---------- e4a: trilinear mip sample, explicit LOD=0.5, uv=((x&3)+0.5)/4 ---- (16x16 out), 8x8 2-level input ----------
e4a_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti1 = mb.t_int(1);
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv2f32 = mb.t_vec(tf32, 2);
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");
    const uint32_t tp_tex = mb.t_ptr(t_tex2d, 1);
    const uint32_t t_samp = mb.t_opaque("struct._sampler_t");
    const uint32_t tp_samp = mb.t_ptr(t_samp, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_samp, tp_tex, tp_tex, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e4a", main_t, false);
    const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tf32, tf32, ti32});
    const uint32_t fn_sample = mb.add_func("air.sample_texture_2d.v4f32", fn_sample_t, true);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c3_32 = mb.add_const_int(ti32, 3);
    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cfhalf = mb.add_const_float(tf32, 0.5f);
    const uint32_t cfquarter = mb.add_const_float(tf32, 0.25f);

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[3], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[3], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst ax{}; ax.kind = InstKind::BinOp; ax.type_id = ti32; ax.opcode = 10; ax.operands = {vx, c3_32};
    const uint32_t ix = mb.emit(fidx, 0, ax);
    AirInst ay{}; ay.kind = InstKind::BinOp; ay.type_id = ti32; ay.opcode = 10; ay.operands = {vy, c3_32};
    const uint32_t iy = mb.emit(fidx, 0, ay);
    AirInst cx{}; cx.kind = InstKind::Cast; cx.type_id = tf32; cx.opcode = 5; cx.operands = {ix};
    const uint32_t fx = mb.emit(fidx, 0, cx);
    AirInst cy{}; cy.kind = InstKind::Cast; cy.type_id = tf32; cy.opcode = 5; cy.operands = {iy};
    const uint32_t fy = mb.emit(fidx, 0, cy);
    AirInst axh{}; axh.kind = InstKind::BinOp; axh.type_id = tf32; axh.opcode = 0; axh.operands = {fx, cfhalf};
    const uint32_t fxh = mb.emit(fidx, 0, axh);
    AirInst ayh{}; ayh.kind = InstKind::BinOp; ayh.type_id = tf32; ayh.opcode = 0; ayh.operands = {fy, cfhalf};
    const uint32_t fyh = mb.emit(fidx, 0, ayh);
    AirInst mx{}; mx.kind = InstKind::BinOp; mx.type_id = tf32; mx.opcode = 2; mx.operands = {fxh, cfquarter};
    const uint32_t ux = mb.emit(fidx, 0, mx);
    AirInst my{}; my.kind = InstKind::BinOp; my.type_id = tf32; my.opcode = 2; my.operands = {fyh, cfquarter};
    const uint32_t uy = mb.emit(fidx, 0, my);
    const uint32_t c_zero_v2 = mb.add_const_agg(tv2f32, {cf0, cf0});
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv2f32; i0.operands = {c_zero_v2, ux, c0_32};
    const uint32_t uv0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv2f32; i1.operands = {uv0, uy, c1_32};
    const uint32_t uv = mb.emit(fidx, 0, i1);
    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[1], args[0], uv, c_is_lod, cfhalf, cf0, c0_32};
    const uint32_t col = mb.emit(fidx, 0, sm);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[2], args[3], col, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e4a";
    AirArgMeta a_samp{}; a_samp.arg_index = 0; a_samp.kind = AirArgKind::Sampler; a_samp.location_index = 0;
    a_samp.has_location_index = true; a_samp.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 1; a_in.kind = AirArgKind::Texture; a_in.location_index = 1;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "texture2d<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp, a_in, a_out, a_tid};

'''
open(os.path.join(base, 'nm_ib_e4a_gen.cpp'), 'w', encoding='utf-8').write(prefix + e4a_body + tail('nm_ib_e4a'))

# ---------- e4b: typed buffer store (device float* -> STORE, no texture output) ----------
e4b_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tp_buf = mb.t_ptr(tf32, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_buf, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e4b", main_t, false);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c16_32 = mb.add_const_int(ti32, 16);
    const uint32_t c100f = mb.add_const_float(tf32, 100.0f);

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[1], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[1], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst ml{}; ml.kind = InstKind::BinOp; ml.type_id = ti32; ml.opcode = 2; ml.operands = {vy, c16_32};
    const uint32_t row = mb.emit(fidx, 0, ml);
    AirInst ad{}; ad.kind = InstKind::BinOp; ad.type_id = ti32; ad.opcode = 0; ad.operands = {row, vx};
    const uint32_t idx = mb.emit(fidx, 0, ad);
    AirInst cx{}; cx.kind = InstKind::Cast; cx.type_id = tf32; cx.opcode = 5; cx.operands = {vx};
    const uint32_t fx = mb.emit(fidx, 0, cx);
    AirInst cy{}; cy.kind = InstKind::Cast; cy.type_id = tf32; cy.opcode = 5; cy.operands = {vy};
    const uint32_t fy = mb.emit(fidx, 0, cy);
    AirInst my{}; my.kind = InstKind::BinOp; my.type_id = tf32; my.opcode = 2; my.operands = {fy, c100f};
    const uint32_t fy100 = mb.emit(fidx, 0, my);
    AirInst vv{}; vv.kind = InstKind::BinOp; vv.type_id = tf32; vv.opcode = 0; vv.operands = {fy100, fx};
    const uint32_t val = mb.emit(fidx, 0, vv);
    AirInst gep{}; gep.kind = InstKind::Gep; gep.type_id = tp_buf; gep.aux_type_id = tf32;
    gep.operands = {args[0], idx};
    const uint32_t pelem = mb.emit(fidx, 0, gep);
    AirInst st{}; st.kind = InstKind::Store; st.type_id = tv; st.operands = {pelem, val}; st.alignment = 4;
    mb.emit(fidx, 0, st, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e4b";
    AirArgMeta a_b0{}; a_b0.arg_index = 0; a_b0.kind = AirArgKind::Buffer; a_b0.location_index = 0;
    a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 3; a_b0.type_size = 4; a_b0.buffer_size = 1024;
    AirArgMeta a_tid = make_sys_arg(1, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_b0, a_tid};

'''
open(os.path.join(base, 'nm_ib_e4b_gen.cpp'), 'w', encoding='utf-8').write(prefix + e4b_body + tail('nm_ib_e4b'))

# ---------- e4c: atomic f32 add (each thread atom.add 1.0 to out[ty]) ----------
e4c_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tp_buf = mb.t_ptr(tf32, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_buf, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e4c", main_t, false);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t cf1 = mb.add_const_float(tf32, 1.0f);

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[1], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst gep{}; gep.kind = InstKind::Gep; gep.type_id = tp_buf; gep.aux_type_id = tf32;
    gep.operands = {args[0], vy};
    const uint32_t pelem = mb.emit(fidx, 0, gep);
    AirInst at{}; at.kind = InstKind::AtomicRmw; at.type_id = tf32; at.opcode = 11; at.operands = {pelem, cf1}; at.alignment = 4;
    mb.emit(fidx, 0, at, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e4c";
    AirArgMeta a_b0{}; a_b0.arg_index = 0; a_b0.kind = AirArgKind::Buffer; a_b0.location_index = 0;
    a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 3; a_b0.type_size = 4; a_b0.buffer_size = 1024;
    AirArgMeta a_tid = make_sys_arg(1, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_b0, a_tid};

'''
open(os.path.join(base, 'nm_ib_e4c_gen.cpp'), 'w', encoding='utf-8').write(prefix + e4c_body + tail('nm_ib_e4c'))

# ---------- e4d: sample_compare_depth_2d EQUAL (8x8 FMT6_32_FLOAT depth texture, nearest) ----------
e4d_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti1 = mb.t_int(1);
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv2f32 = mb.t_vec(tf32, 2);
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");
    const uint32_t tp_tex = mb.t_ptr(t_tex2d, 1);
    const uint32_t t_samp = mb.t_opaque("struct._sampler_t");
    const uint32_t tp_samp = mb.t_ptr(t_samp, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_samp, tp_tex, tp_tex, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e4d", main_t, false);
    const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, tf32, ti1, tf32, tf32, ti32});
    const uint32_t fn_sample = mb.add_func("air.sample_compare_depth_2d.f32", fn_sample_t, true);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c2_32 = mb.add_const_int(ti32, 2);
    const uint32_t c3_32 = mb.add_const_int(ti32, 3);
    const uint32_t c4_32 = mb.add_const_int(ti32, 4);
    const uint32_t c7_32 = mb.add_const_int(ti32, 7);
    const uint32_t c8_32 = mb.add_const_int(ti32, 8);
    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cfhalf = mb.add_const_float(tf32, 0.5f);
    const uint32_t cfinv8 = mb.add_const_float(tf32, 0.125f);
    const uint32_t c_zero_v4 = mb.add_const_agg(tv4f32, {cf0, cf0, cf0, cf0});

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[3], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[3], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    // ix = x & 7, iy = y & 7
    AirInst ax{}; ax.kind = InstKind::BinOp; ax.type_id = ti32; ax.opcode = 10; ax.operands = {vx, c7_32};
    const uint32_t ix = mb.emit(fidx, 0, ax);
    AirInst ay{}; ay.kind = InstKind::BinOp; ay.type_id = ti32; ay.opcode = 10; ay.operands = {vy, c7_32};
    const uint32_t iy = mb.emit(fidx, 0, ay);
    // uv = ((i+0.5)/8, (j+0.5)/8)
    AirInst cx{}; cx.kind = InstKind::Cast; cx.type_id = tf32; cx.opcode = 5; cx.operands = {ix};
    const uint32_t fx = mb.emit(fidx, 0, cx);
    AirInst cy{}; cy.kind = InstKind::Cast; cy.type_id = tf32; cy.opcode = 5; cy.operands = {iy};
    const uint32_t fy = mb.emit(fidx, 0, cy);
    AirInst axh{}; axh.kind = InstKind::BinOp; axh.type_id = tf32; axh.opcode = 0; axh.operands = {fx, cfhalf};
    const uint32_t fxh = mb.emit(fidx, 0, axh);
    AirInst ayh{}; ayh.kind = InstKind::BinOp; ayh.type_id = tf32; ayh.opcode = 0; ayh.operands = {fy, cfhalf};
    const uint32_t fyh = mb.emit(fidx, 0, ayh);
    AirInst mx{}; mx.kind = InstKind::BinOp; mx.type_id = tf32; mx.opcode = 2; mx.operands = {fxh, cfinv8};
    const uint32_t ux = mb.emit(fidx, 0, mx);
    AirInst my{}; my.kind = InstKind::BinOp; my.type_id = tf32; my.opcode = 2; my.operands = {fyh, cfinv8};
    const uint32_t uy = mb.emit(fidx, 0, my);
    const uint32_t c_zero_v2 = mb.add_const_agg(tv2f32, {cf0, cf0});
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv2f32; i0.operands = {c_zero_v2, ux, c0_32};
    const uint32_t uv0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv2f32; i1.operands = {uv0, uy, c1_32};
    const uint32_t uv = mb.emit(fidx, 0, i1);
    // cmp_ref int = 4*iy + ix + 1 + ((x>>2)&1)
    AirInst m4{}; m4.kind = InstKind::BinOp; m4.type_id = ti32; m4.opcode = 2; m4.operands = {iy, c4_32};
    const uint32_t v4y = mb.emit(fidx, 0, m4);
    AirInst a1{}; a1.kind = InstKind::BinOp; a1.type_id = ti32; a1.opcode = 0; a1.operands = {v4y, ix};
    const uint32_t vip = mb.emit(fidx, 0, a1);
    AirInst a2{}; a2.kind = InstKind::BinOp; a2.type_id = ti32; a2.opcode = 0; a2.operands = {vip, c1_32};
    const uint32_t val_i = mb.emit(fidx, 0, a2);
    AirInst sh{}; sh.kind = InstKind::BinOp; sh.type_id = ti32; sh.opcode = 8; sh.operands = {vx, c2_32};
    const uint32_t vsh = mb.emit(fidx, 0, sh);
    AirInst fl{}; fl.kind = InstKind::BinOp; fl.type_id = ti32; fl.opcode = 10; fl.operands = {vsh, c1_32};
    const uint32_t vflag = mb.emit(fidx, 0, fl);
    AirInst rf{}; rf.kind = InstKind::BinOp; rf.type_id = ti32; rf.opcode = 0; rf.operands = {val_i, vflag};
    const uint32_t ref_i = mb.emit(fidx, 0, rf);
    AirInst cr{}; cr.kind = InstKind::Cast; cr.type_id = tf32; cr.opcode = 5; cr.operands = {ref_i};
    const uint32_t ref_f = mb.emit(fidx, 0, cr);
    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tf32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[1], args[0], c1_32, uv, ref_f, c_is_lod, cf0, cf0, c0_32};
    const uint32_t cmp_res = mb.emit(fidx, 0, sm);
    AirInst w0{}; w0.kind = InstKind::InsertElement; w0.type_id = tv4f32; w0.operands = {c_zero_v4, cmp_res, c0_32};
    const uint32_t outv = mb.emit(fidx, 0, w0);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[2], args[3], outv, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e4d";
    AirArgMeta a_samp{}; a_samp.arg_index = 0; a_samp.kind = AirArgKind::Sampler; a_samp.location_index = 0;
    a_samp.has_location_index = true; a_samp.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 1; a_in.kind = AirArgKind::Texture; a_in.location_index = 1;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "depth2d<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp, a_in, a_out, a_tid};

'''
open(os.path.join(base, 'nm_ib_e4d_gen.cpp'), 'w', encoding='utf-8').write(prefix + e4d_body + tail('nm_ib_e4d'))
print('generated e4a/e4b/e4c/e4d gen sources')

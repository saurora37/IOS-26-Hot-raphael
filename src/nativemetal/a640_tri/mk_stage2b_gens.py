# -*- coding: utf-8 -*-
import re, os
base = '/home/user/nmwork/a640_tri'
tpl = open(os.path.join(base, 'nm_ib_e3a_gen.cpp'), encoding='utf-8').read()
prefix = tpl[:tpl.index('int main() {')]
# tail: from AirEntryPointMeta block onward, parameterize name
tail_tpl = tpl[tpl.index('    struct fd_dev_id dev_id{};'):]

def tail(name):
    t = tail_tpl.replace('nm_ib_e3a', name)
    return t

# ---------- e3d: cube sample ----------
e3d_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti1 = mb.t_int(1);
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv3f32 = mb.t_vec(tf32, 3);
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t t_texcube = mb.t_opaque("struct._texture_cube_t");
    const uint32_t tp_tex = mb.t_ptr(t_texcube, 1);
    const uint32_t t_samp = mb.t_opaque("struct._sampler_t");
    const uint32_t tp_samp = mb.t_ptr(t_samp, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_samp, tp_tex, tp_tex, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e3d", main_t, false);
    const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv3f32});
    const uint32_t fn_sample = mb.add_func("air.sample_texture_cube.v4f32", fn_sample_t, true);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c2_32 = mb.add_const_int(ti32, 2);
    const uint32_t c8_32 = mb.add_const_int(ti32, 8);
    const uint32_t c12_32 = mb.add_const_int(ti32, 12);
    const uint32_t cfm1 = mb.add_const_float(tf32, -1.0f);
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cf1 = mb.add_const_float(tf32, 1.0f);
    const uint32_t c_zero_v3 = mb.add_const_agg(tv3f32, {cf0, cf0, cf0});

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[3], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[3], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst cxlt{}; cxlt.kind = InstKind::Cmp; cxlt.type_id = ti1; cxlt.opcode = 36; cxlt.operands = {vx, c8_32};
    const uint32_t xlt8 = mb.emit(fidx, 0, cxlt);
    AirInst cylt{}; cylt.kind = InstKind::Cmp; cylt.type_id = ti1; cylt.opcode = 36; cylt.operands = {vy, c8_32};
    const uint32_t ylt8 = mb.emit(fidx, 0, cylt);
    AirInst cylt12{}; cylt12.kind = InstKind::Cmp; cylt12.type_id = ti1; cylt12.opcode = 36; cylt12.operands = {vy, c12_32};
    const uint32_t ylt12 = mb.emit(fidx, 0, cylt12);
    AirInst sx{}; sx.kind = InstKind::Select; sx.type_id = tf32; sx.operands = {xlt8, cf1, cfm1};
    const uint32_t xsgn = mb.emit(fidx, 0, sx);
    AirInst fx{}; fx.kind = InstKind::Select; fx.type_id = tf32; fx.operands = {ylt8, xsgn, cf0};
    const uint32_t dx = mb.emit(fidx, 0, fx);
    AirInst ysg{}; ysg.kind = InstKind::Select; ysg.type_id = tf32; ysg.operands = {ylt12, cf1, cfm1};
    const uint32_t ymid = mb.emit(fidx, 0, ysg);
    AirInst yl{}; yl.kind = InstKind::Select; yl.type_id = tf32; yl.operands = {xlt8, ymid, cf0};
    const uint32_t yleft = mb.emit(fidx, 0, yl);
    AirInst fy{}; fy.kind = InstKind::Select; fy.type_id = tf32; fy.operands = {ylt8, cf0, yleft};
    const uint32_t dy = mb.emit(fidx, 0, fy);
    AirInst zr{}; zr.kind = InstKind::Select; zr.type_id = tf32; zr.operands = {xlt8, cf0, ymid};
    const uint32_t zright = mb.emit(fidx, 0, zr);
    AirInst fz{}; fz.kind = InstKind::Select; fz.type_id = tf32; fz.operands = {ylt8, cf0, zright};
    const uint32_t dz = mb.emit(fidx, 0, fz);
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv3f32; i0.operands = {c_zero_v3, dx, c0_32};
    const uint32_t d0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv3f32; i1.operands = {d0, dy, c1_32};
    const uint32_t d1 = mb.emit(fidx, 0, i1);
    AirInst i2{}; i2.kind = InstKind::InsertElement; i2.type_id = tv3f32; i2.operands = {d1, dz, c2_32};
    const uint32_t dir = mb.emit(fidx, 0, i2);
    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[1], args[0], dir};
    const uint32_t col = mb.emit(fidx, 0, sm);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[2], args[3], col, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e3d";
    AirArgMeta a_samp{}; a_samp.arg_index = 0; a_samp.kind = AirArgKind::Sampler; a_samp.location_index = 0;
    a_samp.has_location_index = true; a_samp.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 1; a_in.kind = AirArgKind::Texture; a_in.location_index = 1;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 4; a_in.type_name = "texturecube<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp, a_in, a_out, a_tid};

'''
open(os.path.join(base, 'nm_ib_e3d_gen.cpp'), 'w', encoding='utf-8').write(prefix + e3d_body + tail('nm_ib_e3d'))

# ---------- e3e: 2D sample, coordinate u=(tx+0.5)/8 to exercise wrap ----------
e3e_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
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
    const uint32_t fidx = mb.add_func("nm_ib_e3e", main_t, false);
    const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32});
    const uint32_t fn_sample = mb.add_func("air.sample_texture_2d.v4f32", fn_sample_t, true);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cfinv8 = mb.add_const_float(tf32, 0.125f);
    const uint32_t cfhalf8 = mb.add_const_float(tf32, 0.0625f);
    const uint32_t c_zero_v2 = mb.add_const_agg(tv2f32, {cf0, cf0});

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[3], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[3], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst cx{}; cx.kind = InstKind::Cast; cx.type_id = tf32; cx.opcode = 5; cx.operands = {vx};
    const uint32_t fx = mb.emit(fidx, 0, cx);
    AirInst cy{}; cy.kind = InstKind::Cast; cy.type_id = tf32; cy.opcode = 5; cy.operands = {vy};
    const uint32_t fy = mb.emit(fidx, 0, cy);
    AirInst mx{}; mx.kind = InstKind::BinOp; mx.type_id = tf32; mx.opcode = 2; mx.operands = {fx, cfinv8};
    const uint32_t qx = mb.emit(fidx, 0, mx);
    AirInst my{}; my.kind = InstKind::BinOp; my.type_id = tf32; my.opcode = 2; my.operands = {fy, cfinv8};
    const uint32_t qy = mb.emit(fidx, 0, my);
    AirInst ax{}; ax.kind = InstKind::BinOp; ax.type_id = tf32; ax.opcode = 0; ax.operands = {qx, cfhalf8};
    const uint32_t ux = mb.emit(fidx, 0, ax);
    AirInst ay{}; ay.kind = InstKind::BinOp; ay.type_id = tf32; ay.opcode = 0; ay.operands = {qy, cfhalf8};
    const uint32_t uy = mb.emit(fidx, 0, ay);
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv2f32; i0.operands = {c_zero_v2, ux, c0_32};
    const uint32_t uv0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv2f32; i1.operands = {uv0, uy, c1_32};
    const uint32_t uv = mb.emit(fidx, 0, i1);
    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[1], args[0], uv};
    const uint32_t col = mb.emit(fidx, 0, sm);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[2], args[3], col, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e3e";
    AirArgMeta a_samp{}; a_samp.arg_index = 0; a_samp.kind = AirArgKind::Sampler; a_samp.location_index = 0;
    a_samp.has_location_index = true; a_samp.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 1; a_in.kind = AirArgKind::Texture; a_in.location_index = 1;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "texture2d<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp, a_in, a_out, a_tid};

'''
open(os.path.join(base, 'nm_ib_e3e_gen.cpp'), 'w', encoding='utf-8').write(prefix + e3e_body + tail('nm_ib_e3e'))

# ---------- e3f: Selected buffer pointer (2 device buffers -> float, write texture) ----------
e3f_body = r'''int main() {
    ModBuilder mb;
    const uint32_t tv = mb.t_void();
    const uint32_t ti1 = mb.t_int(1);
    const uint32_t ti32 = mb.t_int(32);
    const uint32_t tv2i32 = mb.t_vec(ti32, 2);
    const uint32_t tf32 = mb.t_float();
    const uint32_t tv4f32 = mb.t_vec(tf32, 4);
    const uint32_t tp_buf = mb.t_ptr(tf32, 1);
    const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");
    const uint32_t tp_tex = mb.t_ptr(t_tex2d, 1);

    const uint32_t main_t = mb.t_fn(tv, {tp_buf, tp_buf, tp_tex, tv2i32});
    const uint32_t fidx = mb.add_func("nm_ib_e3f", main_t, false);
    const uint32_t fn_write_t = mb.t_fn(tv, {tp_tex, tv2i32, tv4f32, ti32});
    const uint32_t fn_write = mb.add_func("air.write_texture_2d.v4f32", fn_write_t, true);

    const uint32_t c0_32 = mb.add_const_int(ti32, 0);
    const uint32_t c1_32 = mb.add_const_int(ti32, 1);
    const uint32_t c2_32 = mb.add_const_int(ti32, 2);
    const uint32_t c3_32 = mb.add_const_int(ti32, 3);
    const uint32_t c8_32 = mb.add_const_int(ti32, 8);
    const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);
    const uint32_t cf42 = mb.add_const_float(tf32, 42.0f);
    const uint32_t cf1 = mb.add_const_float(tf32, 1.0f);
    const uint32_t c_zero_v4 = mb.add_const_agg(tv4f32, {cf0, cf0, cf0, cf0});

    mb.begin_func_body(fidx, 1);
    const auto &args = mb.mod.functions[fidx].arg_value_ids;
    AirInst ex{}; ex.kind = InstKind::ExtractElement; ex.type_id = ti32; ex.operands = {args[3], c0_32};
    const uint32_t vx = mb.emit(fidx, 0, ex);
    AirInst ey{}; ey.kind = InstKind::ExtractElement; ey.type_id = ti32; ey.operands = {args[3], c1_32};
    const uint32_t vy = mb.emit(fidx, 0, ey);
    AirInst cmp{}; cmp.kind = InstKind::Cmp; cmp.type_id = ti1; cmp.opcode = 36; cmp.operands = {vx, c8_32};
    const uint32_t cond = mb.emit(fidx, 0, cmp);
    AirInst selp{}; selp.kind = InstKind::Select; selp.type_id = tp_buf; selp.operands = {cond, args[0], args[1]};
    const uint32_t psel = mb.emit(fidx, 0, selp);
    AirInst gep{}; gep.kind = InstKind::Gep; gep.type_id = tp_buf; gep.aux_type_id = tf32;
    gep.operands = {psel, vy};
    const uint32_t pelem = mb.emit(fidx, 0, gep);
    AirInst ld{}; ld.kind = InstKind::Load; ld.type_id = tf32; ld.operands = {pelem}; ld.alignment = 4;
    const uint32_t val = mb.emit(fidx, 0, ld);
    AirInst i0{}; i0.kind = InstKind::InsertElement; i0.type_id = tv4f32; i0.operands = {c_zero_v4, val, c0_32};
    const uint32_t v0 = mb.emit(fidx, 0, i0);
    AirInst i1{}; i1.kind = InstKind::InsertElement; i1.type_id = tv4f32; i1.operands = {v0, cf42, c1_32};
    const uint32_t v1 = mb.emit(fidx, 0, i1);
    AirInst i2{}; i2.kind = InstKind::InsertElement; i2.type_id = tv4f32; i2.operands = {v1, cf0, c2_32};
    const uint32_t v2 = mb.emit(fidx, 0, i2);
    AirInst i3{}; i3.kind = InstKind::InsertElement; i3.type_id = tv4f32; i3.operands = {v2, cf1, c3_32};
    const uint32_t v3 = mb.emit(fidx, 0, i3);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[2], args[3], v3, c0_32};
    mb.emit(fidx, 0, wr, false);
    AirInst ret{}; ret.kind = InstKind::Ret; ret.type_id = tv;
    mb.emit(fidx, 0, ret, false);

    AirEntryPointMeta ep{};
    ep.stage = AirStage::Compute;
    ep.func_val_id = mb.mod.functions[fidx].value_id;
    ep.func_name = "nm_ib_e3f";
    AirArgMeta a_b0{}; a_b0.arg_index = 0; a_b0.kind = AirArgKind::Buffer; a_b0.location_index = 0;
    a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 1; a_b0.type_size = 4; a_b0.buffer_size = 1024;
    AirArgMeta a_b1{}; a_b1.arg_index = 1; a_b1.kind = AirArgKind::Buffer; a_b1.location_index = 1;
    a_b1.has_location_index = true; a_b1.address_space = 1; a_b1.access = 1; a_b1.type_size = 4; a_b1.buffer_size = 1024;
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_b0, a_b1, a_out, a_tid};

'''
open(os.path.join(base, 'nm_ib_e3f_gen.cpp'), 'w', encoding='utf-8').write(prefix + e3f_body + tail('nm_ib_e3f'))
print('generated e3d/e3e/e3f gen sources')

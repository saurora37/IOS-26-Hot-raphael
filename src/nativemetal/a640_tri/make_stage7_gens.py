# -*- coding: utf-8 -*-
# Stage 7 generators cs50..cs52 (nm_ib_e7a..e7c)
import os
base = '/home/user/nmwork/a640_tri'

def rep(s, a, b, cnt=1):
    assert s.count(a) == cnt, (a[:90], s.count(a), cnt)
    return s.replace(a, b)

# ---- cs50 (e7a): Selected compare-depth sampler (GREATER vs LESS chosen by x<8) ----
s = open(os.path.join(base, 'nm_ib_e4d_gen.cpp')).read()
s = rep(s, 'nm_ib_e4d', 'nm_ib_e7a', s.count('nm_ib_e4d'))
# two sampler args + depth in + out + tid
s = rep(s,
    'const uint32_t main_t = mb.t_fn(tv, {tp_samp, tp_tex, tp_tex, tv2i32});',
    'const uint32_t main_t = mb.t_fn(tv, {tp_samp, tp_samp, tp_tex, tp_tex, tv2i32});')
s = rep(s, 'ex.operands = {args[3], c0_32};', 'ex.operands = {args[4], c0_32};')
s = rep(s, 'ey.operands = {args[3], c1_32};', 'ey.operands = {args[4], c1_32};')
old = '''    // cmp_ref int = 4*iy + ix + 1 + ((x>>2)&1)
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
    const uint32_t cmp_res = mb.emit(fidx, 0, sm);'''
new = '''    // ref = depth + 0.5 = 4*iy + ix + 1.5  (depth fill = 4*y+x+1, pitch 64; ix=x&7,iy=y&7)
    AirInst m4{}; m4.kind = InstKind::BinOp; m4.type_id = ti32; m4.opcode = 2; m4.operands = {iy, c4_32};
    const uint32_t v4y = mb.emit(fidx, 0, m4);
    AirInst a1{}; a1.kind = InstKind::BinOp; a1.type_id = ti32; a1.opcode = 0; a1.operands = {v4y, ix};
    const uint32_t vip = mb.emit(fidx, 0, a1);
    AirInst a2{}; a2.kind = InstKind::BinOp; a2.type_id = ti32; a2.opcode = 0; a2.operands = {vip, c1_32};
    const uint32_t val_i = mb.emit(fidx, 0, a2);
    AirInst cr{}; cr.kind = InstKind::Cast; cr.type_id = tf32; cr.opcode = 5; cr.operands = {val_i};
    const uint32_t val_f = mb.emit(fidx, 0, cr);
    AirInst rf{}; rf.kind = InstKind::BinOp; rf.type_id = tf32; rf.opcode = 0; rf.operands = {val_f, cfhalf};
    const uint32_t ref_f = mb.emit(fidx, 0, rf);
    AirInst cmp{}; cmp.kind = InstKind::Cmp; cmp.opcode = 36; cmp.type_id = ti1; cmp.operands = {vx, c8_32};
    const uint32_t cond = mb.emit(fidx, 0, cmp);
    AirInst sel{}; sel.kind = InstKind::Select; sel.type_id = tp_samp; sel.operands = {cond, args[0], args[1]};
    const uint32_t ssel = mb.emit(fidx, 0, sel);
    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tf32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[2], ssel, c1_32, uv, ref_f, c_is_lod, cf0, cf0, c0_32};
    const uint32_t cmp_res = mb.emit(fidx, 0, sm);'''
s = rep(s, old, new)
s = rep(s, 'wr.operands = {args[2], args[3], outv, c0_32};', 'wr.operands = {args[3], args[4], outv, c0_32};')
s = rep(s,
    '''    AirArgMeta a_samp{}; a_samp.arg_index = 0; a_samp.kind = AirArgKind::Sampler; a_samp.location_index = 0;
    a_samp.has_location_index = true; a_samp.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 1; a_in.kind = AirArgKind::Texture; a_in.location_index = 1;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "depth2d<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 2; a_out.kind = AirArgKind::Texture; a_out.location_index = 2;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(3, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp, a_in, a_out, a_tid};''',
    '''    AirArgMeta a_samp0{}; a_samp0.arg_index = 0; a_samp0.kind = AirArgKind::Sampler; a_samp0.location_index = 0;
    a_samp0.has_location_index = true; a_samp0.type_name = "sampler";
    AirArgMeta a_samp1{}; a_samp1.arg_index = 1; a_samp1.kind = AirArgKind::Sampler; a_samp1.location_index = 1;
    a_samp1.has_location_index = true; a_samp1.type_name = "sampler";
    AirArgMeta a_in{}; a_in.arg_index = 2; a_in.kind = AirArgKind::Texture; a_in.location_index = 2;
    a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "depth2d<float, access::sample>";
    AirArgMeta a_out{}; a_out.arg_index = 3; a_out.kind = AirArgKind::Texture; a_out.location_index = 3;
    a_out.has_location_index = true; a_out.access = 2; a_out.tex_dim = 2; a_out.type_name = "texture2d<float, access::write>";
    AirArgMeta a_tid = make_sys_arg(4, AirArgKind::ThreadPosInThreadgroup);
    ep.inputs = {a_samp0, a_samp1, a_in, a_out, a_tid};''')
open(os.path.join(base, 'nm_ib_e7a_gen.cpp'), 'w').write(s)

# ---- cs51 (e7b): compare-depth 2d array slice=1 GREATER, no offset ----
s = open(os.path.join(base, 'nm_ib_e4d_gen.cpp')).read()
s = rep(s, 'nm_ib_e4d', 'nm_ib_e7b', s.count('nm_ib_e4d'))
s = rep(s,
    'const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_t");',
    'const uint32_t t_tex2d = mb.t_opaque("struct._texture_2d_array_t");')
s = rep(s,
    'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, tf32, ti1, tf32, tf32, ti32});\n'
    '    const uint32_t fn_sample = mb.add_func("air.sample_compare_depth_2d.f32", fn_sample_t, true);',
    'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, ti32, tf32, ti1, tf32, tf32, ti32});\n'
    '    const uint32_t fn_sample = mb.add_func("air.sample_compare_depth_2d_array.f32", fn_sample_t, true);')
# depth is 2 layers 8x8 each; layer 1 at +4096; keep same formula but array slice=1
s = rep(s,
    'sm.operands = {args[1], args[0], c1_32, uv, ref_f, c_is_lod, cf0, cf0, c0_32};',
    'sm.operands = {args[1], args[0], c1_32, uv, c1_32, ref_f, c_is_lod, cf0, cf0, c0_32};')
s = rep(s,
    'a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.type_name = "depth2d<float, access::sample>";',
    'a_in.has_location_index = true; a_in.access = 1; a_in.tex_dim = 2; a_in.tex_array = true; a_in.type_name = "depth2d_array<float, access::sample>";')
# remove unused c2/c3/c7? leave harmless. But main_t uses args[3] tid still fine.
open(os.path.join(base, 'nm_ib_e7b_gen.cpp'), 'w').write(s)

# ---- cs52 (e7c): dynamic is_lod branch (is_lod = x>=8) on 2-level mip ----
s = open(os.path.join(base, 'nm_ib_e2z_gen.cpp')).read()
s = rep(s, 'nm_ib_e2z', 'nm_ib_e7c', s.count('nm_ib_e2z'))
s = rep(s,
    'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tf32, tf32, ti32});',
    'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tf32, tf32, ti32});')
# replace constant is_lod with runtime compare (x >= 8)
s = rep(s,
    '    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);\n',
    '    const uint32_t c8_32 = mb.add_const_int(ti32, 8);\n')
s = rep(s,
    '    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;\n'
    '    sm.operands = {args[1], args[0], uv, c_is_lod, cf1, cf0, c0_32};',
    '    AirInst cond{}; cond.kind = InstKind::Cmp; cond.opcode = 36; cond.type_id = ti1; cond.operands = {vx, c8_32};\n'
    '    const uint32_t is_lod_dyn = mb.emit(fidx, 0, cond);\n'
    '    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;\n'
    '    sm.operands = {args[1], args[0], uv, is_lod_dyn, cf1, cf0, c0_32};')
# above replacement leaves old 'AirInst sm{}...' line? check original line includes declaration exactly
open(os.path.join(base, 'nm_ib_e7c_gen.cpp'), 'w').write(s)
print('wrote e7a e7b e7c')

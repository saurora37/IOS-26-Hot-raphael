# -*- coding: utf-8 -*-
# Stage 6 generators cs46..cs49 (nm_ib_e6e..e6h) derived from Stage 5 generators.
import os
base = '/home/user/nmwork/a640_tri'

def rep(s, a, b, cnt=1):
    assert s.count(a) == cnt, (a[:80], s.count(a), cnt)
    return s.replace(a, b)

# ---- cs46 (e6e): AIR min_lod_clamp non-explicit-lod path, compute txl lod=1.0 ----
s = open(os.path.join(base, 'nm_ib_e2z_gen.cpp')).read()
s = rep(s, 'nm_ib_e2z', 'nm_ib_e6e', s.count('nm_ib_e2z'))
s = rep(s,
    'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tf32, tf32, ti32});',
    'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tv2i32, ti1, tf32, tf32, ti32});')
s = rep(s,
    '    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);\n',
    '    const uint32_t c_is_off = mb.add_const_int(ti1, 1);\n'
    '    const uint32_t c_is_lod = mb.add_const_int(ti1, 0);\n'
    '    const uint32_t c_off_zero = mb.add_const_agg(tv2i32, {c0_32, c0_32});\n')
s = rep(s,
    'sm.operands = {args[1], args[0], uv, c_is_lod, cf1, cf0, c0_32};',
    'sm.operands = {args[1], args[0], uv, c_is_off, c_off_zero, c_is_lod, cf0, cf1, c0_32};')
open(os.path.join(base, 'nm_ib_e6e_gen.cpp'), 'w').write(s)

# ---- cs47 (e6f): explicit LOD=0.0, sampler descriptor MIN_LOD=1.0 hardware clamp ----
s = open(os.path.join(base, 'nm_ib_e2z_gen.cpp')).read()
s = rep(s, 'nm_ib_e2z', 'nm_ib_e6f', s.count('nm_ib_e2z'))
s = rep(s,
    'sm.operands = {args[1], args[0], uv, c_is_lod, cf1, cf0, c0_32};',
    'sm.operands = {args[1], args[0], uv, c_is_lod, cf0, cf0, c0_32};')
open(os.path.join(base, 'nm_ib_e6f_gen.cpp'), 'w').write(s)

# ---- cs48 (e6g): compare-depth GREATER + AIR const offset (1,0) ----
s = open(os.path.join(base, 'nm_ib_e4d_gen.cpp')).read()
s = rep(s, 'nm_ib_e4d', 'nm_ib_e6g', s.count('nm_ib_e4d'))
s = rep(s,
    'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, tf32, ti1, tf32, tf32, ti32});',
    'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, tf32, ti1, tv2i32, ti1, tf32, tf32, ti32});')
s = rep(s,
    '    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);\n',
    '    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);\n'
    '    const uint32_t c_is_off = mb.add_const_int(ti1, 1);\n'
    '    const uint32_t c_off_x1 = mb.add_const_agg(tv2i32, {c1_32, c0_32});\n')
s = rep(s,
    'sm.operands = {args[1], args[0], c1_32, uv, ref_f, c_is_lod, cf0, cf0, c0_32};',
    'sm.operands = {args[1], args[0], c1_32, uv, ref_f, c_is_off, c_off_x1, c_is_lod, cf0, cf0, c0_32};')
open(os.path.join(base, 'nm_ib_e6g_gen.cpp'), 'w').write(s)

# ---- cs49 (e6h): nested struct SSBO Outer{head, Inner{float2 p; float4 v}, tail} ----
s = open(os.path.join(base, 'nm_ib_e6a_gen.cpp')).read()
s = rep(s, 'nm_ib_e6a', 'nm_ib_e6h', s.count('nm_ib_e6a'))
s = rep(s,
    '    const uint32_t t_pair = mb.t_struct({tv4f32, tv4f32}, "Pair");\n'
    '    const uint32_t tp_buf4 = mb.t_ptr(t_pair, 1);\n'
    '    const uint32_t tp_f4 = mb.t_ptr(tv4f32, 1);',
    '    const uint32_t tv2f32 = mb.t_vec(tf32, 2);\n'
    '    const uint32_t t_inner = mb.t_struct({tv2f32, tv4f32}, "Inner");\n'
    '    const uint32_t t_outer = mb.t_struct({tv4f32, t_inner, tv4f32}, "Outer");\n'
    '    const uint32_t tp_buf4 = mb.t_ptr(t_outer, 1);\n'
    '    const uint32_t tp_f4 = mb.t_ptr(tv4f32, 1);\n'
    '    const uint32_t tp_inner = mb.t_ptr(t_inner, 1);')
s = rep(s,
    '    const uint32_t c16_32 = mb.add_const_int(ti32, 16);\n',
    '    const uint32_t c2_32 = mb.add_const_int(ti32, 2);\n'
    '    const uint32_t c16_32 = mb.add_const_int(ti32, 16);\n')
old_body = '''    /* pair[k].a = GEP(base, idx, field=0) */
    AirInst gepa{}; gepa.kind = InstKind::Gep; gepa.type_id = tp_f4; gepa.aux_type_id = t_pair;
    gepa.operands = {args[0], idx, c0_32};
    const uint32_t pa = mb.emit(fidx, 0, gepa);
    AirInst lda{}; lda.kind = InstKind::Load; lda.type_id = tv4f32; lda.operands = {pa}; lda.alignment = 16;
    const uint32_t va = mb.emit(fidx, 0, lda);
    /* pair[k].b = GEP(base, idx, field=1) */
    AirInst gepb{}; gepb.kind = InstKind::Gep; gepb.type_id = tp_f4; gepb.aux_type_id = t_pair;
    gepb.operands = {args[0], idx, c1_32};
    const uint32_t pb = mb.emit(fidx, 0, gepb);
    AirInst ldb{}; ldb.kind = InstKind::Load; ldb.type_id = tv4f32; ldb.operands = {pb}; ldb.alignment = 16;
    const uint32_t vb = mb.emit(fidx, 0, ldb);
    AirInst sum{}; sum.kind = InstKind::BinOp; sum.type_id = tv4f32; sum.opcode = 0; sum.operands = {va, vb};
    const uint32_t vsum = mb.emit(fidx, 0, sum);
    /* store sum back into pair[k].b */
    AirInst stb{}; stb.kind = InstKind::Store; stb.type_id = tv; stb.operands = {pb, vsum}; stb.alignment = 16;
    mb.emit(fidx, 0, stb, false);'''
new_body = '''    /* outer[k].head = GEP(base, idx, field=0) @ +0 */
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
    mb.emit(fidx, 0, stb, false);'''
s = rep(s, old_body, new_body)
s = rep(s,
    'a_b0.type_size = 32; a_b0.buffer_size = 8192;',
    'a_b0.type_size = 64; a_b0.buffer_size = 16384;')
open(os.path.join(base, 'nm_ib_e6h_gen.cpp'), 'w').write(s)
print('wrote e6e e6f e6g e6h')
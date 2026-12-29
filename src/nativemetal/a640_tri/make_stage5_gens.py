import os
base='/home/user/nmwork/a640_tri'

def rep(s, old, new, cnt=1):
    assert old in s, ('missing', old[:80])
    return s.replace(old, new, cnt)

# ---------- e6a: struct Pair{float4 a; float4 b;} SSBO read both fields, sum -> texture + store sum into field b ----------
s=open(base+'/nm_ib_e5b_gen.cpp').read()
s=rep(s,'nm_ib_e5b','nm_ib_e6a')
s=rep(s,'const uint32_t tp_buf4 = mb.t_ptr(tv4f32, 1);',
        'const uint32_t t_pair = mb.t_struct({tv4f32, tv4f32}, "Pair");\n    const uint32_t tp_buf4 = mb.t_ptr(t_pair, 1);\n    const uint32_t tp_f4 = mb.t_ptr(tv4f32, 1);')
# replace body from gep through write
old='''    AirInst gep{}; gep.kind = InstKind::Gep; gep.type_id = tp_buf4; gep.aux_type_id = tv4f32;
    gep.operands = {args[0], idx};
    const uint32_t pelem = mb.emit(fidx, 0, gep);
    AirInst ld{}; ld.kind = InstKind::Load; ld.type_id = tv4f32; ld.operands = {pelem}; ld.alignment = 16;
    const uint32_t val = mb.emit(fidx, 0, ld);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[1], args[2], val, c0_32};
    mb.emit(fidx, 0, wr, false);'''
new='''    /* pair[k].a = GEP(base, idx, field=0) */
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
    mb.emit(fidx, 0, stb, false);
    AirInst wr{}; wr.kind = InstKind::Call; wr.type_id = tv; wr.callee_val_id = mb.mod.functions[fn_write].value_id;
    wr.operands = {args[1], args[2], vsum, c0_32};
    mb.emit(fidx, 0, wr, false);'''
s=rep(s,old,new)
s=rep(s,'a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 3; a_b0.type_size = 16; a_b0.buffer_size = 4096;',
        'a_b0.has_location_index = true; a_b0.address_space = 1; a_b0.access = 3; a_b0.type_size = 32; a_b0.buffer_size = 8192;')
open(base+'/nm_ib_e6a_gen.cpp','w').write(s)

# ---------- e6b: sample_texture_2d nearest wrap repeat with const offset (1,0) ----------
s=open(base+'/nm_ib_e3e_gen.cpp').read()
s=rep(s,'nm_ib_e3e','nm_ib_e6b')
s=rep(s,'const uint32_t tv = mb.t_void();\n    const uint32_t ti32 = mb.t_int(32);',
        'const uint32_t tv = mb.t_void();\n    const uint32_t ti1 = mb.t_int(1);\n    const uint32_t ti32 = mb.t_int(32);')
s=rep(s,'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32});',
        'const uint32_t fn_sample_t = mb.t_fn(tv4f32, {tp_tex, tp_samp, tv2f32, ti1, tv2i32, ti1, tf32, tf32, ti32});')
s=rep(s,'const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);',
        'const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);\n    const uint32_t c_is_off = mb.add_const_int(ti1, 1);\n    const uint32_t c_is_lod = mb.add_const_int(ti1, 1);\n    const uint32_t c_off_v2 = mb.add_const_agg(tv2i32, {c1_32, c0_32});')
old='''    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    sm.operands = {args[1], args[0], uv};'''
new='''    AirInst sm{}; sm.kind = InstKind::Call; sm.type_id = tv4f32; sm.callee_val_id = mb.mod.functions[fn_sample].value_id;
    /* (tex, smp, coord, is_off_const, offset<2xi32>=(1,0), is_lod, lod=0, min_lod=0, mode=0) */
    sm.operands = {args[1], args[0], uv, c_is_off, c_off_v2, c_is_lod, cf0, cf0, c0_32};'''
s=rep(s,old,new)
open(base+'/nm_ib_e6b_gen.cpp','w').write(s)

# ---------- e6c: sample_texture_2d explicit LOD=0 with min_lod_clamp=1.0 on 2-level mip ----------
s=open(base+'/nm_ib_e4a_gen.cpp').read()
s=rep(s,'nm_ib_e4a','nm_ib_e6c')
s=rep(s,'const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);',
        'const uint32_t cf0 = mb.add_const_float(tf32, 0.0f);\n    const uint32_t cfone = mb.add_const_float(tf32, 1.0f);')
s=rep(s,'sm.operands = {args[1], args[0], uv, c_is_lod, cfhalf, cf0, c0_32};',
        '/* is_lod=1, lod=0.0, min_lod_clamp=1.0, lod_mode=0 -> must clamp sample up to mip level 1 */\n    sm.operands = {args[1], args[0], uv, c_is_lod, cf0, cfone, c0_32};')
open(base+'/nm_ib_e6c_gen.cpp','w').write(s)

# ---------- e6d: sample_depth_2d.f32 non-compare depth sample ----------
s=open(base+'/nm_ib_e4d_gen.cpp').read()
s=rep(s,'nm_ib_e4d','nm_ib_e6d')
s=rep(s,'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, tf32, ti1, tf32, tf32, ti32});\n    const uint32_t fn_sample = mb.add_func("air.sample_compare_depth_2d.f32", fn_sample_t, true);',
        'const uint32_t fn_sample_t = mb.t_fn(tf32, {tp_tex, tp_samp, ti32, tv2f32, ti1, tf32, tf32, ti32});\n    const uint32_t fn_sample = mb.add_func("air.sample_depth_2d.f32", fn_sample_t, true);')
s=rep(s,'sm.operands = {args[1], args[0], c1_32, uv, ref_f, c_is_lod, cf0, cf0, c0_32};',
        '/* non-compare depth sample: (tex, smp, depth_flag=1, coord, is_lod=1, lod=0, min_lod=0, mode=0) */\n    sm.operands = {args[1], args[0], c1_32, uv, c_is_lod, cf0, cf0, c0_32};')
open(base+'/nm_ib_e6d_gen.cpp','w').write(s)
print('generated')

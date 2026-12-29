// A640 Stage 1l compute explicit-imageblock slice-write core path smoke.
// Models NativeMetal's explicit compute imageblock lowering on A640:
//  - descriptor slot 31: 400-byte __nm_buf_va_table UBO read via bindless UBO
//    (air_imageblock.inc imageblock_parameter(field) = load_ubo(table, 384+4*field, range=400)):
//    [0]=width=16, [1]=height=16, [2]=dyn_shared_base=256 (bytes)
//  - each of 256 invocations (16x16 workgroup) writes one imageblock<v4f32>
//    pixel (16-byte stride) into dynamic shared memory at
//    dyn_shared_base + (y*width + x)*16 using stl u32x4
//  - workgroup barrier (fence.r.w + bar.g)
//  - each invocation reads the 180-degree mirrored shared pixel
//    (width-1-x, height-1-y), then writes it to a 16x16 RGBA8 UNORM storage
//    image via bindless image descriptor slot 0 (stib.b.typed.2d.f32.4)
// The kernel checks the full 16x16 image byte-for-byte.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "util/u_math.h"
#include "freedreno/common/freedreno_dev_info.h"
#include "freedreno/ir3/ir3.h"
#include "freedreno/ir3/ir3_compiler.h"
#include "freedreno/ir3/ir3_shader.h"
#include "freedreno/ir3/ir3_nir.h"
#include "compiler/nir/nir_builder.h"
#include "compiler/shader_enums.h"

static nir_def *ib_param(nir_builder *b, nir_def *tbl, unsigned field) {
    struct _nir_load_ubo_indices idx = {0};
    idx.align_mul = 4;
    idx.range = 400;
    return _nir_build_load_ubo(b, 1, 32, tbl, nir_imm_int(b, 384 + 4 * field), idx);
}

static struct ir3_shader_variant *compile_nir(struct ir3_compiler *compiler, nir_shader *nir) {
    struct ir3_shader_nir_options nir_opts = {0};
    ir3_finalize_nir(compiler, &nir_opts, nir);
    struct ir3_shader_options sh_opts = {0};
    sh_opts.api_wavesize = IR3_SINGLE_ONLY;
    sh_opts.real_wavesize = IR3_SINGLE_ONLY;
    struct ir3_shader *shader = ir3_shader_from_nir(compiler, nir, &sh_opts);
    struct ir3_shader_key key = {0};
    return ir3_shader_get_variant(shader, &key, false, true, NULL, NULL);
}

int main() {
    struct fd_dev_id dev_id = {0};
    dev_id.chip_id = 0x06040001ULL;
    const struct fd_dev_info *info = fd_dev_info_raw(&dev_id);
    struct fd_dev_info dev_info = *info;
    dev_info.props.has_early_preamble = false;
    dev_info.props.load_shader_consts_via_preamble = false;
    struct ir3_compiler_options opts = {0};
    opts.disable_cache = true;
    opts.push_ubo_with_preamble = true;
    opts.bindless_fb_read_descriptor = -1;
    opts.bindless_fb_read_slot = -1;
    opts.storage_16bit = dev_info.props.storage_16bit;
    opts.storage_8bit = false;
    opts.uche_trap_base = 0x0001fffffffff000ull;
    struct ir3_compiler *compiler = ir3_compiler_create(NULL, &dev_id, &dev_info, &opts);

    nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, ir3_get_compiler_options(compiler), "a640_cs8");
    b.shader->info.workgroup_size[0] = 16;
    b.shader->info.workgroup_size[1] = 16;
    b.shader->info.workgroup_size[2] = 1;
    b.shader->info.workgroup_size_variable = false;
    b.shader->info.writes_memory = true;
    b.shader->info.num_images = 1;
    b.shader->info.num_ubos = 1;
    b.shader->info.shared_size = 4352; /* dyn_shared_base=256 + 256 px * 16 B = 4352 */

    nir_def *img = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 0), .desc_set = 0);
    nir_def *tbl = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 31), .desc_set = 0);
    nir_def *w = ib_param(&b, tbl, 0);
    nir_def *h = ib_param(&b, tbl, 1);
    nir_def *base = ib_param(&b, tbl, 2);

    nir_def *lid = nir_load_local_invocation_id(&b);
    nir_def *x = nir_channel(&b, lid, 0);
    nir_def *y = nir_channel(&b, lid, 1);
    nir_def *idx = nir_iadd(&b, x, nir_imul(&b, y, w));
    nir_def *ib_off = nir_iadd(&b, base, nir_ishl_imm(&b, idx, 4));

    nir_def *r8 = nir_iand(&b, nir_iadd(&b, nir_imul_imm(&b, x, 11), nir_imul_imm(&b, y, 3)), nir_imm_int(&b, 0xff));
    nir_def *g8 = nir_iand(&b, nir_iadd_imm(&b, nir_iadd(&b, nir_imul_imm(&b, x, 5), nir_imul_imm(&b, y, 7)), 17), nir_imm_int(&b, 0xff));
    nir_def *b8 = nir_iand(&b, nir_imul_imm(&b, nir_ixor(&b, x, y), 17), nir_imm_int(&b, 0xff));
    nir_def *a8 = nir_iadd_imm(&b, nir_iand(&b, nir_iadd(&b, x, nir_imul_imm(&b, y, 2)), nir_imm_int(&b, 0x7f)), 0x80);
    nir_def *inv255 = nir_imm_float(&b, 1.0f / 255.0f);
    nir_def *rf = nir_fmul(&b, nir_u2fN(&b, r8, 32), inv255);
    nir_def *gf = nir_fmul(&b, nir_u2fN(&b, g8, 32), inv255);
    nir_def *bf = nir_fmul(&b, nir_u2fN(&b, b8, 32), inv255);
    nir_def *af = nir_fmul(&b, nir_u2fN(&b, a8, 32), inv255);
    nir_def *carr[4] = {rf, gf, bf, af};
    nir_def *color = nir_vec(&b, carr, 4);

    struct _nir_store_shared_indices st = {0};
    st.base = 0; st.align_mul = 4; st.align_offset = 0;
    _nir_build_store_shared(&b, color, ib_off, st);

    struct _nir_barrier_indices bi = {0};
    bi.execution_scope = SCOPE_WORKGROUP;
    bi.memory_scope = SCOPE_WORKGROUP;
    bi.memory_semantics = NIR_MEMORY_ACQ_REL;
    bi.memory_modes = nir_var_mem_shared;
    _nir_build_barrier(&b, bi);

    nir_def *sx = nir_isub(&b, nir_iadd_imm(&b, w, -1), x);
    nir_def *sy = nir_isub(&b, nir_iadd_imm(&b, h, -1), y);
    nir_def *sidx = nir_iadd(&b, sx, nir_imul(&b, sy, w));
    nir_def *src_off = nir_iadd(&b, base, nir_ishl_imm(&b, sidx, 4));
    struct _nir_load_shared_indices ld = {0};
    ld.base = 0; ld.align_mul = 4; ld.align_offset = 0;
    nir_def *got = _nir_build_load_shared(&b, 4, 32, src_off, ld);

    nir_def *coord_arr[4] = {x, y, nir_imm_int(&b, 0), nir_imm_int(&b, 0)};
    nir_def *coord = nir_vec(&b, coord_arr, 4);
    struct _nir_bindless_image_store_indices write = {0};
    write.image_dim = GLSL_SAMPLER_DIM_2D;
    write.image_array = false;
    write.format = PIPE_FORMAT_NONE;
    write.src_type = nir_type_float32;
    _nir_build_bindless_image_store(&b, img, coord, nir_imm_int(&b, 0), got, nir_imm_int(&b, 0), write);

    struct ir3_shader_variant *cs = compile_nir(compiler, b.shader);
    printf("CS8 size=%u instrlen=%u constlen=%u max_reg=%d max_half=%d branch=%u early=%d merged=%d dbl=%d shared=%u num_uavs=%u num_samp=%d bindless_tex=%d bindless_samp=%d bindless_ibo=%d bindless_ubo=%d\n",
           cs->info.size, cs->instrlen, cs->constlen, cs->info.max_reg, cs->info.max_half_reg,
           ir3_shader_branchstack_hw(cs), (int)cs->early_preamble, (int)cs->mergedregs, (int)cs->info.double_threadsize,
           cs->shared_size, cs->num_uavs, cs->num_samp, (int)cs->bindless_tex, (int)cs->bindless_samp,
           (int)cs->bindless_ibo, (int)cs->bindless_ubo);
    const struct ir3_const_state *cst = ir3_const_state(cs);
    printf("max_const_offset_vec4=%u imm_count=%u imm_values:", cst->allocs.max_const_offset_vec4, cs->imm_state.count);
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 32; ii++) printf(" 0x%08x", cs->imm_state.values[ii]);
    printf("\n");
    printf("local_inv_id_regid=0x%02x local_inv_idx_regid=0x%02x wgid=0x%02x\n",
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID),
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_INDEX),
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    if (cs->disasm_info.disasm) printf("--- disasm ---\n%s\n", cs->disasm_info.disasm);
    FILE *f = fopen("/home/user/nmwork/a640_tri/cs8.bin", "wb");
    fwrite(cs->bin, 1, cs->info.size, f); fclose(f);
    FILE *hf = fopen("/home/user/nmwork/a640_tri/a640_cs8_meta.h", "w");
    fprintf(hf, "/* generated by gen_a640_cs8.c - do not edit */\n#pragma once\n#include <stdint.h>\n");
    fprintf(hf, "#define A640_CS8_BIN_DWORDS %uu\nstatic const uint32_t a640_cs8_bin[] = {\n", cs->info.size / 4);
    for (uint32_t i = 0; i < cs->info.size / 4; i++) {
        if (i % 8 == 0) fprintf(hf, "\t");
        fprintf(hf, "0x%08xu,", cs->bin[i]);
        if (i % 8 == 7 || i + 1 == cs->info.size / 4) fprintf(hf, "\n");
    }
    fprintf(hf, "};\n");
    fprintf(hf, "#define A640_CS8_INSTRLEN %uu\n", cs->instrlen);
    fprintf(hf, "#define A640_CS8_CONSTLEN %uu\n", cs->constlen);
    fprintf(hf, "#define A640_CS8_MAX_REG %d\n", cs->info.max_reg);
    fprintf(hf, "#define A640_CS8_MAX_HALF_REG %d\n", cs->info.max_half_reg);
    fprintf(hf, "#define A640_CS8_BRANCHSTACK %uu\n", ir3_shader_branchstack_hw(cs));
    fprintf(hf, "#define A640_CS8_EARLY_PREAMBLE %d\n", (int)cs->early_preamble);
    fprintf(hf, "#define A640_CS8_MERGEDREGS %d\n", (int)cs->mergedregs);
    fprintf(hf, "#define A640_CS8_DOUBLE_THREADSIZE %d\n", (int)cs->info.double_threadsize);
    fprintf(hf, "#define A640_CS8_SHARED_SIZE %uu\n", cs->shared_size);
    fprintf(hf, "#define A640_CS8_NUAV %uu\n", cs->num_uavs);
    fprintf(hf, "#define A640_CS8_NUM_SAMP %d\n", cs->num_samp);
    fprintf(hf, "#define A640_CS8_BINDLESS_TEX %d\n", (int)cs->bindless_tex);
    fprintf(hf, "#define A640_CS8_BINDLESS_SAMP %d\n", (int)cs->bindless_samp);
    fprintf(hf, "#define A640_CS8_BINDLESS_IBO %d\n", (int)cs->bindless_ibo);
    fprintf(hf, "#define A640_CS8_BINDLESS_UBO %d\n", (int)cs->bindless_ubo);
    fprintf(hf, "#define A640_CS8_IMM_BASE_VEC4 %uu\n", cst->allocs.max_const_offset_vec4);
    fprintf(hf, "#define A640_CS8_IMM_COUNT %uu\n", cs->imm_state.count);
    fprintf(hf, "static const uint32_t a640_cs8_imm[] = {");
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 16; ii++) fprintf(hf, "0x%08xu%s", cs->imm_state.values[ii], (ii + 1 < cs->imm_state.count && ii < 15) ? "," : "");
    fprintf(hf, "};\n");
    fprintf(hf, "#define A640_CS8_LOCAL_ID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID));
    fprintf(hf, "#define A640_CS8_WGID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    fclose(hf);
    printf("wrote a640_cs8_meta.h\n");
    return 0;
}

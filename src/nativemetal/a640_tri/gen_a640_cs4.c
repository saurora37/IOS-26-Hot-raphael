// A640 Stage 1h compute bindless sampled texture + sampler smoke.
// 8x8 workgroup; each invocation samples a 64x64 RGBA8 UNORM texture via
// bindless texture descriptor slot 0 + bindless sampler descriptor slot 1,
// using explicit LOD=0 (saml), then writes packed RGBA bytes to bindless
// SSBO descriptor slot 2. Sampled texel for invocation (x,y):
//   sx = x*8 + 1, sy = y*8 + 2  (0..63), coords = (sx+0.5)/64, (sy+0.5)/64.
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

static struct ir3_shader_variant *compile_nir(struct ir3_compiler *compiler, nir_shader *nir) {
    struct ir3_shader_nir_options nir_opts= {0};
    ir3_finalize_nir(compiler, &nir_opts, nir);
    struct ir3_shader_options sh_opts= {0};
    sh_opts.api_wavesize = IR3_SINGLE_OR_DOUBLE;
    sh_opts.real_wavesize = IR3_SINGLE_OR_DOUBLE;
    struct ir3_shader *shader = ir3_shader_from_nir(compiler, nir, &sh_opts);
    struct ir3_shader_key key= {0};
    struct ir3_shader_variant *v = ir3_shader_get_variant(shader, &key, false, true, NULL, NULL);
    return v;
}

int main() {
    struct fd_dev_id dev_id= {0};
    dev_id.chip_id = 0x06040001ULL;
    const struct fd_dev_info *info = fd_dev_info_raw(&dev_id);
    struct fd_dev_info dev_info = *info;
    dev_info.props.has_early_preamble = false;
    dev_info.props.load_shader_consts_via_preamble = false;
    struct ir3_compiler_options opts= {0};
    opts.disable_cache = true;
    opts.push_ubo_with_preamble = true;
    opts.bindless_fb_read_descriptor = -1;
    opts.bindless_fb_read_slot = -1;
    opts.storage_16bit = dev_info.props.storage_16bit;
    opts.storage_8bit = false;
    opts.uche_trap_base = 0x0001fffffffff000ull;
    struct ir3_compiler *compiler = ir3_compiler_create(NULL, &dev_id, &dev_info, &opts);

    nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, ir3_get_compiler_options(compiler), "a640_cs4");
    b.shader->info.workgroup_size[0] = 8;
    b.shader->info.workgroup_size[1] = 8;
    b.shader->info.workgroup_size[2] = 1;
    b.shader->info.workgroup_size_variable = false;
    b.shader->info.writes_memory = true;
    b.shader->info.num_ssbos = 1; /* bindless SSBO out (descriptor slot 2) */

    nir_def *tex = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 0), .desc_set = 0);
    nir_def *samp = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 1), .desc_set = 0);
    nir_def *out_buf = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 2), .desc_set = 0);

    nir_def *lid = nir_load_local_invocation_id(&b);
    nir_def *x = nir_channel(&b, lid, 0);
    nir_def *y = nir_channel(&b, lid, 1);
    nir_def *idx = nir_iadd(&b, nir_ishl_imm(&b, y, 3), x);
    /* sample texel (sx, sy) = (x*8+1, y*8+2) at its center */
    nir_def *sx = nir_iadd(&b, nir_ishl_imm(&b, x, 3), nir_imm_int(&b, 1));
    nir_def *sy = nir_iadd(&b, nir_ishl_imm(&b, y, 3), nir_imm_int(&b, 2));
    nir_def *uf = nir_fmul_imm(&b, nir_fadd_imm(&b, nir_u2fN(&b, sx, 32), 0.5), 1.0 / 64.0);
    nir_def *vf = nir_fmul_imm(&b, nir_fadd_imm(&b, nir_u2fN(&b, sy, 32), 0.5), 1.0 / 64.0);
    nir_def *coord_arr[2] = {uf, vf};
    nir_def *coord = nir_vec(&b, coord_arr, 2);

    nir_def *color = nir_build_tex(&b, nir_texop_tex,
        .coord = coord,
        .texture_handle = tex,
        .sampler_handle = samp,
        .dim = GLSL_SAMPLER_DIM_2D,
        .dest_type = nir_type_float32,
        .lod = nir_imm_float(&b, 0.0f));

    nir_def *r = nir_f2uN(&b, nir_fadd_imm(&b, nir_fmul_imm(&b, nir_channel(&b, color, 0), 255.0), 0.5), 32);
    nir_def *g = nir_f2uN(&b, nir_fadd_imm(&b, nir_fmul_imm(&b, nir_channel(&b, color, 1), 255.0), 0.5), 32);
    nir_def *bb = nir_f2uN(&b, nir_fadd_imm(&b, nir_fmul_imm(&b, nir_channel(&b, color, 2), 255.0), 0.5), 32);
    nir_def *a = nir_f2uN(&b, nir_fadd_imm(&b, nir_fmul_imm(&b, nir_channel(&b, color, 3), 255.0), 0.5), 32);
    nir_def *packed = nir_ior(&b, r, nir_ishl_imm(&b, g, 8));
    packed = nir_ior(&b, packed, nir_ishl_imm(&b, bb, 16));
    packed = nir_ior(&b, packed, nir_ishl_imm(&b, a, 24));

    nir_def *off = nir_ishl_imm(&b, idx, 2);
    nir_store_ssbo(&b, packed, out_buf, off, .align_mul = 4);

    nir_shader *cs_nir = b.shader;
    struct ir3_shader_variant *cs = compile_nir(compiler, cs_nir);
    printf("CS4 size=%u instrlen=%u constlen=%u max_reg=%d max_half=%d branch=%u early=%d merged=%d dbl=%d num_uavs=%u num_samp=%d bindless_tex=%d bindless_samp=%d bindless_ibo=%d bindless_ubo=%d\n",
           cs->info.size, cs->instrlen, cs->constlen, cs->info.max_reg, cs->info.max_half_reg,
           ir3_shader_branchstack_hw(cs), (int)cs->early_preamble, (int)cs->mergedregs, (int)cs->info.double_threadsize,
           cs->num_uavs, cs->num_samp, (int)cs->bindless_tex, (int)cs->bindless_samp,
           (int)cs->bindless_ibo, (int)cs->bindless_ubo);
    const struct ir3_const_state *cst = ir3_const_state(cs);
    printf("max_const_offset_vec4=%u imm_count=%u imm_values:", cst->allocs.max_const_offset_vec4, cs->imm_state.count);
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 32; ii++)
        printf(" 0x%08x", cs->imm_state.values[ii]);
    printf("\n");
    printf("local_inv_id_regid=0x%02x local_inv_idx_regid=0x%02x wgid=0x%02x\n",
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID),
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_INDEX),
           ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    if (cs->disasm_info.disasm) { printf("--- disasm ---\n%s\n", cs->disasm_info.disasm); }
    printf("--- bin dwords %u ---\n", cs->info.size / 4);
    for (uint32_t i = 0; i < cs->info.size / 4; i++) {
        if (i % 8 == 0) printf("  ");
        printf("%08x ", cs->bin[i]);
        if (i % 8 == 7 || i + 1 == cs->info.size / 4) printf("\n");
    }
    FILE *f = fopen("/home/user/nmwork/a640_tri/cs4.bin", "wb");
    fwrite(cs->bin, 1, cs->info.size, f); fclose(f);
    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_cs4_meta.h", "w");
    fprintf(h, "/* generated by gen_a640_cs4.c - do not edit */\n#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS4_BIN_DWORDS %uu\nstatic const uint32_t a640_cs4_bin[] = {\n", cs->info.size / 4);
    for (uint32_t i = 0; i < cs->info.size / 4; i++) {
        if (i % 8 == 0) fprintf(h, "\t");
        fprintf(h, "0x%08xu,", cs->bin[i]);
        if (i % 8 == 7 || i + 1 == cs->info.size / 4) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS4_INSTRLEN %uu\n", cs->instrlen);
    fprintf(h, "#define A640_CS4_CONSTLEN %uu\n", cs->constlen);
    fprintf(h, "#define A640_CS4_MAX_REG %d\n", cs->info.max_reg);
    fprintf(h, "#define A640_CS4_MAX_HALF_REG %d\n", cs->info.max_half_reg);
    fprintf(h, "#define A640_CS4_BRANCHSTACK %uu\n", ir3_shader_branchstack_hw(cs));
    fprintf(h, "#define A640_CS4_EARLY_PREAMBLE %d\n", (int)cs->early_preamble);
    fprintf(h, "#define A640_CS4_MERGEDREGS %d\n", (int)cs->mergedregs);
    fprintf(h, "#define A640_CS4_DOUBLE_THREADSIZE %d\n", (int)cs->info.double_threadsize);
    fprintf(h, "#define A640_CS4_NUAV %uu\n", cs->num_uavs);
    fprintf(h, "#define A640_CS4_NUM_SAMP %d\n", cs->num_samp);
    fprintf(h, "#define A640_CS4_BINDLESS_TEX %d\n", (int)cs->bindless_tex);
    fprintf(h, "#define A640_CS4_BINDLESS_SAMP %d\n", (int)cs->bindless_samp);
    fprintf(h, "#define A640_CS4_BINDLESS_IBO %d\n", (int)cs->bindless_ibo);
    fprintf(h, "#define A640_CS4_BINDLESS_UBO %d\n", (int)cs->bindless_ubo);
    fprintf(h, "#define A640_CS4_IMM_BASE_VEC4 %uu\n", cst->allocs.max_const_offset_vec4);
    fprintf(h, "#define A640_CS4_IMM_COUNT %uu\n", cs->imm_state.count);
    fprintf(h, "static const uint32_t a640_cs4_imm[] = {");
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 16; ii++) fprintf(h, "0x%08xu%s", cs->imm_state.values[ii], (ii + 1 < cs->imm_state.count && ii < 15) ? "," : "");
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS4_LOCAL_ID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID));
    fprintf(h, "#define A640_CS4_WGID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    fclose(h);
    printf("wrote a640_cs4_meta.h\n");
    return 0;
}
// A640 Stage 1i compute bindless storage image 2D typed store smoke.
// Workgroup 64x16x1 (1 group); each invocation stores 4 pixels (y = lid.y + k*16)
// covering a full 64x64 RGBA8 UNORM image via bindless image descriptor slot 0.
// Pixel (x,y): r=(x*3+y*5)&0xff, g=(x*7+11)&0xff, b=(y*13+17)&0xff, a=0x80+((x+y)&0x7f).
// Values are normalized floats (byte/255.0) stored with stib.b.typed (F32 -> RGBA8 UNORM).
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

    nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, ir3_get_compiler_options(compiler), "a640_cs5");
    b.shader->info.workgroup_size[0] = 64;
    b.shader->info.workgroup_size[1] = 16;
    b.shader->info.workgroup_size[2] = 1;
    b.shader->info.workgroup_size_variable = false;
    b.shader->info.writes_memory = true;
    b.shader->info.num_images = 1;

    nir_def *img = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 0), .desc_set = 0);
    nir_def *lid = nir_load_local_invocation_id(&b);
    nir_def *px = nir_channel(&b, lid, 0);
    nir_def *y0 = nir_channel(&b, lid, 1);
    nir_def *inv255 = nir_imm_float(&b, 1.0f / 255.0f);

    for (int k = 0; k < 4; k++) {
        nir_def *py = nir_iadd_imm(&b, y0, k * 16);
        nir_def *r8 = nir_iand(&b, nir_iadd(&b, nir_imul_imm(&b, px, 3), nir_imul_imm(&b, py, 5)), nir_imm_int(&b, 0xff));
        nir_def *g8 = nir_iand(&b, nir_iadd_imm(&b, nir_imul_imm(&b, px, 7), 11), nir_imm_int(&b, 0xff));
        nir_def *b8 = nir_iand(&b, nir_iadd_imm(&b, nir_imul_imm(&b, py, 13), 17), nir_imm_int(&b, 0xff));
        nir_def *a8 = nir_iadd_imm(&b, nir_iand(&b, nir_iadd(&b, px, py), nir_imm_int(&b, 0x7f)), 0x80);
        nir_def *rf = nir_fmul(&b, nir_u2fN(&b, r8, 32), inv255);
        nir_def *gf = nir_fmul(&b, nir_u2fN(&b, g8, 32), inv255);
        nir_def *bf = nir_fmul(&b, nir_u2fN(&b, b8, 32), inv255);
        nir_def *af = nir_fmul(&b, nir_u2fN(&b, a8, 32), inv255);
        nir_def *carr[4] = {rf, gf, bf, af};
        nir_def *color = nir_vec(&b, carr, 4);
        nir_def *carr4[4] = {px, py, nir_imm_int(&b, 0), nir_imm_int(&b, 0)};
        nir_def *coord = nir_vec(&b, carr4, 4);
        struct _nir_bindless_image_store_indices write = {0};
        write.image_dim = GLSL_SAMPLER_DIM_2D;
        write.image_array = false;
        write.format = PIPE_FORMAT_NONE;
        write.src_type = nir_type_float32;
        _nir_build_bindless_image_store(&b, img, coord, nir_imm_int(&b, 0), color, nir_imm_int(&b, 0), write);
    }

    struct ir3_shader_variant *cs = compile_nir(compiler, b.shader);
    printf("CS5 size=%u instrlen=%u constlen=%u max_reg=%d max_half=%d branch=%u early=%d merged=%d dbl=%d num_uavs=%u num_samp=%d bindless_tex=%d bindless_samp=%d bindless_ibo=%d bindless_ubo=%d\n",
           cs->info.size, cs->instrlen, cs->constlen, cs->info.max_reg, cs->info.max_half_reg,
           ir3_shader_branchstack_hw(cs), (int)cs->early_preamble, (int)cs->mergedregs, (int)cs->info.double_threadsize,
           cs->num_uavs, cs->num_samp, (int)cs->bindless_tex, (int)cs->bindless_samp,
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
    FILE *f = fopen("/home/user/nmwork/a640_tri/cs5.bin", "wb");
    fwrite(cs->bin, 1, cs->info.size, f); fclose(f);
    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_cs5_meta.h", "w");
    fprintf(h, "/* generated by gen_a640_cs5.c - do not edit */\n#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS5_BIN_DWORDS %uu\nstatic const uint32_t a640_cs5_bin[] = {\n", cs->info.size / 4);
    for (uint32_t i = 0; i < cs->info.size / 4; i++) {
        if (i % 8 == 0) fprintf(h, "\t");
        fprintf(h, "0x%08xu,", cs->bin[i]);
        if (i % 8 == 7 || i + 1 == cs->info.size / 4) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS5_INSTRLEN %uu\n", cs->instrlen);
    fprintf(h, "#define A640_CS5_CONSTLEN %uu\n", cs->constlen);
    fprintf(h, "#define A640_CS5_MAX_REG %d\n", cs->info.max_reg);
    fprintf(h, "#define A640_CS5_MAX_HALF_REG %d\n", cs->info.max_half_reg);
    fprintf(h, "#define A640_CS5_BRANCHSTACK %uu\n", ir3_shader_branchstack_hw(cs));
    fprintf(h, "#define A640_CS5_EARLY_PREAMBLE %d\n", (int)cs->early_preamble);
    fprintf(h, "#define A640_CS5_MERGEDREGS %d\n", (int)cs->mergedregs);
    fprintf(h, "#define A640_CS5_DOUBLE_THREADSIZE %d\n", (int)cs->info.double_threadsize);
    fprintf(h, "#define A640_CS5_NUAV %uu\n", cs->num_uavs);
    fprintf(h, "#define A640_CS5_NUM_SAMP %d\n", cs->num_samp);
    fprintf(h, "#define A640_CS5_BINDLESS_TEX %d\n", (int)cs->bindless_tex);
    fprintf(h, "#define A640_CS5_BINDLESS_SAMP %d\n", (int)cs->bindless_samp);
    fprintf(h, "#define A640_CS5_BINDLESS_IBO %d\n", (int)cs->bindless_ibo);
    fprintf(h, "#define A640_CS5_BINDLESS_UBO %d\n", (int)cs->bindless_ubo);
    fprintf(h, "#define A640_CS5_IMM_BASE_VEC4 %uu\n", cst->allocs.max_const_offset_vec4);
    fprintf(h, "#define A640_CS5_IMM_COUNT %uu\n", cs->imm_state.count);
    fprintf(h, "static const uint32_t a640_cs5_imm[] = {");
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 16; ii++) fprintf(h, "0x%08xu%s", cs->imm_state.values[ii], (ii + 1 < cs->imm_state.count && ii < 15) ? "," : "");
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS5_LOCAL_ID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID));
    fprintf(h, "#define A640_CS5_WGID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    fclose(h);
    printf("wrote a640_cs5_meta.h\n");
    return 0;
}

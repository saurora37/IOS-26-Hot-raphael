// A640 Stage 1g compute bindless UBO + SSBO smoke: 8x8 workgroup, each
// invocation reads input[idx] via bindless SSBO descriptor 0, loads a uvec4
// from bindless UBO descriptor 2 (64B UBO descriptor: BASE_LO + BASE_HI|SIZE),
// and writes ((in ^ u.x) + u.y*3 + u.z*5 + u.w*7 + idx) via SSBO descriptor 1.
// Tests mixed UBO/SSBO descriptor table (64B slots 0/1/2) + ldc UBO path.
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

    nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, ir3_get_compiler_options(compiler), "a640_cs3");
    b.shader->info.workgroup_size[0] = 8;
    b.shader->info.workgroup_size[1] = 8;
    b.shader->info.workgroup_size[2] = 1;
    b.shader->info.workgroup_size_variable = false;
    b.shader->info.writes_memory = true;
    b.shader->info.num_ssbos = 2; /* bindless SSBOs (descriptor 0/1) */
    b.shader->info.num_ubos = 1;  /* bindless UBO (descriptor 2) */

    nir_def *in_buf = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 0), .desc_set = 0);
    nir_def *out_buf = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 1), .desc_set = 0);
    nir_def *ubo = nir_bindless_resource_ir3(&b, 32, nir_imm_int(&b, 2), .desc_set = 0);
    nir_def *lid = nir_load_local_invocation_id(&b);
    nir_def *x = nir_channel(&b, lid, 0);
    nir_def *y = nir_channel(&b, lid, 1);
    nir_def *idx = nir_iadd(&b, nir_ishl_imm(&b, y, 3), x);
    nir_def *off = nir_ishl_imm(&b, idx, 2);
    nir_def *in = nir_load_ssbo(&b, 1, 32, in_buf, off, .align_mul = 4);
    nir_def *u = nir_load_ubo(&b, 4, 32, ubo, nir_imm_int(&b, 0),
                              .align_mul = 16, .align_offset = 0, .range_base = 0, .range = 16);
    nir_def *ux = nir_channel(&b, u, 0);
    nir_def *uy = nir_channel(&b, u, 1);
    nir_def *uz = nir_channel(&b, u, 2);
    nir_def *uw = nir_channel(&b, u, 3);
    nir_def *val = nir_ixor(&b, in, ux);
    val = nir_iadd(&b, val, nir_imul_imm(&b, uy, 3));
    val = nir_iadd(&b, val, nir_imul_imm(&b, uz, 5));
    val = nir_iadd(&b, val, nir_imul_imm(&b, uw, 7));
    val = nir_iadd(&b, val, idx);
    nir_store_ssbo(&b, val, out_buf, off, .align_mul = 4);

    nir_shader *cs_nir = b.shader;
    struct ir3_shader_variant *cs = compile_nir(compiler, cs_nir);
    printf("CS3 size=%u instrlen=%u constlen=%u max_reg=%d max_half=%d branch=%u early=%d merged=%d dbl=%d num_uavs=%u bindless_ibo=%d bindless_ubo=%d\n",
           cs->info.size, cs->instrlen, cs->constlen, cs->info.max_reg, cs->info.max_half_reg,
           ir3_shader_branchstack_hw(cs), (int)cs->early_preamble, (int)cs->mergedregs, (int)cs->info.double_threadsize,
           cs->num_uavs, (int)cs->bindless_ibo, (int)cs->bindless_ubo);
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
    FILE *f = fopen("/home/user/nmwork/a640_tri/cs3.bin", "wb");
    fwrite(cs->bin, 1, cs->info.size, f); fclose(f);
    FILE *h = fopen("/home/user/nmwork/a640_tri/a640_cs3_meta.h", "w");
    fprintf(h, "/* generated by gen_a640_cs3.c - do not edit */\n#pragma once\n#include <stdint.h>\n");
    fprintf(h, "#define A640_CS3_BIN_DWORDS %uu\nstatic const uint32_t a640_cs3_bin[] = {\n", cs->info.size / 4);
    for (uint32_t i = 0; i < cs->info.size / 4; i++) {
        if (i % 8 == 0) fprintf(h, "\t");
        fprintf(h, "0x%08xu,", cs->bin[i]);
        if (i % 8 == 7 || i + 1 == cs->info.size / 4) fprintf(h, "\n");
    }
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS3_INSTRLEN %uu\n", cs->instrlen);
    fprintf(h, "#define A640_CS3_CONSTLEN %uu\n", cs->constlen);
    fprintf(h, "#define A640_CS3_MAX_REG %d\n", cs->info.max_reg);
    fprintf(h, "#define A640_CS3_MAX_HALF_REG %d\n", cs->info.max_half_reg);
    fprintf(h, "#define A640_CS3_BRANCHSTACK %uu\n", ir3_shader_branchstack_hw(cs));
    fprintf(h, "#define A640_CS3_EARLY_PREAMBLE %d\n", (int)cs->early_preamble);
    fprintf(h, "#define A640_CS3_MERGEDREGS %d\n", (int)cs->mergedregs);
    fprintf(h, "#define A640_CS3_DOUBLE_THREADSIZE %d\n", (int)cs->info.double_threadsize);
    fprintf(h, "#define A640_CS3_NUAV %uu\n", cs->num_uavs);
    fprintf(h, "#define A640_CS3_BINDLESS_IBO %d\n", (int)cs->bindless_ibo);
    fprintf(h, "#define A640_CS3_BINDLESS_UBO %d\n", (int)cs->bindless_ubo);
    fprintf(h, "#define A640_CS3_IMM_BASE_VEC4 %uu\n", cst->allocs.max_const_offset_vec4);
    fprintf(h, "#define A640_CS3_IMM_COUNT %uu\n", cs->imm_state.count);
    fprintf(h, "static const uint32_t a640_cs3_imm[] = {");
    for (unsigned ii = 0; ii < cs->imm_state.count && ii < 16; ii++) fprintf(h, "0x%08xu%s", cs->imm_state.values[ii], (ii + 1 < cs->imm_state.count && ii < 15) ? "," : "");
    fprintf(h, "};\n");
    fprintf(h, "#define A640_CS3_LOCAL_ID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_LOCAL_INVOCATION_ID));
    fprintf(h, "#define A640_CS3_WGID_REGID 0x%02xu\n", ir3_find_sysval_regid(cs, SYSTEM_VALUE_WORKGROUP_ID));
    fclose(h);
    printf("wrote a640_cs3_meta.h\n");
    return 0;
}

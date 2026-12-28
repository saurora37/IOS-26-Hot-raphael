// Build minimal A640 VS/FS triangle shaders via Mesa NIR/IR3 and print metadata.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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


static void emit_store_output(nir_builder *b, unsigned location, unsigned base, nir_def *value) {
    nir_shader *s = b->shader;
    nir_intrinsic_instr *st = nir_intrinsic_instr_create(s, nir_intrinsic_store_output);
    st->num_components = value->num_components;
    st->src[0] = nir_src_for_ssa(value);
    st->src[1] = nir_src_for_ssa(nir_imm_int(b, 0));
    nir_intrinsic_set_range(st, 0);
    nir_intrinsic_set_base(st, base);
    nir_intrinsic_set_component(st, 0);
    nir_intrinsic_set_src_type(st, nir_type_float32);
    nir_intrinsic_set_write_mask(st, 0xf);
    nir_io_semantics sem = {0};
    sem.location = location;
    sem.num_slots = 1;
    nir_intrinsic_set_io_semantics(st, sem);
    nir_builder_instr_insert(b, &st->instr);
    s->info.outputs_written |= BITFIELD64_BIT(location);
    fprintf(stderr, "dbg set loc=%u outputs_written=%llx\n", location, (unsigned long long)s->info.outputs_written);
}

static void print_shader(const char *name, struct ir3_shader_variant *v) {
    printf("=== %s ===\n", name);
    printf("size=%u sizedwords=%u instrlen=%u constlen=%u\n",
           v->info.size, v->info.sizedwords, v->instrlen, v->constlen);
    printf("max_reg=%d max_half_reg=%d branchstack=%u early_preamble=%d mergedregs=%d double_threadsize=%d\n",
           v->info.max_reg, v->info.max_half_reg, ir3_shader_branchstack_hw(v),
           (int)v->early_preamble, (int)v->mergedregs, (int)v->info.double_threadsize);
    printf("attr_in=%u total_in=%u varying_in=%u sysval_in=%u writes_pos=%d pvtmem=%u shared=%u\n",
           v->attr_in, v->total_in, v->varying_in, v->sysval_in,
           (int)v->writes_pos, v->pvtmem_size, v->shared_size);
    printf("vs_vertex_id_regid=0x%02x vs_pos_regid=0x%02x\n",
           ir3_find_sysval_regid(v, SYSTEM_VALUE_VERTEX_ID),
           ir3_find_output_regid(v, VARYING_SLOT_POS));
    for (unsigned i = 0; i < 8; i++) {
        int oi = ir3_find_output(v, (gl_varying_slot)(FRAG_RESULT_DATA0 + i));
        if (oi >= 0) {
            const struct ir3_shader_output *fo = &v->outputs[oi];
            printf("fs_mrt[%u] slot=%u regid=%02x aliased=%x half=%d\n",
                   i, fo->slot, ir3_get_output_regid(fo), fo->aliased_components, (int)fo->half);
            break;
        }
    }
    printf("outputs_count=%u:\n", v->outputs_count);
    for (unsigned i = 0; i < v->outputs_count && i < 16; i++) {
        printf("  out[%u] slot=%u regid=%02x aliased=%x half=%d\n", i, v->outputs[i].slot,
               ir3_get_output_regid(&v->outputs[i]), v->outputs[i].aliased_components, (int)v->outputs[i].half);
    }
    printf("inputs_count=%u:\n", v->inputs_count);
    for (unsigned i = 0; i < v->inputs_count && i < 16; i++) {
        printf("  in[%u] slot=%u regid=%02x compmask=%x inloc=%u sysval=%d bary=%d flat=%d half=%d rasterflat=%d\n",
               i, v->inputs[i].slot, v->inputs[i].regid, v->inputs[i].compmask, v->inputs[i].inloc,
               (int)v->inputs[i].sysval, (int)v->inputs[i].bary, (int)v->inputs[i].flat,
               (int)v->inputs[i].half, (int)v->inputs[i].rasterflat);
    }
    const struct ir3_const_state *cs = ir3_const_state(v);
    if (cs) {
        printf("const_state: max_const_offset_vec4=%u num_driver_params=%u consts_ubo=%d\n",
               cs->allocs.max_const_offset_vec4, cs->num_driver_params, cs->consts_ubo.idx);
    }
    printf("prefetch: count=%u bary_type=%d end_of_quad=%d\n",
           v->num_sampler_prefetch, (int)v->prefetch_bary_type, (int)v->prefetch_end_of_quad);
    for (unsigned i = 0; i < v->num_sampler_prefetch; i++) {
        const struct ir3_sampler_prefetch *pf = &v->sampler_prefetch[i];
        printf("  prefetch[%u]: src=%u samp=%u tex=%u dst=%u wrmask=%x half=%d bindless=%d cmd=%d samp_bindless=%u tex_bindless=%u\n",
               i, pf->src, pf->samp_id, pf->tex_id, pf->dst, pf->wrmask,
               (int)pf->half_precision, (int)pf->bindless, (int)pf->tex_opc,
               pf->samp_bindless_id, pf->tex_bindless_id);
    }
    printf("imm_state: count=%u values=%p\n", v->imm_state.count, (void*)v->imm_state.values);
    if (v->imm_state.values && v->imm_state.count) {
        printf("imm words (%u):", v->imm_state.count);
        for (unsigned i = 0; i < v->imm_state.count; i++)
            printf(" %08x", v->imm_state.values[i]);
        printf("\n");
    }
    if (v->disasm_info.disasm) {
        printf("--- disasm ---\n%s\n", v->disasm_info.disasm);
    } else {
        printf("(no disasm)\n");
    }
    printf("--- bin dwords ---\n");
    uint32_t n = v->info.size / 4;
    for (uint32_t i = 0; i < n; i++) {
        if (i % 8 == 0) printf("  ");
        printf("%08x ", v->bin[i]);
        if (i % 8 == 7 || i + 1 == n) printf("\n");
    }
}

static void dump_bin(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(data, 1, len, f);
    fclose(f);
}


static void write_meta_header(const char *path, struct ir3_shader_variant *vs, struct ir3_shader_variant *fs) {
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "/* generated by gen_a640_tex.c - do not edit */\n#pragma once\n#include <stdint.h>\n");
    struct ir3_shader_variant *arr[2] = { vs, fs };
    const char *pre[2] = { "A640_TEX2_VS", "A640_TEX2_FS" };
    for (int k = 0; k < 2; k++) {
        struct ir3_shader_variant *v = arr[k];
        const char *P = pre[k];
        fprintf(f, "\n#define %s_BIN_DWORDS %uu\nstatic const uint32_t a640_tex2_%s_bin[] = {\n",
                P, v->info.size / 4, k ? "fs" : "vs");
        for (uint32_t i = 0; i < v->info.size / 4; i++) {
            if (i % 8 == 0) fprintf(f, "\t");
            fprintf(f, "0x%08xu,", v->bin[i]);
            if (i % 8 == 7 || i + 1 == v->info.size / 4) fprintf(f, "\n");
        }
        fprintf(f, "};\n");
        const struct ir3_const_state *cs = ir3_const_state(v);
        unsigned imm_count = v->imm_state.count;
        unsigned imm_base = cs ? cs->allocs.max_const_offset_vec4 : 0;
        unsigned imm_vec4 = (unsigned)MAX2(0, (int)(MIN2(DIV_ROUND_UP(imm_count, 4) + imm_base, v->constlen) - imm_base));
        fprintf(f, "#define %s_INSTRLEN %uu\n", P, v->instrlen);
        fprintf(f, "#define %s_CONSTLEN %uu\n", P, v->constlen);
        fprintf(f, "#define %s_MAX_REG %d\n", P, v->info.max_reg);
        fprintf(f, "#define %s_MAX_HALF_REG %d\n", P, v->info.max_half_reg);
        fprintf(f, "#define %s_BRANCHSTACK %uu\n", P, ir3_shader_branchstack_hw(v));
        fprintf(f, "#define %s_EARLY_PREAMBLE %d\n", P, (int)v->early_preamble);
        fprintf(f, "#define %s_MERGEDREGS %d\n", P, (int)v->mergedregs);
        fprintf(f, "#define %s_DOUBLE_THREADSIZE %d\n", P, (int)v->info.double_threadsize);
        fprintf(f, "#define %s_PVT_MEM_SIZE %uu\n", P, v->pvtmem_size);
        fprintf(f, "#define %s_SHARED_SIZE %uu\n", P, v->shared_size);
        fprintf(f, "#define %s_TOTAL_IN %uu\n", P, v->total_in);
        fprintf(f, "#define %s_ATTR_IN %uu\n", P, v->attr_in);
        fprintf(f, "#define %s_NEED_FULL_QUAD %d\n", P, (int)v->need_full_quad);
        fprintf(f, "#define %s_NEED_PIXLOD %d\n", P, (int)v->need_pixlod);
        fprintf(f, "#define %s_IMM_BASE %uu\n", P, imm_base);
        fprintf(f, "#define %s_IMM_COUNT %uu\n", P, imm_count);
        fprintf(f, "#define %s_IMM_VEC4 %uu\n", P, imm_vec4);
        fprintf(f, "#define %s_DRIVER_PARAMS_NUM %uu\n", P, cs ? cs->num_driver_params : 0u);
        fprintf(f, "#define %s_CONSTS_UBO_IDX %d\n", P, cs ? (int)cs->consts_ubo.idx : -1);
        if (cs) {
            for (int a = 0; a < IR3_CONST_ALLOC_MAX; a++)
                if (cs->allocs.consts[a].size_vec4)
                    fprintf(f, "/* consts[%d].offset_vec4=%u size=%u */\n", a,
                            cs->allocs.consts[a].offset_vec4, cs->allocs.consts[a].size_vec4);
        }
        unsigned n = imm_count ? ((imm_count + 3) & ~3u) : 0;
        fprintf(f, "static const uint32_t a640_tex2_%s_imm[] = {", k ? "fs" : "vs");
        for (unsigned i = 0; i < n; i++)
            fprintf(f, " 0x%08xu,", i < imm_count ? v->imm_state.values[i] : 0);
        fprintf(f, " 0x00000000u };\n");
        if (k == 0) {
            fprintf(f, "#define A640_TEX2_VS_VERTEX_ID_REGID 0x%02xu\n", ir3_find_sysval_regid(v, SYSTEM_VALUE_VERTEX_ID));
            fprintf(f, "#define A640_TEX2_VS_POS_REGID 0x%02xu\n", ir3_find_output_regid(v, VARYING_SLOT_POS));
            fprintf(f, "#define A640_TEX2_VS_COL_REGID 0x%02xu\n", ir3_find_output_regid(v, VARYING_SLOT_COL0));
        } else {
            fprintf(f, "#define A640_TEX2_FS_MRT_REGID 0x%02xu\n", ir3_find_output_regid(v, FRAG_RESULT_DATA0));
            fprintf(f, "#define A640_TEX2_FS_NUM_PREFETCH %uu\n", v->num_sampler_prefetch);
            fprintf(f, "#define A640_TEX2_FS_PREFETCH_BARY_TYPE %d\n", (int)v->prefetch_bary_type);
            fprintf(f, "#define A640_TEX2_FS_PREFETCH_END_OF_QUAD %d\n", (int)v->prefetch_end_of_quad);
            for (unsigned pi = 0; pi < v->num_sampler_prefetch; pi++) {
                const struct ir3_sampler_prefetch *pf = &v->sampler_prefetch[pi];
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_SRC %uu\n", pi, pf->src);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_SAMP_ID %uu\n", pi, pf->samp_id);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_TEX_ID %uu\n", pi, pf->tex_id);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_DST %uu\n", pi, pf->dst);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_WRMASK 0x%xu\n", pi, pf->wrmask);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_HALF %d\n", pi, (int)pf->half_precision);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_BINDLESS %d\n", pi, (int)pf->bindless);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_TEX_OPC %d\n", pi, (int)pf->tex_opc);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_SAMP_BINDLESS_ID %uu\n", pi, pf->samp_bindless_id);
                fprintf(f, "#define A640_TEX2_FS_PREFETCH_%u_TEX_BINDLESS_ID %uu\n", pi, pf->tex_bindless_id);
            }
        }
    }
    /* compute VPC linkage exactly like Turnip tu6_emit_vpc() */
    struct ir3_shader_linkage linkage = { .primid_loc = 0xff, .clip0_loc = 0xff, .clip1_loc = 0xff };
    ir3_link_shaders(&linkage, vs, fs, true);
    uint32_t position_loc = 0xff;
    unsigned extra_pos = 0;
    for (unsigned i = 0; i < vs->outputs_count; i++) {
        if (vs->outputs[i].slot != VARYING_SLOT_POS)
            continue;
        if (position_loc == 0xff)
            position_loc = linkage.max_loc;
        ir3_link_add(&linkage, vs->outputs[i].slot, vs->outputs[i].regid,
                     0xf, position_loc + 4 * vs->outputs[i].view);
        extra_pos = MAX2(extra_pos, vs->outputs[i].view);
    }
    uint32_t sp_out[16] = {0};
    uint32_t sp_vpc_dst[8] = {0};
    for (uint32_t i = 0; i < linkage.cnt; i++) {
        sp_out[i / 2] |= ((linkage.var[i].regid & 0xff) |
                          ((linkage.var[i].compmask & 0xf) << 8)) << ((i % 2) * 16);
        sp_vpc_dst[i / 4] |= (linkage.var[i].loc & 0xff) << ((i % 4) * 8);
    }
    uint32_t sp_out_count = DIV_ROUND_UP(linkage.cnt, 2);
    uint32_t sp_vpc_count = DIV_ROUND_UP(linkage.cnt, 4);
    fprintf(f, "#define A640_TEX2_LINK_CNT %uu\n", linkage.cnt);
    fprintf(f, "#define A640_TEX2_MAX_LOC %uu\n", linkage.max_loc);
    fprintf(f, "#define A640_TEX2_POSITION_LOC %uu\n", position_loc);
    fprintf(f, "#define A640_TEX2_EXTRA_POS %uu\n", extra_pos);
    fprintf(f, "#define A640_TEX2_SP_OUT_COUNT %uu\n", sp_out_count);
    fprintf(f, "#define A640_TEX2_SP_VPC_COUNT %uu\n", sp_vpc_count);
    fprintf(f, "static const uint32_t a640_tex2_sp_out[] = {");
    for (uint32_t i = 0; i < sp_out_count; i++) fprintf(f, " 0x%08xu,", sp_out[i]);
    fprintf(f, " 0u };\n");
    fprintf(f, "static const uint32_t a640_tex2_sp_vpc_dst[] = {");
    for (uint32_t i = 0; i < sp_vpc_count; i++) fprintf(f, " 0x%08xu,", sp_vpc_dst[i]);
    fprintf(f, " 0u };\n");
    for (uint32_t i = 0; i < linkage.cnt; i++) {
        fprintf(f, "/* vpc var[%u]: slot=%u regid=0x%02x compmask=0x%x loc=%u */\n", i,
                linkage.var[i].slot, linkage.var[i].regid, linkage.var[i].compmask, linkage.var[i].loc);
    }
    uint32_t varmask[4] = { 0 };
    for (int i = -1; (i = ir3_next_varying(fs, i)) < (int)fs->inputs_count;) {
        if (fs->inputs[i].inloc >= fs->total_in) continue;
        unsigned loc = fs->inputs[i].inloc;
        for (int j = 0; j < util_last_bit(fs->inputs[i].compmask); j++) {
            uint8_t comploc = loc + j;
            varmask[comploc / 32] |= 1u << (comploc % 32);
        }
    }
    fprintf(f, "#define A640_TEX2_FS_TOTAL_IN %uu\n", fs->total_in);
    fprintf(f, "#define A640_TEX2_FS_VARYING_IN %uu\n", fs->varying_in);
    fprintf(f, "#define A640_TEX2_FS_INPUTS_COUNT %uu\n", fs->inputs_count);
    fprintf(f, "#define A640_TEX2_FS_INLOC %uu\n", ir3_find_input_loc(fs, VARYING_SLOT_COL0));
    fprintf(f, "#define A640_TEX2_FS_COL_COMPMASK 0x%xu\n", fs->inputs[0].compmask);
    fprintf(f, "#define A640_TEX2_FS_COL_FLAT %d\n", (int)fs->inputs[0].flat);
    fprintf(f, "#define A640_TEX2_VARMASK_0 0x%08xu\n", varmask[0]);
    fprintf(f, "#define A640_TEX2_VARMASK_1 0x%08xu\n", varmask[1]);
    fprintf(f, "#define A640_TEX2_VARMASK_2 0x%08xu\n", varmask[2]);
    fprintf(f, "#define A640_TEX2_VARMASK_3 0x%08xu\n", varmask[3]);
    fprintf(f, "#define A640_TEX2_FS_IJ_PERSP_PIXEL_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_PERSP_PIXEL));
    fprintf(f, "#define A640_TEX2_FS_IJ_LINEAR_PIXEL_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_LINEAR_PIXEL));
    fprintf(f, "#define A640_TEX2_FS_IJ_PERSP_CENTROID_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_PERSP_CENTROID));
    fprintf(f, "#define A640_TEX2_FS_IJ_LINEAR_CENTROID_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_LINEAR_CENTROID));
    fprintf(f, "#define A640_TEX2_FS_IJ_PERSP_SAMPLE_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_PERSP_SAMPLE));
    fprintf(f, "#define A640_TEX2_FS_IJ_LINEAR_SAMPLE_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_LINEAR_SAMPLE));
    fprintf(f, "#define A640_TEX2_FS_IJ_CENTER_RHW_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_BARYCENTRIC_PERSP_CENTER_RHW));
    fprintf(f, "#define A640_TEX2_FS_FACE_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_FRONT_FACE));
    fprintf(f, "#define A640_TEX2_FS_SAMPLEID_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_SAMPLE_ID));
    fprintf(f, "#define A640_TEX2_FS_SAMPLEMASK_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_SAMPLE_MASK_IN));
    fprintf(f, "#define A640_TEX2_FS_XYCOORD_REGID 0x%02xu\n", ir3_find_sysval_regid(fs, SYSTEM_VALUE_FRAG_COORD));
    fprintf(f, "#define A640_TEX2_FS_FRAGCOORD_MASK %uu\n", fs->fragcoord_compmask);
    fclose(f);
}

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

    const struct glsl_type *vec4 = glsl_vec4_type();

    // VS: three clip-space vertices + barycentric UV varying selected by vertex_id.
    nir_shader *vs_nir = NULL;
    {
        nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_VERTEX, ir3_get_compiler_options(compiler), "a640_tex2_vs");
        nir_def *vid = nir_load_system_value(&b, nir_intrinsic_load_vertex_id, 0, 1, 32);
        nir_def *is0 = nir_ieq_imm(&b, vid, 0);
        nir_def *is1 = nir_ieq_imm(&b, vid, 1);
        nir_def *is2 = nir_ieq_imm(&b, vid, 2);
        nir_def *x = nir_bcsel(&b, is0, nir_imm_float(&b, -0.65f),
                              nir_bcsel(&b, is1, nir_imm_float(&b, 0.65f), nir_imm_float(&b, 0.0f)));
        nir_def *y = nir_bcsel(&b, is2, nir_imm_float(&b, 0.65f), nir_imm_float(&b, -0.65f));
        nir_def *pos = nir_vec4(&b, x, y, nir_imm_float(&b, 0.0f), nir_imm_float(&b, 1.0f));
        emit_store_output(&b, VARYING_SLOT_POS, 0, pos);
        nir_def *r = nir_bcsel(&b, is0, nir_imm_float(&b, 0.15f),
                              nir_bcsel(&b, is1, nir_imm_float(&b, 0.85f), nir_imm_float(&b, 0.5f)));
        nir_def *g = nir_bcsel(&b, is2, nir_imm_float(&b, 0.85f), nir_imm_float(&b, 0.15f));
        nir_def *col = nir_vec4(&b, r, g, nir_imm_float(&b, 0.0f), nir_imm_float(&b, 1.0f));
        emit_store_output(&b, VARYING_SLOT_COL0, 1, col);
        vs_nir = b.shader;
        vs_nir->num_outputs = 2;
    }

    // FS: load interpolated UV varying, sample 2D texture, write to RT0.
    nir_shader *fs_nir = NULL;
    {
        nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT, ir3_get_compiler_options(compiler), "a640_tex2_fs");
        nir_def *bary = nir_load_barycentric(&b, nir_intrinsic_load_barycentric_pixel, INTERP_MODE_NONE);
        nir_def *uv4 = nir_load_interpolated_input(&b, 4, 32, bary, nir_imm_int(&b, 0),
                                                   .base = 0,
                                                   .io_semantics.location = VARYING_SLOT_COL0);
        nir_def *uv = nir_vec2(&b, nir_channel(&b, uv4, 0), nir_channel(&b, uv4, 1));
        nir_tex_instr *tex = nir_tex_instr_create(b.shader, 2);
        tex->op = nir_texop_txl;
        tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
        tex->coord_components = 2;
        tex->dest_type = nir_type_float32;
        tex->is_array = false;
        tex->is_shadow = false;
        tex->sampler_index = 0;
        tex->texture_index = 0;
        tex->can_speculate = false;
        tex->src[0] = nir_tex_src_for_ssa(nir_tex_src_coord, uv);
        tex->src[1] = nir_tex_src_for_ssa(nir_tex_src_lod, nir_imm_float(&b, 0.0f));
        nir_def_init(&tex->instr, &tex->def, 4, 32);
        nir_builder_instr_insert(&b, &tex->instr);
        emit_store_output(&b, FRAG_RESULT_DATA0, 0, &tex->def);
        fs_nir = b.shader;
        fs_nir->num_inputs = 1;
        fs_nir->num_outputs = 1;
    }

    fprintf(stderr, "dbg sizeof instr=%zu intr=%zu def=%zu intrinsic=%zu src=%zu osz=%zu info_ow_off=%zu shader_ow=%llx\n", sizeof(nir_instr), sizeof(nir_intrinsic_instr), offsetof(nir_intrinsic_instr, def), offsetof(nir_intrinsic_instr, intrinsic), offsetof(nir_intrinsic_instr, src), sizeof(struct shader_info), offsetof(struct shader_info, outputs_written), (unsigned long long)vs_nir->info.outputs_written);
    struct ir3_shader_variant *vs = compile_nir(compiler, vs_nir);
    struct ir3_shader_variant *fs = compile_nir(compiler, fs_nir);
    print_shader("VS", vs);
    print_shader("FS", fs);
    dump_bin("/home/user/nmwork/a640_tri/tex2_vs.ir3", vs->bin, vs->info.size);
    dump_bin("/home/user/nmwork/a640_tri/tex2_fs.ir3", fs->bin, fs->info.size);
    write_meta_header("/home/user/nmwork/a640_tri/a640_tex2_meta.h", vs, fs);
    printf("wrote a640_tex2_meta.h\n");
    return 0;
}

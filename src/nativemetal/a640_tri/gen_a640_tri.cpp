// Build minimal A640 VS/FS triangle shaders via Mesa NIR/IR3 and print metadata.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <vector>
#include <string>

#include "util/u_math.h"
#include "freedreno/common/freedreno_dev_info.h"

#include "freedreno/ir3/ir3.h"
#include "freedreno/ir3/ir3_compiler.h"
#include "freedreno/ir3/ir3_shader.h"
#include "freedreno/ir3/ir3_nir.h"
#include "compiler/nir/nir_builder.h"
#include "compiler/shader_enums.h"


static void emit_store_output(nir_builder *b, unsigned location, nir_def *value) {
    nir_shader *s = b->shader;
    nir_intrinsic_instr *st = nir_intrinsic_instr_create(s, nir_intrinsic_store_output);
    st->num_components = value->num_components;
    st->src[0] = nir_src_for_ssa(value);
    st->src[1] = nir_src_for_ssa(nir_imm_int(b, 0));
    nir_intrinsic_set_range(st, 0);
    fprintf(stderr,"ncomp after src1=%u\n", st->num_components);
    nir_intrinsic_set_base(st, 0);
    fprintf(stderr,"ncomp after base=%u\n", st->num_components);
    nir_intrinsic_set_component(st, 0);
    fprintf(stderr,"ncomp after comp=%u\n", st->num_components);
    nir_intrinsic_set_src_type(st, nir_type_float32);
    fprintf(stderr,"ncomp after srctype=%u\n", st->num_components);
    nir_intrinsic_set_write_mask(st, 0xf);
    fprintf(stderr,"ncomp after wm=%u\n", st->num_components);
    nir_io_semantics sem = {0};
    sem.location = location;
    sem.num_slots = 1;
    nir_intrinsic_set_io_semantics(st, sem);
    fprintf(stderr,"insert: val_ncomp=%u val_bitsize=%u stype=%d ncomp=%u src0=%p src1=%p cursor_opt=%d cur_block=%p cur_instr=%p impl=%p\n",
        (unsigned)value->num_components, (unsigned)value->bit_size, (int)st->instr.type, st->num_components, (void*)st->src[0].ssa, (void*)st->src[1].ssa,
        (int)b->cursor.option, (void*)b->cursor.block, (void*)b->cursor.instr, (void*)b->impl);
    fflush(stderr);
    nir_builder_instr_insert(b, &st->instr);
    s->info.outputs_written |= BITFIELD64_BIT(location);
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
            const auto &fo = v->outputs[oi];
            printf("fs_mrt[%u] slot=%u regid=%02x aliased=%x half=%d\n",
                   i, fo.slot, ir3_get_output_regid(&fo), fo.aliased_components, (int)fo.half);
            break;
        }
    }
    printf("outputs_count=%u:\n", v->outputs_count);
    for (unsigned i = 0; i < v->outputs_count && i < 16; i++) {
        printf("  out[%u] slot=%u regid=%02x aliased=%x half=%d\n", i, v->outputs[i].slot,
               ir3_get_output_regid(&v->outputs[i]), v->outputs[i].aliased_components, (int)v->outputs[i].half);
    }
    const struct ir3_const_state *cs = ir3_const_state(v);
    if (cs) {
        printf("const_state: max_const_offset_vec4=%u num_driver_params=%u consts_ubo=%d\n",
               cs->allocs.max_const_offset_vec4, cs->num_driver_params, cs->consts_ubo.idx);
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

static struct ir3_shader_variant *compile_nir(struct ir3_compiler *compiler, nir_shader *nir) {
    struct ir3_shader_nir_options nir_opts{};
    ir3_finalize_nir(compiler, &nir_opts, nir);
    struct ir3_shader_options sh_opts{};
    sh_opts.api_wavesize = IR3_SINGLE_OR_DOUBLE;
    sh_opts.real_wavesize = IR3_SINGLE_OR_DOUBLE;
    struct ir3_shader *shader = ir3_shader_from_nir(compiler, nir, &sh_opts);
    struct ir3_shader_key key{};
    struct ir3_shader_variant *v = ir3_shader_get_variant(shader, &key, false, true, nullptr, nullptr);
    return v;
}

int main() {
    struct fd_dev_id dev_id{};
    dev_id.chip_id = 0x06040001ULL;
    fprintf(stderr,"step1\n");
    const struct fd_dev_info *info = fd_dev_info_raw(&dev_id);
    fprintf(stderr,"info=%p\n", (void*)info);
    struct fd_dev_info dev_info = *info;
    dev_info.props.has_early_preamble = false;
    dev_info.props.load_shader_consts_via_preamble = false;
    struct ir3_compiler_options opts{};
    opts.disable_cache = true;
    opts.push_ubo_with_preamble = true;
    opts.bindless_fb_read_descriptor = -1;
    opts.bindless_fb_read_slot = -1;
    opts.storage_16bit = dev_info.props.storage_16bit;
    opts.storage_8bit = false;
    opts.uche_trap_base = 0x0001fffffffff000ull;
    struct ir3_compiler *compiler = ir3_compiler_create(nullptr, &dev_id, &dev_info, &opts);
    fprintf(stderr,"compiler=%p\n", (void*)compiler);

    const struct glsl_type *vec4 = glsl_vec4_type();

    // VS: three hard-coded clip-space vertices selected by vertex_id.
    nir_shader *vs_nir = nullptr;
    {
        fprintf(stderr,"vs begin\n");
        nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_VERTEX, ir3_get_compiler_options(compiler), "a640_tri_vs");
        nir_def *vid = nir_load_system_value(&b, nir_intrinsic_load_vertex_id, 0, 1, 32);
        nir_def *is0 = nir_ieq_imm(&b, vid, 0);
        nir_def *is1 = nir_ieq_imm(&b, vid, 1);
        nir_def *is2 = nir_ieq_imm(&b, vid, 2);
        nir_def *x = nir_bcsel(&b, is0, nir_imm_float(&b, -0.65f),
                              nir_bcsel(&b, is1, nir_imm_float(&b, 0.65f), nir_imm_float(&b, 0.0f)));
        nir_def *y = nir_bcsel(&b, is2, nir_imm_float(&b, 0.65f), nir_imm_float(&b, -0.65f));
        nir_def *pos = nir_vec4(&b, x, y, nir_imm_float(&b, 0.0f), nir_imm_float(&b, 1.0f));
        fprintf(stderr,"vs pre-store\n");
        emit_store_output(&b, VARYING_SLOT_POS, pos);
        fprintf(stderr,"vs post-store\n");
        vs_nir = b.shader;
    }

    // FS: constant opaque green.
    nir_shader *fs_nir = nullptr;
    {
        fprintf(stderr,"fs begin\n");
        nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT, ir3_get_compiler_options(compiler), "a640_tri_fs");
        nir_def *color = nir_vec4(&b, nir_imm_float(&b, 0.0f), nir_imm_float(&b, 1.0f),
                                      nir_imm_float(&b, 0.0f), nir_imm_float(&b, 1.0f));
        emit_store_output(&b, FRAG_RESULT_DATA0, color);
        fprintf(stderr,"fs post-store\n");
        fs_nir = b.shader;
    }

    fprintf(stderr,"compile vs\n");
    struct ir3_shader_variant *vs = compile_nir(compiler, vs_nir);
    fprintf(stderr,"compiled vs\n");
    fprintf(stderr,"compile fs\n");
    struct ir3_shader_variant *fs = compile_nir(compiler, fs_nir);
    fprintf(stderr,"compiled fs\n");
    print_shader("VS", vs);
    print_shader("FS", fs);
    dump_bin("/home/user/nmwork/a640_tri/vs.ir3", vs->bin, vs->info.size);
    dump_bin("/home/user/nmwork/a640_tri/fs.ir3", fs->bin, fs->info.size);
    return 0;
}

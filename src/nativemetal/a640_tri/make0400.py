#!/usr/bin/env python3
# Stage 11 (0400): LOD_BIAS +1, compare NEVER/ALWAYS, non-fast border color, anisotropic 16x with asymmetric gradient.
import hashlib
src_path = '/home/user/nmwork/kpatch/post0399_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0400_sweet_gpu.c'
hdr_path = '/home/user/nmwork/a640_tri/a640_ib4f_ib_data.h'
hdr2_path = '/home/user/nmwork/a640_tri/a640_ib4g_ib_data.h'
src = open(src_path, encoding='utf-8').read()

# Inject two new 64-dword IR3 binaries before a640_smoke_run:
#   a640_ib4f2_bin: e7f asymmetric gradient ddx=(0.25,0), ddy=(0,0.01) for cs72/cs73.
#   a640_ib11g_bin: e80 symmetric gradient ddx=(0.125,0), ddy=(0,0.125) -> LOD0 baseline for cs68 LOD_BIAS.
def clean_hdr(path, reps=()):
    h = open(path, encoding='utf-8').read()
    for a, b in reps:
        h = h.replace(a, b)
    return '\n'.join(l for l in h.splitlines() if not l.startswith('#pragma') and not l.startswith('#include')) + '\n\n'
hdr = clean_hdr(hdr_path, [('a640_ib4f_bin', 'a640_ib4f2_bin'), ('A640_IB4F_BIN_DWORDS', 'A640_IB4F2_BIN_DWORDS')])
hdr += clean_hdr(hdr2_path)
anchor_hdr = 'static void\na640_smoke_run(void)'
assert src.count(anchor_hdr) == 1
src = src.replace(anchor_hdr, hdr + anchor_hdr, 1)

blocks = []

# cs68 LOD_BIAS=+1.0 on implicit-gradient ib11g (LOD0 baseline -> LOD1)
blocks.append(r'''
		/* ---- 0400: Stage 11 cs68 sampler LOD_BIAS=+1.0 shifts implicit-gradient LOD0 sample to LOD1 ---- */
		if (rc == 0) {
			static uint8_t ib11a_in[2048], ib11a_out[4096];
			static uint32_t ib11a_desc[512];
			uint32_t ib11a_bad = 0, ib11a_first = 0xFFFFFFFFu, ib11a_got = 0, ib11a_want = 0;
			memset(ib11a_in, 0, sizeof(ib11a_in));
			a640_ib3_fill_const8(ib11a_in, 0u);
			for (uint32_t y = 0; y < 4u; y++) {
				for (uint32_t x = 0; x < 4u; x++) {
					uint32_t k = y * 4u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t fb = a640_ibz_fbits_u32(a640_ib3_l1_c(x, y, c));
						memcpy(&ib11a_in[1024u + k * 16u + c * 4u], &fb, 4);
					}
				}
			}
			memcpy(ib11a_desc, a640_ib4x_desc, sizeof(ib11a_desc));
			ib11a_desc[0] = 0x08060920u; /* LOD_BIAS=+1.0: +256<<19 = 0x08000000 */
			ib11a_desc[1] = 0x00040000u;
			memset(ib11a_out, 0x5A, sizeof(ib11a_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib11a_in, sizeof(ib11a_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib11a_out, sizeof(ib11a_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib11a_desc, sizeof(ib11a_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib11g_bin, sizeof(a640_ib11g_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4x_ib, sizeof(a640_ib4x_ib));
			int ib11a_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4x_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib11a_out, sizeof(ib11a_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib11a_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32(a640_ib3_l1_c(x >> 2, y >> 2, c));
						if (got != want) {
							if (ib11a_bad == 0) { ib11a_first = k * 4u + c; ib11a_got = got; ib11a_want = want; }
							ib11a_bad++;
						}
					}
				}
			}
			uint32_t ib11a_o0, ib11a_o1, ib11a_o2, ib11a_o3, ib11a_e0, ib11a_e1, ib11a_e2, ib11a_e3;
			memcpy(&ib11a_o0, &ib11a_out[0], 4); memcpy(&ib11a_o1, &ib11a_out[4], 4);
			memcpy(&ib11a_o2, &ib11a_out[8], 4); memcpy(&ib11a_o3, &ib11a_out[12], 4);
			memcpy(&ib11a_e0, &ib11a_out[4080], 4); memcpy(&ib11a_e1, &ib11a_out[4084], 4);
			memcpy(&ib11a_e2, &ib11a_out[4088], 4); memcpy(&ib11a_e3, &ib11a_out[4092], 4);
			bool ib11a_pass = ib11a_rc == 0 && ib11a_bad == 0;
			a6_log("A640SMOKE: cs68 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage11 sampler LOD_BIAS=+1.0: word0=0x08060920 bits19..31=+256 fixed8, word1=0x00040000, ib11g gradient ddx=(0.125,0) ddy=(0,0.125) -> LOD0 baseline; +1 bias -> LOD1 -> L1 grad all pixels (bias ignored would stay L0 const7))\n",
			    ib11a_rc, ib11a_bad, ib11a_first, ib11a_got, ib11a_want,
			    ib11a_o0, ib11a_o1, ib11a_o2, ib11a_o3, ib11a_e0, ib11a_e1, ib11a_e2, ib11a_e3,
			    ib11a_pass ? "PASS" : "FAIL");
			rc = ib11a_rc;
		}
''')

# cs69 NEVER and cs70 ALWAYS compare funcs
for name, cs, tag, func, descword, want_expr, desc_text in [
    ('ib11b', 'cs69', 'NEVER', 0, '0x00040000u', '0u', 'NEVER func=0 -> R=0 all pixels, G=B=A=0'),
    ('ib11c', 'cs70', 'ALWAYS', 7, '0x0004000eu', '((c == 0) ? a640_ibz_fbits_u32(1u) : 0u)', 'ALWAYS func=7 -> R=1.0 all pixels, G=B=A=0'),
]:
    blocks.append(f'''
		/* ---- 0400: Stage 11 {cs} sample_compare_depth_2d {tag} (word1 {descword}) ---- */
		if (rc == 0) {{
			static uint8_t {name}_in[1024], {name}_out[4096];
			uint32_t {name}_bad = 0, {name}_first = 0xFFFFFFFFu, {name}_got = 0, {name}_want = 0;
			uint32_t {name}_desc[512];
			memcpy({name}_desc, a640_ib4j_desc, sizeof({name}_desc));
			{name}_desc[1] = {descword}; /* COMPARE_FUNC={func} {tag}, MAX_LOD=4.0 */
			memset({name}_in, 0, sizeof({name}_in));
			for (uint32_t y = 0; y < 8u; y++) {{
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32({name}_in, (y * 16u + x) * 4u, 4u * y + x + 1u);
			}}
			memset({name}_out, 0x5A, sizeof({name}_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), {name}_in, sizeof({name}_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), {name}_out, sizeof({name}_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), {name}_desc, sizeof({name}_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4j_bin, sizeof(a640_ib4j_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4j_ib, sizeof(a640_ib4j_ib));
			int {name}_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4j_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), {name}_out, sizeof({name}_out));
			for (uint32_t y = 0; y < 16u; y++) {{
				for (uint32_t x = 0; x < 16u; x++) {{
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {{
						uint32_t got;
						memcpy(&got, &{name}_out[k * 16u + c * 4u], 4);
						uint32_t want = {want_expr};
						if (got != want) {{
							if ({name}_bad == 0) {{ {name}_first = k * 4u + c; {name}_got = got; {name}_want = want; }}
							{name}_bad++;
						}}
					}}
				}}
			}}
			uint32_t {name}_o0, {name}_o1, {name}_o2, {name}_o3, {name}_e0, {name}_e1, {name}_e2, {name}_e3;
			memcpy(&{name}_o0, &{name}_out[0], 4); memcpy(&{name}_o1, &{name}_out[4], 4);
			memcpy(&{name}_o2, &{name}_out[8], 4); memcpy(&{name}_o3, &{name}_out[12], 4);
			memcpy(&{name}_e0, &{name}_out[4080], 4); memcpy(&{name}_e1, &{name}_out[4084], 4);
			memcpy(&{name}_e2, &{name}_out[4088], 4); memcpy(&{name}_e3, &{name}_out[4092], 4);
			bool {name}_pass = {name}_rc == 0 && {name}_bad == 0;
			a6_log("A640SMOKE: {cs} rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage11 compare_depth {desc_text}: depth=4*y+x+1, ref=depth+((x>>2)&1), word1={descword})\\n",
			    {name}_rc, {name}_bad, {name}_first, {name}_got, {name}_want,
			    {name}_o0, {name}_o1, {name}_o2, {name}_o3, {name}_e0, {name}_e1, {name}_e2, {name}_e3,
			    {name}_pass ? "PASS" : "FAIL");
			rc = {name}_rc;
		}}
''')

# cs71 regular (non-fast) border color zero
blocks.append(r'''
		/* ---- 0400: Stage 11 cs71 sampler CLAMP_TO_BORDER non-fast BCOLOR=0 ---- */
		if (rc == 0) {
			static uint8_t ib11d_in[1024], ib11d_out[4096];
			uint32_t ib11d_bad = 0, ib11d_first = 0xFFFFFFFFu, ib11d_got = 0, ib11d_want = 0;
			uint32_t ib11d_desc[512];
			memcpy(ib11d_desc, a640_ib4n_desc, sizeof(ib11d_desc));
			ib11d_desc[0] = 0x00061b60u; /* WRAP S/T/R=3 CLAMP_TO_BORDER, nearest */
			ib11d_desc[2] = 0x00000000u; /* FASTBORDERCOLOREN=0, BCOLOR=0 (0,0,0,0) */
			a640_ib3_fill_grad8(ib11d_in, 0u, 0u);
			memset(ib11d_out, 0x5A, sizeof(ib11d_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib11d_in, sizeof(ib11d_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib11d_out, sizeof(ib11d_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib11d_desc, sizeof(ib11d_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4n_bin, sizeof(a640_ib4n_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4n_ib, sizeof(a640_ib4n_ib));
			int ib11d_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4n_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib11d_out, sizeof(ib11d_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib11d_out[k * 16u + c * 4u], 4);
						uint32_t want = (x < 7u && y < 8u) ? a640_ibz_fbits_u32(a640_ibz_texel_c(x + 1u, y, c)) : 0u;
						if (got != want) {
							if (ib11d_bad == 0) { ib11d_first = k * 4u + c; ib11d_got = got; ib11d_want = want; }
							ib11d_bad++;
						}
					}
				}
			}
			uint32_t ib11d_o0, ib11d_o1, ib11d_o2, ib11d_o3, ib11d_e0, ib11d_e1, ib11d_e2, ib11d_e3;
			memcpy(&ib11d_o0, &ib11d_out[0], 4); memcpy(&ib11d_o1, &ib11d_out[4], 4);
			memcpy(&ib11d_o2, &ib11d_out[8], 4); memcpy(&ib11d_o3, &ib11d_out[12], 4);
			memcpy(&ib11d_e0, &ib11d_out[4080], 4); memcpy(&ib11d_e1, &ib11d_out[4084], 4);
			memcpy(&ib11d_e2, &ib11d_out[4088], 4); memcpy(&ib11d_e3, &ib11d_out[4092], 4);
			bool ib11d_pass = ib11d_rc == 0 && ib11d_bad == 0;
			a6_log("A640SMOKE: cs71 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage11 sampler CLAMP_TO_BORDER non-fast path: word0=0x00061b60, word2=0 BCOLOR=0 0,0,0,0, e6b offset (1,0): x<=6 && y<=7 texel(x+1,y), otherwise border 0)\n",
			    ib11d_rc, ib11d_bad, ib11d_first, ib11d_got, ib11d_want,
			    ib11d_o0, ib11d_o1, ib11d_o2, ib11d_o3, ib11d_e0, ib11d_e1, ib11d_e2, ib11d_e3,
			    ib11d_pass ? "PASS" : "FAIL");
			rc = ib11d_rc;
		}
''')

# cs72 baseline asymmetric gradient aniso off; cs73 aniso 16x
for name, cs, word0, aniso, text in [
    ('ib11e', 'cs72', 0x00060920, 0, 'sampler aniso off 0x00060920: asymmetric gradient ddx=(0.25,0) ddy=(0,0.01) LOD=log2(2)=1 -> L1 grad'),
    ('ib11f', 'cs73', 0x00070930, 1, 'sampler ANISO=4 (16x) word0=0x00070930: minor-axis footprint 0.08 clamps lod to L0 -> const 7.0 all channels'),
]:
    want = 'a640_ibz_fbits_u32(a640_ib3_l1_c(x >> 2, y >> 2, c))' if not aniso else 'a640_ibz_fbits_u32(7u)'
    blocks.append(f'''
		/* ---- 0400: Stage 11 {cs} asymmetric gradient sample_texture_2d_grad (new IB e7f) {text} ---- */
		if (rc == 0) {{
			static uint8_t {name}_in[2048], {name}_out[4096];
			uint32_t {name}_bad = 0, {name}_first = 0xFFFFFFFFu, {name}_got = 0, {name}_want = 0;
			uint32_t {name}_desc[512];
			memset({name}_in, 0, sizeof({name}_in));
			a640_ib3_fill_const8({name}_in, 0u);
			for (uint32_t y = 0; y < 4u; y++) {{
				for (uint32_t x = 0; x < 4u; x++) {{
					uint32_t k = y * 4u + x;
					for (uint32_t c = 0; c < 4u; c++) {{
						uint32_t fb = a640_ibz_fbits_u32(a640_ib3_l1_c(x, y, c));
						memcpy(&{name}_in[1024u + k * 16u + c * 4u], &fb, 4);
					}}
				}}
			}}
			memcpy({name}_desc, a640_ib4x_desc, sizeof({name}_desc));
			{name}_desc[0] = {word0:#010x}u;
			{name}_desc[1] = 0x00040000u;
			memset({name}_out, 0x5A, sizeof({name}_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), {name}_in, sizeof({name}_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), {name}_out, sizeof({name}_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), {name}_desc, sizeof({name}_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4f_bin, sizeof(a640_ib4f_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4x_ib, sizeof(a640_ib4x_ib));
			int {name}_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4x_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), {name}_out, sizeof({name}_out));
			for (uint32_t y = 0; y < 16u; y++) {{
				for (uint32_t x = 0; x < 16u; x++) {{
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {{
						uint32_t got;
						memcpy(&got, &{name}_out[k * 16u + c * 4u], 4);
						uint32_t want = {want};
						if (got != want) {{
							if ({name}_bad == 0) {{ {name}_first = k * 4u + c; {name}_got = got; {name}_want = want; }}
							{name}_bad++;
						}}
					}}
				}}
			}}
			uint32_t {name}_o0, {name}_o1, {name}_o2, {name}_o3, {name}_e0, {name}_e1, {name}_e2, {name}_e3;
			memcpy(&{name}_o0, &{name}_out[0], 4); memcpy(&{name}_o1, &{name}_out[4], 4);
			memcpy(&{name}_o2, &{name}_out[8], 4); memcpy(&{name}_o3, &{name}_out[12], 4);
			memcpy(&{name}_e0, &{name}_out[4080], 4); memcpy(&{name}_e1, &{name}_out[4084], 4);
			memcpy(&{name}_e2, &{name}_out[4088], 4); memcpy(&{name}_e3, &{name}_out[4092], 4);
			bool {name}_pass = {name}_rc == 0 && {name}_bad == 0;
			a6_log("A640SMOKE: {cs} rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage11 {text})\\n",
			    {name}_rc, {name}_bad, {name}_first, {name}_got, {name}_want,
			    {name}_o0, {name}_o1, {name}_o2, {name}_o3, {name}_e0, {name}_e1, {name}_e2, {name}_e3,
			    {name}_pass ? "PASS" : "FAIL");
			rc = {name}_rc;
		}}
''')

block = ''.join(blocks).replace('a640_ib4f_bin', 'a640_ib4f2_bin')
anchor = '\t\t\trc = ib10f_rc;\n\t\t}\n\n\n\t}\n}\n\nstatic void\ngpu_thread'
assert anchor in src
src = src.replace(anchor, '\t\t\trc = ib10f_rc;\n\t\t}\n' + block + '\n\t}\n}\n\nstatic void\ngpu_thread', 1)
open(out_path, 'w', encoding='utf-8').write(src)
print('wrote', out_path, len(src), hashlib.sha256(src.encode()).hexdigest()[:16])

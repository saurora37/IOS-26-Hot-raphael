# -*- coding: utf-8 -*-
src = open('/home/user/nmwork/kpatch/post0396_sweet_gpu.c', encoding='utf-8').read()
tri = '/home/user/nmwork/a640_tri/'

def header_body(path):
    out = []
    for ln in open(path, encoding='utf-8').read().splitlines():
        if ln.startswith('#pragma') or ln.startswith('#include') or ln.startswith('/*'):
            continue
        out.append(ln)
    return '\n'.join(out)

blocks = []
blocks.append('/* ---- 0397: Stage 8 sampler MAX_LOD / LOD_BIAS / cube array (a640smoke=1) ---- */')
hb = header_body(tri + 'a640_ib4y_ib_data.h')
assert 'static const uint32_t a640_ib4y_desc[]' in hb
assert 'a640_ib4y_imm' in hb
blocks.append(hb)
ins = '\n'.join(blocks) + '\n\n'
marker = 'static void\na640_smoke_run(void)'
assert marker in src
src = src.replace(marker, ins + marker, 1)

smoke = r'''
		/* ---- 0397: Stage 8 cs54 corrected cs48 oracle: compare_depth_2d GREATER + offset (1,0), expect R=1 iff (x&7)==7 ---- */
		if (rc == 0) {
			static uint8_t ib8a_in[1024], ib8a_out[4096];
			uint32_t ib8a_bad = 0, ib8a_first = 0xFFFFFFFFu, ib8a_got = 0, ib8a_want = 0;
			memset(ib8a_in, 0, sizeof(ib8a_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32(ib8a_in, (y * 16u + x) * 4u, 4u * y + x + 1u);
			}
			memset(ib8a_out, 0x5A, sizeof(ib8a_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib8a_in, sizeof(ib8a_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8a_out, sizeof(ib8a_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), a640_ib4s_desc, sizeof(a640_ib4s_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4s_bin, sizeof(a640_ib4s_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4s_ib, sizeof(a640_ib4s_ib));
			int ib8a_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4s_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8a_out, sizeof(ib8a_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib8a_out[k * 16u + c * 4u], 4);
						uint32_t want = (c == 0 && (x & 7u) == 7u) ? a640_ibz_fbits_u32(1u) : 0u;
						if (got != want) {
							if (ib8a_bad == 0) { ib8a_first = k * 4u + c; ib8a_got = got; ib8a_want = want; }
							ib8a_bad++;
						}
					}
				}
			}
			uint32_t ib8a_o0, ib8a_o1, ib8a_o2, ib8a_o3, ib8a_e0, ib8a_e1, ib8a_e2, ib8a_e3;
			memcpy(&ib8a_o0, &ib8a_out[0], 4); memcpy(&ib8a_o1, &ib8a_out[4], 4);
			memcpy(&ib8a_o2, &ib8a_out[8], 4); memcpy(&ib8a_o3, &ib8a_out[12], 4);
			memcpy(&ib8a_e0, &ib8a_out[4080], 4); memcpy(&ib8a_e1, &ib8a_out[4084], 4);
			memcpy(&ib8a_e2, &ib8a_out[4088], 4); memcpy(&ib8a_e3, &ib8a_out[4092], 4);
			bool ib8a_pass = ib8a_rc == 0 && ib8a_bad == 0;
			a6_log("A640SMOKE: cs54 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage8 corrected cs48 oracle: sample_compare_depth_2d.f32 GREATER + AIR const offset (1,0) on 8x8 FMT6_32_FLOAT depth=4*y+x+1, sampler 0x00060920/0x00040008, ref=4*iy+ix+1+((x>>2)&1); A640 ref>depth semantics -> boundary col x&7==7 wraps offset to ix=0 depth=base-7, ref=base+1 -> R=1.0 iff (x&7)==7, G=B=A=0; out_end R=1.0)\n",
			    ib8a_rc, ib8a_bad, ib8a_first, ib8a_got, ib8a_want,
			    ib8a_o0, ib8a_o1, ib8a_o2, ib8a_o3, ib8a_e0, ib8a_e1, ib8a_e2, ib8a_e3,
			    ib8a_pass ? "PASS" : "FAIL");
			rc = ib8a_rc;
		}

		/* ---- 0397: Stage 8 cs55 sampler MAX_LOD=0.0 clamp with shader explicit LOD=1.0 ---- */
		if (rc == 0) {
			static uint8_t ib8b_in[2048], ib8b_out[4096];
			static uint32_t ib8b_desc[512];
			uint32_t ib8b_bad = 0, ib8b_first = 0xFFFFFFFFu, ib8b_got = 0, ib8b_want = 0;
			memset(ib8b_in, 0, sizeof(ib8b_in));
			a640_ib3_fill_const8(ib8b_in, 0u);
			for (uint32_t y = 0; y < 4u; y++) {
				for (uint32_t x = 0; x < 4u; x++) {
					uint32_t k = y * 4u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t fb = a640_ibz_fbits_u32(a640_ib3_l1_c(x, y, c));
						memcpy(&ib8b_in[1024u + k * 16u + c * 4u], &fb, 4);
					}
				}
			}
			memcpy(ib8b_desc, a640_ib4q_desc, sizeof(a640_ib4q_desc));
			ib8b_desc[1] = 0x00000000u; /* MIN_LOD=0.0 MAX_LOD=0.0 */
			memset(ib8b_out, 0x5A, sizeof(ib8b_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib8b_in, sizeof(ib8b_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8b_out, sizeof(ib8b_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib8b_desc, sizeof(ib8b_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4q_bin, sizeof(a640_ib4q_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4q_ib, sizeof(a640_ib4q_ib));
			int ib8b_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4q_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8b_out, sizeof(ib8b_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib8b_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32(7u);
						if (got != want) {
							if (ib8b_bad == 0) { ib8b_first = k * 4u + c; ib8b_got = got; ib8b_want = want; }
							ib8b_bad++;
						}
					}
				}
			}
			uint32_t ib8b_o0, ib8b_o1, ib8b_o2, ib8b_o3, ib8b_e0, ib8b_e1, ib8b_e2, ib8b_e3;
			memcpy(&ib8b_o0, &ib8b_out[0], 4); memcpy(&ib8b_o1, &ib8b_out[4], 4);
			memcpy(&ib8b_o2, &ib8b_out[8], 4); memcpy(&ib8b_o3, &ib8b_out[12], 4);
			memcpy(&ib8b_e0, &ib8b_out[4080], 4); memcpy(&ib8b_e1, &ib8b_out[4084], 4);
			memcpy(&ib8b_e2, &ib8b_out[4088], 4); memcpy(&ib8b_e3, &ib8b_out[4092], 4);
			bool ib8b_pass = ib8b_rc == 0 && ib8b_bad == 0;
			a6_log("A640SMOKE: cs55 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage8 sampler MAX_LOD clamp: word1=0x00000000 MIN_LOD=0.0 MAX_LOD=0.0 with shader explicit LOD=1.0 on 2-level mip 8x8 const7.0 vs 4x4 L1 grad at +1024: if HW clamps explicit lod to MAX_LOD expect L0 const 7.0 all channels PASS else L1 grad FAIL)\n",
			    ib8b_rc, ib8b_bad, ib8b_first, ib8b_got, ib8b_want,
			    ib8b_o0, ib8b_o1, ib8b_o2, ib8b_o3, ib8b_e0, ib8b_e1, ib8b_e2, ib8b_e3,
			    ib8b_pass ? "PASS" : "FAIL");
			rc = ib8b_rc;
		}

		/* ---- 0397: Stage 8 cs56 sampler LOD_BIAS=-1.0 applied to shader explicit LOD=1.0 ---- */
		if (rc == 0) {
			static uint8_t ib8c_in[2048], ib8c_out[4096];
			static uint32_t ib8c_desc[512];
			uint32_t ib8c_bad = 0, ib8c_first = 0xFFFFFFFFu, ib8c_got = 0, ib8c_want = 0;
			memset(ib8c_in, 0, sizeof(ib8c_in));
			a640_ib3_fill_const8(ib8c_in, 0u);
			for (uint32_t y = 0; y < 4u; y++) {
				for (uint32_t x = 0; x < 4u; x++) {
					uint32_t k = y * 4u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t fb = a640_ibz_fbits_u32(a640_ib3_l1_c(x, y, c));
						memcpy(&ib8c_in[1024u + k * 16u + c * 4u], &fb, 4);
					}
				}
			}
			memcpy(ib8c_desc, a640_ib4q_desc, sizeof(a640_ib4q_desc));
			ib8c_desc[0] = 0xF8060920u; /* LOD_BIAS=-1.0 (field -256<<19) */
			ib8c_desc[1] = 0x00040000u; /* MIN_LOD=0.0 MAX_LOD=4.0 */
			memset(ib8c_out, 0x5A, sizeof(ib8c_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib8c_in, sizeof(ib8c_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8c_out, sizeof(ib8c_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib8c_desc, sizeof(ib8c_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4q_bin, sizeof(a640_ib4q_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4q_ib, sizeof(a640_ib4q_ib));
			int ib8c_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4q_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib8c_out, sizeof(ib8c_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib8c_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32(7u);
						if (got != want) {
							if (ib8c_bad == 0) { ib8c_first = k * 4u + c; ib8c_got = got; ib8c_want = want; }
							ib8c_bad++;
						}
					}
				}
			}
			uint32_t ib8c_o0, ib8c_o1, ib8c_o2, ib8c_o3, ib8c_e0, ib8c_e1, ib8c_e2, ib8c_e3;
			memcpy(&ib8c_o0, &ib8c_out[0], 4); memcpy(&ib8c_o1, &ib8c_out[4], 4);
			memcpy(&ib8c_o2, &ib8c_out[8], 4); memcpy(&ib8c_o3, &ib8c_out[12], 4);
			memcpy(&ib8c_e0, &ib8c_out[4080], 4); memcpy(&ib8c_e1, &ib8c_out[4084], 4);
			memcpy(&ib8c_e2, &ib8c_out[4088], 4); memcpy(&ib8c_e3, &ib8c_out[4092], 4);
			bool ib8c_pass = ib8c_rc == 0 && ib8c_bad == 0;
			a6_log("A640SMOKE: cs56 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage8 sampler LOD_BIAS=-1.0: word0=0xF8060920 bits19..31=-256 fixed8, word1=0x00040000 MIN0 MAX4.0, shader explicit LOD=1.0 on 2-level mip: if HW adds bias before clamp expect lod=0 -> L0 const 7.0 PASS else L1 grad FAIL)\n",
			    ib8c_rc, ib8c_bad, ib8c_first, ib8c_got, ib8c_want,
			    ib8c_o0, ib8c_o1, ib8c_o2, ib8c_o3, ib8c_e0, ib8c_e1, ib8c_e2, ib8c_e3,
			    ib8c_pass ? "PASS" : "FAIL");
			rc = ib8c_rc;
		}

		/* ---- 0397: Stage 8 cs57 AIR sample_texture_cube_array slice=x&1 on 2 slices x 6 faces ---- */
		if (rc == 0) {
			static uint8_t ib8d_in[49152], ib8d_out[4096];
			uint32_t ib8d_bad = 0, ib8d_first = 0xFFFFFFFFu, ib8d_got = 0, ib8d_want = 0;
			memset(ib8d_in, 0, sizeof(ib8d_in));
			for (uint32_t f = 0; f < 6u; f++) a640_ib4_fill_cube_face(ib8d_in, f);
			for (uint32_t f = 0; f < 6u; f++) {
				for (uint32_t k = 0; k < 64u; k++) {
					for (uint32_t c = 0; c < 4u; c++) {
						a640_ib4_put32(ib8d_in, 24576u + f * 4096u + k * 16u + c * 4u, 100u + c * 10u + f);
					}
				}
			}
			memset(ib8d_out, 0x5A, sizeof(ib8d_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB4Y_IN_OFF), ib8d_in, sizeof(ib8d_in));
			a6_write(a6_pool_pa(&gpu, A640_IB4Y_OUT_OFF), ib8d_out, sizeof(ib8d_out));
			a6_write(a6_pool_pa(&gpu, A640_IB4Y_DESC_OFF), a640_ib4y_desc, sizeof(a640_ib4y_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB4Y_BIN_OFF), a640_ib4y_bin, sizeof(a640_ib4y_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4y_ib, sizeof(a640_ib4y_ib));
			int ib8d_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4y_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB4Y_OUT_OFF), ib8d_out, sizeof(ib8d_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t face;
					if (y < 8u) face = (x < 8u) ? 0u : 1u;
					else if (x < 8u) face = (y < 12u) ? 2u : 3u;
					else face = (y < 12u) ? 4u : 5u;
					uint32_t slice = x & 1u;
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib8d_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32((slice ? 100u : 10u) + c * 10u + face);
						if (got != want) {
							if (ib8d_bad == 0) { ib8d_first = k * 4u + c; ib8d_got = got; ib8d_want = want; }
							ib8d_bad++;
						}
					}
				}
			}
			uint32_t ib8d_o0, ib8d_o1, ib8d_o2, ib8d_o3, ib8d_e0, ib8d_e1, ib8d_e2, ib8d_e3;
			memcpy(&ib8d_o0, &ib8d_out[0], 4); memcpy(&ib8d_o1, &ib8d_out[4], 4);
			memcpy(&ib8d_o2, &ib8d_out[8], 4); memcpy(&ib8d_o3, &ib8d_out[12], 4);
			memcpy(&ib8d_e0, &ib8d_out[4080], 4); memcpy(&ib8d_e1, &ib8d_out[4084], 4);
			memcpy(&ib8d_e2, &ib8d_out[4088], 4); memcpy(&ib8d_e3, &ib8d_out[4092], 4);
			bool ib8d_pass = ib8d_rc == 0 && ib8d_bad == 0;
			a6_log("A640SMOKE: cs57 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage8 AIR sample_texture_cube_array.v4f32: 8x8 RGBA32F CUBE depth=2 slices array_pitch4096, slice=x&1, 6 face dirs by quadrant; slice0 faces 10+10c+f, slice1 faces 100+10c+f; expect out0=(10,20,30,40), out_end=(105,115,125,135))\n",
			    ib8d_rc, ib8d_bad, ib8d_first, ib8d_got, ib8d_want,
			    ib8d_o0, ib8d_o1, ib8d_o2, ib8d_o3, ib8d_e0, ib8d_e1, ib8d_e2, ib8d_e3,
			    ib8d_pass ? "PASS" : "FAIL");
			rc = ib8d_rc;
		}
'''
tail = '\t}\n}\n\nstatic void\ngpu_thread'
assert tail in src, 'tail marker missing'
src = src.replace(tail, smoke + tail, 1)
open('/home/user/nmwork/kpatch/post0397_sweet_gpu.c', 'w', encoding='utf-8').write(src)
print('wrote post0397_sweet_gpu.c', len(src))

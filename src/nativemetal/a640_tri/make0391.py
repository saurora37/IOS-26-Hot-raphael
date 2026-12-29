# -*- coding: utf-8 -*-
src = open('post0390_sweet_gpu.c', encoding='utf-8').read()
tri = '/home/user/nmwork/a640_tri/'

def header_body(path):
    out = []
    for ln in open(path, encoding='utf-8').read().splitlines():
        if ln.startswith('#pragma') or ln.startswith('#include') or ln.startswith('/*'):
            continue
        out.append(ln)
    return '\n'.join(out)

blocks = []
blocks.append('/* ---- 0391: Stage 3 mip-filter / buffer-store / atomic-cas / compare-depth (a640smoke=1) ---- */')
blocks.append('#define A640_IB5_IN_OFF 0x1c98000ULL')
blocks.append('#define A640_IB5_OUT_OFF 0x1ca0000ULL')
blocks.append('#define A640_IB5_DESC_OFF 0x1ca1000ULL')
blocks.append('#define A640_IB5_BIN_OFF 0x1ca2000ULL')
for tag in ['ib4g','ib4h','ib4i','ib4j']:
    hb = header_body(tri + 'a640_' + tag + '_ib_data.h')
    hb = hb.replace('static const uint32_t a640_ib4i_imm[] = {};', 'static const uint32_t a640_ib4i_imm[] = {0u};')
    blocks.append(hb)
ins = '\n'.join(blocks) + '\n\n'
marker = 'static void\na640_smoke_run(void)'
assert marker in src
src = src.replace(marker, ins + marker, 1)

smoke = r'''
		/* ---- 0391: Stage 3 cs34 sample_texture_2d explicit LOD=0.5 trilinear (linear min/mag + mipfilter near, max_lod=4.0, 2-level 8x8 RGBA32F) ---- */
		if (rc == 0) {
			static uint8_t ib5g_in[1280], ib5g_out[4096];
			uint32_t ib5g_bad = 0, ib5g_first = 0xFFFFFFFFu, ib5g_got = 0, ib5g_want = 0;
			memset(ib5g_in, 0, sizeof(ib5g_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++) {
					uint32_t k = y * 8u + x;
					for (uint32_t c = 0; c < 4u; c++)
						a640_ib4_put32(ib5g_in, k * 16u + c * 4u, 100u + 20u * y + 4u * x + c);
				}
			}
			for (uint32_t y = 0; y < 4u; y++) {
				for (uint32_t x = 0; x < 4u; x++) {
					uint32_t k = y * 4u + x;
					for (uint32_t c = 0; c < 4u; c++)
						a640_ib4_put32(ib5g_in, 1024u + k * 16u + c * 4u, 200u + 40u * y + 16u * x + c);
				}
			}
			memset(ib5g_out, 0x5A, sizeof(ib5g_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5g_in, sizeof(ib5g_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib5g_out, sizeof(ib5g_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), a640_ib4g_desc, sizeof(a640_ib4g_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4g_bin, sizeof(a640_ib4g_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4g_ib, sizeof(a640_ib4g_ib));
			int ib5g_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4g_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib5g_out, sizeof(ib5g_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x, i = x & 3u, j = y & 3u;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib5g_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32(156u + 40u * j + 12u * i + c);
						if (got != want) {
							if (ib5g_bad == 0) { ib5g_first = k * 4u + c; ib5g_got = got; ib5g_want = want; }
							ib5g_bad++;
						}
					}
				}
			}
			uint32_t ib5g_o0, ib5g_o1, ib5g_o2, ib5g_o3, ib5g_e0, ib5g_e1, ib5g_e2, ib5g_e3;
			memcpy(&ib5g_o0, &ib5g_out[0], 4); memcpy(&ib5g_o1, &ib5g_out[4], 4);
			memcpy(&ib5g_o2, &ib5g_out[8], 4); memcpy(&ib5g_o3, &ib5g_out[12], 4);
			memcpy(&ib5g_e0, &ib5g_out[4080], 4); memcpy(&ib5g_e1, &ib5g_out[4084], 4);
			memcpy(&ib5g_e2, &ib5g_out[4088], 4); memcpy(&ib5g_e3, &ib5g_out[4092], 4);
			bool ib5g_pass = ib5g_rc == 0 && ib5g_bad == 0;
			a6_log("A640SMOKE: cs34 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (air-to-nir sample_texture_2d explicit LOD=0.5 trilinear: L0 8x8 RGBA32F + L1 4x4 at +1024; L0 avg(2i/2i+1,2j/2j+1) = 112+40j+8i+c, L1(i,j)=200+40j+16i+c, blend=156+40j+12i+c; sampler 0x0006092b/0x00040000)\n",
			    ib5g_rc, ib5g_bad, ib5g_first, ib5g_got, ib5g_want,
			    ib5g_o0, ib5g_o1, ib5g_o2, ib5g_o3, ib5g_e0, ib5g_e1, ib5g_e2, ib5g_e3,
			    ib5g_pass ? "PASS" : "FAIL");
			rc = ib5g_rc;
		}

		/* ---- 0391: Stage 3 cs35 typed buffer Store (stib untyped word path) ---- */
		if (rc == 0) {
			static uint8_t ib5h_buf[1024];
			uint32_t ib5h_bad = 0, ib5h_first = 0xFFFFFFFFu, ib5h_got = 0, ib5h_want = 0;
			memset(ib5h_buf, 0x5A, sizeof(ib5h_buf));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5h_buf, sizeof(ib5h_buf));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), a640_ib4h_desc, sizeof(a640_ib4h_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4h_bin, sizeof(a640_ib4h_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4h_ib, sizeof(a640_ib4h_ib));
			int ib5h_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4h_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5h_buf, sizeof(ib5h_buf));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					uint32_t got, want;
					memcpy(&got, &ib5h_buf[k * 4u], 4);
					want = a640_ibz_fbits_u32(x + 100u * y);
					if (got != want) {
						if (ib5h_bad == 0) { ib5h_first = k; ib5h_got = got; ib5h_want = want; }
						ib5h_bad++;
					}
				}
			}
			uint32_t ib5h_o0, ib5h_o1, ib5h_o2, ib5h_o3, ib5h_e0, ib5h_e1, ib5h_e2, ib5h_e3;
			memcpy(&ib5h_o0, &ib5h_buf[0], 4); memcpy(&ib5h_o1, &ib5h_buf[4], 4);
			memcpy(&ib5h_o2, &ib5h_buf[8], 4); memcpy(&ib5h_o3, &ib5h_buf[12], 4);
			memcpy(&ib5h_e0, &ib5h_buf[1008], 4); memcpy(&ib5h_e1, &ib5h_buf[1012], 4);
			memcpy(&ib5h_e2, &ib5h_buf[1016], 4); memcpy(&ib5h_e3, &ib5h_buf[1020], 4);
			bool ib5h_pass = ib5h_rc == 0 && ib5h_bad == 0;
			a6_log("A640SMOKE: cs35 rc=%d bad=%u/256 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (air-to-nir Store to device float* -> stib untyped word: out[ty*16+tx] = tx + 100*ty, FMT6_32_FLOAT SSBO 1024B)\n",
			    ib5h_rc, ib5h_bad, ib5h_first, ib5h_got, ib5h_want,
			    ib5h_o0, ib5h_o1, ib5h_o2, ib5h_o3, ib5h_e0, ib5h_e1, ib5h_e2, ib5h_e3,
			    ib5h_pass ? "PASS" : "FAIL");
			rc = ib5h_rc;
		}

		/* ---- 0391: Stage 3 cs36 atomic f32 add via CAS loop (256 threads atom.add 1.0 to out[ty]) ---- */
		if (rc == 0) {
			static uint8_t ib5i_buf[1024];
			uint32_t ib5i_bad = 0, ib5i_first = 0xFFFFFFFFu, ib5i_got = 0, ib5i_want = 0;
			memset(ib5i_buf, 0, sizeof(ib5i_buf));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5i_buf, sizeof(ib5i_buf));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), a640_ib4i_desc, sizeof(a640_ib4i_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4i_bin, sizeof(a640_ib4i_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4i_ib, sizeof(a640_ib4i_ib));
			int ib5i_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4i_ib) / 4), 4000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5i_buf, sizeof(ib5i_buf));
			for (uint32_t k = 0; k < 256u; k++) {
				uint32_t got, want;
				memcpy(&got, &ib5i_buf[k * 4u], 4);
				want = (k < 16u) ? a640_ibz_fbits_u32(16u) : 0u;
				if (got != want) {
					if (ib5i_bad == 0) { ib5i_first = k; ib5i_got = got; ib5i_want = want; }
					ib5i_bad++;
				}
			}
			uint32_t ib5i_o0, ib5i_o1, ib5i_o15, ib5i_o16, ib5i_o255;
			memcpy(&ib5i_o0, &ib5i_buf[0], 4); memcpy(&ib5i_o1, &ib5i_buf[4], 4);
			memcpy(&ib5i_o15, &ib5i_buf[60], 4); memcpy(&ib5i_o16, &ib5i_buf[64], 4);
			memcpy(&ib5i_o255, &ib5i_buf[1020], 4);
			bool ib5i_pass = ib5i_rc == 0 && ib5i_bad == 0;
			a6_log("A640SMOKE: cs36 rc=%d bad=%u/256 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x out15=0x%08x out16=0x%08x out255=0x%08x %s (air-to-nir atomicRmw FAdd f32 lowered to load+cmpxchg loop: 16x16 threads each +1.0 to out[ty], expect out[0..15]=16.0, out[16..255]=0.0)\n",
			    ib5i_rc, ib5i_bad, ib5i_first, ib5i_got, ib5i_want,
			    ib5i_o0, ib5i_o1, ib5i_o15, ib5i_o16, ib5i_o255,
			    ib5i_pass ? "PASS" : "FAIL");
			rc = ib5i_rc;
		}

		/* ---- 0391: Stage 3 cs37 sample_compare_depth_2d EQUAL (8x8 FMT6_32_FLOAT depth, nearest) ---- */
		if (rc == 0) {
			static uint8_t ib5j_in[1024], ib5j_out[4096];
			uint32_t ib5j_bad = 0, ib5j_first = 0xFFFFFFFFu, ib5j_got = 0, ib5j_want = 0;
			memset(ib5j_in, 0, sizeof(ib5j_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32(ib5j_in, (y * 8u + x) * 4u, 4u * y + x + 1u);
			}
			memset(ib5j_out, 0x5A, sizeof(ib5j_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib5j_in, sizeof(ib5j_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib5j_out, sizeof(ib5j_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), a640_ib4j_desc, sizeof(a640_ib4j_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4j_bin, sizeof(a640_ib4j_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4j_ib, sizeof(a640_ib4j_ib));
			int ib5j_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4j_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib5j_out, sizeof(ib5j_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib5j_out[k * 16u + c * 4u], 4);
						uint32_t want = (c == 0 && (x & 7u) < 4u) ? a640_ibz_fbits_u32(1u) : 0u;
						if (got != want) {
							if (ib5j_bad == 0) { ib5j_first = k * 4u + c; ib5j_got = got; ib5j_want = want; }
							ib5j_bad++;
						}
					}
				}
			}
			uint32_t ib5j_o0, ib5j_o1, ib5j_o2, ib5j_o3, ib5j_e0, ib5j_e1, ib5j_e2, ib5j_e3;
			memcpy(&ib5j_o0, &ib5j_out[0], 4); memcpy(&ib5j_o1, &ib5j_out[4], 4);
			memcpy(&ib5j_o2, &ib5j_out[8], 4); memcpy(&ib5j_o3, &ib5j_out[12], 4);
			memcpy(&ib5j_e0, &ib5j_out[4080], 4); memcpy(&ib5j_e1, &ib5j_out[4084], 4);
			memcpy(&ib5j_e2, &ib5j_out[4088], 4); memcpy(&ib5j_e3, &ib5j_out[4092], 4);
			bool ib5j_pass = ib5j_rc == 0 && ib5j_bad == 0;
			a6_log("A640SMOKE: cs37 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (air-to-nir sample_compare_depth_2d EQUAL: depth 8x8 FMT6_32_FLOAT texel=4*y+x+1, uv=((x&7)+0.5)/8, ref=texel+((x>>2)&1), expect R=1.0 iff (x&7)<4, RGB->R,G=B=A=0; sampler 0x00060920/0x00040004)\n",
			    ib5j_rc, ib5j_bad, ib5j_first, ib5j_got, ib5j_want,
			    ib5j_o0, ib5j_o1, ib5j_o2, ib5j_o3, ib5j_e0, ib5j_e1, ib5j_e2, ib5j_e3,
			    ib5j_pass ? "PASS" : "FAIL");
			rc = ib5j_rc;
		}
'''
anchor = '\t\t\trc = ib4m_rc;\n\t\t}\n\t}\n}'
assert anchor in src
src = src.replace(anchor, '\t\t\trc = ib4m_rc;\n\t\t}\n' + smoke + '\t}\n}', 1)
open('post0391_sweet_gpu.c', 'w', encoding='utf-8').write(src)
print('post0391 lines', src.count('\n')+1, 'bytes', len(src.encode()))

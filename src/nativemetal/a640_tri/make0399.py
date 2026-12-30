#!/usr/bin/env python3
# Stage 10 (0399): BGRA8/BGRA8_SRGB sample, CLAMP_TO_EDGE, compare LEQUAL/GEQUAL/NOTEQUAL.
# Pure additive patch on top of post0398; reuses existing IBs (ibz/ib4n/ib4j), only descriptor words change.
src_path = '/home/user/nmwork/kpatch/post0398_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0399_sweet_gpu.c'
src = open(src_path, encoding='utf-8').read()

block = r'''
		/* ---- 0399: Stage 10 cs62 BGRA8_UNORM sample via texture descriptor SWAP=WXYZ (bits30..31=1) ---- */
		if (rc == 0) {
			static uint8_t ib10a_in[4096], ib10a_out[4096];
			uint32_t ib10a_bad = 0, ib10a_near = 0, ib10a_first = 0xFFFFFFFFu, ib10a_got = 0, ib10a_want = 0;
			uint32_t ib10a_desc[512];
			memcpy(ib10a_desc, a640_ib9_desc_srgb, sizeof(ib10a_desc));
			ib10a_desc[16] = 0x4c006880u; /* FMT6_8_8_8_8_UNORM + SWAP_WXYZ (1<<30), no SRGB */
			memset(ib10a_in, 0, sizeof(ib10a_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++) {
					uint32_t o = y * 64u + x * 4u;
					ib10a_in[o + 0u] = 0x40u; /* B */
					ib10a_in[o + 1u] = 0x80u; /* G */
					ib10a_in[o + 2u] = 0xC0u; /* R */
					ib10a_in[o + 3u] = 0xFFu; /* A */
				}
			}
			memset(ib10a_out, 0x5A, sizeof(ib10a_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_IN_OFF), ib10a_in, sizeof(ib10a_in));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_OUT_OFF), ib10a_out, sizeof(ib10a_out));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_DESC_OFF), ib10a_desc, sizeof(ib10a_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_BIN_OFF), a640_ibz_bin, sizeof(a640_ibz_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ibz_ib, sizeof(a640_ibz_ib));
			int ib10a_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ibz_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IBZ_OUT_OFF), ib10a_out, sizeof(ib10a_out));
			const uint32_t ib10a_exp[4] = {0x3f40c0c1u, 0x3f008081u, 0x3e808081u, 0x3f800000u};
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib10a_out[k * 16u + c * 4u], 4);
						uint32_t want = ib10a_exp[c];
						uint32_t df = got > want ? got - want : want - got;
						if (df != 0u) {
							if (df <= 1u) {
								ib10a_near++;
							} else {
								if (ib10a_bad == 0) { ib10a_first = k * 4u + c; ib10a_got = got; ib10a_want = want; }
								ib10a_bad++;
							}
						}
					}
				}
			}
			uint32_t ib10a_o0, ib10a_o1, ib10a_o2, ib10a_o3, ib10a_e0, ib10a_e1, ib10a_e2, ib10a_e3;
			memcpy(&ib10a_o0, &ib10a_out[0], 4); memcpy(&ib10a_o1, &ib10a_out[4], 4);
			memcpy(&ib10a_o2, &ib10a_out[8], 4); memcpy(&ib10a_o3, &ib10a_out[12], 4);
			memcpy(&ib10a_e0, &ib10a_out[4080], 4); memcpy(&ib10a_e1, &ib10a_out[4084], 4);
			memcpy(&ib10a_e2, &ib10a_out[4088], 4); memcpy(&ib10a_e3, &ib10a_out[4092], 4);
			bool ib10a_pass = ib10a_rc == 0 && ib10a_bad == 0;
			a6_log("A640SMOKE: cs62 rc=%d bad=%u/1024 near1=%u first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 BGRA8_UNORM sample: slot1 desc0=0x4c006880 SWAP_WXYZ bit30, mem bytes B=0x40 G=0x80 R=0xC0 A=0xFF -> float exp R=0.75294 G=0.50196 B=0.25098 A=1.0 within 1 ULP; uniform 8x8->16x16 nearest)\n",
			    ib10a_rc, ib10a_bad, ib10a_near, ib10a_first, ib10a_got, ib10a_want,
			    ib10a_o0, ib10a_o1, ib10a_o2, ib10a_o3, ib10a_e0, ib10a_e1, ib10a_e2, ib10a_e3,
			    ib10a_pass ? "PASS" : "FAIL");
			rc = ib10a_rc;
		}

		/* ---- 0399: Stage 10 cs63 BGRA8_UNORM_SRGB sample (SWAP_WXYZ + SRGB decode) ---- */
		if (rc == 0) {
			static uint8_t ib10b_in[4096], ib10b_out[4096];
			uint32_t ib10b_bad = 0, ib10b_first = 0xFFFFFFFFu, ib10b_got = 0, ib10b_want = 0;
			uint32_t ib10b_maxerr = 0;
			uint32_t ib10b_desc[512];
			memcpy(ib10b_desc, a640_ib9_desc_srgb, sizeof(ib10b_desc));
			ib10b_desc[16] = 0x4c006884u; /* FMT6_8_8_8_8_UNORM + SWAP_WXYZ + SRGB bit2 */
			memset(ib10b_in, 0, sizeof(ib10b_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++) {
					uint32_t o = y * 64u + x * 4u;
					ib10b_in[o + 0u] = 0x00u; /* B -> linear 0 */
					ib10b_in[o + 1u] = 0x40u; /* G -> linear 0.051269 */
					ib10b_in[o + 2u] = 0x80u; /* R -> linear 0.215861 */
					ib10b_in[o + 3u] = 0xFFu; /* A -> 1.0 */
				}
			}
			memset(ib10b_out, 0x5A, sizeof(ib10b_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_IN_OFF), ib10b_in, sizeof(ib10b_in));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_OUT_OFF), ib10b_out, sizeof(ib10b_out));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_DESC_OFF), ib10b_desc, sizeof(ib10b_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IBZ_BIN_OFF), a640_ibz_bin, sizeof(a640_ibz_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ibz_ib, sizeof(a640_ibz_ib));
			int ib10b_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ibz_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IBZ_OUT_OFF), ib10b_out, sizeof(ib10b_out));
			const float ib10b_exp[4] = {0.215860500f, 0.051269458f, 0.0f, 1.0f};
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						float gf;
						memcpy(&got, &ib10b_out[k * 16u + c * 4u], 4);
						memcpy(&gf, &got, 4);
						float wf = ib10b_exp[c];
						float d = gf > wf ? gf - wf : wf - gf;
						uint32_t dm = (uint32_t)(d * 1000000.0f);
						if (dm > ib10b_maxerr) ib10b_maxerr = dm;
						if (d > 0.002f) {
							if (ib10b_bad == 0) { ib10b_first = k * 4u + c; ib10b_got = got; ib10b_want = a640_ibz_fbits_u32(wf); }
							ib10b_bad++;
						}
					}
				}
			}
			uint32_t ib10b_o0, ib10b_o1, ib10b_o2, ib10b_o3, ib10b_e0, ib10b_e1, ib10b_e2, ib10b_e3;
			memcpy(&ib10b_o0, &ib10b_out[0], 4); memcpy(&ib10b_o1, &ib10b_out[4], 4);
			memcpy(&ib10b_o2, &ib10b_out[8], 4); memcpy(&ib10b_o3, &ib10b_out[12], 4);
			memcpy(&ib10b_e0, &ib10b_out[4080], 4); memcpy(&ib10b_e1, &ib10b_out[4084], 4);
			memcpy(&ib10b_e2, &ib10b_out[4088], 4); memcpy(&ib10b_e3, &ib10b_out[4092], 4);
			bool ib10b_pass = ib10b_rc == 0 && ib10b_bad == 0;
			a6_log("A640SMOKE: cs63 rc=%d bad=%u/1024 maxerr_u=%u first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 BGRA8_UNORM_SRGB sample: slot1 desc0=0x4c006884 SWAP_WXYZ bit30 + SRGB bit2, mem bytes B=0 G=0x40 R=0x80 A=0xFF -> linear exp R=0.215861 G=0.051269 B=0 A=1.0 tol 2e-3)\n",
			    ib10b_rc, ib10b_bad, ib10b_maxerr, ib10b_first, ib10b_got, ib10b_want,
			    ib10b_o0, ib10b_o1, ib10b_o2, ib10b_o3, ib10b_e0, ib10b_e1, ib10b_e2, ib10b_e3,
			    ib10b_pass ? "PASS" : "FAIL");
			rc = ib10b_rc;
		}

		/* ---- 0399: Stage 10 cs64 CLAMP_TO_EDGE wrap (word0=0x00060920) on e6b offset path ---- */
		if (rc == 0) {
			static uint8_t ib10c_in[1024], ib10c_out[4096];
			uint32_t ib10c_bad = 0, ib10c_first = 0xFFFFFFFFu, ib10c_got = 0, ib10c_want = 0;
			uint32_t ib10c_desc[512];
			memcpy(ib10c_desc, a640_ib4n_desc, sizeof(ib10c_desc));
			ib10c_desc[0] = 0x00060920u; /* WRAP S/T/R = 1 CLAMP_TO_EDGE, nearest, max_lod 4.0 */
			a640_ib3_fill_grad8(ib10c_in, 0u, 0u);
			memset(ib10c_out, 0x5A, sizeof(ib10c_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib10c_in, sizeof(ib10c_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10c_out, sizeof(ib10c_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib10c_desc, sizeof(ib10c_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4n_bin, sizeof(a640_ib4n_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4n_ib, sizeof(a640_ib4n_ib));
			int ib10c_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4n_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10c_out, sizeof(ib10c_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					uint32_t tx = (x + 1u < 7u) ? x + 1u : 7u;
					uint32_t ty = (y < 7u) ? y : 7u;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib10c_out[k * 16u + c * 4u], 4);
						uint32_t want = a640_ibz_fbits_u32(a640_ibz_texel_c(tx, ty, c));
						if (got != want) {
							if (ib10c_bad == 0) { ib10c_first = k * 4u + c; ib10c_got = got; ib10c_want = want; }
							ib10c_bad++;
						}
					}
				}
			}
			uint32_t ib10c_o0, ib10c_o1, ib10c_o2, ib10c_o3, ib10c_e0, ib10c_e1, ib10c_e2, ib10c_e3;
			memcpy(&ib10c_o0, &ib10c_out[0], 4); memcpy(&ib10c_o1, &ib10c_out[4], 4);
			memcpy(&ib10c_o2, &ib10c_out[8], 4); memcpy(&ib10c_o3, &ib10c_out[12], 4);
			memcpy(&ib10c_e0, &ib10c_out[4080], 4); memcpy(&ib10c_e1, &ib10c_out[4084], 4);
			memcpy(&ib10c_e2, &ib10c_out[4088], 4); memcpy(&ib10c_e3, &ib10c_out[4092], 4);
			bool ib10c_pass = ib10c_rc == 0 && ib10c_bad == 0;
			a6_log("A640SMOKE: cs64 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 sampler CLAMP_TO_EDGE word0=0x00060920 wrap S/T/R=1: e6b AIR const offset (1,0) 8x8 grad -> expect texel(min(x+1,7), min(y,7)) exact; x>=7 clamps to edge column 7, y>=8 clamps to bottom edge row 7)\n",
			    ib10c_rc, ib10c_bad, ib10c_first, ib10c_got, ib10c_want,
			    ib10c_o0, ib10c_o1, ib10c_o2, ib10c_o3, ib10c_e0, ib10c_e1, ib10c_e2, ib10c_e3,
			    ib10c_pass ? "PASS" : "FAIL");
			rc = ib10c_rc;
		}

		/* ---- 0399: Stage 10 cs65 sample_compare_depth_2d LEQUAL (func=3 -> word1 0x00040006) ---- */
		if (rc == 0) {
			static uint8_t ib10d_in[1024], ib10d_out[4096];
			uint32_t ib10d_bad = 0, ib10d_first = 0xFFFFFFFFu, ib10d_got = 0, ib10d_want = 0;
			uint32_t ib10d_desc[512];
			memcpy(ib10d_desc, a640_ib4j_desc, sizeof(ib10d_desc));
			ib10d_desc[1] = 0x00040006u; /* COMPARE_FUNC=3 LEQUAL, MAX_LOD=4.0 */
			memset(ib10d_in, 0, sizeof(ib10d_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32(ib10d_in, (y * 16u + x) * 4u, 4u * y + x + 1u);
			}
			memset(ib10d_out, 0x5A, sizeof(ib10d_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib10d_in, sizeof(ib10d_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10d_out, sizeof(ib10d_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib10d_desc, sizeof(ib10d_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4j_bin, sizeof(a640_ib4j_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4j_ib, sizeof(a640_ib4j_ib));
			int ib10d_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4j_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10d_out, sizeof(ib10d_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib10d_out[k * 16u + c * 4u], 4);
						uint32_t want = (c == 0 && (x & 7u) < 4u) ? a640_ibz_fbits_u32(1u) : 0u;
						if (got != want) {
							if (ib10d_bad == 0) { ib10d_first = k * 4u + c; ib10d_got = got; ib10d_want = want; }
							ib10d_bad++;
						}
					}
				}
			}
			uint32_t ib10d_o0, ib10d_o1, ib10d_o2, ib10d_o3, ib10d_e0, ib10d_e1, ib10d_e2, ib10d_e3;
			memcpy(&ib10d_o0, &ib10d_out[0], 4); memcpy(&ib10d_o1, &ib10d_out[4], 4);
			memcpy(&ib10d_o2, &ib10d_out[8], 4); memcpy(&ib10d_o3, &ib10d_out[12], 4);
			memcpy(&ib10d_e0, &ib10d_out[4080], 4); memcpy(&ib10d_e1, &ib10d_out[4084], 4);
			memcpy(&ib10d_e2, &ib10d_out[4088], 4); memcpy(&ib10d_e3, &ib10d_out[4092], 4);
			bool ib10d_pass = ib10d_rc == 0 && ib10d_bad == 0;
			a6_log("A640SMOKE: cs65 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 compare_depth LEQUAL func=3 word1=0x00040006: depth=4*y+x+1, ref=depth+((x>>2)&1); A640 ref<=depth -> true iff (x&7)<4 (equal case), R=1/0, G=B=A=0)\n",
			    ib10d_rc, ib10d_bad, ib10d_first, ib10d_got, ib10d_want,
			    ib10d_o0, ib10d_o1, ib10d_o2, ib10d_o3, ib10d_e0, ib10d_e1, ib10d_e2, ib10d_e3,
			    ib10d_pass ? "PASS" : "FAIL");
			rc = ib10d_rc;
		}

		/* ---- 0399: Stage 10 cs66 sample_compare_depth_2d GEQUAL (func=6 -> word1 0x0004000c) ---- */
		if (rc == 0) {
			static uint8_t ib10e_in[1024], ib10e_out[4096];
			uint32_t ib10e_bad = 0, ib10e_first = 0xFFFFFFFFu, ib10e_got = 0, ib10e_want = 0;
			uint32_t ib10e_desc[512];
			memcpy(ib10e_desc, a640_ib4j_desc, sizeof(ib10e_desc));
			ib10e_desc[1] = 0x0004000cu; /* COMPARE_FUNC=6 GEQUAL, MAX_LOD=4.0 */
			memset(ib10e_in, 0, sizeof(ib10e_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32(ib10e_in, (y * 16u + x) * 4u, 4u * y + x + 1u);
			}
			memset(ib10e_out, 0x5A, sizeof(ib10e_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib10e_in, sizeof(ib10e_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10e_out, sizeof(ib10e_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib10e_desc, sizeof(ib10e_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4j_bin, sizeof(a640_ib4j_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4j_ib, sizeof(a640_ib4j_ib));
			int ib10e_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4j_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10e_out, sizeof(ib10e_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib10e_out[k * 16u + c * 4u], 4);
						uint32_t want = (c == 0) ? a640_ibz_fbits_u32(1u) : 0u;
						if (got != want) {
							if (ib10e_bad == 0) { ib10e_first = k * 4u + c; ib10e_got = got; ib10e_want = want; }
							ib10e_bad++;
						}
					}
				}
			}
			uint32_t ib10e_o0, ib10e_o1, ib10e_o2, ib10e_o3, ib10e_e0, ib10e_e1, ib10e_e2, ib10e_e3;
			memcpy(&ib10e_o0, &ib10e_out[0], 4); memcpy(&ib10e_o1, &ib10e_out[4], 4);
			memcpy(&ib10e_o2, &ib10e_out[8], 4); memcpy(&ib10e_o3, &ib10e_out[12], 4);
			memcpy(&ib10e_e0, &ib10e_out[4080], 4); memcpy(&ib10e_e1, &ib10e_out[4084], 4);
			memcpy(&ib10e_e2, &ib10e_out[4088], 4); memcpy(&ib10e_e3, &ib10e_out[4092], 4);
			bool ib10e_pass = ib10e_rc == 0 && ib10e_bad == 0;
			a6_log("A640SMOKE: cs66 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 compare_depth GEQUAL func=6 word1=0x0004000c: depth=4*y+x+1, ref=depth or depth+1 -> A640 ref>=depth always true, expect R=1.0 all 1024 pixels, G=B=A=0)\n",
			    ib10e_rc, ib10e_bad, ib10e_first, ib10e_got, ib10e_want,
			    ib10e_o0, ib10e_o1, ib10e_o2, ib10e_o3, ib10e_e0, ib10e_e1, ib10e_e2, ib10e_e3,
			    ib10e_pass ? "PASS" : "FAIL");
			rc = ib10e_rc;
		}

		/* ---- 0399: Stage 10 cs67 sample_compare_depth_2d NOTEQUAL (func=5 -> word1 0x0004000a) ---- */
		if (rc == 0) {
			static uint8_t ib10f_in[1024], ib10f_out[4096];
			uint32_t ib10f_bad = 0, ib10f_first = 0xFFFFFFFFu, ib10f_got = 0, ib10f_want = 0;
			uint32_t ib10f_desc[512];
			memcpy(ib10f_desc, a640_ib4j_desc, sizeof(ib10f_desc));
			ib10f_desc[1] = 0x0004000au; /* COMPARE_FUNC=5 NOTEQUAL, MAX_LOD=4.0 */
			memset(ib10f_in, 0, sizeof(ib10f_in));
			for (uint32_t y = 0; y < 8u; y++) {
				for (uint32_t x = 0; x < 8u; x++)
					a640_ib4_put32(ib10f_in, (y * 16u + x) * 4u, 4u * y + x + 1u);
			}
			memset(ib10f_out, 0x5A, sizeof(ib10f_out));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_IN_OFF), ib10f_in, sizeof(ib10f_in));
			a6_write(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10f_out, sizeof(ib10f_out));
			a6_write(a6_pool_pa(&gpu, A640_IB5_DESC_OFF), ib10f_desc, sizeof(ib10f_desc));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_IB5_BIN_OFF), a640_ib4j_bin, sizeof(a640_ib4j_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ib4j_ib, sizeof(a640_ib4j_ib));
			int ib10f_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ib4j_ib) / 4), 2000);
			a6_read(a6_pool_pa(&gpu, A640_IB5_OUT_OFF), ib10f_out, sizeof(ib10f_out));
			for (uint32_t y = 0; y < 16u; y++) {
				for (uint32_t x = 0; x < 16u; x++) {
					uint32_t k = y * 16u + x;
					for (uint32_t c = 0; c < 4u; c++) {
						uint32_t got;
						memcpy(&got, &ib10f_out[k * 16u + c * 4u], 4);
						uint32_t want = (c == 0 && (x & 7u) >= 4u) ? a640_ibz_fbits_u32(1u) : 0u;
						if (got != want) {
							if (ib10f_bad == 0) { ib10f_first = k * 4u + c; ib10f_got = got; ib10f_want = want; }
							ib10f_bad++;
						}
					}
				}
			}
			uint32_t ib10f_o0, ib10f_o1, ib10f_o2, ib10f_o3, ib10f_e0, ib10f_e1, ib10f_e2, ib10f_e3;
			memcpy(&ib10f_o0, &ib10f_out[0], 4); memcpy(&ib10f_o1, &ib10f_out[4], 4);
			memcpy(&ib10f_o2, &ib10f_out[8], 4); memcpy(&ib10f_o3, &ib10f_out[12], 4);
			memcpy(&ib10f_e0, &ib10f_out[4080], 4); memcpy(&ib10f_e1, &ib10f_out[4084], 4);
			memcpy(&ib10f_e2, &ib10f_out[4088], 4); memcpy(&ib10f_e3, &ib10f_out[4092], 4);
			bool ib10f_pass = ib10f_rc == 0 && ib10f_bad == 0;
			a6_log("A640SMOKE: cs67 rc=%d bad=%u/1024 first=%u got=0x%08x want=0x%08x out0=0x%08x,0x%08x,0x%08x,0x%08x out_end=0x%08x,0x%08x,0x%08x,0x%08x %s (Stage10 compare_depth NOTEQUAL func=5 word1=0x0004000a: ref=depth+((x>>2)&1) -> A640 ref!=depth true iff (x&7)>=4, R=1/0, G=B=A=0)\n",
			    ib10f_rc, ib10f_bad, ib10f_first, ib10f_got, ib10f_want,
			    ib10f_o0, ib10f_o1, ib10f_o2, ib10f_o3, ib10f_e0, ib10f_e1, ib10f_e2, ib10f_e3,
			    ib10f_pass ? "PASS" : "FAIL");
			rc = ib10f_rc;
		}

'''

marker = '\t\t\trc = ib9d_rc;\n\t\t}\n'
assert src.count(marker) == 1, src.count(marker)
pos = src.index(marker) + len(marker)
out = src[:pos] + block + src[pos:]
# sanity: pure insertion at marker, prefix/suffix preserved
assert out.startswith(src[:pos])
assert out.endswith(src[pos:])
open(out_path, 'w', encoding='utf-8').write(out)
print('wrote', out_path, len(out))

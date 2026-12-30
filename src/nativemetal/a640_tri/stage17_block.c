		/* ---- 0406: Stage 17 cs85-cs88 A640 GMEM LOAD/STORE bin geometry fixed offsets ---- */
		if (rc == 0) {
			struct gls17_case {
				const uint32_t *ib;
				uint32_t bytes;
				uint64_t soff;
				uint64_t doff;
				uint32_t goff;
				const char *tag;
			};
			const struct gls17_case gls17_cases[4] = {
				{ a640_gmem_s17_ctrl_bin0_ib, (uint32_t)sizeof(a640_gmem_s17_ctrl_bin0_ib),
				  A640_SMOKE_S17_SRC0_OFF, A640_SMOKE_S17_DST0_OFF, 0x4000u, "ctrl_bin0_fix" },
				{ a640_gmem_s17_rc3_64_ib, (uint32_t)sizeof(a640_gmem_s17_rc3_64_ib),
				  A640_SMOKE_S17_SRC1_OFF, A640_SMOKE_S17_DST1_OFF, 0x4000u, "rc3_64_fix" },
				{ a640_gmem_s17_full64_lrz2_ib, (uint32_t)sizeof(a640_gmem_s17_full64_lrz2_ib),
				  A640_SMOKE_S17_SRC2_OFF, A640_SMOKE_S17_DST2_OFF, 0x4000u, "full64_lrz2_fix" },
				{ a640_gmem_s17_full64_lrz0_ib, (uint32_t)sizeof(a640_gmem_s17_full64_lrz0_ib),
				  A640_SMOKE_S17_SRC3_OFF, A640_SMOKE_S17_DST3_OFF, 0x4000u, "full64_lrz0_fix" },
			};
			int gls17_rc_all = 0;
			for (uint32_t ci = 0; ci < 4; ci++) {
				uint32_t bad = 0, first = 0xFFFFFFFFu;
				uint32_t ts[4] = { 0, 0, 0, 0 };
				int grc = -1;
				for (uint32_t y = 0; y < 64; y++) {
					for (uint32_t x = 0; x < 64; x++) {
						uint32_t pat = 0x5100002Du | (y << 16) | (x << 8);
						((uint32_t *)(void *)src)[y * 64u + x] = pat;
						((uint32_t *)(void *)dst)[y * 64u + x] = 0xD00DF00Du;
					}
				}
				memset(zero, 0, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, gls17_cases[ci].soff), src, sizeof(src));
				a6_write(a6_pool_pa(&gpu, gls17_cases[ci].doff), dst, sizeof(dst));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), gls17_cases[ci].ib, gls17_cases[ci].bytes);
				grc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
				    gls17_cases[ci].bytes / 4u, 3000);
				if (grc == 0) {
					a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), ts, sizeof(ts));
					a6_read(a6_pool_pa(&gpu, gls17_cases[ci].doff), dst, sizeof(dst));
					for (uint32_t i = 0; i < 4096; i++) {
						uint32_t y = i >> 6, x = i & 63u;
						uint32_t want = 0x5100002Du | (y << 16) | (x << 8);
						uint32_t v = ((const uint32_t *)(const void *)dst)[i];
						if (v != want) {
							if (bad == 0) first = i;
							bad++;
						}
					}
				}
				const uint32_t *dw = (const uint32_t *)(const void *)dst;
				bool gpass = grc == 0 && bad == 0;
				a6_log("A640SMOKE: cs%d rc=%d tag=%s goff=0x%x bad=%u/4096 first=%u d0=0x%08x d1=0x%08x d16=0x%08x d32=0x%08x d63=0x%08x d64=0x%08x dlast=0x%08x ts=0x%08x,0x%08x %s (Stage17 A640 GMEM 64x64 RGBA8 LOAD->STORE fixed offsets: ctrl bin0 vs RC3 64x64 only vs full 64x64 lrz2 vs full 64x64 lrz0; gmem_off=0x4000)\n",
				    85 + (int)ci, grc, gls17_cases[ci].tag, gls17_cases[ci].goff, bad, first,
				    dw[0], dw[1], dw[16], dw[32], dw[63], dw[64], dw[4095], ts[0], ts[1],
				    gpass ? "PASS" : "FAIL");
				if (!gpass) {
					for (uint32_t oy = 0; oy < 64; oy++) {
						const uint32_t *row = dw + oy * 64u;
						a6_log("A640SMOKE: map cs%d y=%02u x0=%08x x1=%08x x15=%08x x16=%08x x31=%08x x32=%08x x47=%08x x48=%08x x63=%08x\n",
						    85 + (int)ci, oy, row[0], row[1], row[15], row[16], row[31], row[32], row[47], row[48], row[63]);
					}
				}
				if (grc != 0) gls17_rc_all = grc;
			}
			rc = gls17_rc_all;
		}


		/* ---- 0408: Stage 19 cs90 A640 GMEM 4x MSAA render-to-texture triangle (CLEAR->MSAA draw->resolve STORE) ---- */
		if (rc == 0) {
			uint32_t green = 0, bg = 0, partial = 0, mbad = 0, mfirst = 0xFFFFFFFFu;
			uint32_t gmin = 0xFFFFFFFFu, gmax = 0;
			uint32_t ts[4] = { 0, 0, 0, 0 };
			int mrc = -1;
			for (uint32_t y = 0; y < 64; y++) {
				for (uint32_t x = 0; x < 64; x++) {
					((uint32_t *)(void *)dst)[y * 64u + x] = 0xA5A5A5A5u;
				}
			}
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_S19_DST_OFF), dst, sizeof(dst));
			a6_write(a6_pool_pa(&gpu, A640_TRI_VS_OFF), a640_tri_vs_bin, sizeof(a640_tri_vs_bin));
			a6_write(a6_pool_pa(&gpu, A640_TRI_FS_OFF), a640_tri_fs_bin, sizeof(a640_tri_fs_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_gmem_s19_msaa4_ib, sizeof(a640_gmem_s19_msaa4_ib));
			mrc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_gmem_s19_msaa4_ib) / 4u), 3000);
			if (mrc == 0) {
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), ts, sizeof(ts));
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_S19_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < 4096; i++) {
					uint32_t v = ((const uint32_t *)(const void *)dst)[i];
					if (v == 0xFF00FF00u) {
						green++;
					} else if (v == 0xFF000000u) {
						bg++;
					} else if ((v & 0xFFFF00FFu) == 0xFF000000u) {
						uint32_t g = (v >> 8) & 0xffu;
						partial++;
						if (g < gmin) gmin = g;
						if (g > gmax) gmax = g;
					} else {
						if (mbad == 0) mfirst = i;
						mbad++;
					}
				}
			}
			const uint32_t *mdw = (const uint32_t *)(const void *)dst;
			uint32_t mcenter = mdw[32u * 64u + 32u];
			bool mpass = mrc == 0 && mbad == 0 && mcenter == 0xFF00FF00u &&
			    green >= 200 && green < 880 && partial >= 16 && bg >= 1000 &&
			    (green + bg + partial) == 4096u;
			a6_log("A640SMOKE: cs90 rc=%d tag=gmem_msaa4_tri green=%u bg=%u partial=%u gmin=0x%x gmax=0x%x bad=%u/4096 first=%u center=0x%08x d0=0x%08x d63=0x%08x d64=0x%08x dlast=0x%08x ts=0x%08x,0x%08x %s (Stage19 A640 GMEM CLEAR 4x MSAA->3D triangle->resolve STORE 64x64 RGBA8 goff=0x4000 bg=0xFF000000 green=0xFF00FF00)\n",
			    mrc, green, bg, partial, gmin, gmax, mbad, mfirst, mcenter,
			    mdw[0], mdw[63], mdw[64], mdw[4095], ts[0], ts[1],
			    mpass ? "PASS" : "FAIL");
			if (!mpass) {
				for (uint32_t oy = 0; oy < 64; oy++) {
					const uint32_t *row = mdw + oy * 64u;
					a6_log("A640SMOKE: map cs90 y=%02u x0=%08x x1=%08x x15=%08x x16=%08x x31=%08x x32=%08x x47=%08x x48=%08x x63=%08x\n",
					    oy, row[0], row[1], row[15], row[16], row[31], row[32], row[47], row[48], row[63]);
				}
			}
			rc = mrc;
		}

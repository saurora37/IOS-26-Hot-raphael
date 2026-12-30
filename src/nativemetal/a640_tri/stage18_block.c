		/* ---- 0407: Stage 18 cs89 A640 GMEM render-to-texture triangle (LOAD->draw->STORE) ---- */
		if (rc == 0) {
			uint32_t green = 0, bg = 0, gbad = 0, gfirst = 0xFFFFFFFFu;
			uint32_t ts[4] = { 0, 0, 0, 0 };
			int grc = -1;
			for (uint32_t y = 0; y < 64; y++) {
				for (uint32_t x = 0; x < 64; x++) {
					((uint32_t *)(void *)src)[y * 64u + x] = 0xFF000000u | (y << 16) | (x << 8) | 0x5Au;
					((uint32_t *)(void *)dst)[y * 64u + x] = 0xA5A5A5A5u;
				}
			}
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_S18_SRC_OFF), src, sizeof(src));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_S18_DST_OFF), dst, sizeof(dst));
			a6_write(a6_pool_pa(&gpu, A640_TRI_VS_OFF), a640_tri_vs_bin, sizeof(a640_tri_vs_bin));
			a6_write(a6_pool_pa(&gpu, A640_TRI_FS_OFF), a640_tri_fs_bin, sizeof(a640_tri_fs_bin));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_gmem_s18_tri_ib, sizeof(a640_gmem_s18_tri_ib));
			grc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_gmem_s18_tri_ib) / 4u), 3000);
			if (grc == 0) {
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), ts, sizeof(ts));
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_S18_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < 4096; i++) {
					uint32_t y = i >> 6, x = i & 63u;
					uint32_t want_bg = 0xFF000000u | (y << 16) | (x << 8) | 0x5Au;
					uint32_t v = ((const uint32_t *)(const void *)dst)[i];
					if (v == 0xFF00FF00u) {
						green++;
					} else if (v == want_bg) {
						bg++;
					} else {
						if (gbad == 0) gfirst = i;
						gbad++;
					}
				}
			}
			const uint32_t *gdw = (const uint32_t *)(const void *)dst;
			uint32_t gcenter = gdw[32u * 64u + 32u];
			bool gpass = grc == 0 && gbad == 0 && gcenter == 0xFF00FF00u &&
			    green >= 400 && green <= 1400 && (green + bg) == 4096u;
			a6_log("A640SMOKE: cs89 rc=%d tag=gmem_rt_tri green=%u bg=%u bad=%u/4096 first=%u center=0x%08x d0=0x%08x d1=0x%08x d63=0x%08x d64=0x%08x dlast=0x%08x ts=0x%08x,0x%08x %s (Stage18 A640 GMEM LOAD->3D triangle->STORE 64x64 RGBA8 goff=0x4000 rc3=0x402 fullbin lrz2; outside=sentinel inside=green)\n",
			    grc, green, bg, gbad, gfirst, gcenter,
			    gdw[0], gdw[1], gdw[63], gdw[64], gdw[4095], ts[0], ts[1],
			    gpass ? "PASS" : "FAIL");
			if (!gpass) {
				for (uint32_t oy = 0; oy < 64; oy++) {
					const uint32_t *row = gdw + oy * 64u;
					a6_log("A640SMOKE: map cs89 y=%02u x0=%08x x1=%08x x15=%08x x16=%08x x31=%08x x32=%08x x47=%08x x48=%08x x63=%08x\n",
					    oy, row[0], row[1], row[15], row[16], row[31], row[32], row[47], row[48], row[63]);
				}
			}
			rc = grc;
		}

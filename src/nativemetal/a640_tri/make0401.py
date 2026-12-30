#!/usr/bin/env python3
# Stage 12 (0401): A640 CCU sysmem->gmem->sysmem transition smoke (clear + 3D triangle post-check).
import hashlib
src_path = '/home/user/nmwork/kpatch/post0400_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0401_sweet_gpu.c'
src_file = '/home/user/nmwork/a640_pm4/out/a640_ccu_toggle.c'
src = open(src_path, encoding='utf-8').read()

hdr = open(src_file, encoding='utf-8').read()
hdr = '\n'.join(l for l in hdr.splitlines() if not l.startswith('#pragma') and not l.startswith('#include')) + '\n\n'
anchor_hdr = 'static void\na640_smoke_run(void)'
assert src.count(anchor_hdr) == 1
src = src.replace(anchor_hdr, hdr + anchor_hdr, 1)

block = r'''
		/* ---- 0401: Stage 12 cs74 A640 CCU sysmem->gmem->sysmem toggle + r2d clear ---- */
		if (rc == 0) {
			uint32_t ccu_bad = 0, ccu_first = 0xFFFFFFFFu;
			uint32_t ccu_ts[2] = { 0, 0 };
			int ccu_clr_rc = -1;
			uint32_t ccu_dw0 = 0;
			memset(dst, 0xA5, sizeof(dst));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ccu_toggle_ib, sizeof(a640_ccu_toggle_ib));
			int ccu_tog_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ccu_toggle_ib) / 4), 2000);
			if (ccu_tog_rc == 0) {
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF + 0x100), ccu_ts, sizeof(ccu_ts));
				memset(dst, 0xA5, sizeof(dst));
				memset(zero, 0, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_smoke_clear, sizeof(a640_smoke_clear));
				ccu_clr_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
				    (uint32_t)(sizeof(a640_smoke_clear) / 4), 2000);
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < sizeof(dst); i += 4) {
					if (dst[i] != 0x00 || dst[i + 1] != 0x00 || dst[i + 2] != 0xff || dst[i + 3] != 0xff) {
						if (ccu_bad == 0) ccu_first = i;
						ccu_bad++;
					}
				}
				ccu_dw0 = ((const uint32_t *)(const void *)dst)[0];
			}
			bool ccu_pass = ccu_tog_rc == 0 && ccu_clr_rc == 0 && ccu_bad == 0;
			a6_log("A640SMOKE: cs74 rc=%d clear_rc=%d bad=%u/1024 first=0x%x ts=0x%08x,0x%08x dw0=0x%08x %s (Stage12 A640 CCU roundtrip sysmem->gmem 0x7c400000 ->sysmem 0x10000000: FLUSH_COLOR_TS/FLUSH_DEPTH_TS, INVALIDATE_COLOR/DEPTH, WAIT_MEM_WRITES, WFI, RB_CCU_CNTL; post-toggle r2d clear red)\n",
			    ccu_tog_rc, ccu_clr_rc, ccu_bad, ccu_first, ccu_ts[0], ccu_ts[1], ccu_dw0,
			    ccu_pass ? "PASS" : "FAIL");
			rc = ccu_tog_rc != 0 ? ccu_tog_rc : ccu_clr_rc;
		}

		/* ---- 0401: Stage 12 cs75 CCU toggle followed by 3D triangle ---- */
		if (rc == 0) {
			uint32_t ccu2_green = 0, ccu2_other = 0, ccu2_first_other = 0xFFFFFFFFu, ccu2_center = 0;
			uint32_t ccu2_tri_rc = -1;
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_ccu_toggle_ib, sizeof(a640_ccu_toggle_ib));
			int ccu2_tog_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_ccu_toggle_ib) / 4), 2000);
			if (ccu2_tog_rc == 0) {
				memset(dst, 0xA5, sizeof(dst));
				memset(zero, 0, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
				a6_write(a6_pool_pa(&gpu, A640_TRI_VS_OFF), a640_tri_vs_bin, sizeof(a640_tri_vs_bin));
				a6_write(a6_pool_pa(&gpu, A640_TRI_FS_OFF), a640_tri_fs_bin, sizeof(a640_tri_fs_bin));
				a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_tri_ib, sizeof(a640_tri_ib));
				ccu2_tri_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
				    (uint32_t)(sizeof(a640_tri_ib) / 4), 2000);
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < sizeof(dst); i += 4) {
					uint32_t v = ((const uint32_t *)(const void *)(dst + i))[0];
					if (v == 0xFF00FF00u) ccu2_green++;
					else {
						if (ccu2_other == 0) ccu2_first_other = i;
						ccu2_other++;
					}
				}
				ccu2_center = ((const uint32_t *)(const void *)(dst + (32 * 64 + 32) * 4))[0];
			}
			bool ccu2_pass = ccu2_tog_rc == 0 && ccu2_tri_rc == 0 && ccu2_center == 0xFF00FF00u && ccu2_green >= 400 && ccu2_green <= 1400;
			a6_log("A640SMOKE: cs75 rc=%d tri_rc=%d green=%u/4096 other=%u center=0x%08x first=0x%x %s (Stage12 A640 CCU roundtrip completed before existing 3D triangle IB; want center green 0xff00ff00 and ~865 green px)\n",
			    ccu2_tog_rc, ccu2_tri_rc, ccu2_green, ccu2_other, ccu2_center, ccu2_first_other,
			    ccu2_pass ? "PASS" : "FAIL");
			rc = ccu2_tog_rc != 0 ? ccu2_tog_rc : ccu2_tri_rc;
		}

'''
anchor = '\t\t\trc = ib11f_rc;\n\t\t}\n\n\t}\n}'
assert src.count(anchor) == 1
src = src.replace(anchor, '\t\t\trc = ib11f_rc;\n\t\t}\n' + block + '\n\t}\n}', 1)
open(out_path, 'w', encoding='utf-8').write(src)
print('post0401 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

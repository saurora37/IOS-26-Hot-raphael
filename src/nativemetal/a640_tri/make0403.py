#!/usr/bin/env python3
# Stage 14 (0403): A640 GMEM sysmem->gmem LOAD + store resolve roundtrip smoke.
import hashlib
src_path = '/home/user/nmwork/kpatch/post0402_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0403_sweet_gpu.c'
src_file = '/home/user/nmwork/a640_pm4/out/a640_gmem_load_store_kernel.c'
src = open(src_path, encoding='utf-8').read()

hdr = open(src_file, encoding='utf-8').read()
hdr = '\n'.join(l for l in hdr.splitlines() if not l.startswith('#pragma') and not l.startswith('#include')) + '\n\n'
anchor_hdr = 'static void\na640_smoke_run(void)'
assert src.count(anchor_hdr) == 1
src = src.replace(anchor_hdr, hdr + anchor_hdr, 1)

block = r'''
		/* ---- 0403: Stage 14 cs77 A640 GMEM sysmem->gmem LOAD -> STORE roundtrip ---- */
		if (rc == 0) {
			uint32_t gls_bad = 0, gls_first = 0xFFFFFFFFu;
			uint32_t gls_ts[4] = { 0, 0, 0, 0 };
			int gls_rc = -1;
			for (uint32_t i = 0; i < 1024; i++) {
				uint32_t pat = 0x5A000000u | ((i >> 6) << 16) | ((i & 63u) << 8) | 0xA5u;
				((uint32_t *)(void *)src)[i] = pat;
				((uint32_t *)(void *)dst)[i] = 0xA5A5A5A5u;
			}
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SRC_OFF), src, sizeof(src));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_gmem_load_store_ib, sizeof(a640_gmem_load_store_ib));
			gls_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_gmem_load_store_ib) / 4), 3000);
			if (gls_rc == 0) {
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), gls_ts, sizeof(gls_ts));
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < 1024; i++) {
					uint32_t want = 0x5A000000u | ((i >> 6) << 16) | ((i & 63u) << 8) | 0xA5u;
					uint32_t v = ((const uint32_t *)(const void *)(dst + i * 4u))[0];
					if (v != want) {
						if (gls_bad == 0) gls_first = i * 4u;
						gls_bad++;
					}
				}
			}
			uint32_t gls_dw0 = ((const uint32_t *)(const void *)dst)[0];
			uint32_t gls_dwlast = ((const uint32_t *)(const void *)(dst + sizeof(dst) - 4))[0];
			bool gls_pass = gls_rc == 0 && gls_bad == 0;
			a6_log("A640SMOKE: cs77 rc=%d bad=%u/1024 first=0x%x dw0=0x%08x dwlast=0x%08x ts=0x%08x,0x%08x %s (Stage14 A640 GMEM sysmem->gmem LOAD->STORE resolve 64x64 RGBA8 at gmem_off=0x4000: RB_RESOLVE_OPERATION LOAD=0x3 from sysmem 0x11c00000 linear 0x1800 pitch=0x100, DRAIN PC_CCU_RESOLVE_TS+WFI, STORE=0x0 to sysmem 0x11c10000, DRAIN, CCU->sysmem; want unique per-pixel dword 0x5A0000A5..0x5A3F3FA5)\n",
			    gls_rc, gls_bad, gls_first, gls_dw0, gls_dwlast, gls_ts[0], gls_ts[1],
			    gls_pass ? "PASS" : "FAIL");
			rc = gls_rc;
		}
'''
anchor = '\t\t\trc = gm_rc;\n\t\t}\n'
assert src.count(anchor) == 1
src = src.replace(anchor, anchor + block, 1)
open(out_path, 'w', encoding='utf-8').write(src)
print('post0403 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

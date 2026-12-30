#!/usr/bin/env python3
# Stage 13 (0402): A640 GMEM RB_RESOLVE_OPERATION CLEAR -> STORE resolve smoke (64x64 RGBA8 -> sysmem).
import hashlib
src_path = '/home/user/nmwork/kpatch/post0401_sweet_gpu.c'
out_path = '/home/user/nmwork/kpatch/post0402_sweet_gpu.c'
src_file = '/home/user/nmwork/a640_pm4/out/a640_gmem_clear_store_kernel.c'
src = open(src_path, encoding='utf-8').read()

hdr = open(src_file, encoding='utf-8').read()
hdr = '\n'.join(l for l in hdr.splitlines() if not l.startswith('#pragma') and not l.startswith('#include')) + '\n\n'
anchor_hdr = 'static void\na640_smoke_run(void)'
assert src.count(anchor_hdr) == 1
src = src.replace(anchor_hdr, hdr + anchor_hdr, 1)

block = r'''
		/* ---- 0402: Stage 13 cs76 A640 GMEM clear -> store resolve -> sysmem ---- */
		if (rc == 0) {
			uint32_t gm_bad = 0, gm_first = 0xFFFFFFFFu;
			uint32_t gm_ts[4] = { 0, 0, 0, 0 };
			int gm_rc = -1;
			memset(dst, 0xA5, sizeof(dst));
			memset(zero, 0, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), zero, sizeof(zero));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
			a6_write(a6_pool_pa(&gpu, A640_SMOKE_IB_OFF), a640_gmem_clear_store_ib, sizeof(a640_gmem_clear_store_ib));
			gm_rc = a6_submit_ib(&gpu, a6_pool_va(A640_SMOKE_IB_OFF),
			    (uint32_t)(sizeof(a640_gmem_clear_store_ib) / 4), 3000);
			if (gm_rc == 0) {
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_SCR_OFF), gm_ts, sizeof(gm_ts));
				a6_read(a6_pool_pa(&gpu, A640_SMOKE_DST_OFF), dst, sizeof(dst));
				for (uint32_t i = 0; i < sizeof(dst); i += 4) {
					uint32_t v = ((const uint32_t *)(const void *)(dst + i))[0];
					if (v != 0x44332211u) {
						if (gm_bad == 0) gm_first = i;
						gm_bad++;
					}
				}
			}
			uint32_t gm_dw0 = ((const uint32_t *)(const void *)dst)[0];
			uint32_t gm_dwlast = ((const uint32_t *)(const void *)(dst + sizeof(dst) - 4))[0];
			bool gm_pass = gm_rc == 0 && gm_bad == 0;
			a6_log("A640SMOKE: cs76 rc=%d bad=%u/1024 first=0x%x dw0=0x%08x dwlast=0x%08x ts=0x%08x,0x%08x %s (Stage13 A640 GMEM clear->store resolve 64x64 RGBA8: CCU->gmem 0x7c400000, RB_RESOLVE_OPERATION CLEAR=0xf2 color=0x44332211 gmem_off=0, DRAIN PC_CCU_RESOLVE_TS+WFI, STORE linear RGBA8 sysmem 0x11c10000 pitch=0x100, DRAIN, CCU->sysmem; want every pixel dword 0x44332211)\n",
			    gm_rc, gm_bad, gm_first, gm_dw0, gm_dwlast, gm_ts[0], gm_ts[1],
			    gm_pass ? "PASS" : "FAIL");
			rc = gm_rc;
		}
'''
anchor = '\t\t\trc = ccu2_tog_rc != 0 ? ccu2_tog_rc : ccu2_tri_rc;\n\t\t}\n'
assert src.count(anchor) == 1
src = src.replace(anchor, anchor + block, 1)
open(out_path, 'w', encoding='utf-8').write(src)
print('post0402 bytes', len(src.encode()), hashlib.sha256(src.encode()).hexdigest())

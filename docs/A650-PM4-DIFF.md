# A650 PM4 → A640 迁移差异表（2026-12-30）

参考：`ye3912/NativeMetal-a650-ios16` @ `a62c1f8`（同 Mesa pin `85fda3b3`），与 `src/nativemetal/a640_pm4/`、`bsd/dev/sweet_gpu.c` 当前 A640 smoke 对照；A640 硬件参数取自 Mesa `freedreno_devices.py` / `fd6_gmem_cache.h` 与设备实测。

## 1. A640 与 A650 的关键参数差异（必须先替换）

| 参数 | A650v2（参考仓硬编码） | A640（raphael / SM8150-AC，已核对 Mesa） | 依据 |
|---|---|---|---|
| GMEM 总量 | `0x120000`（1.125 MiB） | `0x100000`（1 MiB） | Mesa `freedreno_devices.py` / `gmem_size` |
| CCU 数量 | 3（`num_ccu=3`） | 2（`num_ccu=2`） | `freedreno_devices.py` |
| sysmem depth CCU | 3×64 KiB = 192 KiB @ `0x0` | 2×64 KiB = 128 KiB @ `0x0` | `fd6_gmem_cache.h` |
| sysmem color CCU | 3×64 KiB @ `0x30000` | 2×64 KiB @ `0x20000` | `fd6_gmem_cache.h` |
| gmem color CCU 比例 | QUARTER，3×16 KiB = 48 KiB @ `0x114000` | QUARTER，2×16 KiB = 32 KiB @ `0xF8000` | `CCUColorCacheFraction::QUARTER` |
| gmem 可用区 | `0x114000`（1,130,496 B） | `0xF8000`（1,015,808 B） | 上式 |
| `RB_CCU_CNTL` sysmem | `0x18000000`（COLOR_OFFSET=0x30000, FULL） | `0x10000000`（COLOR_OFFSET=0x20000, FULL） | 寄存器字段移位 23 |
| `RB_CCU_CNTL` gmem | `0x8a400000`（COLOR_OFFSET=0x114000, QUARTER） | `0x7c400000`（COLOR_OFFSET=0xF8000, QUARTER） | 寄存器字段移位 23 |
| tile 对齐 | W=96（1bpp 为 192）, H=16 | W=32, H=16 | `tile_align_w/h` |
| gmem tile block | `0x3000`（12,288 B） | `0x1000`（8×32×16 = 4096 B，248 blocks） | `gmem_align` |

Stage 12 已把以上 A640 常量、`a640_rb_ccu_cntl()`、`emit_ccu_transition()` 落入 `src/nativemetal/a640_pm4/`，并由主机构造/验证 38 dword 的 `a640_ccu_toggle_ib`（sysmem → gmem → sysmem）；`xnu-406` / `shim-436` 实机 cs74（toggle 后 clear 1024 像素）与 cs75（toggle 后 3D 三角形 center 绿）均 PASS。Stage 13 进一步实现 225-dword GMEM `RB_RESOLVE_OPERATION` CLEAR(`0xf2`)→STORE(`0x0`)：GMEM 相对偏移 0（A640 GMEM base 仍为 `0x100000`），`RB_RESOLVE_SYSTEM_BUFFER_INFO=0x1800`（TILE6_LINEAR/64×64/RGBA8），`PC_CCU_RESOLVE_TS(0x1a)`+`CACHE_FLUSH_TS(0x04)`+WMW+WFI 排空，`xnu-407` / `shim-437` cs76 `bad=0/1024 dw0=dwlast=0x44332211` PASS。

## 2. A650 参考仓组件与 A640 现状对照

| A650 `cpp/pm4-a650/` 组件 | 作用 | 搬入 A640 的方式 | 当前状态 |
|---|---|---|---|
| `gmem_a650.cpp` 的 CCU 切换/clean-before-invalidate | 模式切换、RB_CCU_CNTL、WFI | 已按 A640 常量重写为 `emit_ccu_transition()` | **Stage 12 已实现并上机验证** |
| `gmem_a650.cpp` tile planner / VSC PKT4 / gmem load/store | 离屏 render pass 核心 | 需先实现 A640 `GmemLayout`：单/多附件按 248 blocks、tile_align 32×16、QUARTER CCU；再移植 VSC/load/store | Stage 13 已打通 resolve CLEAR/STORE 基础，tile planner/VSC/load-store 为 Stage 14 候选 |
| `descriptors_a740.cpp` + A650 bindless 修复 | bindless slot 描述符/同步 | A640 现有 `a640_pm4` 只有手写 IB；需对齐标准 slot 映射（0–31 buffers、32–159 textures、160–175 samplers、176–191 constexpr、192–199 FB fetch、256+ arg buffers） | 未开始 |
| A7xx→A6xx 事件翻译（`*_TS` + seqno dummy BO） | 事件同步 | 已确认 A640 用 `CP_EVENT_WRITE` 4-dword TS（如 `0x1d` + 0x11c20100）；`CP_WAIT_MEM_WRITES=18`、`CP_WAIT_FOR_IDLE=38`；Stage 13 resolve 排空用 `PC_CCU_RESOLVE_TS=0x1a` + `CACHE_FLUSH_TS=0x04` + WMW/WFI | 部分落地（CCU + GMEM resolve 路径） |
| `sysmem_3d.cpp` / `IbWriter` 自动分段 | 3D IB 组织 | A640 已有 Turnip 捕获的三角形 IB，但缺通用 emitter；可后接 | 未开始 |
| A650 MSAA / render-to-texture 测试 | 验证 render pass | 待 A640 tile planner + load/store on-chip 路径 | 未开始 |

## 3. 明确不能直接搬的部分

- A740/A650 的 `TILE6_3` 硬编码、`num_ccu=3`、`0x114000` gmem 布局、`tile_align 96×16` / `gmem_align 0x3000` 与 LRZ 限制不能直接用于 A640；必须用上表 A640 参数。
- A650 仓的 iOS 16 arm64 bundle 不能用于 iOS 26 arm64e；ObjC bundle 与 PAC 方案应取上游 `objc/NativeAdrenoMetalV2` + `RustPacBoundary.c` / `tools/rust_arm64e_pac.cpp`。
- 显示继续走“借 ABL 面板 + 低 4GB staging”，不采用上游 UBWC 4.0 direct/companion DPU scanout / 120 Hz pacing。
- 上游暂无 `dispatchThreadsPerTile` 和 implicit tile shader；不要期待它解决 Turnip `NeedsInput(TileAttachments)`。

## 4. ABI v2 / ObjC bundle 参考（尚未实施）

- ABI 规格：`rust/backend-xnu-adreno/src/abi.rs`（`NATIVE_ADRENO_ABI_VERSION=2`，Method 1–21，`SubmitManifestFlex` Method 21，48 B header）。
- 当前 `sweet_gpu` 仍是 v1（Method 16 BOImport 已有，缺 ManifestFlex/fence/queue/priority 完整语义）；接入 ObjC bundle 前需补最小 v2。
- 目标顺序：Stage 13 已打通 GMEM clear→store resolve；Stage 14 = A640 tile planner + VSC PKT4 + GMEM load/store（用 MSAA/render-to-texture smoke 验证），并并行准备最小 ABI v2 补丁；不在正式系统开启 NativeMetal（保持 `a640smoke=1` 诊断门控）。

## Stage 18 实测落点（2026-12-30）

- A640 已在 Stage 18（0407 / xnu-412 / shim-442）用 GMEM render-to-texture 三角形实机验证：sysmem src → GMEM LOAD → `CP_SET_MARKER 0x14/0x16/0x7`（`RM6_BIN_RENDER_START|USES_GMEM` / `RM6_BIN_RESOLVE|USES_GMEM` / `RM6_BIN_RENDER_END`）→ `CP_DRAW_INDX_2` → GMEM STORE → sysmem dst，64×64 RGBA8 `green=882 bg=3214 bad=0/4096 center=0xff00ff00` PASS。
- 已复用的 A650 思路：bin render marker 顺序、`RB_MRT_BASE_GMEM`、full-bin RC3（64×64 raw `0x402`）与 GMEM LOAD/STORE resolve drain；仍保留 A640 参数（`num_ccu=2`、usable `0xF8000`、tile align 32×16、gmem block `0x1000`、`RB_CCU_CNTL` gmem `0x7c400000`/sysmem `0x10000000`）。
- Stage 19（0408 / xnu-413 / shim-443）进一步用 GMEM 4x MSAA render-to-texture 三角形验证：GMEM CLEAR 4x (`RB_RESOLVE_OPERATION=0xf2`, clear color `0xFF000000`) → 4x MSAA draw（`0x80a2/0x80a3/0x8802/0x8803=2`、`0xb300/0xb301=2`、sample pos 0）→ MSAA_FOUR resolve STORE（`RB_RESOLVE_GMEM_BUFFER_INFO=0x10`）→ sysmem dst，64×64 RGBA8。实机 cs90 `green=800 bg=3193 partial=103 gmin=0x3f gmax=0xbf bad=0/4096 center=0xff00ff00 PASS`，证明 A6xx GMEM MSAA resolve 参数与 draw MSAA 状态在 A640 上生效。
- 尚未迁移：`cpp/pm4-a650/` 的 `gmem_a650.cpp` tile planner/VSC PKT4、多 tile/多附件 render pass、A6xx `*_TS` 事件与 seqno dummy BO、bindless base/同步；下一步按 `docs/NATIVEMETAL.md` Stage 20 与 ABI v2 推进。

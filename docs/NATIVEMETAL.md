# NativeMetal A640 实验路线（raphael，SM8150-AC）

> 状态：**实验分支**，不替换原 HotMetal2 生产主线。2026-12-28 已实机打通 Stage 1a / 1b / 1c。
> 硬件：Redmi K20 Pro 尊享版 `raphael`，SM8150-AC，Adreno 640 `chip_id 0x06040001`；iOS 26.5.2 (23F84)，xnu-12377.121.6。

## 路线评估（Stage 0）

NativeMetal 前端（AIR → NIR → IR3）对真实 iOS 26.5.2 metallib 的覆盖良好，但后端仍为 A740/A750 专用（`cpp/pm4-a740`，没有 A640 PM4 编码），内核驱动需要 NativeAdrenoABI v2（当时本地 `/dev/sweet_gpu` 为 v1），iOS 26 ObjC bundle 也尚未适配。因此保持 HotMetal2 生产主线不动，NativeMetal 作为实验分支按 Stage 推进 A640 最小可运行链路。

| 测试对象 | 规模 | A640 前端结果 |
|---|---|---|
| `NRFV1.bundle/default.metallib`（1,686,952 B，md5 `2cb475e3bfd4d8d63466d9329b991094`） | 156 函数 / 130 compute | **130 OK / 0 FAIL**（108 条 fc=0 直接通过，22 条仅以合成零 FC 验证覆盖）；相机被拒的 `adjustEvmPyramidColor`、`mstmsApply` 均 fc=0 通过，使用 `layout_explicit` imageblock |
| `QuartzCore.framework/default.metallib`（6,669,040 B，md5 `457258ee90bf1cfbd31b764b39bdd2fc`） | 189 函数 / 24 compute | **11 OK / 13 FAIL**；11 条为 `variable_blur_*_compute` 等 explicit compute imageblock（NativeMetal Apple4 / WindowServer 路径）；13 条 `tile_*` 为 implicit imageblock tile shader，被 `air_to_nir.cpp:3407-3410` 仅接受 `layout_explicit` 的限制拒绝（与芯片无关） |

结论：A640 前端足以覆盖当前关键真实 compute；NativeMetal GPL 的 `dispatchThreadsPerTile` 明确不支持，V2 以 `supportsFamily:Apple4=YES` + `supportsTileShaders=NO` 让 WindowServer 走 explicit compute 路径。

## Stage 1a：A640 PM4 copy / clear smoke（实机 PASS）

- 源码见 [`src/nativemetal/a640_pm4/`](../src/nativemetal/a640_pm4/)：独立于 A740 emitter 的 A640 最小 PM4 发射器 `a640_pm4.h/.cpp`、主机测试 `test_a640_pm4.cpp`、`gen_kernel_ib.cpp`、`build_and_test.sh`。
- 实现：pkt4/pkt7 parity 头；A640 Turnip r2d 初始化序列取自 `sweet_a6xx.c` `blit_init[]`；`CP_BLIT` copy `op=3`；`CP_BLIT` SOLID_COLOR clear `op=0` + `RB_A2D_CLEAR_COLOR_DW0..3=R,G,B,A`；`validate_ib()` 校验包结构与边界。
- 布局：src@`0x10000000`、dst@`0x10010000`、scratch@`0x10020000`（≥0x1000），64×64 RGBA8，pitch `0x100`；pool base `0x10000000`。
- 主机自测 `./build_and_test.sh` PASS：copy IB 173 dwords/692 B，clear IB 163 dwords/652 B。
- 实机：随 Stage 1b/1c 诊断内核在开机时提交，`log397`/`log398` 中 `copy rc=0 bad=0/16384`、`clear rc=0 bad=0/1024`（BGRA red `ffff0000`）均为 PASS。

## Stage 1b：A640 3D sysmem 常量色三角形（实机 PASS）

- 源码见 [`src/nativemetal/a640_tri/`](../src/nativemetal/a640_tri/)：`gen_a640_tri.c` / `gen_a640_tri.cpp`（Mesa NIR/IR3 VS/FS）、`tri_ib.cpp`（639-dword IB）与 `tri_ib_data.h`。补丁：[`patches/0363-sweet-gpu-a640-tri.patch`](../patches/0363-sweet-gpu-a640-tri.patch)（`saurora37/IOS-26-Hot` `ci/sb16` commit `5e8e986e`）。
- **关键踩坑**：tri IB 把 `PC_CCU_INVALIDATE_DEPTH` 误写成 `0x1a`（实为 `PC_CCU_RESOLVE_TS`，需要 `seqno=true` 的 4-dword `CP_EVENT_WRITE` 写时间戳），但只发了 count=1 的事件；硬件把紧随其后的 8 字节 `0x70460001 0x00000031` 当作 64-bit 时间戳地址写，产生 `smmu fsr 2 far 3170460000`，卡死 CP（log396 `tri rc=-1`、ring `TIMEOUT status 800005 cp_status1 8100430e`）。修正为 `0x18`（invalidate color `0x19` 不变）后通过。
- 验证：CI run 328 SUCCESS → release `xnu-328`（kernel 21,970,368 B，md5 `027b73a3efef5214611ff9fa8ff227bc`）；镜像 `shim-397-a640tri-auto300.img`（md5 `858b203dd41372de76a95e8650b534d3`）实机 `log397.txt`：`copy PASS`、`clear PASS`、`tri rc=0 green=882/4096 other=3214 center=0xff00ff00 PASS`、`GPU ready in 285 ms`，无 TIMEOUT / SMMU fault / GPU hang，SpringBoard、iconservicesagent、cameracaptured 正常启动。

## Stage 1c：A640 3D RGB varying 插值三角形（实机 PASS）

目标：在常量色三角形基础上，打通完整 varying 链路：**VS 输出 COLOR0 → SP_VS_OUTPUT / VPC_DEST linkage → VPC smooth 插值 → FS `bary.f` 采样 → MRT0**。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_vary.c`：用 Mesa NIR/IR3 生成 VS/FS；产出 `a640_vary_meta.h`、`vary_vs.ir3`、`vary_fs.ir3`、`vary_gen_out.txt`。
  - VS 按 `SYSTEM_VALUE_VERTEX_ID` 输出红/绿/蓝三顶点色到 `VARYING_SLOT_COL0`（slot 1，regid `0x09`），`POSITION` regid `0x05`；64 dwords，`constlen=8`，立即数 `{0x3f266666, 0, 0xbf266666, 0}`。
  - FS 使用 `nir_load_barycentric_pixel` + `nir_load_interpolated_input` 生成 `(rpt3)bary.f`，输出 DATA0 regid `0x02`；32 dwords，`constlen=0`，`double_threadsize=1`（THREAD128）。
- `src/nativemetal/a640_tri/vary_ib.cpp`：生成 643-dword `vary.ib` 并导出 `vary_ib_data.h`；按 Turnip linkage 配置 VPC：loc0=COLOR0（4 分量）、loc4=POSITION、stride_in_vpc=8。
- 关键寄存器配置（与 Turnip 对齐）：

| 寄存器 | 值 |
|---|---|
| `SP_VS_OUTPUT_CNTL` | `out=2` |
| `SP_VS_OUTPUT_REG0` | `0x0f050f09`（低 16 位 color regid `0x09` compmask `0xf`，高 16 位 pos regid `0x05` compmask `0xf`） |
| `SP_VS_VPC_DEST_REG0` | `0x00000400`（color loc 0，pos loc 4） |
| `VPC_VS_CNTL` | `0x00ff0408`（stride 8，positionloc 4） |
| `PC_VS_CNTL` | `0x8` |
| `SP_VS_CNTL_0` | `0x00100200` |
| `VPC_PS_CNTL` | `0xff01ff04`（numnonposvar=4，varying=1，primidloc/viewidloc=0xff） |
| `SP_PS_CNTL_0` | `0x81500100` |
| `SP_PS_WAVE_CNTL` | `3`（`varyings=1`） |
| `SP_REG_PROG_ID_1` | `0xfcfcfc00`（ij_persp_pixel=r0.x=0） |
| `GRAS_CL_INTERP_CNTL` | `1` |
| `RB_INTERP_CNTL` | `0x401` |
| `VPC_VARYING_INTERP_MODE[0]` / `REPLACE_MODE[0]` | `0` / `0` |
| `VPC_VARYING_LM_TRANSFER_CNTL[0..3]` | `0xfffffff0 / 0xffffffff / 0xffffffff / 0xffffffff` |

- IB 与池内布局：RT `0x1C10000`、SCR `0x1C20000`、IB `0x1C30000`、VS `0x1C50000`、FS `0x1C58000`，pool base `0x10000000`。
- 内核补丁：[`patches/0364-sweet-gpu-a640-vary.patch`](../patches/0364-sweet-gpu-a640-vary.patch)（12,958 B，sha256 `986a814ebcaa2e02311bfecb9ffa34b533bacfdcf337698d7ba769210be9b5a8`）；合入 `a640_vary_ib[]`、`a640_vary_vs_bin[]`、`a640_vary_fs_bin[]` 与开机自检。上游 `saurora37/IOS-26-Hot` `ci/sb16` commit `bd38a229afc7daff98cd1e471a67126799621a34`（0363+0364 顺序 apply，本地与 `final_sweet_gpu.c` `cmp` 一致）。

### 测试判据踩坑（重要）

初版判据把视口中心 `(32,32)` 当成质心，错误期望灰色 `0xff555555`。实际上 64×64 视口三角形底边 y=11.2、顶点 y=52.8，像素 y=32 正好处于高度中点，透视重心权重为 `0.25 / 0.25 / 0.5`，所以排序后的通道应为一个约 `0x80`、两个约 `0x40`（与 Y 翻转和 R/B 通道交换无关）。

修正后的判据：排序通道 `lo/mid ∈ [0x30,0x50]`、`hi ∈ [0x68,0x98]`、`hi-mid ≥ 30`、`mid-lo ≤ 12`、alpha=0xff；同时要求 `alpha=ff` 像素数 400..1400，且 R/G/B 主导像素各 ≥60。

### CI 与刷机

- GitHub 托管 `macos-26-intel` runner 曾出现排队 5–15 分钟无法分配（`The job was not acquired by Runner of type hosted`）以及拿到 runner 后中途失联（run 333 在 Build 约 50 分钟后 `The hosted runner lost communication with the server`，无 release）；重试后 run 334 SUCCESS，产出 release `xnu-334`，`kernel.development.sweet` 21,970,464 B，md5 `d2e29d9a0e25fac46a9c766204e41440`，markers `A640SMOKE=4` / `a640smoke=1`。这类 runner 故障不要误判成补丁编译错误。
- 镜像：基模板 `shim-392-sweetshot.img`（md5 `2993939809785fda51e7f066551bf0a0`）；诊断版 `shim-398-a640vary-auto300.img` 75,698,176 B，md5 `dfadc69e11d5e4c98c502ae653a9127d`（cmdline `a640smoke=1 flamereboot=300`）；生产/常规版 `shim-398-a640vary.img` md5 `39df12dadd83fa3bcf5ab3c4f05f643f`。
- 刷机流程：`fastboot flash boot` 成功，重启后 `flamereboot=300` 看门狗超时自动回落 fastboot，watcher 自动 `fastboot boot rec-12.img` 进入 TWRP 并拉取 ring/log/HFS。**注意**：不要在设备可能进入 fastboot 且 watcher 已 armed 时刷机——watcher 会抢先 `fastboot boot rec-12.img` 导致 `fastboot flash boot` 报 `AdbWriteEndpointSync failed (22)`；应先停 watcher，刷完 `fastboot reboot` 后再启动 watcher。

### 实机结果（`log398.txt`）

日志 308,794 chars，运行到 357.080 s：

```text
A640SMOKE: copy rc=0 bad=0/16384 first=0xffffffff dw0=0xff2040f0 PASS
A640SMOKE: clear rc=0 bad=0/1024 first=0xffffffff dw0=0xffff0000 dw1=0xffff0000 PASS (want BGRA red ffff0000)
A640SMOKE: tri rc=0 green=882/4096 other=3214 center=0xff00ff00 first=0x0 dw0=0xa5a5a5a5 PASS
A640SMOKE: vary rc=0 rendered=882 rgb_dom=229/229/228 gray=6 center=0xff83413b dw0=0xa5a5a5a5 PASS
SWEET GPU: bring-up done, GPU ready in 284 ms (pool 0x108400000)
```

中心值 `0xff83413b` 小端字节为 `[0x3b, 0x41, 0x83, 0xff]`，通道排序约 `0x3b/0x41/0x83`，符合 `0.25/0.25/0.5` 重心混合，alpha=0xff。全程无 `TIMEOUT` / `smmu fsr` / `GPU hang`；SpringBoard、iconservicesagent、cameracaptured 正常启动。

产物（本地测试机）：`log398.txt`、`ring398.bin`（4,198,498 B）、`dump_slots_398.bin`（426,079 B）、`slot0_398.png`、`fetched/auto398_summary.txt`、`fetched/auto398_done.txt`。

## 当前结论与下一步

- Stage 1a/1b/1c 已依次实机验证 A640 2D copy/clear、3D 常量色三角形、3D RGB varying 插值三角形；NativeMetal A640 最小 3D 链路打通。
- 下一步（Stage 1d）：纹理采样 / UBO 或 compute 小项，随后再评估 NativeAdrenoABI v1→v2 与 iOS 26 ObjC bundle 适配。
- 原 HotMetal2 生产主线不变；NativeMetal 不进入生产镜像，仅通过 boot-arg `a640smoke=1` 门控诊断内容。
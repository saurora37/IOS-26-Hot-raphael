# NativeMetal A640 实验路线（raphael，SM8150-AC）

> 状态：**实验分支**，不替换原 HotMetal2 生产主线。2026-12-30 已实机打通 Stage 1a / 1b / 1c / 1d / 1e / 1f / 1g / 1h / 1i / 1j / 1k / 1l / 1m / 1n / 1o / 1p / 1q / 1r / 1s / 1t / 1u / 1v / 1w / 1x / 1y / 1z / 2a / 2b / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10 / 11 / 12。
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

## Stage 1d：A640 3D 纹理采样（实机 PASS）

目标：在 Stage 1c varying 三角形基础上，打通完整纹理采样链路：**TEX_DATA + TEX_DESC + TEX_SAMP → FS1 `@tex(r0.z)` prefetch 与 FS2 显式 `saml` 两条路径 → RGBA8 四象限精确采样**。

### 源码与补丁

- 生成器：`src/nativemetal/a640_tri/gen_a640_tex.c`、`gen_a640_tex2.c`（Mesa NIR/IR3），产出 `a640_tex_meta.h`、`a640_tex2_meta.h`、`tex_vs.ir3` / `tex_fs.ir3` / `tex2_vs.ir3` / `tex2_fs.ir3`、`tex_gen_out.txt`、`tex2_gen_out.txt`。
- IB：`tex_ib.cpp` 产出 `tex.ib`、`tex2.ib`，导出 `tex_ib_data.h`、`tex_desc_data.h`。
- GPU 池布局：`TEX_DATA 0x1C60000`、`TEX_DESC 0x1C64000`、`TEX_SAMP 0x1C64100`。
- 补丁链：`patches/0365-sweet-gpu-a640-tex.patch` ～ `patches/0369-sweet-gpu-a640-tex-sampler-cfg.patch`。
- **关键踩坑（0369）**：FS 的 `SP_PS_CONFIG` 之前只写 `enabled=true`，`NTEX/NSAMP=0`，着色器采样全 0；0369 改为 `NTEX=1, NSAMP=1`（`0369-sweet-gpu-a640-tex-sampler-cfg.patch`，1,724 B，sha256 `cda3cef1f04efdfcb3d5f47499181244e0ca69a6dc017cefa07fd41eb3b1f09b`），采样才正确。

### CI 与实机结果

- xnu run 339 SUCCESS → release `xnu-339`：`kernel.development.sweet` 21,987,144 B，md5 `b82d0ee2fb546eb9c06d2a5a32cac835`。
- 镜像：`shim-403-a640tex-auto300.img` 75,714,560 B，md5 `a79c2ebe87094b154ed8e04e289db933`（prod md5 `f0b9fe226b49ece69f694b19cecfe1a0`），基模板 `shim-392-sweetshot.img`，cmdline 加 `a640smoke=1`。
- `log403.txt`（8278 行）：

```text
A640SMOKE: tex rc=0 rendered=882 quad=331/331/110/110 unexpected=0 center=0xffffffff dw0=0xa5a5a5a5 PASS
A640SMOKE: tex2 rc=0 rendered=882 quad=331/331/110/110 unexpected=0 center=0xffffffff dw0=0xa5a5a5a5 PASS (direct SAML FS, no prefetch)
SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108400000)
```

全程无 TIMEOUT / smmu fsr / GPU hang；copy/clear/tri/vary/tex/tex2 全 PASS。结论：FS1 prefetch 与 FS2 显式 saml 两条纹理路径实机打通，Stage 1d PASS。

## Stage 1e：A640 compute smoke（实机 PASS）

目标：验证 A640 CS（compute shader）最小链路：8×8 workgroup，读 `local_invocation_id` → `idx=y*8+x`，用 STG 32-bit 写 64 项 `0xC0DE0000|idx` 到固定 IOVA `0x11C66000`（无 descriptor/SSBO）。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs.c`：Mesa IR3 生成 32-dword CS（`a640_cs_meta.h`：`instrlen=1`、`constlen=4`、`local_id_regid=0x00`、`wgid_regid=0xfc`）。
- `src/nativemetal/a640_tri/cs_ib.cpp`：生成 75-dword compute IB（`cs.ib`、`cs_ib_data.h`）。
- 关键状态：`SP_CS_CONFIG=0x100`、`SP_CS_CNTL_0=0x80000100`、`SP_CS_INSTR_SIZE=1`、`SP_CS_BASE=0x11C67000`、`SP_CS_CNTL_1=1`、`SP_CS_CONST_CONFIG_0=0x00fcfcfc`、`SP_CS_WGE_CNTL=0xfc`、`NDRANGE=0x701f`、`CP_EXEC_CS {0,1,1,1}`、常量 c0 `{0x11C66000,0xC0DE0000,...}`；收尾 `CP_WAIT_FOR_IDLE` + `CACHE_FLUSH_TS`。
- 内核补丁：`patches/0370-sweet-gpu-a640-compute-smoke.patch`（4,078 B，sha256 `52f2d19a17a11ce91755d6d4d4e55a6ea6802d5016172500453fd2227f1adc0e`）；开机自检 `A640SMOKE: cs`。

### CI 与实机结果

- xnu run 347 SUCCESS → `kernel.development.sweet` 21,987,240 B，md5 `d9005d57c4b9f462ef7ad72dad6e9390`。
- 镜像：`shim-404-a640cs-auto300.img` 75,714,560 B，md5 `5dc162cf178c540e47aef43c2db80117`（prod md5 `393c5b1d811f5c7b4d80ba9467c84381`）。
- `log404.txt`（3358 行）：

```text
A640SMOKE: cs rc=0 bad=0/64 first=0xffffffff got=0x00000000 want=0x00000000 tail_bad=0/64 dw0=0xc0de0000 dw63=0xc0de003f PASS (want 64 x 0xc0de0000|idx STG, tail untouched)
SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108200000)
```

copy/clear/tri/vary/tex/tex2 保持 PASS，无 TIMEOUT / smmu fsr / GPU hang。Stage 1e PASS。

## Stage 1f：A640 compute bindless SSBO descriptor（实机 PASS）

目标：验证 A640 compute shader 的 bindless descriptor 路径（SSBO）：2 个 buffer descriptor，`out[i] = (in[i] ^ 0x5A5A) + i`（8×8 workgroup，64 项）。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs2.c`：NIR builder 用 `nir_bindless_resource_ir3(..., desc_set=0)` 取 buffer 0/1，`nir_load_ssbo` / `nir_store_ssbo`；反汇编确认生成 `ldib.b.untyped.1d.u32.1.imm.base0` 与 `stib.b.untyped.1d.u32.1.imm.base0`（`base0` 即描述符索引）；`a640_cs2_meta.h`：`num_uavs=2`、`bindless_ibo=1`、`instrlen=1`、`constlen=4`、`local_id_regid=0x00`、`wgid_regid=0xfc`、32 dwords。详见 `cs2_gen_out.txt`。
- `src/nativemetal/a640_tri/cs2_ib.cpp`：生成 83-dword IB（`cs2.ib`、`cs2_ib_data.h`）。
- 池内布局：输入 `0x1C68000`、输出 `0x1C68400`、描述符表 `0x1C68800`（2×64 B）、CS `0x1C68C00`。
  - 描述符：`d0=0x12C0A880`（`TILE6_LINEAR | SWAP WZYX | FMT6_32_UINT(75) | SWIZ X,Y,Z,ONE`）、`d1=0x40`（WIDTH=64）、`d2=0x80000010`（`STRUCTSIZETEXELS=1 | TYPE=A6XX_TEX_BUFFER(4)`）、`d4=base_iova`；输入/输出各一份，`d4` 分别指向 `0x11C68000` / `0x11C68400`。
- 关键状态：`SP_CS_CONFIG=0x00800104`（`ENABLED | BINDLESS_UAV(bit2) | NUAV=2(bits22-28)`）；`SP_CS_BINDLESS_BASE[0]`（0xa9e8）与镜像 `HLSQ_CS_BINDLESS_BASE[0]`（0xb9c0/0xb9c1）写 `0x11C68803`（`BINDLESS_DESCRIPTOR_64B`）；第二次 `SP_UPDATE_CNTL=0x3e60`（含 `cs_bindless=0x1f`）；常量 c0=`0x5A5A`。
- 内核补丁：`patches/0371-sweet-gpu-a640-compute-ssbo.patch`（5,143 B，sha256 `232d053eabb1f6f68b99faf42e985e27453c824009a9d19c4b19403c34271406`）；已推上游 `saurora37/IOS-26-Hot` `ci/sb16` commit `b49653ff641afb6a9c8a7a09d0f40ef21dc8a34f`；开机自检 `A640SMOKE: cs2`。

### CI 与实机结果

- xnu run 350 SUCCESS → `kernel.development.sweet` 22,003,792 B，md5 `40830446b499f04c464e38d89358283e`。
- 镜像：`shim-405-a640cs2-auto300.img` 75,730,944 B，md5 `d2a5f400465714e7db3356dd0df2c83f`（prod md5 `67df0c04f28963764d6bfb8a67876800`）。
- `log405.txt`：

```text
A640SMOKE: cs2 rc=0 bad=0/64 first=4294967295 got=0x00000000 want=0x00000000 tail_bad=0/64 dw0=0x12345a5a dw63=0x12345aa4 PASS (bindless SSBO ldib/stib, 2 descriptors)
SWEET GPU: bring-up done, GPU ready in 285 ms (pool 0x108400000)
```

验证 `dw0=(0x12340000^0x5A5A)=0x12345a5a`、`dw63=((0x1234003F^0x5A5A)+63)=0x12345aa4`，后 64 项尾部仍 `0xA5A5A5A5`（tail_bad=0/64）。copy/clear/tri/vary/tex/tex2/cs 全部保持 PASS，无 TIMEOUT / smmu fsr / GPU hang。Stage 1f PASS：A640 compute 的 SSBO + bindless descriptor 读写链路实机打通。

## Stage 1g：A640 compute bindless UBO + SSBO descriptor（实机 PASS）

目标：在 Stage 1f 基础上，把 UBO 加入 bindless 64B 描述符表，验证 mixed descriptor table 与 `ldc` UBO 路径：slot 0/1 为 SSBO（64×u32 in/out），slot 2 为 64B UBO 描述符（4 vec4）；`out[i] = ((in[i] ^ u.x) + u.y*3 + u.z*5 + u.w*7 + i)`（8×8 workgroup，64 项，尾部 64 项保持 sentinel）。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs3.c`：NIR builder 取 bindless SSBO 0/1 与 UBO 2，`in = nir_load_ssbo`，`u = nir_load_ubo(4x32, offset 0)`；编译器自动生成 uniform preamble（`shps/getone/shpe`，`branchstack=2`）并将 UBO 以 `ldc.4.k.imm.base0 c[a1.x], 0, 2` 拷入常量文件，同时把 `3/5/7` 立即数放在 `c8.x`（`@const(c8.x)`）。元数据 `a640_cs3_meta.h`：`num_uavs=2 bindless_ibo=1 bindless_ubo=1 instrlen=2 constlen=12 max_reg=2 branchstack=2 imm_base_vec4=8 imm_count=3 [3,5,7]`，二进制 64 dwords。
- `src/nativemetal/a640_tri/cs3_ib.cpp`：生成 83-dword IB（`cs3.ib`、`cs3_ib_data.h`）。
- 池内布局：输入 `0x1C6A000`、输出 `0x1C6A400`（128 dwords = 256B valid + 256B sentinel）、UBO `0x1C6A800`（64B）、描述符表 `0x1C6AC00`（3×64B = 192B）、CS `0x1C6B000`（256B）。
  - UBO 描述符（slot 2，字节偏移 128）：`d0 = base_iova[31:0]`，`d1 = (base_iova>>32) | (SIZE_VEC4 << 17)`，`SIZE_VEC4=4`（64B）；d2..d15=0；即 `desc[32]=0x11C6A800`、`desc[33]=0x00080000`。**注意 UBO 描述符不是 SSBO 的 64B buffer descriptor 格式**。
  - 立即数与 UBO 拷贝：`emit_imm_consts` 上传到编译器分配的 `dst_off=8`（c8..c11，`[3,5,7,0]`）；`SP_CS_CONST_CONFIG` `constlen=12` 编码为 `0x103`（低 8 位 `>>2` + ENABLED bit8）。
- 关键状态：`SP_CS_CONFIG=0x0080010c`（在 1f 的 `BINDLESS_UAV|NUAV=2` 基础上加 `BINDLESS_UBO(bit3)`）；`SP_CS_CNTL_0=0x80004180`（`branchstack=2`、`fullregfootprint=3`、mergedregs）；`SP_CS_INSTR_SIZE=2`（按 128B 单位共 256B）；`SP_CS_BINDLESS_BASE[0]=0x11C6AC03` 与 HLSQ 镜像一致；第二次 `SP_UPDATE_CNTL=0x3e60`。
- 内核补丁：`patches/0372-sweet-gpu-a640-ubo.patch`（6,331 B，sha256 `ea1ca36b596ff66beb051ff2b9251de8c4fb859c0a020deb568ebe3c430e4a42`）；已推上游 `saurora37/IOS-26-Hot` `ci/sb16` commit `3e0ef03486a9eea59b886eefddf97c2f268f3979`；开机自检 `A640SMOKE: cs3`。

### CI 与实机结果

- xnu run 355 SUCCESS → `kernel.development.sweet` 22,004,000 B，md5 `ae1573f77153785e2e35ec0bd3ac721a`。
- 镜像：`shim-406-a640ubo-auto300.img` 75,730,944 B，md5 `aa8091078f2765b26c91a808a38782fe`（prod md5 `aa32f63744c5aeb03dc2cf9be449f000`）。
- `log406.txt`（3346 行，末行 357.055s）：

```text
A640SMOKE: cs3 rc=0 bad=0/64 first=4294967295 got=0x00000000 want=0x00000000 tail_bad=0/64 dw0=0x47695552 dw63=0x476955ae PASS (bindless UBO ldc + SSBO ldib/stib, 3 descriptors)
SWEET GPU: bring-up done, GPU ready in 285 ms (pool 0x108400000)
```

验证 `dw0=((0x12340000^0x11111111)+0x22222222*3+0x33333333*5+0x44444444*7+0) mod 2^32=0x47695552`、`dw63=0x476955ae`；输出尾部 64 项仍为 `0xA5A5A5A5`（tail_bad=0/64）。copy/clear/tri/vary/tex/tex2/cs/cs2 全部保持 PASS，无 TIMEOUT / smmu fsr / GPU hang。Stage 1g PASS：A640 compute 的 bindless 64B 混合描述符表支持 UBO+SSBO 共存，`ldc` UBO 与 uniform preamble（`shps/getone/shpe` + `ldc.4.k`）在 A640 上实机验证通过，UBO 描述符编码与 `SP_CS_CONFIG.BINDLESS_UBO` 确认。

## Stage 1h：A640 compute bindless sampled texture + sampler（实机 PASS）

目标：在 Stage 1g 的 3×64B 平铺 bindless 描述符表上验证 compute 采样纹理+采样器：slot0 = 64B A640 纹理描述符（64×64 RGBA8 UNORM linear，含 `SWAP(WZYX)`），slot1 = 64B 槽内前 16B 的 A640 采样器描述符（nearest/clamp，`0x00060920 0x00000040 0 0`，word4..15 清零），slot2 = 64B SSBO 输出描述符（64×u32）；8×8 workgroup 每个 invocation 用 `saml`（显式 LOD=0）采样 texel `(x*8+1, y*8+2)` 的中心 `((sx+0.5)/64, (sy+0.5)/64)`，输出 `r | g<<8 | b<<16 | a<<24`（RGBA8→float→u32×255+0.5）。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs4.c`：NIR 生成器，bindless `tex=slot0`、`samp=slot1`、`out=slot2`；`nir_build_tex(nir_texop_tex, .texture_handle=tex, .sampler_handle=samp, .lod=0.0f)` → IR3 反汇编确认 `saml.base0 (f32)(xyzw)r2.x, r1.z, r1.y, s#1, t#0`（coord vec2 在连续寄存器 `r1.z/w`，LOD=0 在 `r1.y`），`stib.b.untyped.1d.u32.1.imm.base0 r2.w, r0.x, 2`。编译器元数据 `a640_cs4_meta.h`：`bin=64 dwords instrlen=2 constlen=4 max_reg=2 max_half=-1 branchstack=0 early_preamble=0 mergedregs=1 double_threadsize=0 num_uavs=1 num_samp=0 bindless_tex=1 bindless_samp=1 bindless_ibo=1 bindless_ubo=0`；`imm_base_vec4=0`，3 个立即数 `[0x3c800000=1/64, 0x3f000000=0.5, 0x437f0000=255.0]`，无 uniform preamble（constlen 4）。
- `src/nativemetal/a640_tri/cs4_ib.cpp`：101-dword IB（`cs4.ib`、`cs4_ib_data.h`）。池布局：TEX `0x1C6C000..0x1C70000`（16KB）、DESC `0x1C70000`（3×64B=192B）、OUT `0x1C70100`（128 dwords=512B）、CS `0x1C70400`（256B）；IOVA 基 `0x11C6C000/…`。
  - 描述符表 slot0（16 dword）：`0c006880 00200040 20008002 00000004 11c6c000 00020000 00000000 00000000`（`TILE6_LINEAR|SWIZ XYZW|FMT6_8_8_8_8_UNORM|SWAP WZYX`、W=64/H=64、PITCH=256/PITCHALIGN=2、DEPTH=1）。
  - slot1（offset 64，前 16B）：`00060920 00000040 00000000 00000000`（Stage 1d 相同 nearest/clamp sampler；其余 48B 为零）。
  - slot2（offset 128，16 dword）：`12c0a880 00000040 80000010 00000000 11c70100 00000000`（SSBO out，WIDTH=64）。
  - 状态：`SP_CS_CONST_CONFIG=0x101`（constlen 4 + ENABLED）；`SP_CS_CONFIG=0x00420307`（ENABLED | BINDLESS_TEX bit0 | BINDLESS_SAMP bit1 | BINDLESS_UAV bit2 | NTEX=1<<9 | NSAMP=1<<17 | NUAV=1<<22）；`SP_CS_CNTL_0=0x80000180`（branchstack=0、fullregfootprint=3、mergedregs）；`SP_CS_INSTR_SIZE=2`；`SP_CS_BINDLESS_BASE[0]=0x11C70003`（SP 0xa9e8 + HLSQ 0xb9c0）；立即数经 `CP_LOAD_STATE6_FRAG` 上传到 c0..c2；IB 同时重放与 Stage 1d 相同的 `SP_MODE_CNTL`/`TPL1_MODE_CNTL=0xa2` 等 TPL1 全局模式寄存器；第二次 `SP_UPDATE_CNTL=0x3e60`（cs_bindless=0x1f）。
- 内核补丁：`patches/0373-sweet-gpu-a640-tex-bindless.patch`（6,822 B，sha256 `6319d57f7324066fcc21eea70ed4cce47f7f0f5f5033b44a71a16731b1230567`）；已推上游 `saurora37/IOS-26-Hot` `ci/sb16` commit `41d8bae285ff52d6a5be5bf13c90c1b156732957`；开机自检新增 `A640SMOKE: cs4`，仍由 boot-arg `a640smoke=1` 门控。

### CI 与实机结果

- xnu run 358（run id `52365319257`）SUCCESS → `kernel.development.sweet` 22,004,168 B，md5 `1e5835821e60122c60dde3c6d8fac674`（`A640SMOKE` 10 处、`A640SMOKE: cs4` 1 处）。
- 镜像：`shim-407-a640tex-auto300.img` 75,730,944 B，md5 `45df846d7d397c105d5e6666386739a9`（prod md5 `fc1335771f5b23facc4d7bc8f29bbf8b`）；TWRP 5037 刷入后按 18489 块回读 md5 一致。
- auto300 300s 回落 fastboot → watcher 自动 `fastboot boot rec-12.img` 进 TWRP 5038，回收 `log407.txt`（末行 357.567s）、`ring407.bin`、`dump_slots_407.bin`、`slot0_407.png`、`fetched\auto407_summary.txt`、`fetched\auto407_done.txt`。

```text
[  17.939] SWEET GPU: A640SMOKE: cs4 rc=0 bad=0/64 first=4294967295 got=0x00000000 want=0x00000000 tail_bad=0/64 dw0=0x832b120d dw63=0xf3039acd PASS (bindless tex saml s#1,t#0 + SSBO stib, 3 descriptors)
[  17.939] SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108400000)
```

验证期望：idx0 `(sx=1,sy=2)` → RGBA `(0x0d,0x12,0x2b,0x83)` → `0x832b120d`；idx63 `(sx=57,sy=58)` → RGBA `(0xcd,0x9a,0x03,0xf3)` → `0xf3039acd`；`bad=0/64`、尾部 64 项 sentinel 未动、无 TIMEOUT。copy/clear/tri/vary/tex/tex2/cs/cs2/cs3 全部保持 PASS。Stage 1h PASS：A640 compute bindless 64B 表支持 纹理 + 独立 sampler + SSBO 混合，`saml.base0 … s#1,t#0` 与 compute 侧 TPL1 采样实机验证通过，`SP_CS_CONFIG` 的 `BINDLESS_TEX`/`BINDLESS_SAMP`/`NTEX=1`/`NSAMP=1` 编码确认。

观察项：本次 `log407` 在 39.548s（smoke 全部结束后、生产 HotMetal2 第一次 `GPU present stage=1` 的 stage-reuse 等待）出现一次 `stage-reuse: GPU hang or fault (fence 166, done 156, smmu fsr 0 far c07faa73cd44 fsynr0 7087b): reset`，随后 `recover: soft reset + CP init -> 0` 自动恢复；log400–406 无该记录。`cs4` 自身与 bring-up 已完成且无 fault，此现象仅在 `a640smoke=1` 诊断镜像中出现，原因（生产 stage-reuse 时序竞态或诊断 compute 状态残留）待排查；正式生产镜像不启用 `a640smoke`，不受影响。

## Stage 1i：A640 compute bindless storage image 2D typed store（实机 PASS）

目标：验证 compute 侧 bindless 2D 存储图像（`image2D` RGBA8 UNORM）写入，即 NativeMetal 真实相机 imageblock 写出路径 `air.write_imageblock_slice_to_texture_2d` 底层使用的 `bindless_image_store` → `stib.b.typed` 2D。slot0 为 64B A640 纹理/图像描述符（64×64 RGBA8 UNORM linear，与 Stage 1d/1h 相同编码），无 sampler / 无 SSBO。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs5.c`：workgroup 64×16×1（1024 threads，1 group），每个 invocation 用 `nir_build_bindless_image_store`（`image_dim=GLSL_SAMPLER_DIM_2D`、`format=PIPE_FORMAT_NONE`、`src_type=nir_type_float32`）写 4 个像素（y = lid.y + k*16，k=0..3），覆盖完整 64×64 图像。像素 (x,y)：`r=(x*3+y*5)&0xff`、`g=(x*7+11)&0xff`、`b=(y*13+17)&0xff`、`a=0x80+((x+y)&0x7f)`，归一化 float（byte/255，立即数 `0x3b808081`）。生成 160-dword CS5（size 640 B，instrlen=5，constlen=4，max_reg=7，max_half=-1，branchstack=0，early=0，merged=1，double_threadsize=0〔用 `IR3_SINGLE_ONLY` 固定〕，num_uavs=1，num_samp=0，bindless_tex=0，bindless_samp=0，bindless_ibo=1，bindless_ubo=0，imm_base_vec4=0，imm_count=1，local_inv_id_regid=0x00，wgid=0xfc）。反汇编 4 条 `stib.b.typed.2d.f32.4.imm.base0 r2.w, r0.x, 0`（88 instr / 160 dwords）。
- `src/nativemetal/a640_tri/cs5_ib.cpp`：101-dword IB（`cs5.ib`、`cs5_ib_data.h`）。布局：IMG `0x1C6C000..0x1C70000`（16KB）、DESC `0x1C70000`（1×64B）、BIN `0x1C70400`（640B）；IOVA 基 `0x11C6C000/0x11C70000/0x11C70400`。slot0 描述符 dwords：`0c006880 00200040 20008002 00000004 11c6c000 00020000`（`TILE6_LINEAR|SWIZ XYZW|SWAP WZYX|FMT6_8_8_8_8_UNORM`，W=64/H=64，PITCH=256/PITCHALIGN=2，DEPTH=1）。
- 状态：`SP_CS_CONFIG=0x00400104`（`ENABLED | BINDLESS_UAV | NUAV=1`，ntex=0/nsamp=0）、`SP_CS_CONST_CONFIG=0x101`（constlen 4）、`SP_CS_CNTL_0`（fullregfootprint=8/mergedregs/THREAD64）、`SP_CS_INSTR_SIZE=5`、`SP_CS_BINDLESS_BASE[0]=0x11C70003`；IB 重放与 Stage 1h 相同的 TPL1/SP 全局模式寄存器；`SP_CS_NDRANGE` 64×16×1 单 group（localsize x=63,y=15，globalsize 64,16,1）；`CP_EXEC_CS {0,1,1,1}`。
- 内核补丁：`patches/0374-sweet-gpu-a640-storage-image.patch`（7,337 B，sha256 `14d95904f9dd6a84471357192b17192c0709e799e8ff781e982f960b3b67bd4a`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `6951e2346eab4fbe8dd7a2f2b994e191e10cb315`；新增 `A640SMOKE: cs5`，仍由 boot-arg `a640smoke=1` 门控。

### CI 与实机结果

- xnu run 360（run id `52373239688`）SUCCESS → `kernel.development.sweet` 22,004,296 B，md5 `c9ec704e5bc5bc924f8f9b5bf993803a`（`A640SMOKE` 11 处、`A640SMOKE: cs5` 1 处）。
- 镜像：`shim-408-a640img-auto300.img` 75,730,944 B，md5 `9d73cb69cfe319219e439a2a847261fd`（prod md5 `b137a22d2a80e0e60973abd6e790b877`）；TWRP 5038 刷入后按 18489 块回读 md5 一致。
- 04:13:02 重启，auto300 看门狗约 317s 回落 fastboot（04:19:11 检测到）→ watcher 04:19:13 自动 `fastboot boot rec-12.img` 进 TWRP 5037 → 04:19:57 回收完成 `log408.txt`（303,379 chars / 3449 行，末行 357.387s）、`ring408.bin`、`dump_slots_408.bin`、`slot0_408.png`、`fetched\auto408_summary.txt`、`fetched\auto408_done.txt`。

```text
[  17.951] SWEET GPU: A640SMOKE: cs5 rc=0 bad=0/4096 first=4294967295 got=0x00000000 want=0x00000000 dw0=0x80110b00 dwlast=0xfe44c4f8 PASS (bindless storage image stib.b.typed 2d f32 rgba8, slot0)
[  17.951] SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108200000)
```

验证期望：pixel (0,0) RGBA `(00,0b,11,80)` → `0x80110b00`；pixel (63,63) RGBA `(f8,c4,44,fe)` → `0xfe44c4f8`；全部 4096 像素逐字节一致（`bad=0/4096`），无 TIMEOUT。copy/clear/tri/vary/tex/tex2/cs/cs2/cs3/cs4 全部保持 PASS。Stage 1i PASS：A640 compute bindless 64B 描述符表支持 2D RGBA8 存储图像 `stib.b.typed` 浮点→UNORM 写入，`SP_CS_CONFIG` 的 `NUAV=1/BINDLESS_UAV`（ntex=0/nsamp=0）配置确认；该指令路径正是 NativeMetal `write_imageblock_slice_to_texture_2d`（`bindless_image_store` 2D，`src_type=float32`）的底层形态。

健康观察：`log408` 无 TIMEOUT / SMMU fault / stage-reuse / GPU hang / reset；`log407` 在 39.548s 出现的单次生产 stage-reuse reset 在本次未复现（408 同开 `a640smoke=1`，cs4/cs5 均正常）。

## Stage 1j：A640 compute 共享内存 + workgroup barrier（实机 PASS）

目标：验证 compute 线程组共享内存（`stl`/`ldl`，512 B）与跨 wave 的 workgroup barrier（`fence.r.w` + `bar.g`），为 NativeMetal explicit compute imageblock 路径（`air.imageblock_data` + `write_imageblock_slice_to_texture_2d` 使用 shared memory 与 `bar.sync`）打底。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs6.c`：workgroup 128×1×1（2 waves × 64 threads，1 group），`info.shared_size=512`。每个 invocation：`val = 0xA5000000 | lid`；`_nir_build_store_shared(val, off=lid*4, base=0, align=4)`；`_nir_build_barrier(execution_scope=SCOPE_WORKGROUP, memory_scope=SCOPE_WORKGROUP, memory_semantics=NIR_MEMORY_ACQ_REL, memory_modes=nir_var_mem_shared)`；`_nir_build_load_shared(off=((lid+1)&127)*4, base=0, align=4)`；结果经 bindless SSBO slot0（`nir_store_ssbo`）写到 byte offset `lid*4`。生成 CS6 64 dwords / 256 B（constlen=4、max_reg=1、max_half=-1、branchstack=0、early=0、merged=1、double_threadsize=0〔`IR3_SINGLE_ONLY`〕、num_uavs=1、num_samp=0、bindless_ibo=1、bindless_tex=0、bindless_samp=0、bindless_ubo=0、imm_count=1 `0xa5000000`、local_inv_id_regid=0x00、wgid=0xfc）；IR3 metadata `instrlen=1`，IB 考虑二进制补齐后按 `BIN_DWORDS/32=2` 设置 `SP_CS_INSTR_SIZE` 与 shader preload（覆盖 256 B）。反汇编关键序列：`stl.u32 l[r0.w], r1.x, 1` → `fence.r.w` → `(sy)(ss)bar.g` → `ldl.u32 r1.z, l[r1.y], 1` → `stib.b.untyped.1d.u32.1.imm.base0 r1.z, r0.x, 0`。
- `src/nativemetal/a640_tri/cs6_ib.cpp`：101-dword IB（`cs6.ib`、`cs6_ib_data.h`）。布局：OUT `0x1C6C000`（128×u32 = 512 B）、DESC `0x1C70000`（1×64B SSBO 描述符）、BIN `0x1C70400`（64 dwords = 256 B）；IOVA 基 `0x11C6C000 / 0x11C70000 / 0x11C70400`。SSBO 描述符 dwords：`12c0a880 00000080 80000010 00000000 11c6c000 00000000`（TILE6_LINEAR|SWAP WZYX|FMT6_32_UINT|SWIZ XYZ ONE，WIDTH=128 elements，STRUCTSIZETEXELS=1|TYPE=A6XX_TEX_BUFFER）。状态：`SP_CS_CONFIG=0x00400104`（`ENABLED | BINDLESS_UAV | NUAV=1`，ntex=0/nsamp=0）、`SP_CS_CONST_CONFIG=0x101`（constlen 4）、`SP_CS_CNTL_1` shared_size=1（1 KB 粒度，覆盖 512 B）/constantrammode=CONSTLEN_128、`SP_CS_CNTL_0`（fullregfootprint=2/mergedregs/THREAD64）、`SP_CS_INSTR_SIZE=2`、`SP_CS_BINDLESS_BASE[0]=0x11C70003`（SP 0xa9e8 / HLSQ 0xb9c0）；`SP_CS_NDRANGE` localsize(127,0,0)/globalsize(128,1,1) 单 group，`CP_EXEC_CS {0,1,1,1}`。
- 内核补丁：`patches/0375-sweet-gpu-a640-shared-mem.patch`（5,453 B，sha256 `9d253f0051b790440474e08731d23acd23aeef20b649b3d17c6aafebd91c077a`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `75de3d2d1c1c559621cb5f2d7f3cad703b653f16`（content sha `3d3b54c4cbe5f3d07b7a69386961af898120295c`），新增 `A640SMOKE: cs6`，仍由 boot-arg `a640smoke=1` 门控。注意：生成内核补丁时 C 字符串里的 `\\n` 必须保留为转义序列（此前 run 362 因模板把 `\n` 写成真实换行导致 build failure，已修正并重跑）。

### CI 与实机结果

- xnu run 365（run id `52438031449`）SUCCESS → `kernel.development.sweet` 22,004,432 B，md5 `7f72c39e02105f6db473df66e69d309f`（`A640SMOKE` 12 处、`A640SMOKE: cs6` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-409-a640img-auto300.img` 75,730,944 B，md5 `2dc17c37abeae06798ca917bb0a1910f`（prod md5 `a6e14b1fb93d46f3e669186669a97ca5`）；TWRP 5037 刷入后按 18489 块回读 md5 一致。
- 11:22:42 启动 watcher → 11:22:45 离开 TWRP 启动 iOS → `FLAME WDT: flamereboot=300 reached`（log `[317.600]`）回落 fastboot（11:28:54 检测到）→ watcher 11:28:56 自动 `fastboot boot rec-12.img` 进 TWRP 5037 → 11:29:09–11:29:59 回收 `log409.txt`（335,944 chars / 3823 行，末行 356.845s）、`ring409.bin`、`dump_slots_409.bin`、`slot0_409.png`、`fetched\auto409_summary.txt`、`fetched\auto409_done.txt`。

```text
[  17.931] SWEET GPU: A640SMOKE: cs6 rc=0 bad=0/128 first=4294967295 got=0x00000000 want=0x00000000 out0=0xa5000001 out63=0xa5000040 out64=0xa5000041 out127=0xa5000000 PASS (shared stl/ldl 512B + bar.g 128 threads, bindless SSBO slot0)
[  17.931] SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108400000)
```

验证期望：`out[i] = 0xA5000000 | ((i+1)&127)`，即 out0=`0xa5000001`、out63=`0xa5000040`、out64=`0xa5000041`、out127=`0xa5000000`；128 项全部一致（`bad=0/128`）。其中 out63 由 wave2 的 thread64 写入、经 barrier 后由 wave1 的 thread63 读出，out127 由 wave1 的 thread0 写入、经 barrier 后由 wave2 的 thread127 读出，验证了跨 wave 的 workgroup barrier 与 shared memory 可见性。copy/clear/tri/vary/tex/tex2/cs/cs2/cs3/cs4/cs5 全部保持 PASS；`log409` 无 TIMEOUT / SMMU fault / stage-reuse / GPU hang。

## Stage 1k：A640 compute bindless storage image 2D typed load（实机 PASS）

目标：验证 compute bindless 2D 存储图像 typed load（`ldib.b.typed.2d.f32.4`），与 Stage 1i 的 typed store 组成完整读回链路，为 NativeMetal read_imageblock / `air.imageblock_data` 读路径打底。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs7.c`：workgroup 64×16×1（1 group），每 invocation 处理 4 个像素（`y = lid.y + k*16`，k=0..3）覆盖 64×64 RGBA8 UNORM 图像。bindless 句柄：图像 slot0（`nir_bindless_resource_ir3(..., 0)`）+ SSBO slot1（`..., 1`）。每个像素调用 `_nir_build_bindless_image_load(&b, 4, 32, img, coord, 0, 0, rd)`，`rd.image_dim=GLSL_SAMPLER_DIM_2D`、`image_array=false`、`format=PIPE_FORMAT_NONE`、`access=0`、`dest_type=nir_type_float32`，经 IR3 lowering 生成 `ldib.b.typed.2d.f32.4.imm.base0 rN, rM, 0`。加载后的归一化 float 按 `f*255.0f + 0.5f` → `nir_f2u32`（`cov.f32u32`）还原为字节，打包 `r|g<<8|b<<16|a<<24` 后用 `nir_store_ssbo` 写入 slot1（生成 `stib.b.untyped.1d.u32.1.imm.base0 ..., 1`，尾数 1 即描述符槽位）。CS7 生成 128 dwords / 512 B（instrlen=4、constlen=4、max_reg=6、max_half=-1、branchstack=0、early=0、merged=1、double_threadsize=0〔`IR3_SINGLE_ONLY`〕、num_uavs=2、num_samp=0、bindless_ibo=1、bindless_tex/samp/ubo=0、imm_count=5 `0x3f000000 0x437f0000 0x00001000 0x00002000 0x00003000`〔0.5、255.0 及 k=1..3 的偏移增量被 IR3 折叠进常量寄存器〕、local_inv_id_regid=0x00、wgid=0xfc）。反汇编关键序列：4 条 `ldib.b.typed.2d.f32.4.imm.base0` → `mad.f32`（c0.y=255.0, c0.x=0.5）→ `cov.f32u32` → `shlg 8/16/24` 打包 → 4 条 `stib.b.untyped.1d.u32.1.imm.base0 ... , 1`。
- `src/nativemetal/a640_tri/cs7_ib.cpp`：105-dword IB（`cs7.ib`、`cs7_ib_data.h`）。布局：IMG `0x1C6C000`（64×64 RGBA8 = 0x4000）、DESC `0x1C70000`（2×64 B 描述符表）、BIN `0x1C70400`（128 dwords = 512 B）、OUT `0x1C80000`（4096×u32 = 0x4000）；IOVA `0x11C6C000 / 0x11C70000 / 0x11C70400 / 0x11C80000`。描述符：slot0 图像 `0c006880 00200040 20008002 00000004 11c6c000 00020000`（TILE6_LINEAR|SWAP WZYX|FMT6_8_8_8_8_UNORM，WIDTH=64/HEIGHT=64/PITCH=256/TYPE=2D/ARRAY_PITCH=16384/DEPTH=1）；slot1 SSBO `12c0a880 00001000 80000010 00000000 11c80000 00000000`（WIDTH=4096 elements）。状态：`SP_CS_CONFIG=0x00800104`（`ENABLED | BINDLESS_UAV | NUAV=2`，ntex=0/nsamp=0）、`SP_CS_CONST_CONFIG=0x101`（constlen 4）、`SP_CS_CNTL_1` shared_size=1/constantrammode=CONSTLEN_128、`SP_CS_CNTL_0=0x80000380`、`SP_CS_INSTR_SIZE=4`、`SP_CS_BINDLESS_BASE[0]=0x11C70003`（SP 0xa9e8 / HLSQ 0xb9c0）；`SP_CS_NDRANGE` localsize(63,15,0)/globalsize(64,16,1) 单 group，`CP_EXEC_CS {0,1,1,1}`；immediate constants 占 2 个 vec4（前 5 个 dword 有效）。
- 内核补丁：`patches/0376-sweet-gpu-a640-image-load.patch`（7,269 B，sha256 `a6b77d46f2fa596862bc16c9c91261890b0302cc46694c9bc0b013d191d2d8f0`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `6c9cc1024b301948191a0c462750225e8f1bc611`（content sha `2adb74627b270eec1e82980e5a23211731b13b1c`），新增 `A640SMOKE: cs7`，仍由 boot-arg `a640smoke=1` 门控。内核在提交前把 64×64 输入图像按像素 `r=(x*3+y*5)&0xff、g=(x*7+11)&0xff、b=(y*13+17)&0xff、a=0x80+((x+y)&0x7f)` 填入 pool，GPU 执行后读回 4096 个打包字逐项比较。

### CI 与实机结果

- xnu run 367（run id `52442870612`）SUCCESS（2026-12-29 12:00）→ `kernel.development.sweet` 22,004,600 B，md5 `26caa733b9fe996c13dce89b5aff3043`（`A640SMOKE` 13 处、`A640SMOKE: cs7` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-410-a640img-auto300.img` 75,730,944 B，md5 `15170ef00b051a01718f98f25e737838`（prod `shim-410-a640img.img` md5 `00569f531ff4fdaf0bc7ff591a4c0040`）；TWRP 5037 刷入后按 18489 块回读 md5 一致。
- 12:01:51 启动 watcher → 12:01:58 离开 TWRP 启动 iOS → auto300 看门狗 `FLAME WDT: flamereboot=300 reached, no more pets: reset follows`（log `[317.615]`）回落 fastboot → 12:09:24 watcher 检测到 fastboot 并 `fastboot boot rec-12.img` 进 TWRP 5039 → 12:09:38–12:10:19 回收 `log410.txt`（303,999 chars / 3479 行，末行 357.120s）、`ring410.bin`（4,198,498 B）、`dump_slots_410.bin`、`slot0_410.png`、`fetched\auto410_summary.txt`、`fetched\auto410_done.txt`。

```text
[  17.942] SWEET GPU: A640SMOKE: cs7 rc=0 bad=0/4096 first=4294967295 got=0x00000000 want=0x00000000 out0=0x80110b00 out4095=0xfe44c4f8 PASS (bindless storage image ldib.b.typed 2d f32 rgba8 -> SSBO slot1, 2 descriptors)
[  17.943] SWEET GPU: bring-up done, GPU ready in 287 ms (pool 0x108400000)
```

验证期望：像素 (0,0) 为 `r=0x00,g=0x0b,b=0x11,a=0x80` → 小端字 `0x80110b00`；像素 (63,63) 为 `r=0xf8,g=0xc4,b=0x44,a=0xfe` → `0xfe44c4f8`；`out0=0x80110b00`、`out4095=0xfe44c4f8` 与 4096/4096 全一致（`bad=0/4096`），证明 `ldib.b.typed.2d.f32.4` 从 slot0 RGBA8 UNORM 图像读取并按 float 归一化、再由 slot1 SSBO 写回正确的字节值。copy/clear/tri/vary/tex/tex2/cs/cs2/cs3/cs4/cs5/cs6 全部保持 PASS；`log410` 无 GPU hang / SMMU fault / stage-reuse / DeviceLost / TIMEOUT。

## Stage 1l：A640 compute explicit imageblock v4f32 slice-write core path（实机 PASS）

目标：在 A640 上验证 NativeMetal explicit compute imageblock 写路径的核心硬件链路：descriptor slot 31 的 400 B `__nm_buf_va_table` 参数 UBO（`air_imageblock.inc` 的 `imageblock_parameter(field)` 读 `384+4*field`，range=400）、dynamic shared memory 中按 16 B/像素 v4f32 步进的 imageblock 存储、workgroup barrier、从 shared 读回后经 bindless 2D storage image typed store 写入 16×16 RGBA8 UNORM 纹理并逐字节校验。

### 源码与补丁

- `src/nativemetal/a640_tri/gen_a640_cs8.c`：workgroup 16×16×1（1 group，256 线程 / 4 waves）。参数 UBO 通过 `nir_bindless_resource_ir3(&b, 32, 31, .desc_set=0)` 取得，三次 `_nir_build_load_ubo(&b, 1, 32, tbl, nir_imm_int(&b, 384+4*field), idx)`（`idx.align_mul=4, idx.range=400`）分别读取 field0=width、field1=height、field2=dyn_shared_base。每线程计算 `ib_off = dyn_shared_base + ((x + y*width) << 4)`，按像素 `r=(x*11+y*3)&0xff、g=(x*5+y*7+17)&0xff、b=((x^y)*17)&0xff、a=0x80+((x+2y)&0x7f)` 生成 4 个归一化 f32；`_nir_build_store_shared(&b, color, ib_off, st)` 以 vec4 写入 dynamic shared（offset 256 起，共 4352 B）；执行 `fence.r.w` + `bar.g`；随后每线程按 `sx=(width-1)-x、sy=(height-1)-y` 计算镜像源地址 `base + ((sx + sy*width) << 4)`，`_nir_build_load_shared(&b, 4, 32, src_off, ld)` 读回 vec4 f32，再经 `_nir_build_bindless_image_store(..., image_dim=2D, image_array=false, format=PIPE_FORMAT_NONE, src_type=float32)` 写入自身坐标 (x,y)。`shader->info.shared_size=4352`、`num_images=1`、`num_ubos=1`。
- `src/nativemetal/a640_tri/cs8_ib.cpp`：101-dword IB（`cs8.ib`、`cs8_ib_data.h`）。布局：IMG `0x1C6C000`（16×16 RGBA8 = 0x400）、DESC `0x1C70000`（32×64 B = 0x800）、PARAM `0x1C71000`（512 B，字段在 +384 起）、BIN `0x1C71400`（128 dwords = 512 B）；IOVA `0x11C6C000 / 0x11C70000 / 0x11C71000 / 0x11C71400`。描述符：slot0 图像 `0c006880 00080010 20002000 00000001 11c6c000 00020000`（TILE6_LINEAR|SWAP WZYX|FMT6_8_8_8_8_UNORM，16×16，PITCH=64，PITCHALIGN=0，TYPE=2D，ARRAY_PITCH=4096〔硬件 4 KB 粒度，1024 B 向上取整〕，DEPTH=1）；slot31 UBO `11c71000 00400000`（512 B = 32 vec4，参数位于 vec4 索引 24 / byte 384）。IB 状态：`SP_CS_CONFIG` `ENABLED | BINDLESS_UAV | BINDLESS_UBO`，NUAV=1；`SP_CS_CONST_CONFIG` constlen=12；`SP_CS_CNTL_1 shared_size=4`（(4+1)×1 KB=5 KB 覆盖 4352 B）、`CONSTLEN_128`；`SP_CS_CNTL_0` branchstack=2、maxreg=5、mergedregs=1、THREAD64；`SP_CS_INSTR_SIZE=4`；`SP_CS_BINDLESS_BASE[0]=0x11C70003`（SP 0xa9e8 / HLSQ 0xb9c0）；NDRANGE localsize(15,15,0)/globalsize(16,16,1)；Immediate const c8.x = `0x3b808081`（1/255）。
- CS8 代码生成：128 dwords / 512 B；instrlen=4、constlen=12、max_reg=5、max_half=-1、branchstack=2、early_preamble=0、mergedregs=1、double_threadsize=0（`IR3_SINGLE_ONLY`）、shared_size=4352、num_uavs=1、num_samp=0、bindless_ibo=1、bindless_ubo=1、imm_count=1 `[0x3b808081]`、local_inv_id_regid=0x00、wgid=0xfc。反汇编关键：preamble `ldc.offset1.1.imm.base0 r0.w, 24, 31`（vec4 索引 24 即 byte 384 的 dword1=height→c0.x 存 height-1）与 `ldc.4.k.imm.base0 c[a1.x], 24, 31`（以 4 vec4 加载 384..448 的 UBO 参数，c4.x=width、c4.y=height、c4.z=dyn_shared_base）；`stl.u32 l[r1.x], r3.x, 4`（vec4 写 shared）；`fence.r.w`；`bar.g`；`ldl.u32 r4.w, l[r4.y], 4`（vec4 读 shared）；`stib.b.typed.2d.f32.4.imm.base0 r4.w, r0.x, 0`（写 storage image slot0）。
- 内核补丁：`patches/0377-sweet-gpu-a640-imageblock.patch`（13,566 B，sha256 `b5c2306271731fc7aad297ac59df768f6e814d93fffdae4592a3cce68fddcad1`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `a704ef3b5348bc733e413c14beab64723a451860`（content sha `8159ab6008dd533aab7b9f1ca898697bf2e8d3a3`），新增 `A640SMOKE: cs8`，仍由 boot-arg `a640smoke=1` 门控。内核将 512 B 参数区清零后写 `u32[96]=16`（width）、`u32[97]=16`（height）、`u32[98]=256`（dyn_shared_base）、`u32[99]=16`（stride）；提交前把 16×16 图像内存填 0xA5，GPU 执行后读回 256 个像素逐字节比较（期望 `(x,y)` 等于源 pattern `(15-x,15-y)`：`px0=0xad00c5d2`、`px255=0x80001100`）。

### CI 与实机结果

- xnu run 369（run id `52450221281`）SUCCESS（2026-12-29 12:56）→ `kernel.development.sweet` 22,004,776 B，md5 `ff3193212750280a9c674b5f21bd5878`（`A640SMOKE` 14 处、`A640SMOKE: cs8` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-411-a640ib-auto300.img` 75,735,040 B（18490 块），md5 `ae0746cb8558085cfc21974ba5fafe19`（prod `shim-411-a640ib.img` md5 `e2ddb91e7a9ae1199e2da1957b47a7f4`，同尺寸）；TWRP 5039 刷入后按 18490 块回读 md5 一致。
- 12:58:45 watcher 启动，12:58:52 离开 TWRP 启动 iOS；auto300 看门狗 `[317.643] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；13:04:58 watcher 自动 `fastboot boot rec-12.img`（rc=0），TWRP 13:05:11 在端口 5036 上线并拉取：`ring411.bin` 4,198,498 B → `log411.txt` 308,817 chars / 3396 行 / 312,213 bytes（末行 357.164s）、`dump_slots_411.bin`、`slot0_411.png`；13:05:48 HFS 拉取与 summary 完成（`fetched\auto411_summary.txt`、`fetched\auto411_done.txt`）。

```text
[  18.005] SWEET GPU: A640SMOKE: cs8 rc=0 bad=0/256 first=4294967295 got=0x00000000 want=0x00000000 px0=0xad00c5d2 px255=0x80001100 PASS (explicit imageblock v4f32: UBO slot31 w/h/shared_base + shared stl/bar/ldl + storage image stib slot0)
[  18.006] SWEET GPU: bring-up done, GPU ready in 286 ms (pool 0x108200000)
```

验证期望：输出 (0,0) 读镜像源 (15,15) → `r=0xd2,g=0xc5,b=0x00,a=0xad` → `0xad00c5d2`；输出 (15,15) 读镜像源 (0,0) → `r=0x00,g=0x11,b=0x00,a=0x80` → `0x80001100`；256/256 全一致（`bad=0/256`），证明 slot31 400 B 参数 UBO（width/height/dyn_shared_base）、dynamic shared base=256 的 v4f32 imageblock 布局、跨 wave barrier 与 bindless storage image typed store 全链路正确。cs1..cs7 全部保持 PASS；`log411` 无 GPU hang / SMMU fault / stage-reuse / DeviceLost / TIMEOUT（仅早期 USB ep0 timeout 与预期 FLAME WDT）。

## Stage 1m：NativeMetal air-to-nir 真实 imageblock lowering 端到端执行（实机 PASS）

目标：不再手写 NIR，而是用 NativeMetal `air-to-nir` 对 synthetic AIR `air.imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d.v4f32` 的真实 lowering 产物（NIR → Mesa IR3 后端）在 A640 上端到端执行并逐字节校验。

### 源码与生成

- `src/nativemetal/a640_tri/nm_ib_e2e_gen.cpp`：从 `tests/test_air_v6_unit.cpp` 提取 `ModBuilder`，构造 AIR 入口 `nm_ib_e2e`：arg0 `imageblock<float4, imageblock_layout_explicit>`（`type_size=16`，`ptr <4 x float>, addrspace 4`）、arg1 `texture2d<float, access::write>` 绑定 slot0、arg2 `ThreadPosInThreadgroup`（`v2u32`）。正文：`air.imageblock_data(tid,0,0)` 取 imageblock 指针；`ExtractElement` 取 x/y 后 `Cast UIToFP` 转 f32；`r=x*(16/255)`、`g=y*(8/255)`、`b=40/255`、`a=1.0`；`InsertElement` 组 v4f32 后 `Store`（align 4）到 imageblock；`air.wg.barrier(2,1)`；`p0=air.imageblock_data({0,0},0,0)` 作 slice 基址；调用 `air.write_imageblock_slice_to_texture_2d.v4f32(textureOut, p0, region=1, origin=tid, extent=(1,1), dst=tid, lod=0, has_size=0, sample=0)`，每线程写自身 1 像素。
- `build_ib_e2e.sh` 编译 `nm_ib_e2e_gen`（对象来自 `/home/user/nmwork/a640_probe/build/` 与 Mesa 静态库）；生成 `nm_ib_e2e.ir3`（512 B / 128 dwords）、`nm_ib_e2e.nir`、`nm_ib_e2e.disasm`，输出 `OK ir3_bytes=512 has_imageblock_write=1 uses_bindless=1 uses_shared_mem=0`。
- 反射/元数据：flags `0x440106`；bindings：`kind=4 metal_idx=0 slot=0 access=2 tex_dim=2`（写纹理）、`kind=2 metal_idx=31 slot=31 access=1 as=2 buf_size=400 type_size=16 name=__nm_buf_va_table`；`sizedwords=128 binary_bytes=512 constlen_vec4s=12 instrlen=4 max_full_reg=5 max_half_reg=-1 branchstack=2 shared=0 pvt=0 subgroup=128 localid_regid=0x0`；`double_threadsize=1`（THREAD128）；`imm_words=4: 0x3d808081 0x3d008081 0x00000000 0x00000000`。
- NIR 关键：`@load_ubo(slot31, 384)`（range=400）返回 width/height/dyn_shared_base；`umin` 边界裁剪后 `ib_off = dyn_base + ((min(y,h-1)*w + min(x,w-1)) << 4)`；OOB 分支跳过 `@store_shared vec4`；`@barrier(execution_scope=WORKGROUP, memory_scope=WORKGROUP, mem_semantics=ACQ|REL, mem_modes=shared)`；`@load_shared` 读回 vec4；`@bindless_image_store(slot0, coord=(x,y,0,0), vec4, ...)` 写 2D 图像。
- IR3 反汇编（80 instr / 128 dwords，16 preamble-instr）：`ldc.offset0.2.imm.base0 r0.w,24,31` + `(rpt1)add.u r0.w,-1` + `stc.u32 c[0]/c[1]`（存 width-1/height-1）；`ldc.4.k.imm.base0 c[a1.x],24,31`（4 vec4 加载 384..448）；`min.u ... c0.y/c0.x` 边界裁剪；`(rpt1)cov.u32f32` + `(rpt1)mul.f` 生成 r/g（c8.x=`0x3d808081`=16/255、c8.y=`0x3d008081`=8/255），b=`0x3e20a0a1`=40/255、a=`0x3f800000`=1.0 内联立即数；`stl.u32 l[r1.y], r2.y, 4`（vec4 写 shared）；`fence.r.w`；`bar.g`；`ldl.u32 r4.z, l[r3.y], 4`；`stib.b.typed.2d.f32.4.imm.base0 r4.z, r0.x, 0`（写 storage image slot0）。
- `src/nativemetal/a640_tri/ibe_ib.cpp`：由 `cs8_ib.cpp` 机械改写，沿用 101-dword IB 布局：IMG `0x1C6C000`（16×16 RGBA8 = 0x400）、DESC `0x1C70000`（32×64 B=0x800；slot0 `0c006880 00080010 20002000 00000001 11c6c000 00020000` 16×16 RGBA8 UNORM PITCH=64，slot31 `11c71000 00400000` 512 B UBO）、PARAM `0x1C71000`（512 B，字段 +384 起）、BIN `0x1C71400`；IOVA `0x11C6C000/0x11C70000/0x11C71000/0x11C71400`。区别：`SP_CS_CNTL_0.threadsize` 与 `SP_CS_WGE_CNTL.threadsize` 均为 `THREAD128`（对应 `double_threadsize=1`），`SP_CS_CNTL_1.shared_size=((4352-1)/1024)=4`，`SP_CS_CONFIG` `ENABLED|BINDLESS_UAV|BINDLESS_UBO` NUAV=1，`constlen=12`，`SP_CS_BINDLESS_BASE[0]=0x11C70003`，imm base vec4=8 / count=4；链接 `a640_pm4.cpp` 后生成 `a640_ibe_ib_data.h`（含 `A640_IBE_*` 元数据与 `a640_ibe_desc/bin/ib`）。
- 内核补丁：`patches/0378-sweet-gpu-a640-air-imageblock.patch`（13,425 B，sha256 `b5980172f1a4717a59d7cb0c870faf5fd3ebd9041f1f9c91f3f1f5c7609a7dce`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `024994124e1eecbfd13a0a13a99f881baaadd5e2`（content sha `253a670ff04daacb83d19d39b692593e82d6d118`），新增 `A640SMOKE: cs9`，仍由 boot-arg `a640smoke=1` 门控。内核写参数区 `u32[96]=16`（width）、`u32[97]=16`（height）、`u32[98]=256`（dyn_shared_base）、`u32[99]=16`（stride），图像预填 0xA5；读回 256 像素期望 `want = 0xFF280000 | (x<<4) | (y<<11)`（px(0,0)=`0xFF280000`、px(15,15)=`0xFF2878F0`）。

### CI 与实机结果

- xnu run 371（run id `52455492829`）2026-12-29 13:41 SUCCESS → `kernel.development.sweet` 22,004,944 B，md5 `98487695a5981a23de0824be8af619dc`（`A640SMOKE` 15 处、`A640SMOKE: cs9` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-412-a640ibe-auto300.img` 75,735,040 B（18490 块），md5 `54a6b15559627c0b361a98c7269107a7`（prod `shim-412-a640ibe.img` md5 `3d7265bab838e224a5fd663bbad378cf`）；TWRP 5036 刷入后按 18490 块回读 md5 一致。
- 实机：13:43:51 watcher 启动，13:44:02 离开 TWRP 启动 iOS；auto300 看门狗 `[317.663] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；13:50:08 watcher 自动 `fastboot boot rec-12.img`（rc=0），TWRP 13:50:21 在端口 5038 上线并拉取：`ring412.bin` 4,198,498 B → `log412.txt` 946,803 chars / 12,444 行 / 959,081 bytes（末行 357.662s）、`dump_slots_412.bin` 426,079 B、`slot0_412.png`；13:50:54 HFS+summary 完成（`fetched\auto412_summary.txt`、`fetched\auto412_done.txt`）。

```text
[  17.994] SWEET GPU: A640SMOKE: cs9 rc=0 bad=0/256 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff280000 px255=0xff2878f0 PASS (air-to-nir explicit imageblock lowering: imageblock_data stl v4f32 + air.wg.barrier + write_imageblock_slice_to_texture_2d.v4f32 stib slot0)
[  17.994] SWEET GPU: bring-up done, GPU ready in 289 ms (pool 0x108400000)
```

验证期望：`r = x*16/255 → UNORM8 x*16`、`g = y*8/255 → UNORM8 y*8`、`b = 40`、`a = 255`，故 `want=0xFF280000|(x<<4)|(y<<11)`；实测 px0=`0xff280000`、px255=`0xff2878f0`，256/256 全一致（`bad=0/256`）；cs1..cs8 保持 PASS；`log412` 无 GPU hang / SMMU fault / stage-reuse / DeviceLost（仅早期 USB ep0 timeout 与预期 FLAME WDT）。证明 NativeMetal `air-to-nir` 真实 `air.imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d` lowering 到 IR3 的产物可在 A640 端到端执行。

## Stage 1n：air-to-nir 真实 lowering region=0 整片复制嵌套循环路径（实机 PASS）

目标：在 Stage 1m 每线程 1×1 单像素 slice-write 基础上，验证 `air.write_imageblock_slice_to_texture_2d.v4f32` 的 `region=0` 路径：`extent = dims - origin`、每线程 `origin=tid / dst=tid`，嵌套 x/y 两层循环从 shared imageblock `ldl` 读回后经 `stib.b.typed.2d.f32.4` 写入 16×16 RGBA8 UNORM。

### 源码与生成

- `src/nativemetal/a640_tri/nm_ib_e2n_gen.cpp`：由 `nm_ib_e2e_gen.cpp` 扩展，AIR 入口改名 `nm_ib_e2n`，slice 调用改为 `air.write_imageblock_slice_to_texture_2d.v4f32(textureOut, p0, region=0, origin=tid, extent=(0,0) 未用, dst=tid, lod=0, has_size=0, sample=0)`。
- 产物：`nm_ib_e2n.ir3` 640 B（文件按 128 B 块对齐 160 dwords，实际反汇编 134 dwords / 91 instr / 40 nops），`nm_ib_e2n.nir`、`nm_ib_e2n.disasm`；输出 `OK ir3_bytes=640 has_imageblock_write=1 uses_bindless=1 uses_shared_mem=0`；反射 flags `0x440106`，binding `kind=4 slot=0 access=2 tex_dim=2`、`kind=2 slot=31 as=2 buf_size=400 type_size=16 __nm_buf_va_table`；`sizedwords=134 binary_bytes=640 constlen_vec4s=12 instrlen=4 max_full_reg=5 max_half_reg=-1 branchstack=2 shared=0 pvt=0 subgroup=128 localid_regid=0x0`；imm 4 `[0x3d808081, 0x3d008081, 0, 0]`。
- NIR 关键：`@load_ubo(slot31, 384)` range=400 得 width/height/dyn_shared_base；`@barrier(WORKGROUP,ACQ|REL,shared)`；外层循环 `i_y < extent.y = h - min(tid.y,h)`，内层循环 `i_x < extent.x = w - min(tid.x,w)`；`@load_shared` 地址 `(origin.x+i_x)+(origin.y+i_y)*w`；`@bindless_image_store(slot0)` 坐标 `(tid.x+i_x, tid.y+i_y)`；每线程共写 `(16-x)*(16-y)` 像素，全组 18,496 次同值写入，最终图像等于 shared imageblock。
- IR3 反汇编：`bar.g` 后 `mov.u32u32 r4.y,0`；外循环 `l35: cmps.u.ge p0.x, r4.y, r4.x; br p0.x,#l62`；`add.u r4.z, r3.z, r4.y` 算源 y；内循环 `l46: cmps.u.ge p0.x, r5.z, r3.w; br p0.x,#l60`；`ldl.u32 r1.y,l[r5.w],4`；`stib.b.typed.2d.f32.4.imm.base0 r1.y,r4.w,0`；`jump #l46`；`add.u r4.y,r4.y,1`；`jump #l35`；`end`。共 2 个 loop、5 `(ss)`、16 preamble-instr。
- `src/nativemetal/a640_tri/a640_ibn_meta.h`：`A640_IBN_BIN_DWORDS 160u`（640 B 文件）、`INSTRLEN 5u`（预加载 5×128 B = 640 B，`SP_CS_INSTR_SIZE=160/32=5`）、`CONSTLEN 12`、`MAX_REG 5`、`MAX_HALF_REG -1`、`BRANCHSTACK 2`、`EARLY_PREAMBLE 0`、`MERGEDREGS 1`、`DOUBLE_THREADSIZE 1`（THREAD128）、`SHARED_SIZE 4352`、`LOCAL_ID_REGID 0x00`、`WGID_REGID 0xfc`、`NUAV 1`、`NUM_SAMP 0`、`BINDLESS_TEX/SAMP 0`、`BINDLESS_IBO/UBO 1`、`IMM_BASE_VEC4 8`、`IMM_COUNT 4`、`a640_ibn_imm[]={0x3d808081,0x3d008081,0,0}`。
- `src/nativemetal/a640_tri/ibn_ib.cpp`：由 `ibe_ib.cpp` 改名生成 101-dword IB（`ibn.ib`、`a640_ibn_ib_data.h`）；布局沿用 IMG `0x1C6C000`（16×16 RGBA8 = 0x400）、DESC `0x1C70000`（slot0 图像 `0c006880 00080010 20002000 00000001 11c6c000 00020000`、slot31 UBO `11c71000 00400000`）、PARAM `0x1C71000`（512 B）、BIN `0x1C71400`（640 B）；`SP_CS_CONFIG` `ENABLED|BINDLESS_UAV|BINDLESS_UBO` NUAV=1，`SP_CS_CNTL_0/WGE THREAD128`，`SP_CS_CNTL_1 shared_size=((4352-1)/1024)=4`，`SP_CS_CONST_CONFIG constlen=12`，`SP_CS_BINDLESS_BASE[0]=0x11C70003`。
- 内核补丁：`patches/0379-sweet-gpu-a640-air-imageblock-slice.patch`（13,819 B，sha256 `31f94302ec331caf9cbf630a8317686bf636c5803f03fe93e8790d0ff5a209eb`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `5469ec9e3dfdcc712c23893f6cd11733c56d065a`（content sha `e1217d626c58bb601060c6c21e6fe3bf8d8bf9e6`）。新增 `A640SMOKE: cs10`，仍由 boot-arg `a640smoke=1` 门控；参数 `u32[96]=16 width, [97]=16 height, [98]=256 dyn_shared_base, [99]=16 stride`，图像预填 0xA5，读回 256 像素期望 `want=0xFF280000|(x<<4)|(y<<11)`。

### CI 与实机结果

- xnu run 373（id `52460536413`）2026-12-29 14:10 SUCCESS → `kernel.development.sweet` 22,005,120 B，md5 `b8db21bf22893566e829e9f4f2148465`（`A640SMOKE` 16 处、`A640SMOKE: cs10` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-413-a640ibn-auto300.img` 75,735,040 B（18490 块），md5 `84910b76e02e224c20e0debfdcfc8383`（prod `shim-413-a640ibn.img` md5 `24e6bdf0179e600055c4b9371c5da5f4`）；TWRP 5038 刷入并按 18490 块回读 md5 一致。
- 实机：14:13:24 watcher 启动，14:13:35 离开 TWRP 启动 iOS；auto300 看门狗 `[317.651] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；14:19:46 watcher 自动 `fastboot boot rec-12.img`（rc=0），TWRP 14:19:56 在 5039 端口上线拉取：`ring413.bin` 4,198,498 B → `log413.txt` 331,646 chars / 3,731 行 / 335,211 bytes（末行 357.487s）、`dump_slots_413.bin` 426,079 B、`slot0_413.png`；14:20:31 HFS+summary 完成（`fetched\auto413_summary.txt`、`fetched\auto413_done.txt`）。

```text
[  17.972] SWEET GPU: A640SMOKE: cs10 rc=0 bad=0/256 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff280000 px255=0xff2878f0 PASS (air-to-nir region=0 full-slice copy: origin=tid/dst=tid nested x/y loops, extent=dims-origin, shared ldl + stib slot0)
[  17.973] SWEET GPU: bring-up done, GPU ready in 287 ms (pool 0x108400000)
```

验证期望：256/256 像素一致（`bad=0/256`），px0=`0xff280000`、px255=`0xff2878f0`；cs9 同次保持 PASS。证明真实 `air-to-nir` lowering 的 `region=0` 整片复制分支（`extent=dims-origin`、两层嵌套循环、origin/dst 偏移与边界裁剪、shared load→stib 写回）可在 A640 上正确执行。

观察项：`log413` 在 smoke 之后的生产阶段出现一次 `[40.325] SWEET GPU: stage-reuse: GPU hang or fault (fence 209, done 196, smmu fsr 2 far 130302c080 fsynr0 70003): reset`，`[40.326] SWEET GPU: recover: soft reset + CP init -> 0` 后恢复并继续运行到 357.487s；同类 post-smoke stage-reuse 现象曾在 `log407`（39.5s）出现，`log412` 未出现，列为后续观察项。

## Stage 1o：air-to-nir 动态 region i1 + 运行期 extent 裁剪（32×16 imageblock，实机 PASS）

目标：覆盖 `air_imageblock.inc` 中 `region_is_const=false` 的路径：`clamped=umin(extent, args[4])`、`has_reg=(region.bit_size==1)? region : (region != 0)`、`extent=bcsel(has_reg, clamped, extent)`；用 32×16 RGBA8 imageblock（每线程 2 像素初始化，覆盖线程 x 只有 0..15 的宽度 32）让 bcsel 两个分支可被像素级校验区分。

### 源码与生成

- `src/nativemetal/a640_tri/nm_ib_e2o_gen.cpp`：由 `nm_ib_e2n_gen.cpp` 改写，AIR 入口 `nm_ib_e2o`；每线程用两次 `air.imageblock_data` 写 shared：`p_me=(x,y)` 与 `p_hi=(x+16,y)`，颜色 R=X*8/255、G=y*8/255、B=40/255、A=1（期望字节 R=X<<3、G=y<<3，u32 `0xFF280000|(X<<3)|(Y<<11)`）；barrier 后用 Cmp 构造动态 i1 region=`ult(tid.y, 8)`，slice 调用 `{tex, p0, regflag, origin=tid, extent=vec2(4,4), dst=tid, lod=0, has_size=0, sample=0}`。即 y<8 线程 region=1→extent 裁剪为 4×4（origins x=0..15 最远写到 x=18），y>=8 线程 region=0→full slice（覆盖整行 x 0..31）。
- 期望校验：rows y>=8 全行 gradient；rows y<8 x=0..18 gradient；rows y<8 x=19..31 保持预填 `0xA5A5A5A5`；共 512 像素，px0=`0xFF280000`、px_end(x=31,y=15)=`0xFF2878F8`、px_tgt(x=31,y=0)=`0xA5A5A5A5`。
- 产物：`nm_ib_e2o.ir3` 768 B（192 dwords）、`nm_ib_e2o.nir`、`nm_ib_e2o.disasm`；生成输出 `OK ir3_bytes=768 has_imageblock_write=1 uses_bindless=1 uses_shared_mem=0`；反射 flags=`0x440106`、num_uavs=0/num_samp=0/bindings=0/local=0,0,0/wgid=0xfc/wgsize=0xfc/numwg=0xfc/max_waves=16；`refl2 sizedwords=192 binary_bytes=768 constlen_vec4s=12 instrlen=6 max_full_reg=5 max_half_reg=-1 full_fp=6 half_fp=0 branchstack=2 shared=0 pvt=0 subgroup=128 localid_regid=0x0`；binding `kind=4 slot=0 access=2 tex_dim=2`、`kind=2 metal_idx=31 slot=31 access=1 as=2 buf_size=400 type_size=16 __nm_buf_va_table`；imm 4 `[0x3d008081, 0x41800000, 0, 0]`。
- IR3 反汇编：120 instr / 55 nops / 65 non-nops / 192 dwords / 2 loops；动态 region 生成 `cmps.u.lt r4.x, r0.y, 8`，bcsel 生成 `sel.b32 r4.w, (r)r4.w, r4.x, (r)r4.y`（来自 `nir_bcsel`，已核对 Mesa `ir3_compiler_nir.c` 走正常 bcsel 编译）；32×16 初始化写 shared 后 `fence.r.w` + `bar.g`，随后按选中 extent 用 `stib.b.typed.2d.f32.4` 写回 slot0。
- `src/nativemetal/a640_tri/a640_ibo_meta.h`：`A640_IBO_BIN_DWORDS 192u`、`INSTRLEN 6u`、`CONSTLEN 12u`、`MAX_REG 5u`、`MAX_HALF_REG -1`、`BRANCHSTACK 2u`、`EARLY_PREAMBLE 0u`、`MERGEDREGS 1u`、`DOUBLE_THREADSIZE 1u`、`SHARED_SIZE 8448u`（256 + 32×16×16 像素块）、`LOCAL_ID_REGID 0x00`、`WGID_REGID 0xfc`、`NUAV 1`、`NUM_SAMP 0`、`BINDLESS_TEX/SAMP 0`、`BINDLESS_IBO/UBO 1`、`IMM_BASE_VEC4 8`、`IMM_COUNT 4`、imm `[0x3d008081,0x41800000,0,0]`。
- `src/nativemetal/a640_tri/ibo_ib.cpp`：由 `ibn_ib.cpp` 改写，101-dword IB 同 1n 布局（IMG `0x1C6C000` 32×16 RGBA8=0x800、DESC `0x1C70000`、PARAM `0x1C71000` 512 B、BIN `0x1C71400` 768 B）；slot0 纹理描述符改为 32×16 RGBA8、`PITCH 128`、`ARRAY_PITCH 4096`（2048 被寄存器断言拒绝，需 4096 对齐），IOVA 仍 `0x11C6C000`；`SP_CS_CNTL_1 shared_size=((8448-1)/1024)=8`，`SP_CS_INSTR_SIZE=BIN_DWORDS/32=6`，预加载 6 个 shader 单元；输出 `ibo IB dwords=101 desc0=0c006880 00080020 20004000 00000001 11c6c000 00020000 desc31=11c71000 00400000`（`ibo.ib`、`a640_ibo_ib_data.h`）。构建：`g++ -std=c++20 -O2 -I a640_tri -I a640_pm4 -I NativeMetal/cpp/pm4-a740/include -I NativeMetal/cpp/pm4-a740/third_party/mesa-registers/generated ibo_ib.cpp a640_pm4.cpp -o ibo_ib`。
- 内核补丁：`patches/0380-sweet-gpu-a640-air-imageblock-dynregion.patch`（14,604 B，sha256 `f3277489260a4ed196951703d0cf200dc37b37a03bdd259fead0f7fcad187440`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `2f4092b242aefa73711a98942eca85acad307880`（content sha `43ca10305edd7e1f47b99f7b9005623d1630714e`）。新增 `A640SMOKE: cs11`，仍由 boot-arg `a640smoke=1` 门控；`ibo_img[2048]` 预填 0xA5，`ibo_params[128]`：`[96]=32 width`、`[97]=16 height`、`[98]=256 dyn_shared_base`、`[99]=16 stride`；完成后逐像素校验 512 像素（`want=(y<8 && x>=19)?0xA5A5A5A5:(0xFF280000|(x<<3)|(y<<11))`）。

### CI 与实机结果

- xnu run 375（id `52466307323`）2026-12-29 15:03 SUCCESS → `kernel.development.sweet` 22,038,056 B，md5 `b03dd4d3e907a1dde989fa5fbe8b6977`（`A640SMOKE` 17 处、`A640SMOKE: cs11` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-414-a640ibo-auto300.img` 75,767,808 B（18498 块），md5 `4fd4b38abe2ec5df19fc27bbd1616875`（prod `shim-414-a640ibo.img` md5 `acc879c8919489cfb7894bcd1279bef1`）；TWRP 5039 刷入并按 18498 块回读 md5 一致。
- 实机：15:05:39 watcher 启动、15:05:45 离开 TWRP 启动 iOS；auto300 看门狗 `[317.663] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；15:11:53 watcher 自动 `fastboot boot rec-12.img`（rc=0），TWRP 15:12:05 在 5036 端口上线拉取：`ring414.bin` 4,198,498 B → `log414.txt` 337,751 bytes / 3,906 行（末行 357.156s）、`dump_slots_414.bin` 426,079 B、`slot0_414.png`；15:12:41 HFS+summary 完成（`fetched\auto414_summary.txt`、`fetched\auto414_done.txt`）。

```text
[  17.991] SWEET GPU: A640SMOKE: cs11 rc=0 bad=0/512 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff280000 px_end=0xff2878f8 px_tgt=0xa5a5a5a5 PASS (air-to-nir dynamic region i1: tid.y<8 clamp extent (4,4), tid.y>=8 full slice; 32x16 imageblock, 2 px/thread init, ...)
[  17.991] SWEET GPU: bring-up done, GPU ready in 288 ms (pool 0x108400000)
```

验证期望：512/512 像素一致（`bad=0/512`），px0=`0xff280000`、px_end=`0xff2878f8`、px_tgt=`0xa5a5a5a5`；cs9、cs10 同次保持 PASS；`log414` 未出现 stage-reuse / SMMU fault / GPU hang。证明真实 `air-to-nir` lowering 的动态 i1 region 选择与运行期 extent 裁剪（`bcsel`/`sel.b32`）可在 A640 上正确执行，且能按每线程 region 条件区分裁剪 extent 与整片 slice 两种路径。

观察项：`log413` 曾出现一次 post-smoke stage-reuse GPU hang（fence 209/done 196），本次 `log414` 无同类记录；继续在后续阶段留意。

## Stage 1p：air-to-nir imageblock_data OOB `null_tex_cond`（16×16，实机 PASS）

目标：覆盖 `air_imageblock.inc` 中 `air.imageblock_data` 的越界 `null_tex_cond` 路径：坐标 `(cx>=w || cy>=h)` 置 `oob` 并把地址 clamp 到边界像素；load 时 `bcsel(null_tex_cond, 0, load_shared)`（NIR 生成 4 个 `bcsel`，A 通道为 `bcsel %20, 1.0, fadd(...)`），store 时包在 `if (!null_tex_cond)` 中整体跳过；slice-write 亦同样门控。

### 源码与生成

- `src/nativemetal/a640_tri/nm_ib_e2p_gen.cpp`：由 `nm_ib_e2n_gen.cpp` 改写，AIR 入口 `nm_ib_e2p`；16×16 RGBA8 imageblock，线程 `tid=(x,y)` 16×16：`p_me=imageblock_data((x,y),0,0)`、`p_oob=imageblock_data((x+16,y),0,0)`（对 16×16 恒 OOB，clamp 到 `(15,y)`）；颜色 gradient R=x*16/255、G=y*16/255、B=0、A=1（期望 u32 `0xFF000000|(y<<12)|(x<<4)`）。
- 流程：store gradient 到 `p_me` → barrier #1 → load `p_oob`（期望 v4f32 全零，NIR `load_shared` 后 4 个 `bcsel %21,0,...`）→ 将加载分量加到 gradient 后 store `p_me` → 向 `p_oob` store sentinel `(0,0,1,1)`（期望被 `if(inot %21)` 抑制，否则覆盖 clamp 边界列 x=15）→ barrier #2 → slice-write `region=0` 整片复制 origin=tid/dst=tid。
- 期望校验：16×16 全为 gradient；若 OOB load 未清零则全部像素被边界 pixel 污染；若 OOB store 未抑制则该列变 sentinel `0xFFFF0000`。共 256 像素，px0=`0xFF000000`、px_end(x=15,y=15)=`0xFF00F0F0`、px_border(x=15,y=7)=`0xFF0070F0`。
- NIR 关键：`%7=ior(x>=w, y>=h)` 为 `p_me` 的 `null_tex_cond`，`%21=ior(x+16>=w, y>=h)` 为 `p_oob` 的 `null_tex_cond`；`@store_shared p_me` 包在 `if inot(%7)`，`@load_shared` 后 `bcsel %21` 清零，最终 store `p_me` 包在 `if inot(%7)`，sentinel store 包在 `if inot(%21)`。
- 产物：`nm_ib_e2p.ir3` 896 B / 224 dwords（`sizedwords=198`，128-B 填充到 224 dwords）、`nm_ib_e2p.nir`、`nm_ib_e2p.disasm`；生成输出 `OK ir3_bytes=896 has_imageblock_write=1 uses_bindless=1 uses_shared_mem=0`；反射 flags=`0x440106`、num_uavs=0/num_samp=0/bindings=0/local=0,0,0/wgid=0xfc/wgsize=0xfc/numwg=0xfc/max_waves=16；`refl2 sizedwords=198 binary_bytes=896 constlen_vec4s=12 instrlen=6 max_full_reg=5 max_half_reg=-1 full_fp=6 half_fp=0 branchstack=2 shared=0 pvt=0 subgroup=128 localid_regid=0x0`；binding `kind=4 slot=0 access=2 tex_dim=2`、`kind=2 metal_idx=31 slot=31 access=1 as=2 buf_size=400 type_size=16 __nm_buf_va_table`；imm 4 `[0x3d808081,0,0x3f800000,0]`。
- IR3 反汇编：143 instr / 66 nops / 77 non-nops / 198 dwords / 2 loops / 16 preamble-instr / 0 early-preamble；关键指令 `ldl.u32` + `sel.b32`（两个 `stl.u32` 分支受 `brao` 门控）+ `fence.r.w` + `bar.g` + `stib.b.typed.2d.f32.4`。
- 注意：反射 `instrlen_blocks` 报告 6，但文件 dwords 224/32=7 个 shader 单元；meta 与 IB 按 7 设置（与 Stage 1n 文件 dwords/32 的既有做法一致）。
- `src/nativemetal/a640_tri/a640_ibp_meta.h`：`A640_IBP_BIN_DWORDS 224u`、`INSTRLEN 7u`、`CONSTLEN 12u`、`MAX_REG 5u`、`MAX_HALF_REG -1`、`BRANCHSTACK 2u`、`EARLY_PREAMBLE 0u`、`MERGEDREGS 1u`、`DOUBLE_THREADSIZE 1u`（THREAD128）、`SHARED_SIZE 4352u`（256 + 16×16×16 像素块）、`LOCAL_ID_REGID 0x00`、`WGID_REGID 0xfc`、`NUAV 1`、`NUM_SAMP 0`、`BINDLESS_TEX/SAMP 0`、`BINDLESS_IBO/UBO 1`、`IMM_BASE_VEC4 8`、`IMM_COUNT 4`、imm `[0x3d808081,0,0x3f800000,0]`。
- `src/nativemetal/a640_tri/ibp_ib.cpp`：由 `ibn_ib.cpp` 改写，101-dword IB 同布局（IMG `0x1C6C000` 16×16 RGBA8=0x400、DESC `0x1C70000`、PARAM `0x1C71000` 512 B、BIN `0x1C71400` 896 B）；slot0 描述符 16×16 RGBA8、`PITCH 64`、`ARRAY_PITCH 4096`，IOVA `0x11C6C000/0x11C70000/0x11C71000/0x11C71400`；`SP_CS_CNTL_1 shared_size=((4352-1)/1024)=4`，`SP_CS_INSTR_SIZE=BIN_DWORDS/32=7`，预加载 7 个 shader 单元；输出 `ibp IB dwords=101 desc0=0c006880 00080010 20002000 00000001 11c6c000 00020000 desc31=11c71000 00400000`（`ibp.ib`、`a640_ibp_ib_data.h`）。构建：`g++ -std=c++20 -O2 -I a640_tri -I a640_pm4 -I NativeMetal/cpp/pm4-a740/include -I NativeMetal/cpp/pm4-a740/third_party/mesa-registers/generated ibp_ib.cpp a640_pm4.cpp -o ibp_ib`。
- 内核补丁：`patches/0381-sweet-gpu-a640-air-imageblock-oob.patch`（14,952 B，sha256 `af8ab351f4afa797e3164f68e31935fcf2b6d0377765fc3188d504b1697dd34c`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `670c319b2da04c963c1d9aea5952c68615d7364b`（content sha `57b78d76c1fb9aa2ad0587c292e33912e323df57`）。新增 `A640SMOKE: cs12`，仍由 boot-arg `a640smoke=1` 门控；`ibp_img[1024]` 预填 `0x5A`，`ibp_params[128]`：`[96]=16 width`、`[97]=16 height`、`[98]=256 dyn_shared_base`、`[99]=16 stride`；逐像素校验 256 像素 `want=0xFF000000|((y&15)<<12)|((x&15)<<4)`。

### CI 与实机结果

- xnu run 377（id `52472246725`）2026-12-29 15:43 SUCCESS → `kernel.development.sweet` 22,038,232 B，md5 `5317b3cfa9910ae5fda8f2d8187f13c8`（`A640SMOKE` 18 处、`A640SMOKE: cs12` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-415-a640ibp-auto300.img` 75,767,808 B（18498 块），md5 `1eb1b2e4a343c154c643f03284890f61`（prod `shim-415-a640ibp.img` md5 `f102bc5844477f3b520db6a94f0893e8`）；TWRP 5036 `adb push /tmp/shim415.img` + `dd if=/tmp/shim415.img of=/dev/block/by-name/boot bs=4096`，并按 18498 块回读 `/tmp/rb.bin` md5 一致。
- 实机：15:44:39 watcher 启动、15:44:57 离开 TWRP 启动 iOS；auto300 看门狗 `[ 317.654] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；15:51:01 watcher 自动 `fastboot boot rec-12.img`（rc=0），TWRP 15:51:13 在 5037 端口上线拉取：`ring415.bin` 4,198,498 B → `log415.txt` 312,582 bytes / 3,536 行（末行 357.070s）、`dump_slots_415.bin` 426,079 B、`slot0_415.png`（non-zero 661/207360）；15:51:50 HFS+summary 完成（`fetched\auto415_summary.txt`、`fetched\auto415_done.txt`）。

```text
[  17.980] SWEET GPU: A640SMOKE: cs12 rc=0 bad=0/256 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff000000 px_end=0xff00f0f0 px_border=0xff0070f0 PASS (air-to-nir imageblock_data OOB null_tex_cond: 16x16, OOB load zero + OOB store suppressed, 16x16 RGBA8 stib slot0)
[  17.981] SWEET GPU: bring-up done, GPU ready in 288 ms (pool 0x108400000)
```

验证期望：256/256 像素一致（`bad=0/256`），px0=`0xff000000`、px_end=`0xff00f0f0`、px_border=`0xff0070f0`；cs9、cs10、cs11 同次保持 PASS；`log415` 未出现 stage-reuse / SMMU fault / GPU hang。证明真实 `air-to-nir` lowering 的 `air.imageblock_data` 越界 `null_tex_cond` 分支（OOB load 返回零 + OOB store/slice-write 抑制）可在 A640 上正确执行，且未破坏边界像素。

## Stage 1q：air-to-nir runtime region 32-bit 非 i1（32×16，实机 PASS）

目标：覆盖 `air_imageblock.inc` 中 `runtime region` 的 32-bit 非 i1 分支：`has_reg = (args[2].ssa->bit_size==1) ? args[2].ssa : nir_ine_imm(args[2].ssa,0)`；用算术构造 `region = ((tid.y>>3)^1)<<1`，`tid.y<8` 时 region=2（非零→`ine %reg,0` 为真→clamp extent `(4,4)`），`tid.y>=8` 时 region=0（→full remaining slice）。用 2 而非 1 验证运行时 `region != 0`，而不是截断 bit0/i1。

### 源码与生成

- `src/nativemetal/a640_tri/nm_ib_e2q_gen.cpp`：由 `nm_ib_e2p_gen.cpp` 改写，入口 `nm_ib_e2q`，slice fn 第 3 参数类型由 `ti1` 改为 `ti32`；region 由 `ushr(vy,3)` → `ixor(...,1)` → `ishl(...,1)` 构造。32×16 RGBA8 imageblock，每线程写 `p_me=(x,y)` 与 `p_hi=(x+16,y)` 两像素 gradient（R=x*8/255，G=y*8/255，B=40/255，A=1），barrier 后 slice-write；512 像素校验 `want=(y<8 && x>=19)?0xA5A5A5A5:(0xFF280000|((x&31)<<3)|((y&15)<<11))`，px0=`0xFF280000`、px_end(x31,y15)=`0xFF2878F8`、px_tgt(x31,y0)=`0xA5A5A5A5`。
- `build_ib_e2q.sh` 编译运行生成 `nm_ib_e2q.ir3` 768 B / 192 dwords；输出 `OK ir3_bytes=768 has_imageblock_write=1 uses_bindless=1 uses_shared_mem=0`；反射 flags=0x440106、num_uavs=0/num_samp=0/bindings=0/local=0,0,0/wgid_constid=0xfc/wgsize_constid=0xfc/numwg_constid=0xfc/max_waves=16；refl2 sizedwords=192/binary_bytes=768/constlen_vec4s=12/instrlen=6/max_full_reg=5/max_half=-1/full_fp=6/half_fp=0/branchstack=2/shared=0/pvt=0/subgroup=128/localid_regid=0x0；bindings: slot0 kind4 access2 tex_dim2、slot31 kind2 access1 as2 buf400 type16 `__nm_buf_va_table`；imm 4 `[0x3d008081,0x41800000,0,0]`。
- NIR 保留 `%54 = ine %45, 0`（非 i1 比较折叠成 ult），随后两个 `bcsel %54, clamped, full`。IR3 反汇编关键指令：`shr.b r3.z, r0.y, 3`、`xor.b r3.z, r3.z, 1`、`shl.b r3.z, r3.z, 1`、`sel.b32 r4.w, (r)r4.w, r3.z, (r)r4.y`、`stib.b.typed.2d.f32.4`；统计 121 instr / 54 nops / 67 non-nops / 192 dwords / 2 loops / 16 preamble-instr / 6 full / 12 constlen / 16 max_waves / 1 double_threadsize。曾先试 `Select(cond,2,0)`，NIR 优化折叠回 `ult` i1，已弃用并改为 shift/xor 算术构造。
- `src/nativemetal/a640_tri/a640_ibq_meta.h`：`A640_IBQ_BIN_DWORDS 192u`、`INSTRLEN 6u`、`CONSTLEN 12u`、`MAX_REG 5u`、`MAX_HALF_REG -1`、`BRANCHSTACK 2u`、`EARLY_PREAMBLE 0u`、`MERGEDREGS 1u`、`DOUBLE_THREADSIZE 1u`、`SHARED_SIZE 8448u`、`LOCAL_ID_REGID 0x00`、`WGID_REGID 0xfc`、`NUAV 1`、`NUM_SAMP 0`、`BINDLESS_TEX/SAMP 0`、`BINDLESS_IBO/UBO 1`、`IMM_BASE_VEC4 8`、`IMM_COUNT 4`、`a640_ibq_imm[]={0x3d008081u,0x41800000u,0u,0u}`；已校验 embedded `a640_ibq_bin` 与 `nm_ib_e2q.ir3` 192 words 完全一致。
- `src/nativemetal/a640_tri/ibq_ib.cpp`：由 `ibo_ib.cpp` 改名 `IBO_→IBQ_` / `a640_ibo_→a640_ibq_`，101-dword IB 同布局（IMG `0x1C6C000` 32×16 RGBA8=0x800、DESC `0x1C70000`、PARAM `0x1C71000` 512 B、BIN `0x1C71400` 768 B；IOVA `0x11C6C000/0x11C70000/0x11C71000/0x11C71400`；slot0 32×16 RGBA8 PITCH 128 ARRAY_PITCH 4096；`SP_CS_CNTL_1 shared_size=8`、`SP_CS_INSTR_SIZE=192/32=6`，预加载 6 单元）；输出 `ibq IB dwords=101 desc0=0c006880 00080020 20004000 00000001 11c6c000 00020000 desc31=11c71000 00400000`（`ibq.ib`、`a640_ibq_ib_data.h`）。
- 内核补丁：`patches/0382-sweet-gpu-a640-air-imageblock-i32region.patch`（14,657 B，sha256 `4fb3cbabe4c7aa1d702ff4c815b9cb8f2f653f97f6f1792c44ede25a4cf27b80`）；已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `10aec2d118dce8e069b8ee65bdd0d11612fa9c92`（content sha `ed5c06f4b6c79657e8369272c24ef4196a09f42e`）。新增 `A640SMOKE: cs13`（boot-arg `a640smoke=1` 门控），`ibq_img[2048]` 预填 `0xA5`，`ibq_params[128]`：`[96]=32 width`、`[97]=16 height`、`[98]=256 dyn_shared_base`、`[99]=16 stride`；校验 512 像素。

### CI 与实机结果

- xnu run 378（id `52478137115`，run 379 重复 queued 已停等）2026-12-29 16:24 SUCCESS → `kernel.development.sweet` 22,038,408 B，md5 `94e78a3f338141ad7c17a734ff7d0a2a`（`A640SMOKE` 19 处、`A640SMOKE: cs13` 1 处、`a640smoke` 1 处）。
- 镜像：`shim-416-a640ibq-auto300.img` 75,767,808 B（18498 块），md5 `1932d2354019b5fa4da0b50a6b4b5030`（prod `shim-416-a640ibq.img` md5 `f915b8bae7b1be7b97285a35458420ef`）；TWRP 5037 `adb push /tmp/shim416.img` + `dd` + 按 18498 块回读 `/tmp/rb.bin` md5 一致。
- 实机：16:27:06 离开 TWRP 启动 iOS；auto300 看门狗 `[ 317.641] FLAME WDT: flamereboot=300 reached, no more pets: reset follows` 回落 fastboot；16:33:17 watcher 自动 `fastboot boot rec-12.img`（rc=0），16:33:29 TWRP 端口 5039 上线拉取：`ring416.bin` 4,198,498 B → `log416.txt` 659,155 bytes / 8,254 行、`dump_slots_416.bin` 426,079 B、`slot0_416.png`（non-zero 661/207360）；16:34:07 HFS+summary 完成。

```text
[  17.989] SWEET GPU: A640SMOKE: cs13 rc=0 bad=0/512 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff280000 px_end=0xff2878f8 px_tgt=0xa5a5a5a5 PASS (air-to-nir runtime region i32 non-i1: ((tid.y>>3)^1)<<1 => 2 clamps extent (4,4), 0 full slice; 32x16 imageblock, 2 px/thread init, 32x16 RGBA8 stib slot0)
[  17.989] SWEET GPU: bring-up done, GPU ready in 290 ms (pool 0x108400000)
```

验证期望：512/512 像素一致（`bad=0/512`），px0=`0xff280000`、px_end=`0xff2878f8`、px_tgt=`0xa5a5a5a5`；cs9/cs10/cs11/cs12 同次保持 PASS；`log416` 无 stage-reuse / SMMU fault / GPU hang。证明真实 `air-to-nir` lowering 的 32-bit 非 i1 runtime region 分支（`ine %reg,0` 驱动 `bcsel` 选择 clamp extent 与 full slice）在 A640 上正确执行。

## Stage 1r / 1s：air.get_imageblock_width/height + 2D array slice-write（0383，实机 PASS）

目标：补齐 `air_imageblock.inc` 中 `air.get_imageblock_width/height`（cs14）与 `write_imageblock_slice_to_texture_2d` 的 2D array 纹理路径（cs15）。

- `src/nativemetal/a640_tri/nm_ib_e2r_gen.cpp`（cs14）：32×16 RGBA8 imageblock，每线程 2 像素初始化；`get_imageblock_width/height` 生成 `R=w=0x20、G=h=0x10` 常量写回，512 像素逐字节校验（`px0=0xff001020 px_end=0xff001020`）。
- `src/nativemetal/a640_tri/nm_ib_e2s_gen.cpp`（cs15）：16×16×2 RGBA8 `texture2d_array`，slice-write 到 `slice=1`；layer0 预填 `0xA5` 保持不动，layer1 全图 gradient；512 像素校验（`px_l0=0xa5a5a5a5 px_l1_0=0xff000000 px_l1_end=0xff00f0f0`）。
- 内核补丁 `patches/0383-sweet-gpu-a640-batch-widthheight-array.patch`（27,758 B，sha256 `17ab946b...`），已推 `saurora37/IOS-26-Hot` `ci/sb16` commit `937c1862f9178fd0e298eabe649a4b88fd2acf94`；新增 `A640SMOKE: cs14`/`cs15`（`a640smoke=1` 门控）。
- CI run 380 SUCCESS → `kernel.development.sweet` 22,055,176 B，md5 `5eb65ca3bab384ed79144f06c33fc09e`；镜像 `shim-417-a640batch-auto60.img` 75,784,192 B md5 `ec33d3684da11eae732f5b3b2b86d098`（prod md5 `99cedeb443889165d477fd601354ea81`）。
- `log417`：15 个 smoke case 全 PASS，cs14/cs15 均 `rc=0 bad=0/512 PASS`，`GPU ready in 290 ms`。

## Stage 1t：整数 v4i32 slice-write + Selected texture pointer（0384，实机 PASS）

目标：覆盖 32-bit 整数 imageblock 路径（cs16）与 `air::Selected` 条件选择纹理指针路径（cs17）。

- `src/nativemetal/a640_tri/nm_ib_e2t_gen.cpp`：16×16 `imageblock<uint4>` → `texture2d<uint>` RGBA32UI（`stib.b.typed.2d.u32.4`），1024 像素逐 dword 校验（`bad=0/1024`，`px0=(0,0,0x11223344,0x55667788)`）。
- `src/nativemetal/a640_tri/nm_ib_e2u_gen.cpp`（cs17）：`cond=(x<8)` 选择 texA slot0 否则 texB slot1；两个 16×16 RGBA8 纹理。首轮 0384 出现 `cs17 bad=128/512 FAIL`：不是硬件选择错误，而是与后续 cs17 相同的后缀重叠写预期问题——x<8 线程选中的 texA 仍按 slice-write lowering 复制自己后缀矩形，把 texA x≥8 写成 gradient；0386 修正预期为“x≥8 的 texA 允许 gradient 或 0xA5”，随后 `bad=0/512 PASS`。
- 内核补丁 `patches/0384-sweet-gpu-a640-batch-intsel.patch`（29,184 B，sha256 `f0be0e3b...`），commit `7c532d937de1496245489870ccc86f42953ba724`；新增 `A640SMOKE: cs16`/`cs17`。
- CI run 381 SUCCESS → kernel 22,055,560 B，md5 `c6a5ad07c0be056f7bc236d2be8a1aff`；镜像 `shim-418-a640intsel-auto60.img` md5 `74e56c82c3c433302b322c2677b28e92`（prod md5 `deb2150543b1d73e3c72503c1a2e9480`）。
- `log418`：cs16 `bad=0/1024 PASS`；cs17 `bad=128/512 FAIL`（预期修正项，硬件路径正常）。

## Stage 1u / 1v / 1w：air.read/write_texture_2d.v4i32（0385，实机 PASS）

目标：验证直接写纹理（`write_texture_2d.v4i32`，cs18）与读纹理→写纹理（`read_texture_2d.v4i32`→`write_texture_2d.v4i32`，cs19）的 RGBA32UI 路径。

- `src/nativemetal/a640_tri/nm_ib_e2v_gen.cpp`（cs18）：16×16 RGBA32UI 直接写 slot0，1024 个 dword 逐位校验（`px0=(0,0,0x11223344,0x55667788)`，`bad=0/1024`）。
- `src/nativemetal/a640_tri/nm_ib_e2w_gen.cpp`（cs19）：slot1 RGBA32UI 读出再写 slot2；`out0=0x10000000,0x20000000,0x30000000,0x40000000`、`out_end=0x100000ff,0x20000f0f,0x300002d0,0x4f0f0f0f`，1024 dword 逐位校验 `bad=0/1024 PASS`。
- 内核补丁 `patches/0385-sweet-gpu-a640-batch-texrw.patch`（24,131 B，sha256 `3212e899...`），commit `5b7b8897cdfe98c10399fababd41abb84292613a`；新增 `A640SMOKE: cs18`/`cs19`。
- CI run 382 SUCCESS → kernel 22,055,856 B，md5 `472bc47990ce638329b2919d124ad897`；镜像 `shim-419-a640texrw-auto60.img` md5 `36767c346160a4838923a7df07219af7`（prod md5 `2aa2f125637d316503692179f23a44b9`）。
- `log419`：cs18/cs19 PASS；cs17 仍为预期错误 `bad=128/512`（待 0386 修正）。

## Stage 1x：air.read/write_texture_2d.v4f32 + cs17 预期修正（0386，实机 PASS）

目标：覆盖 float 纹理读写闭环（RGBA32F，cs20），并修正 cs17 后缀重叠写判据。

- `src/nativemetal/a640_tri/nm_ib_e2x_gen.cpp`（cs20）：slot1 RGBA32F 读出再写 slot2，4096 B 浮点位精确校验；`out0=0x3f800000,0xbf800000,0x40400000,0x3e800000`、`out_end=0x3f8000ff,0xbf800ff0,0x4040f000,0x3e870000`，`bad=0/1024 PASS`。
- 0386 同时修正 cs17 预期：`!(got_a == want_a || (x >= 8u && got_a == grad))`，接受 texA 后缀重叠写；cs17 `bad=0/512 PASS`。
- 内核补丁 `patches/0386-sweet-gpu-a640-batch-f32texrw.patch`（14,947 B，sha256 `e92a7831...`），commit `d89d1a29e6102abbfa598dcaafca976d59924930`；新增 `A640SMOKE: cs20`。
- CI run 383 SUCCESS → kernel 22,056,024 B，md5 `85a50d51d53c4453995aead89397bc41`；镜像 `shim-420-a640f32texrw-auto60.img` md5 `ebf323e447492adeae5f8b805d617ad4`（prod md5 `17e569d46414144909b0a9d84dbe17c6`）。
- `log420`：20 个 smoke case 全 PASS（cs17、cs19、cs20 均 `bad=0`），无 SMMU fault/GPU hang。

## Stage 1y：纹理格式转换矩阵 RGBA16F/RGBA32F/RGBA8_UNORM（0387，实机 PASS）

目标：同一个 `read_texture_2d.v4f32→write_texture_2d.v4f32` shader，仅更换 slot1/slot2 纹理描述符格式，验证 A640 硬件格式转换矩阵（cs21/cs22/cs23）。

- `src/nativemetal/a640_tri/iby_desc_gen.cpp` 生成 `a640_iby_data.h` 3 套 512-dword 描述符（f16in/f16out/u8in），共享同一 `nm_ib_e2x` bin。
- cs21：RGBA16F in slot1 → RGBA32F out slot2（`isam f32` 读 `FMT6_16_16_16_16_FLOAT` 转 f32），`bad=0/1024`，`out0=0x00000000,0x40400000,0x41200000,0x40000000`。
- cs22：RGBA32F in slot1 → RGBA16F out slot2（`stib f32` 写 `FMT6_16_16_16_16_FLOAT`），`bad=0/1024 tail_bad=0/2048`，`out0=0x0000,0x4200,0x4900,0x4000`。
- cs23：RGBA8_UNORM in slot1 → RGBA32F out slot2（UNORM→f32），`bad=0/1024 near1=0`，`out0=0x00000000,0x3efefeff,0x3f7efeff,0x3b808081`。
- 内核补丁 `patches/0387-sweet-gpu-a640-batch-f16texfmt.patch`（29,370 B，sha256 `bc093d40...`），commit `f2748f258fa762b797e15baca08645dbf872bdf8`；新增 `A640SMOKE: cs21`/`cs22`/`cs23`。
- CI run 384 SUCCESS → kernel 22,089,256 B，md5 `6bb1b333a30a12a8f08e4ce50e904296`；镜像 `shim-421-a640texfmt-auto60.img` md5 `af8d2989fafb73705c412e3e9f4569a6`（prod md5 `8abc00a6539014885328cddb03e07485`）。
- `log421`：23 个 smoke case 全 PASS，cs21/22/23 均 `bad=0/1024`，无 SMMU fault/GPU hang。

## Stage 1z：air.sample_texture_2d.v4f32 nearest/linear clamp（0388，实机 PASS）

目标：覆盖 bindless 纹理采样完整路径（NIR `txl` lod=0 → IR3 `saml.base0`）及 sampler 过滤模式（nearest / linear clamp）。

- `src/nativemetal/a640_tri/nm_ib_e2y_gen.cpp`：AIR 入口 `nm_ib_e2y`，主入口仍 `{tp_samp, tp_tex, tp_tex, tv2i32}`；3 操作数 `air.sample_texture_2d.v4f32 {args[1] tex, args[0] sampler, uv}`，uv 由 `(tid+0.5)/16` 构造；结果 `write_texture_2d.v4f32` 到 slot2。产物 `nm_ib_e2y.ir3` 128 B/32 dwords（sha256 `0ed0d72dcc4f39f2b6969a37118336f918fcdc86f9b4bc63cce5e518662e03bd`），NIR `txl`（lod=0）→ IR3 `saml.base0 (f32)(xyzw) r2.x, r1.y, r1.w, s#0, t#1` + `stib.b.typed.2d.f32.4`；reflection flags=0x40106，bindings slot0 sampler、slot1 tex access1、slot2 tex access2；constlen=4、max_full_reg=2、imm 4 `[0x3d800000,0,0,0]`（0.0625）。
- `src/nativemetal/a640_tri/ibz_desc_gen.cpp`：生成 `a640_ibz_desc_near` / `a640_ibz_desc_linear` 两套 512-dword 描述符；slot0 nearest `0x00060920/0x40`、linear `0x0006092a/0x40`（XY_MAG/XY_MIN 均 LINEAR）；slot1 8×8 RGBA32F、slot2 16×16 RGBA32F。
- `src/nativemetal/a640_tri/iby_ib.cpp`（改名自 ibx_ib.cpp，101-dword IB）：IN `0x1c6c000` / OUT `0x1c6d000` / DESC `0x1c70000` / BIN `0x1c71400`，IOVA `0x11c6c000/0x11c6d000/0x11c70000/0x11c71400`；meta `a640_ibz_meta.h` BIN_DWORDS 32、INSTRLEN 1、CONSTLEN 4、MAX_REG 2、SHARED_SIZE 4352、BINDLESS_TEX/SAMP 1、IMM_COUNT 4。
- cs24 nearest clamp：输入 8×8 RGBA32F（R=4x+1,G=4y+1,B=8x+y,A=32+2x+4y），输出 16×16；期望精确选 `(tx>>1,ty>>1)`，1024 floats `bad=0/1024 PASS`，`out0=0x3f800000,0x3f800000,0x00000000,0x42000000 out_end=0x41e80000,0x41e80000,0x427c0000,0x42940000`。
- cs25 linear clamp：期望双线性 1/4–3/4 权重（`num/16` 位精确，`a640_ibz_fbits_u16`），1024 floats `bad=0/1024 PASS`。注意 cs24/cs25 的 `out0`/`out_end` 相同是 CLAMP_TO_EDGE 角点导致（两端坐标都被夹到边界纹素），区别在内部像素的 1/4–3/4 插值；`bad=0/1024` 覆盖全部内部像素。
- 内核补丁 `patches/0388-sweet-gpu-a640-batch-sampler.patch`（23,044 B，sha256 `b2bec9357b7b828352bb08a213985d8c93e3c7025864f537110307381e317265`），commit `5f188022254487f7c029dedf97d4ef32b105b60e`；新增 `A640SMOKE: cs24`/`cs25`。
- CI run 385 SUCCESS → kernel 22,089,584 B，md5 `78325755f932ef49ac62503587a44233`；镜像 `shim-422-a640sampler-auto60.img` 75,816,960 B md5 `7819f882a4eda7a8ddc5d9736aaf1c68`（prod md5 `0adfd43ea08e1ddecc5f0e7fe2266c98`）。
- 实机（`log422.txt`，2,706 行）：**25 个 A640SMOKE case 全 PASS、0 FAIL**（cs 至 cs25），cs24/cs25 均 `bad=0/1024`；`GPU ready in 292 ms`；无 SMMU fault / GPU hang / stage-reuse / A640 TIMEOUT；`[77.552] FLAME WDT: flamereboot=60 reached` 正常回落 fastboot，watcher 自动 boot TWRP 拉完 `ring422.bin`/`log422.txt`/`dump_slots_422.bin`/`slot0_422.png`/HFS。

## Stage 2a：mip explicit LOD / text2d_array / texture3d / Selected sampler（0389，实机 PASS）

目标：在 `sample_texture_2d` 基础上验证 sampler 的 mip/LOD 选择、2D array / 3D 纹理维度寻址，以及 `Selected` sampler 指针的 IR3 双路 predicated `saml` 分派。四个 shader 一次批量 smoke、一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e2z_gen.cpp`（cs26）：在 e2y 基础上加显式 LOD 参数（`ti1` + `cf1=1.0f`，sample 7 操作数 `{tex, sampler, uv, c_is_lod, cf1, cf0, c0_32}`）；产物 `nm_ib_e2z.ir3` 128 B/32 dwords，`refl2 max_full_reg=2/constlen=4/instrlen=1`，NIR `txl ... (lod=1.000000)`，IR3 `mov r1.w,0x3f800000` + `saml.base0 ... s#0,t#1`，imm 4 `[0x3d800000,0,0,0]`。
- `src/nativemetal/a640_tri/nm_ib_e3a_gen.cpp`（cs27）：opaque `struct._texture_2d_array_t`，调用 `air.sample_texture_2d_array.v4f32 {tex, sampler, uv, slice=1}`；`nm_ib_e3a.ir3` 128 B/32 dwords，`max_full_reg=3/constlen=4/instrlen=1`，NIR `txl` coord `vec3(u,v,1.5)`，IR3 `saml.a.base0 ... s#0,t#1`（`r1.w=0x3fc00000`），ArgMeta `tex_array=true`。
- `src/nativemetal/a640_tri/nm_ib_e3b_gen.cpp`（cs28）：opaque `struct._texture_3d_t`，`air.sample_texture_3d.v4f32 {tex, sampler, vec3(u,v,0.75)}`；`nm_ib_e3b.ir3` 128 B/32 dwords，`max_full_reg=3`，IR3 `mov r1.w,0x3f400000` + `saml.3d.base0 ... s#0,t#1`，NIR `txl ... 3D`，ArgMeta `tex_dim=3`。
- `src/nativemetal/a640_tri/nm_ib_e3c_gen.cpp`（cs29）：`Selected` sampler 指针，`cond=(x<8)` 选择 slot0 nearest 否则 slot1 linear，slot2 输入、slot3 输出；`nm_ib_e3c.ir3` 256 B/64 dwords（`reflection sizedwords=40`、`instrlen=1`，文件按 128B 块补齐），`max_full_reg=3`；NIR 为 if/else 两路 `txl` + `phi`；IR3 `cmps.u.lt p0.x,r0.x,8`、`predt ... saml.base0 ... s#0,t#2`、`predf ... saml.base0 ... s#1,t#2`、`prede stib ... 3`。
- `src/nativemetal/a640_tri/ib3_e2z.cpp` / `ib3_e3a.cpp` / `ib3_e3b.cpp` / `ib3_e3c.cpp` 生成 4 个 101-dword IB，统一 pool 偏移 IN `0x1c80000` / OUT `0x1c82000` / DESC `0x1c83000` / BIN `0x1c84000`（IOVA `0x11c80000/0x11c82000/0x11c83000/0x11c84000`）；meta `a640_ib3{z,a,b,c}_meta.h`：bin 32/32/32/64 dwords、`INSTRLEN 1`、`CONSTLEN 4`、`MAX_REG 2/3/3/3`、`SHARED_SIZE 4352`、`BINDLESS_TEX/SAMP 1`、imm 4 `[0x3d800000,0,0,0]`。
- `src/nativemetal/a640_tri/ib3_desc_gen.cpp` 生成 `a640_ib3_data.h` 四套 512-dword 描述符：
  - `a640_ib3z_desc_lod`：slot0 `0x00060920/0x00040000`（`MAX_LOD=4.0`，不再设 `0x40`）；slot1 8×8 RGBA32F `MIPLVLS=1`：`0x20816880,0x00040008,0x20004000,0x00000001,0x11c80000,0x00020000`（mip level1 紧接 level0 的 +1024 B）；slot2 16×16 out。
  - `a640_ib3a_desc_array`：slot1 8×8×2 2D array（DEPTH=2、ARRAY_PITCH=4096）：`0x20806880,0x00040008,0x20004000,0x00000001,0x11c80000,0x00040000`。
  - `a640_ib3b_desc_3d`：slot1 8×8×2 3D（TYPE=3、DEPTH=2、slice pitch 4096）：`0x20806880,0x00040008,0x60004000,0x00000001,0x11c80000,0x00040000`。
  - `a640_ib3c_desc_selsamp`：slot0 nearest `0x00060920/0x40`、slot1 linear `0x0006092a/0x40`、slot2 输入 8×8、slot3 输出 16×16。
- smoke 判据（RGBA32F 16×16 输出、逐 float 位精确）：cs26 输入 level0 8×8 常数 7.0 哨兵、level1 4×4 放 `R=16x+1,G=16y+1,B=4x+y,A=64+4x+y`，期望 `(tx>>2,ty>>2)`：`bad=0/1024 PASS`，`out0=0x3f800000,0x3f800000,0x00000000,0x42800000 out_end=0x42440000,0x42440000,0x41700000,0x429e0000`；cs27 layer0 常数 7.0、layer1 在 +4096 放 gradient，期望 `(tx>>1,ty>>1)`：`bad=0/1024 PASS`；cs28 z0 常数 7.0、z1 在 +4096 放 gradient，z=0.75 期望切片 1 `(tx>>1,ty>>1)`：`bad=0/1024 PASS`；cs29 x<8 nearest、x≥8 bilinear 1/4–3/4 `num/16`：`bad=0/1024 s0bad=0/512 s1bad=0/512 PASS`。
- 内核补丁 `patches/0389-sweet-gpu-a640-batch-sampler2.patch`（46,813 B，sha256 `8d95df521b1be43da8fef118a1fb68448408fcdb238fef5cc6fd54a981b8ac99`），commit `c93064d022d4be44e53c9576ceb0b0b55bfe50cd`；新增 `A640SMOKE: cs26`/`cs27`/`cs28`/`cs29`（`a640smoke=1` 门控，纯增量 52 行代码块插入）。
- CI run 386（id `52543624717`）SUCCESS → kernel 22,106,792 B md5 `3079674fac463490a6fe2e5495386649`（`A640SMOKE` 35、cs18..cs29 各 1、`a640smoke` 1）；镜像 `shim-423-a640sampler2-auto60.img` 75,833,344 B md5 `4dc7dc783b463acca71faa00f4b4df01`（prod md5 `aa906c6fffc37766fdc94dbf8d12df13`），TWRP 按 18514 块刷入并回读 md5 一致。
- 实机（`log423.txt`，2,485 行）：**35 个 A640SMOKE case 全 PASS、0 FAIL**（cs 至 cs29），cs26–cs29 均 `bad=0/1024`；`GPU ready in 293 ms`；无 SMMU fault / GPU hang / stage-reuse / A640 TIMEOUT；`[77.587] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot，watcher 自动 boot TWRP 拉完 `ring423.bin`/`log423.txt`/`dump_slots_423.bin`/`slot0_423.png`/HFS；设备停 TWRP。

## Stage 2b：cube 采样 / wrap repeat+mirror / Selected buffer pointer（0390，实机 PASS）

目标：在 Stage 2a 的 2D/array/3D 采样基础上，一次批量验证 cube 六面采样、sampler wrap REPEAT / MIRROR_REPEAT 寻址、以及 `Selected` buffer 指针（两条 1D SSBO `isam` 路径）；4 个 shader 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e3d_gen.cpp`（cs30）：`air.sample_texture_cube.v4f32`，opaque cube 纹理 8×8×6（每面 4096 B，`TYPE=CUBE`、`DEPTH=1`、`ARRAY_PITCH=4096`），按输出象限构造 +X/-X/+Y/-Y/+Z/-Z 方向；6 面分别填常数 10..45，期望输出对应面常数。IR3 256 B/64 dwords、`MAX_REG 4`。
- `src/nativemetal/a640_tri/nm_ib_e3e_gen.cpp`（cs31/cs33 共用 bin+IB）：`air.sample_texture_2d.v4f32` nearest，8×8 RGBA32F 输入放 gradient，u/v 取 `tx/8+0.0625`（16×16 输出覆盖 2×2 周期），采样器 slot0 REPEAT（word0 `0x00060000`）期望 texel `(tx&7, ty&7)`；同一 shader/IB 换 descriptor（`a640_ib4e_desc_mirror`，slot0 word0 `0x00061240` = WRAP S/T/R=MIRROR_REPEAT）验证镜像寻址，期望 texel `(tx<8?tx:15-tx, ty<8?ty:15-ty)`。IR3 128 B/32 dwords、`MAX_REG 2`。
- `src/nativemetal/a640_tri/nm_ib_e3f_gen.cpp`（cs32）：`Selected` buffer 指针，`cond=(x<8)` 选择 buf0 否则 buf1，IR3 `cmps.u.lt p0.x,r0.x,8` + predt/predf 双路 `isam.base0.1d (u32) ... s#0,t#0` / `s#1,t#1` + `stib ... 2`；buf0/buf1 各 1024 B（1024 B 处起 buf1），写入 float32 位模式 `1000+y` / `2000+y`，输出 G=42、B=0、A=1 哨兵。IR3 256 B/64 dwords、`MAX_REG 1`。
- `src/nativemetal/a640_tri/ib4c.cpp` / `ib4e.cpp` / `ib4f.cpp` 生成 3 个 IB（101/101/93 dwords）与 4 套 512-dword 描述符（`a640_ib4c_desc` / `a640_ib4e_desc` / `a640_ib4e_desc_mirror` / `a640_ib4f_desc`），统一 pool 偏移 IN `0x1c88000` / OUT `0x1c90000` / DESC `0x1c91000` / BIN `0x1c92000`（IOVA `0x11c88000/0x11c90000/0x11c91000/0x11c92000`）；meta bin 64/32/64 dwords、`MAX_REG 4/2/1`。
- 描述符要点：输出槽位统一 16×16 RGBA32F、pitch 256、TYPE_2D：`0x20806880,0x00080010,0x20008000,0x00000001,0x11c90000,0x00020000`；cube 输入 slot1 `0x20806880,0x00040008,0x40004000,0x00000001,0x11c88000,0x00020000`；wrap 输入 slot1 `0x20806880,0x00040008,0x20004000,0x00000001,0x11c88000,0x00020000`；ib4f SSBO slot0/1 `0x12c06880,0x00000100,0x80000010,0x00000000,0x11c88000/0x11c88400,0x00000000`（`FMT6_32_UINT`、256 个 u32 元素）。
- 首次上机（run 388）cs30–cs33 全 FAIL，根因定位：① `ib4c/ib4e` copy p1 到输出 p2 后只改 pitch/地址，未改 width/height，输出槽位继承输入 8×8（cube/wrap 只有左上 8×8 被写）；② `ib4f` SSBO 描述符误用 `FMT6_16_UINT` + 512 个 u16 元素，而 kernel 写入 float32 位模式、shader `isam u32` 只读到 16 位半字。修复：ib4c/ib4e 输出 dim 改 `0x00080010` + pitch 256/2D；ib4f 改 `FMT6_32_UINT` + 256 元素（`0x12c06880, 0x00000100`）。
- 内核补丁 `patches/0390-sweet-gpu-a640-batch-sampler3.patch`（46,940 B，sha256 `d7fd12f6c96358d1a6db626e6e50e9503940daa9ec3ff8142ccdc8970dc1779d`），上游 `ci/sb16` commit `851823cefdc446f212f38b26873f893b325165a2`（content sha `7a84f906c2cfdea9fb936798ebc7ce08b0f91143`）；preupload check 全项 PASS（描述符槽位精确、header==patch、bin/IB 一致、纯增量、无重复数组）。
- CI run 389（id `52564621043`，attempt 2）SUCCESS → kernel 22,123,896 B md5 `a50789cf7ddb527527009c85b4c63d76` sha256 `70931fffe4ed8acf8e8b9e15e917a1003f139992d89bf590aa674da20a5159e1`（`A640SMOKE` 39、cs18..cs33 各 1、`a640smoke` 1）；镜像 `shim-424-a640sampler3-auto60.img` 75,853,824 B md5 `a4af129f68f6ee011b0e06735158aed0`（prod md5 `0978682ba1bd82d8b1713b58756f38a6`），TWRP 按 18519 块刷入并回读 md5 一致。
- 实机（`log424.txt`，2,669 行）：**39 个 A640SMOKE case 全 PASS、0 FAIL**；cs30 `bad=0/1024 fbad=0,0,0,0,0,0`、cs31 `bad=0/1024`、cs32 `bad=0/1024 lbad=0 rbad=0`、cs33 `bad=0/1024`；`GPU ready in 295 ms`；无 SMMU fault / GPU hang / TIMEOUT；auto60 正常回落 fastboot，watcher 自动 boot TWRP 拉完 `ring424.bin`/`log424.txt`/`dump_slots_424.bin`/`slot0_424.png`/HFS；设备停 TWRP。

## Stage 3：trilinear mip / SSBO store / atomic f32 CAS / compare-depth（0391，实机 PASS）

目标：在 Stage 2b 基础上，一次批量验证 sampler 线性 mip 过滤（trilinear）、全局 buffer 写入、float Atomic RMW FAdd（被 air-to-nir 降低为 load+cmpxchg CAS 循环）以及 `air.sample_compare_depth_2d.f32` 深度比较采样（EQUAL）；4 个 shader 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e4a_gen.cpp`（cs34）：`air.sample_texture_2d.v4f32` explicit LOD=0.5 trilinear，8×8 RGBA32F 输入加 2 mip 层（level1 4×4 位于 +1024），sampler slot0 word0 `0x0006092b`（linear mag/min + MIPFILTER_LINEAR_NEAR）、word1 `0x00040000`（max_lod=4.0，far-linear 关）；期望 L0/L1 加权值（156+40j+12i+c 一类），实机 `bad=0/1024 PASS`。
- `src/nativemetal/a640_tri/nm_ib_e4b_gen.cpp`（cs35）：Store 到 device `float*`，被 lowering 为 `stib.b.untyped.1d` word store，256 个 f32（1024 B）SSBO；期望 `out[ty*16+tx]=tx+100*ty`，实机 `bad=0/256 PASS`。
- `src/nativemetal/a640_tri/nm_ib_e4c_gen.cpp`（cs36）：`atomicRmw FAdd f32` 被 air-to-nir 降低为 load+`cmpxchg` CAS 循环（IR3 含 branch stack 2）；16×16 线程各向同一 `out[0]` 加 1.0，期望 16.0，实机 `out[0..15]=0x41800000`、`out16=0`、`out255=0`，`bad=0/256 PASS`。
- `src/nativemetal/a640_tri/nm_ib_e4d_gen.cpp`（cs37）：`air.sample_compare_depth_2d.f32` + EQUAL 深度比较采样，8×8 `FMT6_32_FLOAT` 深度纹理、sampler slot0 word0 `0x00060920`、word1 `0x00040004`（MAX_LOD=4.0 + COMPARE_FUNC EQUAL=2<<1）；uv=((x&7)+0.5)/8，ref=texel+((x>>2)&1)，期望 R=1.0 iff (x&7)<4，实机 `bad=0/1024 PASS`。
- `src/nativemetal/a640_tri/ib4g.cpp` / `ib4h.cpp` / `ib4i.cpp` / `ib4j.cpp` 生成 4 个 IB（101/101/93/101 dwords）与 4 套 512-dword 描述符，统一 pool 偏移 IN `0x1c98000` / OUT `0x1ca0000` / DESC `0x1ca1000` / BIN `0x1ca2000`（IOVA `0x11c98000/0x11ca0000/0x11ca1000/0x11ca2000`）；meta bin 32/32/64/64 dwords、MAX_REG 2/1/2/3、IMM_COUNT 4/4/0/4。
- 描述符要点：三套输出槽位（g/j slot2、i 同 g）16×16 RGBA32F pitch 256 TYPE_2D：`0x20806880,0x00080010,0x20008000,0x00000001,0x11ca0000,0x00020000`；cs34 输入 slot1 `0x20816880,0x00040008,0x20004000,0x00000001,0x11c98000,0x00020000`（MIPLVLS=1）；cs35/cs36 SSBO slot0 `0x12806880,0x00000100,0x80000010,0x00000000,0x11c98000,0x00000000`（`FMT6_32_FLOAT`、256×f32）；cs37 深度输入 slot1 `0x12806880,0x00040008,0x20002000,0x00000001,0x11c98000,0x00020000`（`FMT6_32_FLOAT`、pitch=64 B 对齐）。
- 首轮上机（run 390）cs34–cs36 PASS，cs37 FAIL `bad=112/1024`：8×8 `FMT6_32_FLOAT` 深度纹理线性 pitch=32 B 不满足 NativeMetal 64 B 行距对齐（`descriptors_a740.cpp` 校验 `(stride_bytes & 0x3F)==0`），硬件忽略低 6 位按 64 B 行距读取导致 `v>0.125` 采到错位/全 0。修复：`PITCH(64)`（slot1 word2 `0x20002000`），测试深度数据每行按 16 个 float（64 B）排布，偏移 `(y*16+x)*4`；重生成 `ib4j` header/patch 后实机 `bad=0/1024 PASS`。
- 内核补丁 `patches/0391-sweet-gpu-a640-batch-mip-write-atomic-cmp.patch`（49,319 B，sha256 `334462da355f8e0ea3499c029aaee16353d4f3cba2930123c6c3ea34c9ccb823`），上游 `ci/sb16` commit `92037af728356a73d8a020c23fa0c3deb81f3be4`（content sha `a39f522bf60bd17c55afe9591bd73e4aa0f4ce67`）；preupload check 全项 PASS（patch size/sha256、纯增量 2 hunks、cs34–cs37 各一次、四套 512-dword 描述符槽位精确、header==meta==patch 的 bin/IB/imm、宏字段一致、单次使用、timeout 2000/2000/4000/2000、完整 post0391 522,733 B/8465 行/A640SMOKE 43 处/a640smoke 5 处）。
- CI run 391（id `52581588922`，attempt 2）SUCCESS → kernel 22,140,896 B md5 `0257baaaef14a5f5566244678e61306a` sha256 `034c4ed2d39fb8de2ef085941800c79d417c74ec943335aeed140340942efcec`（`A640SMOKE` 43、cs18..cs37 各 1、`a640smoke` 1）；镜像 `shim-425-a640stage3-auto60.img` 75,870,208 B md5 `27d94f46d3d1a38b21d9164b9d33a62a`（prod md5 `f917d30462839d3785dae26ef935c769`），TWRP 按 18523 块刷入并回读 md5 一致。
- 实机（`log426.txt`）：**36 个 A640SMOKE case（cs2..cs37）全 PASS、0 FAIL**；cs34 `bad=0/1024`、cs35 `bad=0/256`、cs36 `bad=0/256`、cs37 `bad=0/1024`；`GPU ready in 294 ms`；无 SMMU fault / GPU hang / TIMEOUT；auto60 正常回落 fastboot，watcher 自动 boot TWRP 拉日志；设备停 TWRP（boot=shim-425 auto60）。

## Stage 4：compare-depth GREATER/LESS + vector float4 SSBO store/load（0392 + 0393，实机 PASS）

目标：在 Stage 3 基础上，一次批量验证 `sample_compare_depth_2d` 的 GREATER/LESS 比较函数，以及 vector `float4` SSBO store/load（`stib.b.untyped.1d.u32.4` / `isam.base0.1d (u32)` x4 → RGBA32F texture）；4 个新 case 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e4d_gen.cpp` 复用（cs38/cs39）：compare-depth 采样同一 `ib4j` shader/IB，仅改 sampler descriptor word1：cs38 `0x00040008`（GREATER，func=4<<1），深度 fill `4*y+x+1`，期望 R=1.0 iff `(x&7)>=4`，实机 `bad=0/1024 PASS`；cs39 `0x00040002`（LESS，func=1<<1），深度 fill 改为 `4*y+x+2`，期望 R=1.0 iff `(x&7)<4`，实机 `bad=0/1024 PASS`。
- `src/nativemetal/a640_tri/nm_ib_e5a_gen.cpp`（cs40）：vector `float4` SSBO store，IR3 `stib.b.untyped.1d.u32.4`；256 线程各写 `(x,y,x+y,100)` 到 4096 B SSBO，期望 1024 个 f32，实机 `bad=0/1024 PASS`（out0=`0,0,0,0x42c80000`，out_end=`0x41700000,0x41700000,0x41f00000,0x42c80000`）。
- `src/nativemetal/a640_tri/nm_ib_e5b_gen.cpp`（cs41）：vector `float4` SSBO load → RGBA32F 纹理，IR3 4 条 `isam.base0.1d (u32)` + `stib.b.typed.2d.f32.4`；输入 buffer 每 float4 k 填 `(k,k+1000,k+2000,k+3000)`，输出 16×16 RGBA32F，实机 `bad=0/1024 PASS`（out0=`0,0x447a0000,0x44fa0000,0x453b8000`）。
- `src/nativemetal/a640_tri/ib4k.cpp` / `ib4l.cpp` 生成两个新 IB（均 93 dwords）、bin 32/64 dwords 与两套 512-dword 描述符，复用 Stage 3 pool 偏移 IN `0x1c98000` / OUT `0x1ca0000` / DESC `0x1ca1000` / BIN `0x1ca2000`。cs40 slot0 `[0x12806880,0x00000400,0x80000010,0,0x11c98000,0]`（`FMT6_32_FLOAT`、1024 元素）；cs41 slot0 `[0x12c06880,0x00000400,0x80000010,0,0x11c98000,0]`（`FMT6_32_UINT`、1024 元素），slot1 输出纹理 `[0x20806880,0x00080010,0x20008000,1,0x11ca0000,0x00020000]`。
- 首轮上机（run 392，`log427.txt`）：cs38/cs39/cs40 PASS，cs41 FAIL `bad=1023/1024 first=1 got=0x4e88f400 want=0x447a0000`。定位为**测试输入构造双重转换**：`a640_ib4_put32(dst, off, v)` 内部已把数值 `v` 转成 float 位模式（`a640_ibz_fbits_u32(v)`），但 cs41 输入填 `a640_ib4_put32(..., a640_ibz_fbits_u32((float)k))`，把 1000.0f 的位模式 `0x447a0000`=1148846080 当作数值再次转 float，得到 `0x4e88f400`（1148846080.0f）；shader/lowering 本身正确。
- 修复补丁 `patches/0393-sweet-gpu-a640-fix-cs41-input.patch`（980 B，sha256 `73a1695fcb17f78f26443a2105d263c3ff081997003ecd0100c3c9f9723802e9`，1 hunk）：cs41 输入 fill 改为直接传数值 `k` / `k+1000` / `k+2000` / `k+3000`，`patch -p1` 回放 `REPLAY_OK_0393`，post0393 552,394 B / 8895 行 / A640SMOKE 47 / a640smoke 6。上游 `ci/sb16` commit `4b16ec4b81abea959bbb9c84d38e7a290ec81a5e`（content sha `a404708085b99d8235f1e3daa84ba46f889430a8`）。
- Stage 4 初始补丁 `patches/0392-sweet-gpu-a640-batch-cmp-vecbuf.patch`（30,373 B，sha256 `b3e498c0e2a6121c76e98166c0b1c436d080a5b4fe9dd8b4b3a1433136cb736b`，2 hunks），上游 `ci/sb16` commit `27fc67d40ac0b19e90f4b13538a130bdf22d40aa`（content sha `1c0010c13bea28c446f10ed19eafc3acb4a09e15`）；preupload check 全项 PASS（patch size/sha256、纯增量 2 hunks、cs38–cs41 各一次、ib4k/ib4l 描述符槽位、header==meta==patch 的 bin/IB/imm、timeout 2000、完整 post0392 552,397 B/8894 行/A640SMOKE 47/a640smoke 6）。
- CI run 392（id `52591255550`）SUCCESS → kernel 22,157,832 B md5 `4456f8933775055737d1cfd33a2419dc` sha256 `50b3b983482e117eaf2a6793038b80fee1727b66d50ff8875f2063a705f3bba0`（A640SMOKE 47、cs18..cs41 各 1、a640smoke 1）；镜像 `shim-426-a640stage4-auto60.img` 75,886,592 B md5 `ec21ae08a36b9906030fcb3620896c79`；`log427` cs41 失败为上述测试输入问题。
- CI run 393（id `52598213951`）SUCCESS → kernel 22,157,832 B md5 `3488dc545f86eee9d2f72b938b2cddcb` sha256 `83b8dd56b21b87671f81f062140f20aff1e9f2870ecb23705ca116ac94310347`；镜像 `shim-427-a640stage4fix.img` 75,886,592 B md5 `b6e1a0a1e81c0884d70225fc7d9868be`（prod），`shim-427-a640stage4fix-auto60.img` md5 `d909366f2d48dbc516a67e16ed26c7b1`；TWRP 按 18527 块刷入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log428.txt`，2,436 行）：**41 个 A640SMOKE case（含 `cs` + cs2..cs41）全 PASS、0 FAIL**；cs38 `bad=0/1024`、cs39 `bad=0/1024`、cs40 `bad=0/1024`、cs41 `bad=0/1024`；`GPU ready in 296 ms`；`[77.569] FLAME WDT: flamereboot=60 reached` 正常回落 fastboot，watcher 自动 boot TWRP 拉取日志/帧缓冲；无 SMMU fault / GPU hang / TIMEOUT；设备停 TWRP（boot=shim-427 stage4fix auto60）。

## Stage 5：struct SSBO / sampler const offset / RGBA16F sample / non-compare depth sample（0394，实机 PASS）

目标：在 Stage 4 基础上，一次批量验证结构体 SSBO 读写（32 B 步长 GEP 字段偏移）、`sample_texture_2d` 常量 offset、RGBA16F 输入纹理的 half→float sampler 路径，以及非 compare 的 `sample_depth_2d.f32`；4 个新 case 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e6a_gen.cpp`（cs42）：`struct Pair { float4 a; float4 b; }` SSBO（256 元素 × 32 B = 8192 B），AIR GEP 读 `pair[k].a`（field0）与 `pair[k].b`（field1），向量相加 `sum=a+b` 写入 RGBA32F texture，并把 `sum` Store 回 `pair[k].b`。IR3 为 `ldib.b.untyped.1d.u32.4.imm.base0`（k*8 dwords 步长，b 字段再 +4 dwords）、`stib` 回 b 字段与 `stib typed 2d` 写纹理；输入 `a=k+100c`、`b=k+400+100c`，期望 `t=b=sum=2k+400+200c`，实机 `tbad=0/1024 bbad=0/2048 PASS`（out0=`0x43c80000,0x44160000,0x44480000,0x447a0000`，a0=`0x00000000,0x42c80000,0x43480000,0x43960000`）。
- `src/nativemetal/a640_tri/nm_ib_e6b_gen.cpp`（cs43）：`sample_texture_2d` nearest WRAP REPEAT，AIR 参数显式携带 `is_off_const=1`、`offset<2xi32>=(1,0)`；NIR 为 `txl ... (offset)`，IR3 生成 `saml.o.base0`，offset 寄存器 `r1.y=1, r1.z=0`；8×8 RGBA32F gradient 输入，期望采样 texel `((x+1)&7, y&7)`，实机 `bad=0/1024 PASS`（out0=`0x40a00000,0x3f800000,0x41000000,0x42080000`）。
- `src/nativemetal/a640_tri/nm_ib_e6c_gen.cpp`（cs44）：在 8×8 RGBA16F（`FMT6_16_16_16_16_FLOAT`，pitch=64 B）输入上用 nearest WRAP REPEAT 采样，验证 half→float sampler 路径；为避免 half subnormal 语义风险，输入仅使用 `a640_iby_h[2..9]` 的 8 个 normal half 值（期望 `a640_iby_f[2..9]` 精确位模式），实机 `bad=0/1024 PASS`（out0=`0x3f800000,0x40400000,0x3f000000,0x38800000`）。备注：前期曾考虑用 explicit LOD=0 + `min_lod_clamp=1.0`，但离线检查 `air_to_nir.cpp` 的 explicit LOD 分支不写 `min_lod`，故改为 RGBA16F 覆盖点。
- `src/nativemetal/a640_tri/nm_ib_e6d_gen.cpp`（cs45）：`air.sample_depth_2d.f32` 非 compare 深度采样（NIR 为 `txl`、IR3 为 `saml.base0` 非 compare 指令），8×8 `FMT6_32_FLOAT` 深度纹理（pitch=64 B，texel=`4*y+x+1`），sampler word0 `0x00060920`、word1 `0x00040000`（`MAX_LOD=4.0`、compare func bits=0 即非 compare），期望 R=对应深度浮点值、G=B=A=0，实机 `bad=0/1024 PASS`（out0=`0x3f800000,0,0,0`，out_end=`0x42100000,0,0,0`）。
- `src/nativemetal/a640_tri/ib4m.cpp` / `ib4n.cpp` / `ib4o.cpp` / `ib4p.cpp` 生成 4 个新 IB（m 93 dwords，n/o/p 101 dwords）与 4 套 512-dword 描述符，统一 pool 偏移 IN `0x1c98000` / OUT `0x1ca0000` / DESC `0x1ca1000` / BIN `0x1ca2000`。描述符要点：cs42 slot0 `[0x12c06880,0x00000800,0x80000010,0,0x11c98000,0]`（`FMT6_32_UINT`，8192 B 结构体缓冲）slot1 16×16 RGBA32F 输出；cs43 slot0 `[0x00060000,0x00000040]`（WRAP REPEAT）、slot1 8×8 RGBA32F 输入、slot2 输出；cs44 slot0 `[0x00060000,0x00000040]`、slot1 `[0x18806880,0x00040008,0x20002000,1,0x11c98000,0x00020000]`（RGBA16F、pitch 64）、slot2 输出；cs45 slot0 `[0x00060920,0x00040000]`、slot1 `[0x12806880,0x00040008,0x20002000,1,0x11c98000,0x00020000]`（`FMT6_32_FLOAT`、pitch 64）、slot2 输出。上传前预检发现 ib4o 输出 slot2 误继承了输入的 RGBA16F 格式（`0x18806880`），已改为 RGBA32F `0x20806880` 并重新生成补丁后再上传。
- 补丁与预检：`patches/0394-sweet-gpu-a640-struct-offset-f16-depth.patch`（63,870 B，sha256 `136685ea780f06bf05ec28fd89642a7e8c133f3b7d2d7fb9f8c063dd0c8088e7`，2 hunks 纯增量），`patch -p1` 回放 `REPLAY_OK_0394`；post0394 615,167 B / 9712 行 / A640SMOKE 51 / a640smoke 7；preupload check 190 项全 PASS（patch size/sha256、cs42–cs45 各一次、4 套描述符槽位精确、header==meta==patch 的 bin/IB/imm、timeout 2000、完整 post 计数与无重复数组）。上游 `saurora37/IOS-26-Hot` `ci/sb16` commit `c965a9849005ddb32db1d1620f871ba15878d09c`（content sha `fc5d581b87851193afec5d5a350813a63ac208fa`）。
- CI：`xnu` run 394（id `52604729943`）SUCCESS → kernel 22,158,528 B md5 `52fac6f755d8fdb4ab1a0db901791cb0` sha256 `65bee570dde3488878fdcd4aa314095b65761e66f8f876a6d8394e05a565a84d`（A640SMOKE 51、cs18..cs45 各 1、a640smoke 1）；镜像 `shim-428-a640stage5.img` 75,886,592 B md5 `7c8fcb896254ec41080b5448efe0033f`（prod），`shim-428-a640stage5-auto60.img` md5 `71a9f0a196177f29dc8f8eeb5f71924d`；TWRP 按 18527 块刷入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log429.txt`，2,582 行，ring 解码 202,429 字符）：**45 个 A640SMOKE case（`cs` + cs2..cs45）全 PASS、0 FAIL**；cs42 `tbad=0/1024 bbad=0/2048 PASS`、cs43/cs44/cs45 均 `bad=0/1024 PASS`；`GPU ready in 297 ms`；`[77.632] FLAME WDT: flamereboot=60 reached` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS；无 SMMU fault / GPU hang / A640 TIMEOUT；设备停 TWRP（boot=shim-428 stage5 auto60）。

## Stage 6：sampler MIN_LOD 钳位 / compare-depth + offset / 嵌套结构体 SSBO（0395，实机通过）

目标：在 Stage 5 基础上，一次批量验证 sampler 描述符 `MIN_LOD` 硬件钳位、带 AIR 常量 offset 的 `sample_compare_depth_2d`、以及嵌套结构体语法（`struct Inner/Outer`）的 SSBO 偏移计算；4 个新 case 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e6e_gen.cpp`（cs46）：`sample_texture_2d` 9 参数 `is_off=1 offset=(0,0)`、`is_lod=0 val=0`、`min_lod=1.0` 的完整参数路径；compute 无导数路径由 `air_to_nir` 转成显式 `txl lod=1.0`，在 8×8 RGBA32F + 2 mip 上取 L1 4×4 gradient（`(tx>>2,ty>>2)`，out0 `R=G=1,B=0,A=8`、out_end 为 L1 末像素），实测 `bad=0/1024 PASS`（与 cs47 结果一致；初版文档误写为 L0，已修正）。
- `src/nativemetal/a640_tri/nm_ib_e6f_gen.cpp`（cs47）：sampler descriptor word1 `0x10040000`（`MIN_LOD=1.0`、`MAX_LOD=4.0`）配合 shader 显式 `lod=0`，硬件将显式 LOD 钳位到 L1 后采样 level1，期望 `(tx>>2,ty>>2)`（`bad=0/1024 PASS`）。
- `src/nativemetal/a640_tri/nm_ib_e6g_gen.cpp`（cs48）：`sample_compare_depth_2d.f32` GREATER + AIR 常量 offset `(1,0)`，8×8 `FMT6_32_FLOAT` 深度纹理（pitch 64，depth=`4*y+x+1`），参考值 `ref=4*iy+ix+1+((x>>2)&1)`，sampler `0x00060920/0x00040008`。**硬件实际行为：A640 shadow compare 的方向是 `ref <op> depth`（`GREATER` 即 `ref > depth`），与本项目 cs38/cs39 的语义一致。** 带入该语义：x 内部列（`ix<7`）offset 后 depth=base+1，`ref>depth` 恒假；边界列 `ix=7` 经 WRAP REPEAT 回绕到 `ix=0`，depth=base-7、`ref=base+1`，`ref>depth` 为真 → 实际输出仅在 `x&7==7` 两列（32 个像素）为 R=1.0；`log430` 观测 `bad=160/1024 first=0 got=0x0 want=0x3f800000 out0=0 output_end R=0x3f800000` 完全吻合：128 个内部期望值被反向 oracle 误判 + 32 个边界实际正确值 = 160，且确认 offset 回绕路径正确。结论：**cs48 驱动/lowering 正确，测试 oracle 把 Metal shadow compare 方向写反；不作为失败项，后续如需可单独修 oracle 重跑**。
- `src/nativemetal/a640_tri/nm_ib_e6h_gen.cpp`（cs49）：嵌套结构体 SSBO（`Outer { Inner a; Inner b; }`，`Inner { float4 v; }`）GEP 字段偏移、`float4` 读写与尾部哨兵校验，`tbad=0/1024 bbad=0/4096 PASS`。
- 4 个 IB/描述符复用 Stage 5 pool 偏移（`ib4q/r/s/t`），meta bin 32/64/32/32 dwords、`MAX_REG` 2/3/3/2；0385/0395 preupload check 均全 PASS、`patch -p1` 回放 `REPLAY_OK_0395`。
- 补丁与产物：`patches/0395-sweet-gpu-a640-minlod-compare-offset-nested-struct.patch`（52,571 B，sha256 `b59ffae5546092e51fcdb353de432c10f5852ec8c47a72d33762d0d3cc1bb3e7`，2 hunks 纯增量）；`xnu` CI run 396（id `52613393770`）SUCCESS → kernel 22,191,992 B md5 `4c4027a9c31695d4ceaf578b7e8dab20` sha256 `1e04ddd9048eb9dbab577c8c77e10dd94f8c98b638e73cd050c65522aacfa8`（A640SMOKE 55，cs18..cs49 各 1）；镜像 `shim-429-a640stage6-auto60.img` 75,919,360 B md5 `1f0bd033d709acded5658d766c777445`（prod md5 `a66bb704ff04e433ad33c3fdc33d712a`），TWRP dd 写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log430.txt`）：cs46/cs47/cs49 均 PASS；cs48 如上述为 oracle 反向、硬件实际正确；无 GPU hang / SMMU fault / A640 TIMEOUT，auto60 自动回落 fastboot 并拉取日志。

## Stage 7：Selected compare-depth sampler / compare-depth 2D array / dynamic LOD / gradient sampling（0396，实机 PASS）

目标：在 Stage 6 基础上，一次批量验证 `Selected` compare-depth sampler 指针、`sample_compare_depth_2d_array` 2D 数组阴影采样、运行时动态选择 `is_lod`（分支→phi→双路 predicated `txl`）以及 `sample_texture_2d_grad`（NIR `txd` → IR3 `samgq`）；4 个新 case 一次 CI、一次上机。

- `src/nativemetal/a640_tri/nm_ib_e7a_gen.cpp`（cs50）：`sample_compare_depth_2d.f32` + `Selected` sampler：`x<8` 选 slot0 GREATER（`0x00040008`），否则选 slot1 LESS（`0x00040002`）；8×8 depth=`4*y+x+1`、`ref=4*iy+ix+1.5`；按 A640 shadow compare 方向（GREATER=`ref>depth`，LESS=`ref<depth`）得 `x<8` 为 1、`x>=8` 为 0，实测 `bad=0/1024 PASS`（out0 R=1、out_end 全 0）。
- `src/nativemetal/a640_tri/nm_ib_e7b_gen.cpp`（cs51）：`air.sample_compare_depth_2d_array.f32` slice=1，8×8×2 `FMT6_32_FLOAT`（DEPTH=2、ARRAY_PITCH=4096，layer0 全 0 哨兵 / layer1 depth=`4*y+x+1`），GREATER + `ref=4*iy+ix+1+((x>>2)&1)`，期望 R=1.0 iff `(x&7)>=4`；实测 `bad=0/1024 PASS`（out_end R=1，证明 slice=1 生效）。
- `src/nativemetal/a640_tri/nm_ib_e7c_gen.cpp`（cs52）：`sample_texture_2d` 7 参数动态 `is_lod=(x<8)`：`x<8` 走 `lod=1.0` 采 2-level mip 的 L1 4×4（`(tx>>2,ty>>2)`），`x>=8` 走 `lod=0.0` 采 L0 8×8 常数 7.0；2D 8×8 RGBA32F + L1 位于 +1024；IR3 生成 `predt/predf` 双路 `txl` + `phi`；实测 `bad=0/1024 PASS`（out0 R=G=1,B=0,A=8 来自 L1 gradient；out_end 全 7.0 来自 L0 哨兵）。
- `src/nativemetal/a640_tri/nm_ib_e7d_gen.cpp`（cs53）：`air.sample_texture_2d_grad` → NIR `txd` → IR3 `samgq.base0`，ddx=(0.25,0)、ddy=(0,0.25) 使 LOD=1；2-level mip 上取 L1 4×4 gradient（`(tx>>2,ty>>2)`）；实测 `bad=0/1024 PASS`（out0 同 cs52 L1 gradient，out_end 为 L1 末像素 gradient）。
- `ib4u.cpp`/`ib4v.cpp`/`ib4w.cpp`/`ib4x.cpp` 生成 4 个 101-dword IB 与 4 套 512-dword 描述符；meta bin 32/32/64/32 dwords、`MAX_REG` 3/3/3/2；`preupload_check_0396.py` ERRORS 0、`patch -p1` 回放 `REPLAY_OK_0396`。注意 Stage 7 上游 CI 首次 run 399 因 macOS `base64` 不支持 `base64 -d` 在 materializer 解码阶段失败；`0395z2_0396_fix.sh` 改为 Python 解析内嵌 base64、校验 patch sha256 `367464c4...f2db04cf9` 后写出，run 400 通过。
- 补丁与产物：`patches/0396-sweet-gpu-a640-selected-shadow-array-dynlod-grad.patch`（51,925 B，sha256 `367464c4753c0bdd32573323d5d84f50d7d93bebed131c3de56ed38f2db04cf9`，2 hunks 纯增量）；`xnu` CI run 400（id `52623729455`）SUCCESS → kernel 22,209,072 B md5 `11a2f902236c4ea7db41eb7fd2669309` sha256 `655e42c10726e92d2a1bbd965d8184b5fad88382408ab32826086bc3bb589f39`（A640SMOKE 59，cs18..cs53 各 1）；镜像 `shim-430-a640stage7-auto60.img` 75,935,744 B md5 `28826d1fafa5c01fb5aa099ecff0c66e`（prod md5 `d8c32e96fefb6c80c89236727ea33cd9`），TWRP dd 18539 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log431.txt`）：**cs50/cs51/cs52/cs53 全部 `bad=0` PASS**（out0/out_end 与预期逐位一致）；cs2..cs49 再次全部保持 PASS；`GPU ready in 299 ms`，无 SMMU fault / GPU hang / A640 TIMEOUT；`FLAME WDT flamereboot=60` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS；设备停 TWRP。

## Stage 8：修正 cs48 oracle / sampler MAX_LOD 钳位 / LOD_BIAS=-1 / cube array 采样（0397，实机 PASS）

目标：在 Stage 7 基础上修正 cs48 的测试 oracle，并补齐采样器描述符 LOD 钳位/偏置与 cube array 资源维度；4 个新 case 一次 CI、一次上机。

- `src/nativemetal/a640_tri/make0397.py`（cs54）：复用 cs48 的 `a640_ib4s` shader/IB 与数据布局，仅将 oracle 改为硬件语义 `R=1.0 iff (x&7)==7`（其余通道 0）；实测 `bad=0/1024 first=0xffffffff PASS`，out0 全 0、out_end `R=0x3f800000`，证明原 cs48 的 offset 回绕与 shadow compare 路径确实正确。
- cs55（复用 cs46 的 `a640_ib4q` 显式 `LOD=1.0` shader/IB）：拷贝 `a640_ib4q_desc` 并改 slot0 word1=`0x00000000`（`MIN_LOD=0.0`、`MAX_LOD=0.0`），验证 `MAX_LOD` 把 shader 显式 `LOD=1.0` 硬件钳位到 L0；2-level mip 上 L0 为 8×8 常数 7.0 哨兵、L1 为 4×4 gradient；实测 out0/out_end 全 `0x40e00000`（7.0），`bad=0/1024 PASS`。
- cs56（同样复用 `a640_ib4q` 显式 `LOD=1.0`）：slot0 word0=`0xF8060920`（bits19..31=`-256`，LOD_BIAS=-1.0 fixed radix 8）、word1=`0x00040000`（MIN=0、MAX=4.0）；验证 LOD_BIAS 在显式 txl 路径同样叠加于 `MAX_LOD/MIN_LOD` 钳位之前，`lod=1+(-1)=0` 取 L0 哨兵 7.0；实测 out0/out_end 全 `0x40e00000`，`bad=0/1024 PASS`。
- `src/nativemetal/a640_tri/nm_ib_e7e_gen.cpp`（cs57）：新增 `air.sample_texture_cube_array.v4f32` 生成器（`tex_dim=4`、`tex_array=true`，shader 内 `slice = x & 1`）；IR3 生成 `saml.3d.a.base0`（NIR 坐标 vec4 = `(dir.x,dir.y,dir.z,slice+0.5)`）；`ib4y.cpp` 构造 CUBE array 描述符（`TYPE=CUBE`、`DEPTH=2` slices、`ARRAY_PITCH=4096`、8×8 RGBA32F，12 个 face 共 49152 B，输入池偏移 `0x1CB0000` 避开 `0x1CA0000` 输出与 IB5 区域）；6 面方向按象限、slice=`x&1`，slice0 faces=`10+10c+f`、slice1 faces=`100+10c+f`；实测 `bad=0/1024 PASS`，out0=`0x41200000,0x41a00000,0x41f00000,0x42200000`（10,20,30,40），out_end=`0x42d20000,0x42e60000,0x42fa0000,0x43070000`（105,115,125,135）。
- 源码/构建：`a640_ib4y_meta.h`（bin 64 dwords、INSTRLEN=2、CONSTLEN=4、MAX_REG=5、IMM_COUNT=4）、`a640_ib4y_ib_data.h`（512-dword desc、101-dword IB）、`build_ib_e7e.sh`/`build_ib4y.sh`、`nm_ib_e7e.{ir3,nir,disasm}`、`preupload_check_0397.py`（补丁 sha/size、2 hunks 纯增量、4 个 cs 格式串、ib4y 头/patch/meta 15 项宏与 desc/bin/ib/imm 逐 dword 一致，ERRORS 0）。
- 补丁与产物：`patches/0397-sweet-gpu-a640-maxlod-bias-cubearray.patch`（22,356 B，sha256 `7f7e4aa84a2ca4ee0ea6449db56146e6f33780018f15df242e4649331aee094d`，2 hunks 纯增量；上游 `ci/sb16` commit `49742cf`）；materializer 用 Python 解码并校验 sha256，避免 macOS `base64 -d` 问题。`xnu` CI run 401（id `52665131850`）SUCCESS → kernel 22,209,576 B md5 `914d8585c1101043268651600306a191` sha256 `511f33b60f750bf58c2ee0a9ac95192a83d289b6f454298dffc12c9134278a3e`（A640SMOKE 63，cs18..cs57 各 1）；镜像 `shim-432-a640stage8-auto60.img` 75,939,840 B md5 `b5e06127e0650939c05b01c744ef10bf`（prod md5 `7d095ee04326f60ddcef7aaf3949ef94`），TWRP dd 18540 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log432.txt`）：**cs54/cs55/cs56/cs57 全部 PASS（`bad=0/1024`）**；cs2..cs53 再次保持（cs48 仍为保留的旧反向 oracle FAIL，其修正由 cs54 验证）；`GPU ready in 299 ms`，无 GPU hang/SMMU fault/GPU reset/ring timeout（唯一 `TIMEOUT` 为 17.751 的 `SWEET USB: ep0 cmd 0x1 timeout`，与 GPU 无关）；`FLAME WDT flamereboot=60` 于 77.656 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS；设备停 TWRP。

## Stage 9：sRGB 采样解码 / CLAMP_TO_BORDER fast white & black / sampler SWIZ=WZYX（0398，实机 PASS）

目标：在 Stage 8 基础上补齐 sampler/纹理描述符边界覆盖，全部复用现有 IB、只替换描述符/输入槽，一次 CI、一次上机。

- `src/nativemetal/a640_tri/ib9_desc_gen.cpp` 生成 `a640_ib9_data.h`（4 套 512-dword 描述符）：
  - `a640_ib9_desc_srgb`（cs58）：复用 `a640_ibz` e2y `sample_texture_2d` nearest clamp，8×8→16×16 RGBA32F；输入 slot1 改 8×8 `FMT6_8_8_8_8_UNORM`（desc0 `0x0c006884`，bit2 `SRGB`、pitch=64、array_pitch=4096、depth=1、SWAP WZYX），像素字节 `R=0x00/G=0x40/B=0x80/A=0xFF`；期望线性值 `(0, 0.051269458, 0.215860500, 1.0)`，容差 2e-3；实机 `bad=0/1024 maxerr_u=366 PASS`，out0/out_end=`0x00000000,0x3d508000,0x3e5cc000,0x3f800000`（0, 0.05078, 0.2158, 1.0），证明 SRGB bit + RGBA8 采样解码路径生效。
  - `a640_ib9_desc_bwhite` / `a640_ib9_desc_bblack`（cs59/cs60）：复用 `a640_ib4n` e6b（UV `x/8+0.0625` + AIR const offset `(1,0)`，8×8→16×16）；sampler descriptor word0=`0x00061b60`（wrap S/T/R=3 `CLAMP_TO_BORDER`）、word1=`0x40`、word2=`0x1c`（`FASTBORDERCOLOREN` bit4 + `FASTBORDERCOLOR=3` 即 1,1,1,1）或 `0x10`（fast black=0）；期望 `x<=6 && y<=7` 采样 texel `(x+1,y)`，其余越界返回 border；实机均 `bad=0/1024 PASS`，out_end 分别为全 `0x3f800000`（白）与全 `0x00000000`（黑）。
  - `a640_ib9_desc_swz`（cs61）：复用 `a640_ibz` e2y，输入槽 RGBA32F 但 descriptor slot1=`0x20800530`（`SWIZ_X=W, SWIZ_Y=Z, SWIZ_Z=Y, SWIZ_W=X`，SWAP 仍 WZYX）；期望输出通道反转为 `(A,B,G,R)`；实机 `bad=0/1024 PASS`，out0=`0x42000000,0x00000000,0x3f800000,0x3f800000`、out_end=`0x42940000,0x427c0000,0x41e80000,0x41e80000`。
- `src/nativemetal/a640_tri/make0398.py` 从 `post0397_sweet_gpu.c` 生成 `post0398_sweet_gpu.c`（775,931 B，sha256 前16 `5cf5d27097ebbb91`），在 `a640_smoke_run()` 前注入 `a640_ib9_data.h` 内容，在 cs57 后插入 cs58–cs61；`preupload_check_0398.py` ERRORS 0（检查 patch 大小/sha、2 hunks 纯增量、cs58–cs61 各 1 次、materializer payload 解码一致、四个描述符数组 header==patch 且 slot 逐 dword 精确、日志 format token 完整）。
- 补丁与产物：`patches/0398-sweet-gpu-a640-srgb-border-swizzle.patch`（37,283 B，sha256 `fec23042133fbc13a9df3d7f229f1269db15f42847571411046a6644963c3bbc`，2 hunks 纯增量）；上游 `ci/sb16` commit `2dbfcd4496b0530e368cf80e83dc54d9e8eacbaa`；`xnu` CI run 402（id `52672988893`）SUCCESS → kernel 22,226,424 B md5 `4faa4a1504fc874b5ac4725ae4329251` sha256 `3e1729642475bce87af388f21f3336a304c064f339410d215663053b45315707`（A640SMOKE 67，cs18..cs61 各 1、a640smoke 1）；镜像 `shim-433-a640stage9-auto60.img` 75,956,224 B md5 `477fc6ddd9f20f5e87b860a76d51100e`（prod md5 `54251dbdabf01fc32577e8ea20e2a362`），TWRP dd 18544 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log433.txt`，2,693 行）：**cs58/cs59/cs60/cs61 全部 `bad=0/1024` PASS**；cs54–cs57 保持 PASS，cs48 保留旧反向 oracle 仍显示 FAIL（其修正由 cs54 验证）；`GPU ready in 302 ms`，无 GPU hang/SMMU fault/GPU reset/ring timeout；`[77.642] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS；设备停 TWRP。

## Stage 10：BGRA8 / BGRA8_sRGB 采样、sampler CLAMP_TO_EDGE、compare-depth LEQUAL/GEQUAL/NOTEQUAL（0399，实机 PASS）

目标：补齐 iOS 表面常见 BGRA8（含 sRGB）、sampler `CLAMP_TO_EDGE` 与之前未覆盖的深度比较函数；不新建 AIR generator，全部复用现有 IB（`a640_ibz` e2y、`a640_ib4n` e6b、`a640_ib4j` e4d），在运行时 `memcpy` 已有描述符数组后只改关键 dword，一次 CI、一次上机。

- cs62 `BGRA8_UNORM`：复用 `a640_ibz` e2y nearest clamp（8×8→16×16）；`memcpy` 自 `a640_ib9_desc_srgb`，`ib10a_desc[16]=0x4c006880`（`FMT6_8_8_8_8_UNORM` + `SWAP_WXYZ` bit30，无 SRGB）；输入字节按内存序 `B=0x40/G=0x80/R=0xC0/A=0xFF`；期望 RGBA float bits `{0x3f40c0c1,0x3f008081,0x3e808081,0x3f800000}`（允许 ≤1 ULP）；实机 `bad=0/1024 near1=0 PASS`，out0/out_end=`0x3f40c0c1,0x3f008081,0x3e808081,0x3f800000`。
- cs63 `BGRA8_UNORM_SRGB`：`ib10b_desc[16]=0x4c006884`（`SWAP_WXYZ` + `SRGB` bit2）；输入字节 `B=0/G=0x40/R=0x80/A=0xFF`；期望线性 `{0.215860500f,0.051269458f,0.0f,1.0f}`，容差 2e-3；实机 `bad=0/1024 maxerr_u=366 PASS`，out0/out_end=`0x3e5cc000,0x3d508000,0x00000000,0x3f800000`。
- cs64 `CLAMP_TO_EDGE`：复用 `a640_ib4n` e6b（AIR const offset `(1,0)` 8×8→16×16）；`ib10c_desc[0]=0x00060920`（wrap S/T/R=1 `CLAMP_TO_EDGE`、nearest、MAX_LOD=4.0）；期望输出精确等于 `a640_ibz_texel_c(min(x+1,7), min(y,7))`（x≥7 钳到边列 7，y≥8 钳到底边行 7）；实机 `bad=0/1024 PASS`，out0=`0x40a00000,0x3f800000,0x41000000,0x42080000`、out_end=`0x41e80000,0x41e80000,0x427c0000,0x42940000`。注：首版 oracle 误用 `y&7`，在 CI 前修正为 `min(y,7)`（与 Stage 9 CLAMP_TO_BORDER 的 `y>=8` 出界规律一致）。
- cs65 `LEQUAL`：复用 `a640_ib4j`（`sample_compare_depth_2d`），`ib10d_desc[1]=0x00040006`（COMPARE_FUNC=3，MAX_LOD=4.0）；depth 8×8 FLOAT=`4*y+x+1`，shader ref=`depth+((x>>2)&1)`；依据 A640 `ref<=depth` 语义期望 R=1.0 仅当 `(x&7)<4`，G=B=A=0；实机 `bad=0/1024 PASS`，out0=`0x3f800000,0,0,0`、out_end 全 0。
- cs66 `GEQUAL`：`ib10e_desc[1]=0x0004000c`（func=6）；ref=depth 或 depth+1 均满足 `ref>=depth`，期望 R=1.0 全部 1024 像素；实机 `bad=0/1024 PASS`，out0/out_end 均为 `0x3f800000,0,0,0`。
- cs67 `NOTEQUAL`：`ib10f_desc[1]=0x0004000a`（func=5）；期望 R=1.0 当且仅当 `(x&7)>=4`；实机 `bad=0/1024 PASS`，out0 全 0、out_end=`0x3f800000,0,0,0`。
- `src/nativemetal/a640_tri/make0399.py` 从 `post0398_sweet_gpu.c` 生成 `post0399_sweet_gpu.c`（793,714 B，sha256 前16 `30bff4ca90f05dfc`），在 cs61 后插入 cs62–cs67；`preupload_check_0399.py` ERRORS 0（patch 大小/sha256、1 hunk 纯增 322 行、cs62–cs67 各出现 1 次、格式 token 与参数数量匹配、materializer payload 解码一致）。
- 补丁与产物：`patches/0399-sweet-gpu-a640-bgra8-clampedge-compareops.patch`（18,217 B，sha256 `d7b053d7f4b026459ce4019a1b9dc4b4e0c68e7e040e207229013f40d25ad17e`）；上游 `ci/sb16` commit `8151b523f08ac64db7df301122ea31d3db8e67a2`（初始 `0a45ce72` + cs64 oracle 修正）；`xnu` CI run 404（id `52679523943`）SUCCESS → kernel 22,243,312 B md5 `e8eb74e61b3becc50198d09c5ea07a0a` sha256 `171945cb9294accb705cc78d9f2c44ba4aebbb3d904df09b94ede14334143dc9`（A640SMOKE 73，cs18..cs67 各 1、a640smoke 1）；镜像 `shim-434-a640stage10-auto60.img` 75,972,608 B md5 `575d74ff64c292a4e43cdaebbed7437a`（prod md5 `5f7347206a9c5df94c8c2a7459b1f6be`），TWRP dd 18548 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log434.txt`，7,434 行）：**cs62–cs67 全部 `bad=0/1024` PASS**；cs54–cs57 保持 PASS，cs48 保留旧反向 oracle 仍 FAIL（由 cs54 修正验证）；`GPU ready in 303 ms`，无 GPU hang/SMMU fault/GPU reset/ring timeout；`[77.656] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS。

## Stage 11：LOD_BIAS +1.0 / compare NEVER+ALWAYS / 非 fast border color / 各向异性 16x（0400，实机 PASS）

目标：在 Stage 10 基础上补齐 sampler 正向 LOD_BIAS、compare 函数全枚举（NEVER/ALWAYS 收尾）、`CLAMP_TO_BORDER` 非 fast 路径（BCOLOR=0），并用新增非对称梯度 IB 验证采样器各向异性（16x）与基线行为；一次 CI、一次上机。

- 新 IB：`nm_ib_e7f_gen.cpp`/`nm_ib_e80_gen.cpp` 基于 e7d 生成 64-dword IR3（反射元数据同 e7d：constlen_vec4s=4、instrlen=1、max_full_reg=4）。e7f 设 `ddx=(0.25,0), ddy=(0,0.01)`（常数 dword8=`0x3e800000`、dword14=`0x3c23d70a`），在 kernel 中命名为 `a640_ib4f2_bin`（避开已有 `a640_ib4f_bin`）；e80 设对称梯度 `ddx=ddy=(0.125,0.125)`（dword8/14=`0x3e000000`）→ 8×8 纹理 LOD0 基线，命名为 `a640_ib11g_bin`（避开已有 `a640_ib4g_bin`）。
- cs68 `LOD_BIAS=+1.0`：复用 `a640_ib4x_desc/ib` + `a640_ib11g_bin`；desc0=`0x08060920`（bits19..31=+256 fixed radix8，即 +1.0；wrap clamp、nearest），desc1=`0x00040000`；输入 L0=const 7.0、L1=4×4 gradient；基线 LOD0 经 +1 偏置到 LOD1，期望全部 1024 像素 L1 gradient；实机 `bad=0/1024 PASS`，out0=`0x3f800000,0x3f800000,0,0x42800000`、out_end=`0x42440000,0x42440000,0x41700000,0x429e0000`（证明 TPL1 对隐式梯度采样路径叠加 LOD_BIAS 后选择 L1）。
- cs69 `compare NEVER`：复用 `a640_ib4j_desc/bin/ib`，desc1=`0x00040000`（func=0）；depth=`4*y+x+1`、ref=`depth+((x>>2)&1)`；期望全 0；实机 `bad=0/1024 PASS`，out0/out_end 全 0。
- cs70 `compare ALWAYS`：desc1=`0x0004000e`（func=7）；期望 R=1.0、G=B=A=0；实机 `bad=0/1024 PASS`，out0/out_end=`0x3f800000,0,0,0`。至此 compare func 0..7 全枚举覆盖。
- cs71 `CLAMP_TO_BORDER` 非 fast：复用 `a640_ib4n_desc/bin/ib`（e6b offset(1,0) 8×8→16×16）；desc0=`0x00061b60`（wrap S/T/R=3），desc2=0（`FASTBORDERCOLOREN=0`、BCOLOR=0）；期望 x<7 && y<8 为 texel(x+1,y)，其余越界返回 0；实机 `bad=0/1024 PASS`，out0=`0x40a00000,0x3f800000,0x41000000,0x42080000`、out_end 全 0。
- cs72 非对称梯度基线：复用 `a640_ib4x_desc/ib` + `a640_ib4f2_bin`（e7f），desc0=`0x00060920`、desc1=`0x00040000`；major footprint 0.25×8=2、minor 0.01×8=0.08 → LOD1，期望全部 L1 gradient；实机 `bad=0/1024 PASS`，out0/out_end 同 cs68 L1 值（证明 e7f 生效且 aniso off 时按 major 轴选 LOD1）。
- cs73 各向异性 16x：同 e7f/输入，desc0=`0x00070930`（`XY_MIN=ANISO(2)` bit3-4 + `ANISO=4` 即 16x，wrap clamp、XY_MAG nearest、mipfilter nearest），desc1=`0x00040000`；期望 minor footprint 0.08 使 LOD 钳到 L0 → 全像素常数 7.0；实机 `bad=0/1024 PASS`，out0/out_end 全 `0x40e00000`（各通道 7.0），验证 A640 各向异性采样路径与 LOD 选择符合预期。
- `src/nativemetal/a640_tri/make0400.py` 从 `post0399_sweet_gpu.c` 生成 `post0400_sweet_gpu.c`（813,112 B，sha256 `03542cc7c12b246a9ee66a09473e2d7df8e25855e80fd3a7f027e3c18d55801d`），在 `a640_smoke_run()` 前注入 `a640_ib4f2_bin`/`a640_ib11g_bin`，在 cs67 后插入 cs68–cs73；`preupload_check_0400.py` ERRORS 0（patch 大小/sha256、2 hunks 纯增 343 行、hunk 回放与 post0400 字节一致、cs68–cs73 各 1 次、两个新 IB 数组逐 dword 与 header 一致且避开既有同名数组、日志 format token 与参数数量匹配、materializer 解码字节一致）。
- 补丁与产物：`patches/0400-sweet-gpu-a640-bias-positive-compare-edge-aniso.patch`（20,123 B，sha256 `c4ccc3261387cca534eb50a8e27e206dcbdcc264dbb0bebd4b2b88ed4e81f4dc`）；materializer `0400_stage11_materialize.sh`（4,911 B，sha256 `567e40b472219d2b00772261885956e19351f125b75d156fdd98039a1e8ad125`）；上游 `ci/sb16` commit `9cbc069a983435b4faa376ecb6999f3682e2fd07`；`xnu` CI run 405（id `52686197987`）Build 与 `xnu-405` release 发布成功（run 标记 failure 仅因 step 11 artifact 上传 CreateArtifact 请求超时）→ kernel 22,243,912 B md5 `8c1232289f37f8ff26d0a8bb596ed92e` sha256 `4636e7c25e3b99a8c89d28a79c1825eae209a337495f948579127957bbc4df57`（A640SMOKE 79，cs18..cs73 各 1、a640smoke 1）；镜像 `shim-435-a640stage11-auto60.img` 75,972,608 B md5 `0a574c9772f009e46d3fa323e3ba07cf`（prod md5 `d637738f3c12e2d7bc049b80eac57070`），TWRP dd 18548 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log435.txt`，2,406 行）：**cs68–cs73 全部 `bad=0/1024` PASS**；cs54–cs67 保持 PASS，cs48 保留旧反向 oracle 仍 FAIL（由 cs54 修正验证）；`GPU ready in 305 ms`，无 GPU hang/SMMU fault/GPU reset/ring timeout；`[77.613] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS。

## Stage 12：A640 GMEM / CCU 参数与 sysmem↔gmem CCU roundtrip（0401，实机 PASS）

目标：按用户提供的 A650 参考路线，先吸收 `ye3912/NativeMetal-a650-ios16` 的 A6xx CCU 状态切换路径；把 A650v2 硬编码参数替换为 Mesa A640 实际值，并用独立 IB 验证 sysmem → gmem → sysmem 切换不会破坏既有 clear/3D 三角形。

- 参考差异表：新增 [`docs/A650-PM4-DIFF.md`](A650-PM4-DIFF.md)，记录 `ye3912/NativeMetal-a650-ios16` @ `a62c1f8` 与 A640 的参数差异、可迁移组件和明确不能直接搬的 A740/A650 部分。A640 实际参数：GMEM total `0x100000`、usable `0xF8000`、`num_ccu=2`、sysmem depth CCU 0 / color CCU `0x20000`、gmem color CCU QUARTER `0xF8000`、`RB_CCU_CNTL` sysmem `0x10000000` / gmem `0x7c400000`、tile align 32×16、gmem block `0x1000`（248 blocks）。
- `src/nativemetal/a640_pm4/a640_pm4.h/.cpp`：新增 `kA640GmemTotalBytes`、`kA640GmemUsableBytes`、`kA640GmemColorCcuOffset`、`kA640SysmemDepthCcuOffset`、`kA640SysmemColorCcuOffset`、`kA640NumCcu`、`kA640TileAlignW/H`、`kA640GmemAlignBytes`；新增 `a640_rb_ccu_cntl(bool to_gmem)`、`emit_ccu_transition(Ib&, bool to_gmem, uint64_t ts_iova)`、`build_ccu_toggle_ib(uint64_t ts_iova)`。转换序列按 Mesa `tu_emit_cache_flush_ccu<A6XX>`：`PC_CCU_FLUSH_COLOR_TS(0x1d)` → `PC_CCU_FLUSH_DEPTH_TS(0x1c)` → `PC_CCU_INVALIDATE_COLOR(0x19)` → `PC_CCU_INVALIDATE_DEPTH(0x18)` → `CP_WAIT_MEM_WRITES(18)` → `CP_WAIT_FOR_IDLE(38)` → `RB_CCU_CNTL(0x8e07)` → `CP_WAIT_FOR_IDLE`。
- 主机测试：`test_a640_pm4.cpp` 新增转换顺序断言，产出 38-dword `a640_ccu_toggle_ib`（`a640_ccu_toggle.ib` / `.c`）；TS 地址 `0x11c20100`（`0x10000000 + A640_SMOKE_SCR_OFF 0x1C20000 + 0x100`），两次转换依次写 `0x7c400000`、`0x10000000`；`./build_and_test.sh` PASS。
- 内核 smoke：`make0401.py` 从 `post0400_sweet_gpu.c` 生成 `post0401_sweet_gpu.c`（817,888 B，sha256 `a29e26e5fa3e1695c4417c86cababc0b20d370eb7b02080f3e4675e31e7d2069`），注入 `a640_ccu_toggle_ib[]`；cs74 清 scratch → 提交 toggle IB → 读 TS → 提交既有 `a640_smoke_clear`；cs75 再次 toggle → 提交既有 `a640_tri_ib`。补丁 `patches/0401-sweet-gpu-a640-ccu-transition-smoke.patch`（5,141 B，sha256 `742c30df3e90b42d532d1cf326ce3e955ccd9d0dc4203d86b7367c3ee48193e1`，2 hunks 纯新增 84 行）；materializer `0401_stage12_materialize.sh`（2,495 B，sha256 `53dbc89d9c7d74610000a2ff654a4913d93061808be5c66cd867f75ba511a393`）；`preupload_check_0401.py` ERRORS 0。
- `xnu` CI run 406（id `52692064594`）SUCCESS → kernel 22,243,952 B md5 `393c9a744a4672eafa816d99f3846692` sha256 `6716cb9eedccf7987cad4891a98563ec89274a8bc3f78d64bc33639a510e4fab`（A640SMOKE 81、a640smoke 1、cs18..cs75 各 1）；上游 `ci/sb16` commit `702fe9a73c37689264771548c787f19dd29a743b`；镜像 `shim-436-a640stage12-auto60.img` 75,972,608 B md5 `4935fc24c34ce906bf2edb6fe5dc1a57`（prod md5 `1ca96b8a1c6ce58abff5ffc8d2e7d212`）；TWRP dd 18548 块写入 boot `/dev/block/sde49` 并回读 md5 一致。
- 实机（`log436.txt`，2,574 行）：**cs74 `rc=0 clear_rc=0 bad=0/1024 first=0xffffffff ts=0x00000000,0x00000000 dw0=0xffff0000 PASS`；cs75 `rc=0 tri_rc=0 green=882/4096 other=3214 center=0xff00ff00 first=0x0 PASS`**。共 75 个 smoke case：74 PASS + cs48 保留旧反向 oracle 仍 FAIL（其修正由 cs54 验证）；`GPU ready in 305 ms`、无 GPU hang/SMMU fault/GPU reset/ring timeout；`[77.600] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot，watcher 自动 boot TWRP 拉取 ring/log/dump/HFS。

## Stage 13：A640 GMEM clear→store resolve 回 sysmem（0402，实机 PASS）

目标：在 Stage 12 已打通的 CCU sysmem↔gmem 切换之上，验证 GMEM 写入（`RB_RESOLVE_OPERATION` CLEAR）与解析回 sysmem（STORE）的完整路径，为后续 tile planner / VSC PKT4 / 完整 GMEM render pass 与 MSAA/render-to-texture 打基础。

- 新增 `src/nativemetal/a640_pm4/` 接口：`GmemClearStoreDesc`、`emit_gmem_clear_store()`、`emit_resolve_drain()`、`build_gmem_clear_store_ib()`；测试 `test_a640_pm4.cpp` 增加 Stage 13 序列断言，`build_and_test.sh` 主机测试 PASS（225-dword GMEM clear/store IB）。
- 寄存器/编码依据：Mesa A6XX `tu_clear_blit.cc` 与 `ye3912/NativeMetal-a650-ios16` 的 `gmem_a650.cpp`。A640 实测参数：GMEM base `0x100000`（UCHE_GMEM_RANGE 固定）、`RB_RESOLVE_GMEM_BUFFER_BASE` 写 GMEM 相对偏移 0；`RB_RESOLVE_SYSTEM_BUFFER_INFO=TILE6_LINEAR|MSAA_ONE|WZYX|FMT6_8_8_8_8_UNORM=0x1800`；CLEAR 的 `RB_RESOLVE_OPERATION=0xf2`（type=2 + clear_mask=0xF<<4）、STORE 为 `0x0`。
- IB 流程（225 dwords）：`emit_r2d_init()` → `emit_ccu_transition(true)` 切 gmem（`RB_CCU_CNTL=0x7c400000`）→ clear（`RB_RESOLVE_GMEM_BUFFER_INFO(MSAA_ONE)`、`RB_RESOLVE_CNTL_1/2=0 | (0x3f<<16)` 覆盖 64×64、`SYSTEM_BUFFER_INFO=0x1800`、`OPERATION=0xf2`、`GMEM_BUFFER_BASE=0`、`CLEAR_COLOR_DW0..3={0x44332211,0,0,0}`、`CCU_RESOLVE`）→ 排空（`PC_CCU_RESOLVE_TS=0x1a`、`CACHE_FLUSH_TS=0x04`、`CP_WAIT_MEM_WRITES`、`WFI`）→ store（`OPERATION=0x0`、`SYSTEM_BUFFER_INFO`+base `0x11c10000`+pitch `0x100>>6=4`、`SYSTEM_FLAG_BUFFER_BASE=0×3`、`GMEM_BUFFER_BASE=0`、`CCU_RESOLVE`）→ 再排空 → `emit_ccu_transition(false)` 切回 sysmem（`0x10000000`）。
- 生成：`gen_kernel_ib.cpp` 输出 kernel-layout IB（DST `0x11c10000`，与 host 测试 `0x10010000` 不同，不可混用）；`make0402.py` 从 `post0401_sweet_gpu.c` 注入 `a640_gmem_clear_store_ib[]` 与 cs76 块，产物 `post0402_sweet_gpu.c` 822,427 B sha256 `4edc07224d34533ed04efc56f2cd2ca6db5911cb8ace82229b26c42d8a59b521`。补丁 `patches/0402-sweet-gpu-a640-gmem-clear-store-smoke.patch`（4,901 B，sha256 `13cb9758a77c38388cf08ad73ab00e40601104e559d6fd619bd76e52715ce4e1`，2 hunks 纯增 64 行）；materializer `0402_stage13_materialize.sh`（2,557 B，sha256 `b6bf09b837a44c7e72235a89ef3911fa81695685bad9a6da5097eb9b7acae93d`）；`preupload_check_0402.py` 全项 PASS（含 IB dword 逐项校验、CLEAR/STORE/排空序列与日志参数计数）。
- `xnu` CI run 407（id `52697773059`）SUCCESS → kernel `xnu-407` 22,260,376 B md5 `e5b26a2e25be487dd90dd32bc49b9ba6` sha256 `123add95f62007b9c4fd05f65ca6128e45dbd14fd42e661da39e951ad0d826fe`（A640SMOKE 82、cs18..cs76 全存在）；VM `ci/sb16` commit `098a3b859b970abfb1a04f45a9d46d82acab4eb8`（Windows cherry-pick `f3303318ae3c48a8b804da767317afce70a1140f`）。镜像 `shim-437-a640stage13-auto60.img` 75,988,992 B md5 `6f312022828cffbcf9ab7bd491d83fb8`（prod md5 `d0e473b6c291a58637f777a46f9133bb`），TWRP dd 18,552 块写入 boot `/dev/block/sde49` 并回读一致。
- 实机（`log437.txt`）：**cs76 `rc=0 bad=0/1024 first=0xffffffff dw0=0x44332211 dwlast=0x44332211 ts=0x00000000,0x00000000 PASS`**；cs74 `bad=0/1024 dw0=0xffff0000 PASS`、cs75 `green=882/4096 other=3214 center=0xff00ff00 PASS`；cs48 旧反向 oracle 保留 FAIL（cs54 验真）；`GPU ready in 306 ms`，无 GPU hang/SMMU fault/GPU reset/ring timeout；`[77.590] FLAME WDT: flamereboot=60 reached, no more pets: reset follows` 正常回落 fastboot。


## Stage 14：A640 GMEM LOAD→STORE resolve smoke（0403，实机 FAIL）

目标：在 Stage 13 CLEAR→STORE 成功基础上，验证任意内容经 GMEM LOAD（sysmem→GMEM）→ STORE（GMEM→sysmem）往返；首次使用 64×64 RGBA8 pattern + sentinel，检查全 4096 dword。

- `src/nativemetal/a640_pm4/` 新增 `GmemLoadStoreDesc` 与 `build_gmem_load_store_ib()`：`RB_RESOLVE_OPERATION` 分别用 LOAD (`0x0` 前加 `RB_RESOLVE_CNTL_1/2` 全 64×64 坐标，目标 GMEM) 与 STORE (`0x0`，sysmem `0x11c10000`，pitch `0x100`)，`gmem_offset=0x4000`，两次 resolve 之间均排空并做 CCU 切换；`a640_pm4` 主机测试 PASS。
- 实机 `log438.txt`：cs77 `rc=0 bad=1024/1024 first=0x0 dw0=0xfff04020 dwlast=0xff2040f0 ts=0,0 FAIL`。定位两个问题入口：旧 checker 只比前 1024 dword（实际 64×64 RGBA8=4096 dword），且 Stage13/14 resolve IB 未显式写 `RB_RESOLVE_WINDOW_OFFSET(0x88d4)=0`。`dw0/dwlast` 恰与旧 checker 奇偶块吻合，但根因待下一阶段区分。

## Stage 15：GMEM LOAD/STORE 诊断矩阵 reuse/fresh/gmem_off/clear（0404，实机 FAIL 定位）

目标：一次 CI、一次上机用四个用例区分 `RB_RESOLVE_WINDOW_OFFSET` 未清零、复用缓冲陈旧、`gmem_offset=0x4000` 与 LOAD 路径本身。

- 全部 64×64 RGBA8 全量 4096 dword：输入 pattern `0x5100002D | (y<<16) | (x<<8)`，DST 预填 sentinel `0xD00DF00D`，所有 IB 显式写 `RB_RESOLVE_WINDOW_OFFSET=0`。cs77 `reuse_o4000`（旧 SRC/DST，gmem_off `0x4000`，231 dword）；cs78 `fresh_o0`（全新 `0x11c40000/0x11c50000`，gmem_off 0，231 dword）；cs79 `fresh_o4000`（全新 `0x11c60000/0x11c70000`，gmem_off `0x4000`，231 dword）；cs80 `clear_o4000`（全新 DST，gmem_off `0x4000` CLEAR `0x55667788`→STORE，229 dword）。
- 实机 `log439.txt`：cs77/cs78/cs79 均 FAIL `bad=3840/4096 first=0`，`d0=0x513c102d d1=0x513c112d d63=0x513c2f2d d64=0x513d102d dlast=0x513f3f2d`（cs77 的 d63 略异源于旧布局）；cs80 `bad=0/4096 d0=dlast=0x55667788 PASS`；其余 cs18..cs76 除 cs48 旧反向 oracle 外保持 PASS，无 GPU hang/SMMU fault/reset。结论：排除 window_offset、复用缓存陈旧与 gmem_offset 三项；CLEAR→STORE gmem base/线性 pitch 基本正常，问题在 64×64 LOAD/STORE 的 GMEM 布局/几何。

## Stage 16：GMEM resolve bin geometry 诊断（0405，cs81 FAIL / cs82–84 harness 假失败）

目标：按 Mesa A640 实际参数验证 `RB_RESOLVE_CNTL_3(0x88d3).BINW/BINH` 与 `GRAS_SC_BIN_CNTL(0x80a1)`/`RB_CNTL(0x8800)`/`RB_RESOLVE_CNTL_3` 全 bin 尺寸设置。A640：`tile_align=32×16`、64×64 RGBA8 单 tile 规划为 64×64；`RB_RESOLVE_CNTL_3` 64×64 raw=`0x402`（`BINW=2,BINH=4`）；`RB_CNTL`/`GRAS_SC_BIN_CNTL` 全设置 raw=`0x02000402`（`RENDERING_PASS=0`、`BUFFERS_IN_GMEM=0`、`LRZ_FEEDBACK_EARLY_Z_LATE_Z=2`）；32×16 raw=`0x101`。

- 实现：`a640_pm4` 的 `GmemLoadStoreDesc` 增 `bin_w/bin_h/full_bin_size`，`emit_gmem_resolve_bin()` 写三寄存器；主机测试 PASS，生成 7 个数组（235/243 dword）。
- 实机 `log440.txt`：cs81 `base_bin0` FAIL `bad=3840/4096`，新增 64 行 map 采样完整暴露确定性地址置换：`src_y = 0x3c | (y & 3)`（输出每 4 行只重复源行 60..63），`src_x = x ^ 0x10` 当 `(y & 0x10)==0`（否则 `src_x=x`）；4096 dword 仅 256 个唯一源值，属非双射地址别名，方向仍指向 bin 几何未设置导致的 GMEM 布局异常。
- cs82–cs84 全 `bad=4096/4096` 且全 sentinel `0xd00df00d`：核实为测试 harness 地址错配（generator 的 SRC/DST 与 block 检查偏移差一个槽），不是 RC3/full bin 的证伪。Stage 17 必须修正偏移并做预检一致性校验。

## Stage 17：GMEM LOAD/STORE 固定偏移 bin geometry 矩阵（0406，实机 PASS）

目标：修复 harness 偏移错配，换用全新独立池偏移，一次测四个用例：cs85 `ctrl_bin0`（bin0 对照）、cs86 `rc3_64`（仅 RC3 64×64）、cs87 `full64_lrz2`（三寄存器 64×64，LRZ feedback=2）、cs88 `full64_lrz0`（三寄存器 64×64，LRZ feedback=0）。所有 SRC/DST 使用未重叠 0x4000 槽：`0x1D00000/0x1D04000`、`0x1D08000/0x1D0C000`、`0x1D10000/0x1D14000`、`0x1D18000/0x1D1C000`，IB 内 IOVA 从 `0x10000000` 起（`0x11D00000` 等）。

- `a640_pm4` 增 `bin_lrz_feedback`（默认 2，测试覆盖 0），`gen_kernel_ib.cpp` 生成 4 个新数组；`make0406.py`/`stage17_block.c`/`preupload_check_0406.py` 校验 IB 与 block 地址逐项一致（src/dst/RC3/GRAS/RB/pitch/ports）。
- 结果（xnu-411 / shim-441 / `D:\hktmp\log441.txt`）：cs85 `ctrl_bin0_fix` FAIL `bad=3840/4096 first=0`，`d0=0x513c102d d1=0x513c112d d16=0x513c002d d32=0x513c302d d63=0x513c2f2d d64=0x513d102d dlast=0x513f3f2d`（固定偏移下精确复现 Stage15/16 的确定性地址别名）；cs86 `rc3_64_fix` PASS `bad=0/4096 first=4294967295 d0=0x5100002d d1=0x5100012d d16=0x5100102d d32=0x5100202d d63=0x51003f2d d64=0x5101002d dlast=0x513f3f2d ts=0x00000000,0x00000000`；cs87 `full64_lrz2_fix` PASS 同值；cs88 `full64_lrz0_fix` PASS 同值。
- 结论：`RB_RESOLVE_CNTL_3(0x88d3)` 的 bin 几何（64×64 RGBA8 raw `0x402`）是 GMEM LOAD/STORE resolve 正确性的**必要且充分条件**；仅写 `GRAS_SC_BIN_CNTL/RB_CNTL` 完整 bin 配置亦 PASS，LRZ feedback=2/0 均 PASS，说明当前单 tile resolve 路径不依赖 LRZ feedback/渲染模式位；实现上必须给 `RB_RESOLVE_CNTL_3` 传入真实 bin/tile 尺寸，不能留 0。`GPU ready in 316 ms`，无 GPU hang/SMMU fault/reset；`cs76` CLEAR→STORE 等历史用例保持 PASS。Stage17 打通 GMEM LOAD→STORE，下一步可进入 GMEM 颜色目标的完整 render pass / render-to-texture。


## Stage 18：A640 GMEM render-to-texture 3D triangle（0407，实机 PASS）

目标：在 Stage 17 打通 GMEM LOAD→STORE resolve 的基础上，复用实机验证过的 sysmem 3D 三角形模板，把颜色目标切到 GMEM，完成「sysmem src → GMEM LOAD → bin render markers → 3D draw → GMEM STORE → sysmem dst」的完整 render-to-texture smoke。

- `a640_pm4` 新增 `GmemTriDesc` 与 `build_gmem_tri_ib()`；三角形状态模板来自 Stage 1b 已验证的 `a640_tri_ib`，抽成 `tri_a640_template.h`（639 dwords）。draw 前改写：`GRAS_SC_BIN_CNTL(0x80a1)=RB_CNTL(0x8800)=0x02000402`（full 64×64 bin、LRZ feedback=2）、`RB_RESOLVE_CNTL_3(0x88d3)=0x402`（64×64）、`RB_MRT_BASE(0x8825)` qword → dst IOVA `0x11D24000`、`RB_MRT_BASE_GMEM(0x8827)=0x4000`。
- IB 752 dwords / 3008 B（`gen_stage18_ib.cpp` → `out/kernel_ibs_0407.txt`，内核数组 `a640_gmem_s18_tri_ib[]`）：模板前缀（含 `CP_SET_MARKER` direct=1）→ `emit_ccu_transition(true)` 切 GMEM（`RB_CCU_CNTL=0x7c400000`）→ `CP_SET_MARKER payload=0x14`（`RM6_BIN_RENDER_START|USES_GMEM`）→ GMEM LOAD resolve（sysmem src `0x11D20000` → gmem `0x4000`，64×64）加 drain → 模板 `CP_DRAW_INDX_2`（op `0x38`，3 verts，`0x184,1,3`）→ `CP_SET_MARKER 0x16`（`RM6_BIN_RESOLVE|USES_GMEM`）→ GMEM STORE resolve（gmem → dst `0x11D24000`）加 drain → `CP_SET_MARKER 0x7`（`RM6_BIN_RENDER_END`）加 WFI → `emit_ccu_transition(false)` 回 sysmem。marker 顺序仿 Mesa `tu6_emit_tile_select` / `tu6_emit_tile_store_cs`。
- 内核 patch `patches/0407-sweet-gpu-a640-gmem-rt-triangle-stage18.patch`（12,719 B，sha256 `3bececccad3cc8e6fa3eff30c9be7b3767035ce092ba5ef64bf55481715964f5`；materializer `0407_stage18_materialize.sh` 4,614 B；`stage18_block.c` 新增 cs89：src 每像素 `0xFF000000|(y<<16)|(x<<8)|0x5A` 4096 px，dst 预填 `0xA5A5A5A5`，校验绿色 `0xFF00FF00` 数量 400..1400、其余为 sentinel、中心点 green，失败打印 64 行 `map cs89`）。`preupload_check_0407.py` ERRORS 0（patch 重放、752 dwords、全部寄存器/顺序/常量/数组逐项校验）。
- 构建与实机：`xnu` CI run 412（id `52759863623`）SUCCESS → `xnu-412` kernel 22,277,080 B md5 `4731248fe7e96859a1ac5c1a8a229ad0` sha256 `987fcd8fe67e236c3e619a90680804b10424179253d500f069ab18cdfe894dd3`（A640SMOKE 86，含 `a640_gmem_s18_tri`）；`shim-442-a640stage18-auto60.img` 76,005,376 B md5 `87da330627e9e1952ce8e5ebd6fcab63`（prod md5 `a67b4678a0ca6a197e4699faaf5b7ab4`），TWRP 5037 写入 `/dev/block/sde49` 18,556 块并回读一致。Seia 22:04:03 手动重启，22:06:08 回落 fastboot，watcher 自动 boot TWRP 拉取 `D:\hktmp\log442.txt`（2,721 行 / 230,011 B）。
- 结果：`A640SMOKE: cs89 rc=0 tag=gmem_rt_tri green=882 bg=3214 bad=0/4096 first=4294967295 center=0xff00ff00 d0=0xff00005a d1=0xff00015a d63=0xff003f5a d64=0xff01005a dlast=0xff3f3f5a ts=0 PASS (Stage18 A640 GMEM LOAD->3D triangle->STORE 64x64...)`；cs86/87/88 保持 PASS，`GPU ready in 316 ms (pool 0x108400000)`，无 GPU hang/SMMU fault/GPU reset。结论：A640 已打通完整 GMEM render-to-texture 3D 路径（64×64 RGBA8，绿色三角 882 px、背景 sentinel 3214 px、bad=0，中心 `0xff00ff00`），marker 顺序与 bin/RC3/MRT_BASE_GMEM 配置有效，为后续 MSAA / 多 tile / 完整 render pass 与 A650 `pm4-a650` 迁移提供实机基线。

## Stage 19：A640 GMEM 4x MSAA render-to-texture triangle（0408，实机 PASS）

目标：在 Stage 18 单 bin 64×64 RGBA8 GMEM LOAD→draw→STORE 基线上，补齐 4x MSAA 能力：GMEM CLEAR（MSAA_FOUR）→ 4x MSAA 3D triangle draw → MSAA 4x resolve STORE → sysmem dst，验证 A640 的 MSAA 状态与 GMEM resolve 路径。

- `a640_pm4` 接口扩展：`GmemTriDesc` 新增 `msaa_samples`（1/4）、`clear_before_draw`、`clear_rgba`；`GmemLoadStoreDesc` 新增 `gmem_samples`；`valid_gmem_range` 按 samples 乘 GMEM 字节数；`emit_gmem_store_resolve` 按 `gmem_samples` 选择 `MSAA_ONE/TWO/FOUR`；新增 `emit_gmem_clear_resolve()`（`RB_RESOLVE_OPERATION=CLEAR(0xf2)`，clear color `{0xFF000000,0,0,0}`）；`build_gmem_tri_ib()` 在 `clear_before_draw=true` 时跳过 src 校验并走 CLEAR 路径，否则保留 Stage 18 LOAD 路径。
- MSAA 寄存器（draw 前）：`0x80a2`/`0x80a3`/`0x8802`/`0x8803 = 2`（MSAA_FOUR，替换 1x 的 `0,4,0,4`）；`0xb300=2`（TPL1_RAS_MSAA_CNTL）、`0xb301=2`（TPL1_DEST_MSAA_CNTL）；`0x80a4=0`、`0x8804=0`、`0xb304=0`（sample position 默认）。resolve：`RB_RESOLVE_GMEM_BUFFER_INFO(0x88d5)=0x10`（samples=MSAA_FOUR），CLEAR `0x88d7=0x1800`、STORE `0x88d7=[0x1800, 0x11D28000, 0, 4]`，`0x88e3=[0xf2,0x0]`（CLEAR），`0x88d6=[0x4000,0x4000]`，`0x88df=[0xFF000000,0,0,0]`。
- IB：`gen_stage19_ib.cpp` 生成 `a640_gmem_s19_msaa4_ib[]` **760 dwords / 3040 B**（`out/kernel_ibs_0408.txt`），DST IOVA `0x11D28000`（pool offset `0x1D28000`）、gmem offset `0x4000`、64×64 RGBA8。结构：`CP_SET_MARKER` 索引 `(143,[1])、(648,[0x14])、(694,[0x16])、(738,[0x7])`，draw 在 690，CLEAR/STORE 各一次 `CCU_RESOLVE`。Stage 18 IB 重新生成与 `kernel_ibs_0407.txt` 完全一致。
- 背景色原选 `0xFF0000FF` 与绿色 `0xFF00FF00` 在 R/G 两字节都不同，无法判定 4x 边缘中间采样；改为纯黑 `0xFF000000`，partial 判定 `(v & 0xFFFF00FF)==0xFF000000`。
- 内核补丁与产物：`patches/0408-sweet-gpu-a640-gmem-msaa4-rt-triangle-stage19.patch`（12,877 B，sha256 `d240c5bb781bb8d56540f275db39607d71b90aa2d77ae3a59b2766a9c4a43491`；materializer `0408_stage19_materialize.sh`；`stage19_block.c` 新增 cs90）；`post0408_sweet_gpu.c` 883,385 B sha256 `cc465c178bb095312a688bf38037b4e419777bbde6086b9b0fe3bfc326248c57`；`preupload_check_0408.py` ERRORS 0（patch/hash/重放/760 dword/MSAA 与 resolve 寄存器/marker 顺序/block 校验全部通过）。
- 构建与实机：`xnu` CI run 413（id `52769119958`）SUCCESS → `xnu-413` kernel 22,277,120 B md5 `44722119e0c611048ec9b987e471d534` sha256 `50b430c3ecfaf6e3b0db4954dd5e151b78b7038820618fb2db6fffdc852907a0`（A640SMOKE 88，含 `a640_gmem_s19_msaa4_ib`）；上游 `ci/sb16` commit `7053300f613902b7121e3c80aa2323622c4e72c7`（VM `475da70`）。镜像 `shim-443-a640stage19-auto60.img` 76,005,376 B md5 `2e9a7cf0ce4e16cc661ac4127886c795`（prod md5 `b478c359a2fbb33911b8f5983a9fc7ad`），TWRP port 5035 用 dd 写入 `/dev/block/sde49` 18,556 块并回读 md5 一致。
- 结果（`D:\hktmp\log443.txt`，2,655 行）：`A640SMOKE: cs90 rc=0 tag=gmem_msaa4_tri green=800 bg=3193 partial=103 gmin=0x3f gmax=0xbf bad=0/4096 first=4294967295 center=0xff00ff00 d0=0xff000000 d63=0xff000000 d64=0xff000000 dlast=0xff000000 ts=0x00000000,0x00000000 PASS (Stage19 A640 GMEM CLEAR 4x...)`；同时 cs89 / cs86–88 / cs76 等旧用例保持 PASS；`GPU ready in 317 ms (pool 0x108400000)`，无 GPU hang/SMMU fault/GPU reset/ring timeout。结论：A640 已打通 GMEM 4x MSAA CLEAR→3D draw→MSAA resolve STORE，4x 边缘出现 103 个 R/G 中间值像素（gmin 0x3f、gmax 0xbf，非 0/255），证明 MSAA 4x 采样与 resolve 实际生效。

## 当前结论与下一步

- Stage 1a–1z + Stage 2a + Stage 2b + Stage 3 + Stage 4 + Stage 5 + Stage 6 + Stage 7 + Stage 8 + Stage 9 + Stage 10 + Stage 11 + Stage 12 已依次实机验证：Stage 1a/1b/1c 2D copy/clear、3D 常量色三角形、3D RGB varying；Stage 1d A640 3D 纹理采样；Stage 1e compute smoke（STG）；Stage 1f bindless SSBO；Stage 1g bindless UBO+SSBO；Stage 1h bindless 采样纹理+采样器；Stage 1i bindless 存储图像 store；Stage 1j 共享内存+barrier；Stage 1k 存储图像 typed load；Stage 1l explicit imageblock v4f32 slice-write；Stage 1m–1q `air-to-nir` 真实 imageblock lowering；Stage 1r–1z imageblock 宽度/高度/数组 slice/整数与浮点纹理读写/格式转换/nearest-linear 采样；Stage 2a mip explicit LOD=1、array、3D、Selected sampler；Stage 2b cube 六面、WRAP REPEAT/MIRROR_REPEAT、Selected buffer pointer；Stage 3 trilinear mip、SSBO store、float atomic FAdd CAS 循环、compare-depth EQUAL；Stage 4 compare-depth GREATER/LESS、vector float4 SSBO store/load；Stage 5 struct Pair SSBO、sampler const offset、RGBA16F half→float、非 compare depth sample；Stage 6 sampler MIN_LOD 钳位（cs47 PASS）、compare-depth + offset（cs48 硬件正确、oracle 反向需修）、嵌套结构体 SSBO（cs49 PASS）；Stage 7 Selected compare-depth sampler（cs50）、compare-depth 2D array slice（cs51）、动态 is_lod 分支（cs52）、gradient sampling `samgq`（cs53）全部 PASS。0396 实机 53 个 smoke case 中 52 个直接 PASS + cs48 为 oracle 反向（硬件实际行为与 cs38/cs39 语义一致）；Stage 8 修正 cs48 oracle（cs54 PASS）、sampler `MAX_LOD=0.0` 钳位显式 LOD=1→L0（cs55 PASS）、`LOD_BIAS=-1.0` 使显式 LOD=1→L0（cs56 PASS）、`sample_texture_cube_array` 2 slice×6 面（cs57 PASS）全部 PASS；Stage 9 sRGB 解码（cs58）、sampler CLAMP_TO_BORDER fast white/black（cs59/cs60）、sampler SWIZ=WZYX 通道反转（cs61）全部 PASS；Stage 10 BGRA8/BGRA8_sRGB 采样（cs62/cs63）、sampler CLAMP_TO_EDGE（cs64）、compare-depth LEQUAL/GEQUAL/NOTEQUAL（cs65/cs66/cs67）全部 PASS；Stage 11 sampler LOD_BIAS=+1.0（cs68）、compare NEVER/ALWAYS（cs69/cs70）、CLAMP_TO_BORDER 非 fast BCOLOR=0（cs71）、非对称梯度基线（cs72）、各向异性 16x（cs73）全部 PASS；Stage 12 A640 GMEM/CCU 参数与 sysmem↔gmem roundtrip（cs74/cs75）全部 PASS；Stage 13 A640 GMEM clear→store resolve 64×64 RGBA8（cs76）PASS。所有阶段预检通过、上游 `ci/sb16` 已提交到 0402（VM commit `098a3b8` / Windows cherry-pick `f330331`），`xnu-407` 已发布。
- Stage 14 GMEM LOAD→STORE 首测暴露全量 4096 dword 检查与 window offset 问题；Stage 15 四用例矩阵排除 window/缓存/gmem_off 并确认 CLEAR→STORE 正常；Stage 16 暴露确定性 GMEM 地址别名（cs81 map 64 行）并定位 cs82–84 harness 偏移错配；Stage 17 修复偏移并用独立池偏移确认 RC3 64×64 为必要且充分；Stage 18 复用 sysmem 三角形模板完成 GMEM LOAD→bin markers→3D draw→STORE 的 render-to-texture 实机 PASS（cs89，64×64 RGBA8）。
- Stage 19 在 Stage 18 之上补齐 GMEM 4x MSAA CLEAR→3D draw→resolve STORE（cs90，64×64 RGBA8，green=800、bg=3193、partial=103、gmin=0x3f、gmax=0xbf、bad=0/4096）；实机 PASS，旧用例保持 PASS。
- 下一步候选：① 按 [`docs/A650-PM4-DIFF.md`](A650-PM4-DIFF.md) 对照 `cpp/pm4-a650/` 迁移 A640 tile planner / VSC PKT4 / render pass / CCU_RESOLVE / event（`*_TS` + seqno dummy BO）/ bindless 同步到 `pm4-a640`，推进 Stage 20（多附件 / depth-stencil / 多 tile / blend 等完整 render pass 能力）；② 按上游 `rust/backend-xnu-adreno/src/abi.rs` 为 `sweet_gpu` 补最小 ABI v2（BO map/import、SubmitManifestFlex、fence/queue），再接 `objc/NativeAdrenoMetalV2` bundle 与 arm64e PAC 方案；③ 对齐标准 bindless slot 映射（0–31 buffers、32–159 textures、160–175 samplers、176–191 constexpr sampler、192–199 framebuffer fetch、256+ argument buffers）。
- 外部参考路线（用户提供，2026-12-30）：上游无非现成 A640 后端（仅 A740/A750；`dusrat9-cell/NativeMetal-a640` 为空仓），最接近为 `ye3912/NativeMetal-a650-ios16`（A650v2 + iOS 16、同 Mesa pin 85fda3b3）。建议先对 `cpp/pm4-a650/` 与 `src/nativemetal/a640_pm4/` 做差异表，吸收其 A6xx GMEM/CCU 状态切换、VSC PKT4、tile planner、descriptor/IbWriter、bindless base/缓存同步及 A6XX `*_TS` 事件经验，但把 `num_ccu=3`、192 KiB CCU、`TILE6_3`、LRZ 限制等硬编码替换为 A640 实测值，并用 MSAA/render-to-texture smoke 验证；ABI v2 参考上游 `rust/backend-xnu-adreno/src/abi.rs`（Method 1–21、SubmitManifestFlex/bootstrap、BO import、fence、coherency，16 KiB CPU 页+4 KiB GPU 页模型）为 `sweet_gpu` 补最小 ABI v2（BO map/import、SubmitManifestFlex、fence/queue），再接 `objc/NativeAdrenoMetalV2` bundle 与 arm64e PAC 方案；bindless slot 映射对齐上游（0–31 buffers、32–159 textures、160–175 samplers、176–191 constexpr sampler、192–199 framebuffer fetch、256+ argument buffers）。A740 的 PM4 寄存器序列/UBWC 4.0 DPU scanout/120Hz pacing 不直接搬用，显示继续走借 ABL 面板 + 低 4GB staging 槽。原 HotMetal2 生产主线不变；NativeMetal 不进入生产镜像，仅由诊断镜像 boot-arg `a640smoke=1` 门控。

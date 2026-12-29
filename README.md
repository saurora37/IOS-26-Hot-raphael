# IOS-26-Hot · raphael

**把 Apple iOS 26（Darwin 25.5 / “Sweet” xnu，xnu-12377.121.6）往 Redmi K20 Pro 尊享版（raphael，SM8150-AC / 骁龙 855+）上搬的移植工作仓。**

上游：[`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)（分支 `ci/0342-audio` 承载 raphael 的音频/摄像头/ADSP 用户态 CI 改动）。

本仓记录 raphael 支线的进展、补丁与工具：**显示/触摸 → 桌面 → Wi-Fi/电量计 → 音频全链路打通（破音修复）→ 后置 IMX586 常驻相机会话 → iOS 26 摄像头用户态适配（Camera.app 后置预览稳定出帧）→ 前摄 S5K3T2 设备层 + Camera.app 前摄预览持续出帧 → GPU SMMU fault / DeviceLost 修复（Turnip 0110）→ 相机 HAL Phase 1（用户态 `raphael_camera_hal` + 薄 FigCapture bridge，实机后摄/前摄预览 + HEIC 拍照打通）→ NativeMetal A640 实验路线 Stage 1p（air-to-nir imageblock_data OOB null_tex_cond 16×16 实机 PASS）**。

## 最新状态（2026-12-29 阶段 415 · NativeMetal A640 实验路线 Stage 1p 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM，`log410`）→ Stage 1l（手写 explicit imageblock v4f32 slice-write core path，`log411`）→ Stage 1m（`air-to-nir` 真实 `imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d.v4f32` 每线程 1×1 lowering，`log412`）→ Stage 1n（`air-to-nir` 真实 lowering `region=0` 整片复制：`extent=dims-origin`、`origin=tid/dst=tid`、嵌套 x/y 两层循环、每线程 `(16-x)*(16-y)` 像素共 18,496 次同值写，16×16 RGBA8 全图 256 像素逐字节校验，`log413`：`A640SMOKE: cs10 ... PASS`）→ Stage 1o（`air-to-nir` 真实 lowering 动态 region i1 + 运行期 extent 裁剪：`nm_ib_e2o` 32×16 RGBA8 imageblock、每线程 2 像素初始化；`cmps.u.lt` 构造 `tid.y<8` region=1→`clamp extent (4,4)`，`tid.y>=8` region=0→full slice；`sel.b32` 来自 `nir_bcsel`；512 像素逐字节校验 PASS，`log414`：`A640SMOKE: cs11 ... PASS`）→ Stage 1p（`air-to-nir` 真实 lowering `air.imageblock_data` 越界 `null_tex_cond`：`nm_ib_e2p` 16×16 RGBA8 imageblock，`p_oob=imageblock_data((x+16,y))` 恒 OOB；load 后 4 个 `bcsel %21` 清零、store 与 slice-write 包在 `if(inot %21)` 由 `brao` 抑制；256 像素逐字节校验 `bad=0/256`、`px0=0xff000000 px_end=0xff00f0f0 px_border=0xff0070f0`，`log415`：`A640SMOKE: cs12 rc=0 bad=0/256 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff000000 px_end=0xff00f0f0 px_border=0xff0070f0 PASS (air-to-nir imageblock_data OOB null_tex_cond: 16x16, OOB load zero + OOB store suppressed, 16x16 RGBA8 stib slot0)`）依次实机 PASS；内核 `xnu-377`（kernel 22,038,232 B，md5 `5317b3cfa9910ae5fda8f2d8187f13c8`）/ 镜像 `shim-415-a640ibp-auto300.img`（75,767,808 B，md5 `1eb1b2e4a343c154c643f03284890f61`，prod md5 `f102bc5844477f3b520db6a94f0893e8`），`GPU ready in 288 ms`，cs9/cs10/cs11 同次保持 PASS，`log415` 无 stage-reuse / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46...`；`gen_a640_cs7.c` + `cs7_ib.cpp`）；Stage 1l 0377（13,566 B，sha256 `b5c23062...`）；Stage 1m 0378（13,425 B，sha256 `b5980172...`；`nm_ib_e2e_gen.cpp` + `ibe_ib.cpp`）；Stage 1n 0379（13,819 B，sha256 `31f94302...`；`nm_ib_e2n_gen.cpp` + `ibn_ib.cpp`：IR3 640 B/134 dwords/91 instr/2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=4352）；Stage 1o 0380（14,604 B，sha256 `f3277489260a4ed196951703d0cf200dc37b37a03bdd259fead0f7fcad187440`；`nm_ib_e2o_gen.cpp` + `ibo_ib.cpp`：IR3 768 B/192 dwords/120 instr/55 nops/65 non-nops、2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=8448、imm 4 `[0x3d008081,0x41800000,0,0]`，`A640_IBO_BIN_DWORDS=192`/`INSTRLEN=6`，slot0 32×16 RGBA8 `PITCH=128`/`ARRAY_PITCH=4096`）；Stage 1p 0381（14,952 B，sha256 `af8ab351f4afa797e3164f68e31935fcf2b6d0377765fc3188d504b1697dd34c`；`nm_ib_e2p_gen.cpp` + `ibp_ib.cpp`：IR3 896 B/224 dwords/143 instr/66 nops/77 non-nops、2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=4352、imm 4 `[0x3d808081,0,0x3f800000,0]`，`A640_IBP_BIN_DWORDS=224`/`INSTRLEN=7`，slot0 16×16 RGBA8 `PITCH=64`/`ARRAY_PITCH=4096`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0381`（含 [`patches/0381-sweet-gpu-a640-air-imageblock-oob.patch`](patches/0381-sweet-gpu-a640-air-imageblock-oob.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp`、`nm_ib_e2e_gen.cpp`、`ibe_ib.cpp`、`nm_ib_e2n_gen.cpp`、`ibn_ib.cpp`、`nm_ib_e2o_gen.cpp`、`ibo_ib.cpp`、`nm_ib_e2p_gen.cpp`、`ibp_ib.cpp` 与生成 `.ir3/.nir/.disasm`）。

## 历史状态（2026-12-29 阶段 414 · NativeMetal A640 实验路线 Stage 1o 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM，`log410`）→ Stage 1l（手写 explicit imageblock v4f32 slice-write core path，`log411`）→ Stage 1m（`air-to-nir` 真实 `imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d.v4f32` 每线程 1×1 lowering，`log412`）→ Stage 1n（`air-to-nir` 真实 lowering `region=0` 整片复制：`extent=dims-origin`、`origin=tid/dst=tid`、嵌套 x/y 两层循环、每线程 `(16-x)*(16-y)` 像素共 18,496 次同值写，16×16 RGBA8 全图 256 像素逐字节校验，`log413`：`A640SMOKE: cs10 ... PASS`）→ Stage 1o（`air-to-nir` 真实 lowering 动态 region i1 + 运行期 extent 裁剪：`nm_ib_e2o` 32×16 RGBA8 imageblock、每线程 2 像素初始化；`cmps.u.lt` 构造 `tid.y<8` region=1→`clamp extent (4,4)`，`tid.y>=8` region=0→full slice；`sel.b32` 来自 `nir_bcsel`；512 像素逐字节校验 `bad=0/512`、`px0=0xff280000 px_end=0xff2878f8 px_tgt=0xa5a5a5a5`，`log414`：`A640SMOKE: cs11 rc=0 bad=0/512 first=4294967295 got=0x00000000 want=0x00000000 px0=0xff280000 px_end=0xff2878f8 px_tgt=0xa5a5a5a5 PASS (air-to-nir dynamic region i1: tid.y<8 clamp extent (4,4), tid.y>=8 full slice; 32x16 imageblock, 2 px/thread init, ...)`）依次实机 PASS；内核 `xnu-375`（kernel 22,038,056 B，md5 `b03dd4d3e907a1dde989fa5fbe8b6977`）/ 镜像 `shim-414-a640ibo-auto300.img`（75,767,808 B，md5 `4fd4b38abe2ec5df19fc27bbd1616875`，prod md5 `acc879c8919489cfb7894bcd1279bef1`），`GPU ready in 288 ms`，cs9/cs10 同次保持 PASS，`log414` 无 stage-reuse / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46...`；`gen_a640_cs7.c` + `cs7_ib.cpp`）；Stage 1l 0377（13,566 B，sha256 `b5c23062...`）；Stage 1m 0378（13,425 B，sha256 `b5980172...`；`nm_ib_e2e_gen.cpp` + `ibe_ib.cpp`）；Stage 1n 0379（13,819 B，sha256 `31f94302...`；`nm_ib_e2n_gen.cpp` + `ibn_ib.cpp`：IR3 640 B/134 dwords/91 instr/2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=4352）；Stage 1o 0380（14,604 B，sha256 `f3277489260a4ed196951703d0cf200dc37b37a03bdd259fead0f7fcad187440`；`nm_ib_e2o_gen.cpp` + `ibo_ib.cpp`：IR3 768 B/192 dwords/120 instr/55 nops/65 non-nops、2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=8448、imm 4 `[0x3d008081,0x41800000,0,0]`，`A640_IBO_BIN_DWORDS=192`/`INSTRLEN=6`，slot0 32×16 RGBA8 `PITCH=128`/`ARRAY_PITCH=4096`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0380`（含 [`patches/0380-sweet-gpu-a640-air-imageblock-dynregion.patch`](patches/0380-sweet-gpu-a640-air-imageblock-dynregion.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp`、`nm_ib_e2e_gen.cpp`、`ibe_ib.cpp`、`nm_ib_e2n_gen.cpp`、`ibn_ib.cpp`、`nm_ib_e2o_gen.cpp`、`ibo_ib.cpp` 与生成 `.ir3/.nir/.disasm`）。

## 历史状态（2026-12-29 阶段 413 · NativeMetal A640 实验路线 Stage 1n 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM，`log410`）→ Stage 1l（手写 explicit imageblock v4f32 slice-write core path，`log411`）→ Stage 1m（`air-to-nir` 真实 `imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d.v4f32` 每线程 1×1 lowering，`log412`）→ Stage 1n（`air-to-nir` 真实 lowering `region=0` 整片复制：`extent=dims-origin`、`origin=tid/dst=tid`、嵌套 x/y 两层循环、每线程 `(16-x)*(16-y)` 像素共 18,496 次同值写，16×16 RGBA8 全图 256 像素逐字节校验，`log413`：`A640SMOKE: cs10 rc=0 bad=0/256 ... px0=0xff280000 px255=0xff2878f0 PASS (air-to-nir region=0 full-slice copy: origin=tid/dst=tid nested x/y loops, extent=dims-origin, shared ldl + stib slot0)`）依次实机 PASS；内核 `xnu-373`（kernel 22,005,120 B，md5 `b8db21bf22893566e829e9f4f2148465`）/ 镜像 `shim-413-a640ibn-auto300.img`（75,735,040 B，md5 `84910b76e02e224c20e0debfdcfc8383`），`GPU ready in 287 ms`，无 SMMU fault 前 smoke 异常；注：log413 在 40.325s 生产阶段出现一次 stage-reuse GPU hang/reset（fence 209/done 196），`recover: soft reset + CP init -> 0` 恢复并运行至 357.487s，列为观察项。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46...`；`gen_a640_cs7.c` + `cs7_ib.cpp`）；Stage 1l 0377（13,566 B，sha256 `b5c23062...`；`gen_a640_cs8.c` + `cs8_ib.cpp`）；Stage 1m 0378（13,425 B，sha256 `b5980172...`；`nm_ib_e2e_gen.cpp` + `ibe_ib.cpp`）；Stage 1n 0379（13,819 B，sha256 `31f94302ec331caf9cbf630a8317686bf636c5803f03fe93e8790d0ff5a209eb`；`nm_ib_e2n_gen.cpp` + `ibn_ib.cpp`：IR3 640 B 文件/134 dwords 实际/91 instr/40 nops、2 loops、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=4352、imm 4 `[0x3d808081,0x3d008081,0,0]`，`A640_IBN_BIN_DWORDS=160`/`INSTRLEN=5`，ORIGIN=tid/DST=tid、`region=0`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0379`（含 [`patches/0379-sweet-gpu-a640-air-imageblock-slice.patch`](patches/0379-sweet-gpu-a640-air-imageblock-slice.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp`、`nm_ib_e2e_gen.cpp`、`ibe_ib.cpp`、`nm_ib_e2n_gen.cpp`、`ibn_ib.cpp` 与生成 `.ir3/.nir/.disasm`）。

## 历史状态（2026-12-29 阶段 412 · NativeMetal A640 实验路线 Stage 1m 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM，`log410`）→ Stage 1l（手写 explicit imageblock v4f32 slice-write core path，`log411`）→ Stage 1m（NativeMetal `air-to-nir` 真实 `air.imageblock_data` + `air.wg.barrier` + `write_imageblock_slice_to_texture_2d.v4f32` lowering 产物 512 B/128 dword IR3 在 A640 端到端执行，16×16 RGBA8 全图 256 像素逐字节校验，`log412`：`A640SMOKE: cs9 rc=0 bad=0/256 ... px0=0xff280000 px255=0xff2878f0 PASS (air-to-nir explicit imageblock lowering: imageblock_data stl v4f32 + air.wg.barrier + write_imageblock_slice_to_texture_2d.v4f32 stib slot0)`）依次实机 PASS；内核 `xnu-371`（kernel 22,004,944 B，md5 `98487695a5981a23de0824be8af619dc`）/ 镜像 `shim-412-a640ibe-auto300.img`（75,735,040 B，md5 `54a6b15559627c0b361a98c7269107a7`），`GPU ready in 289 ms`，无 TIMEOUT / SMMU fault / stage-reuse / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46...`；`gen_a640_cs7.c` + `cs7_ib.cpp`）；Stage 1l 0377（13,566 B，sha256 `b5c2306271731fc7aad297ac59df768f6e814d93fffdae4592a3cce68fddcad1`；`gen_a640_cs8.c` + `cs8_ib.cpp`）；Stage 1m 0378（13,425 B，sha256 `b5980172f1a4717a59d7cb0c870faf5fd3ebd9041f1f9c91f3f1f5c7609a7dce`；`nm_ib_e2e_gen.cpp` + `ibe_ib.cpp`，air-to-nir 真实 imageblock lowering：512 B/128 dword IR3、80 instr、constlen=12、max_reg=5、branchstack=2、subgroup=128/THREAD128、shared=4352、imm 4 dwords `[0x3d808081,0x3d008081,0,0]`；IR3 `ldc.4.k.imm.base0 c[a1.x],24,31` 读 slot31 UBO、`stl.u32 vec4`/`fence.r.w`/`bar.g`/`ldl.u32 vec4`/`stib.b.typed.2d.f32.4`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0378`（含 [`patches/0378-sweet-gpu-a640-air-imageblock.patch`](patches/0378-sweet-gpu-a640-air-imageblock.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp`、`nm_ib_e2e_gen.cpp`、`ibe_ib.cpp` 与生成 `.ir3/.nir/.disasm`）。

## 历史状态（2026-12-29 阶段 411 · NativeMetal A640 实验路线 Stage 1l 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM，`log410`）→ Stage 1l（compute explicit imageblock v4f32 slice-write core path：descriptor slot31 400 B `__nm_buf_va_table` 参数 UBO 读 width/height/dyn_shared_base，dynamic shared base=256 按 16 B/px 写 v4f32 + `fence.r.w`/`bar.g` + 镜像读回 + bindless storage image `stib.b.typed.2d.f32.4`，16×16 RGBA8 全图 256 像素逐字节校验，`log411`：`A640SMOKE: cs8 rc=0 bad=0/256 ... px0=0xad00c5d2 px255=0x80001100 PASS (explicit imageblock v4f32: UBO slot31 w/h/shared_base + shared stl/bar/ldl + storage image stib slot0)`）依次实机 PASS；内核 `xnu-369`（kernel 22,004,776 B，md5 `ff3193212750280a9c674b5f21bd5878`）/ 镜像 `shim-411-a640ib-auto300.img`（75,735,040 B，md5 `ae0746cb8558085cfc21974ba5fafe19`），`GPU ready in 286 ms`，无 TIMEOUT / SMMU fault / stage-reuse / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46...`；`gen_a640_cs7.c` + `cs7_ib.cpp`）；Stage 1l 0377（13,566 B，sha256 `b5c2306271731fc7aad297ac59df768f6e814d93fffdae4592a3cce68fddcad1`；`gen_a640_cs8.c` + `cs8_ib.cpp`：workgroup 16×16×1、128 dwords/512 B、101-dword IB，32×64 B 描述符表 `0x1C70000` slot0 图像/slot31 UBO、PARAM `0x1C71000` 512 B、BIN `0x1C71400`，`SP_CS_CONFIG` `ENABLED|BINDLESS_UAV|BINDLESS_UBO`、`SP_CS_CNTL_1 shared_size=4`、`SP_CS_CONST_CONFIG` constlen=12、`SP_CS_BINDLESS_BASE[0]=0x11C70003`、`IMM_COUNT=1 [0x3b808081]`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0377`（含 [`patches/0377-sweet-gpu-a640-imageblock.patch`](patches/0377-sweet-gpu-a640-imageblock.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 410 · NativeMetal A640 实验路线 Stage 1k 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像写入，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，`log409`）→ Stage 1k（compute bindless 存储图像 2D typed load `ldib.b.typed.2d.f32.4`，64×64 RGBA8 UNORM 载入转 float 再写 SSBO slot1 回读 4096/4096 像素逐字节校验，`log410`：`A640SMOKE: cs7 rc=0 bad=0/4096 ... out0=0x80110b00 out4095=0xfe44c4f8 PASS (bindless storage image ldib.b.typed 2d f32 rgba8 -> SSBO slot1, 2 descriptors)`）依次实机 PASS；内核 `xnu-367`（kernel 22,004,600 B，md5 `26caa733b9fe996c13dce89b5aff3043`）/ 镜像 `shim-410-a640img-auto300.img`（md5 `15170ef00b051a01718f98f25e737838`），`GPU ready in 287 ms`，无 TIMEOUT / SMMU fault / stage-reuse / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f00...`；`gen_a640_cs6.c` + `cs6_ib.cpp`：128 线程 shared 512 B + `bar.g`）；Stage 1k 0376（7,269 B，sha256 `a6b77d46f2fa596862bc16c9c91261890b0302cc46694c9bc0b013d191d2d8f0`；`gen_a640_cs7.c` + `cs7_ib.cpp`：workgroup 64×16×1，2×64 B 描述符表 slot0 图像/slot1 SSBO，`ldib.b.typed.2d.f32.4.imm.base0 ... 0` + `stib.b.untyped.1d.u32.1.imm.base0 ... 1`，`SP_CS_CONFIG=0x00800104`（`ENABLED|BINDLESS_UAV|NUAV=2`）、`SP_CS_CONST_CONFIG=0x101`、`SP_CS_CNTL_0=0x80000380`、`SP_CS_INSTR_SIZE=4`、`SP_CS_BINDLESS_BASE[0]=0x11C70003`、`IMM_COUNT=5`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0376`（含 [`patches/0376-sweet-gpu-a640-image-load.patch`](patches/0376-sweet-gpu-a640-image-load.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 409 · NativeMetal A640 实验路线 Stage 1j 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像，`log408`）→ Stage 1j（compute 共享内存 512 B + workgroup barrier `bar.g`，128 线程 2 waves 跨 wave 校验 128/128，`log409`：`A640SMOKE: cs6 rc=0 bad=0/128 ... out0=0xa5000001 out63=0xa5000040 out64=0xa5000041 out127=0xa5000000 PASS (shared stl/ldl 512B + bar.g 128 threads, bindless SSBO slot0)`）依次实机 PASS；内核 `xnu-365`（kernel 22,004,432 B，md5 `7f72c39e02105f6db473df66e69d309f`）/ 镜像 `shim-409-a640img-auto300.img`（md5 `2dc17c37abeae06798ca917bb0a1910f`），`GPU ready in 286 ms`，无 TIMEOUT / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370；Stage 1f 0371；Stage 1g 0372；Stage 1h 0373；Stage 1i 0374（storage image 2D `stib.b.typed`，sha256 `14d95904...`）；Stage 1j 0375（5,453 B，sha256 `9d253f0051b790440474e08731d23acd23aeef20b649b3d17c6aafebd91c077a`；`gen_a640_cs6.c` + `cs6_ib.cpp`：workgroup 128×1×1、`shared_size=512`、OUT `0x1C6C000` 512 B、SSBO slot0 描述符 `12c0a880 00000080 80000010 00000000 11c6c000 00000000`、`SP_CS_CONFIG=0x00400104`、`SP_CS_CONST_CONFIG=0x101`、`SP_CS_CNTL_1` shared_size=1、`SP_CS_INSTR_SIZE=2`、`SP_CS_BINDLESS_BASE[0]=0x11C70003`，反汇编 `stl.u32`/`fence.r.w`/`bar.g`/`ldl.u32`/`stib.b.untyped.1d.u32.1.imm.base0`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0375`（含 [`patches/0375-sweet-gpu-a640-shared-mem.patch`](patches/0375-sweet-gpu-a640-shared-mem.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 408 · NativeMetal A640 实验路线 Stage 1i 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403`）→ Stage 1e（compute smoke，`log404`）→ Stage 1f（compute bindless SSBO，`log405`）→ Stage 1g（compute bindless UBO+SSBO，`log406`）→ Stage 1h（compute bindless 采样纹理+采样器，`log407`）→ Stage 1i（compute bindless 2D RGBA8 存储图像 `stib.b.typed.2d.f32.4`，64×64 全图 4096 像素逐字节校验，`log408`：`A640SMOKE: cs5 rc=0 bad=0/4096 ... dw0=0x80110b00 dwlast=0xfe44c4f8 PASS (bindless storage image stib.b.typed 2d f32 rgba8, slot0)`）依次实机 PASS；内核 `xnu-360`（kernel 22,004,296 B，md5 `c9ec704e5bc5bc924f8f9b5bf993803a`）/ 镜像 `shim-408-a640img-auto300.img`（md5 `9d73cb69cfe319219e439a2a847261fd`），`GPU ready in 286 ms`，无 TIMEOUT / SMMU fault / GPU hang（log408 无 stage-reuse reset，log407 单次观察项未复现）。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 补丁 0365–0369；Stage 1e 0370（sha256 `52f2d19a...`）；Stage 1f 0371（sha256 `232d053e...`）；Stage 1g 0372（sha256 `ea1ca36b...`）；Stage 1h 0373（sha256 `6319d57f...`）；Stage 1i 0374（7,337 B，sha256 `14d95904...`；`SP_CS_CONFIG=0x00400104` = `ENABLED|BINDLESS_UAV|NUAV=1`，ntex=0/nsamp=0；workgroup 64×16×1，每线程 4 次 store，1×64B 图像描述符 `0c006880 00200040 20008002 00000004 11c6c000 00020000`，imm 仅 `0x3b808081=1/255`）均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0374`（含 [`patches/0374-sweet-gpu-a640-storage-image.patch`](patches/0374-sweet-gpu-a640-storage-image.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 407 · NativeMetal A640 实验路线 Stage 1h 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403` `tex`/`tex2` PASS）→ Stage 1e（compute smoke，`log404` `A640SMOKE: cs ... PASS`）→ Stage 1f（compute bindless SSBO，2 descriptors，`log405` `A640SMOKE: cs2 ... PASS`）→ Stage 1g（compute bindless UBO+SSBO 混合 3 descriptors，`log406` `A640SMOKE: cs3 ... PASS`）→ Stage 1h（compute bindless 纹理 slot0 + 独立 sampler slot1 + SSBO slot2，`saml.base0 ... s#1,t#0`，`log407` `A640SMOKE: cs4 rc=0 bad=0/64 ... tail_bad=0/64 dw0=0x832b120d dw63=0xf3039acd PASS (bindless tex saml s#1,t#0 + SSBO stib, 3 descriptors)`）依次实机 PASS；内核 `xnu-358`（kernel 22,004,168 B，md5 `1e5835821e60122c60dde3c6d8fac674`）/ 镜像 `shim-407-a640tex-auto300.img`（md5 `45df846d7d397c105d5e6666386739a9`），`GPU ready in 286 ms`。注：log407 在 smoke 结束后的生产 stage-reuse（39.5s）出现一次 GPU hang/reset 并自动恢复，log400–406 无此记录，已列为后续观察项（仅诊断镜像 `a640smoke=1` 出现）。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 用补丁 0365–0369；Stage 1e 补丁 0370（sha256 `52f2d19a...`）；Stage 1f 补丁 0371（sha256 `232d053e...`）；Stage 1g 补丁 0372（sha256 `ea1ca36b...`）；Stage 1h 补丁 0373（6,822 B，sha256 `6319d57f...`；`SP_CS_CONFIG=0x00420307` 加入 `BINDLESS_TEX|BINDLESS_SAMP`、`NTEX=1`、`NSAMP=1`，`SP_CS_CONST_CONFIG=0x101` constlen=4，纹理描述符 `0c006880 00200040 20008002 00000004 11c6c000 00020000`、sampler `00060920 00000040`，均提交上游 `ci/sb16`。Stage 0 前端验证 NRFV1 130/130 compute 可编译、QuartzCore 11/11 explicit compute 可编译。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0373`（含 [`patches/0373-sweet-gpu-a640-tex-bindless.patch`](patches/0373-sweet-gpu-a640-tex-bindless.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 406 · NativeMetal A640 实验路线 Stage 1g 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403` `tex`/`tex2` PASS）→ Stage 1e（compute smoke，`log404` `A640SMOKE: cs ... PASS`）→ Stage 1f（compute bindless SSBO，2 descriptors，`log405` `A640SMOKE: cs2 ... PASS`）→ Stage 1g（compute bindless 64B descriptor table 混合 UBO slot 2 + SSBO slot 0/1，`ldc.4.k` + uniform preamble `shps/getone/shpe`，`log406` `A640SMOKE: cs3 rc=0 bad=0/64 ... tail_bad=0/64 dw0=0x47695552 dw63=0x476955ae PASS (bindless UBO ldc + SSBO ldib/stib, 3 descriptors)`）依次实机 PASS；内核 `xnu-355`（kernel 22,004,000 B，md5 `ae1573f77153785e2e35ec0bd3ac721a`）/ 镜像 `shim-406-a640ubo-auto300.img`（md5 `aa8091078f2765b26c91a808a38782fe`），`GPU ready in 285 ms`，无 TIMEOUT / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 用补丁 0365–0369（0369 修复 FS `SP_PS_CONFIG` 的 `NTEX/NSAMP` 从 0 改为 1）；Stage 1e 补丁 0370（sha256 `52f2d19a...`）；Stage 1f 补丁 0371（sha256 `232d053e...`）；Stage 1g 补丁 0372（6,331 B，sha256 `ea1ca36b...`；`SP_CS_CONFIG=0x0080010c` 增加 `BINDLESS_UBO` bit3，UBO 描述符为 `BASE_LO` + `BASE_HI|SIZE<<17`，常量文件 `constlen=12`、`branchstack=2`、`instrlen=2`）均已提交上游 `ci/sb16`。Stage 0 真实 iOS 26.5.2 metallib 前端验证 NRFV1 130/130 compute 可编译、QuartzCore explicit compute 11/11 可编译（13 条 implicit imageblock tile_* 被 `layout_explicit` 限制拒绝）。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0372`（含 [`patches/0372-sweet-gpu-a640-ubo.patch`](patches/0372-sweet-gpu-a640-ubo.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_tex*.c`、`tex_ib.cpp`、`gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-29 阶段 405 · NativeMetal A640 实验路线 Stage 1f 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1d（A640 3D 纹理采样，`log403` `tex`/`tex2` PASS）→ Stage 1e（compute smoke，STG 写 64 项 `0xC0DE0000|idx`，`log404` `A640SMOKE: cs ... PASS`）→ Stage 1f（compute bindless SSBO descriptor，`ldib/stib` 2 descriptors，`out[i]=(in[i]^0x5A5A)+i`，`log405` `A640SMOKE: cs2 rc=0 bad=0/64 ... dw0=0x12345a5a dw63=0x12345aa4 PASS`）依次实机 PASS；内核 `xnu-350`（kernel 22,003,792 B，md5 `40830446b499f04c464e38d89358283e`）/ 镜像 `shim-405-a640cs2-auto300.img`（md5 `d2a5f400465714e7db3356dd0df2c83f`），`GPU ready in 285 ms`，无 TIMEOUT / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a/1b/1c 已完成；Stage 1d 用补丁 0365–0369（0369 修复 FS `SP_PS_CONFIG` 的 `NTEX/NSAMP` 从 0 改为 1）；Stage 1e 补丁 0370（sha256 `52f2d19a...`）；Stage 1f 补丁 0371（sha256 `232d053e...`）。Stage 0 真实 iOS 26.5.2 metallib 前端验证 NRFV1 130/130 compute 可编译、QuartzCore explicit compute 11/11 可编译（13 条 implicit imageblock tile_* 被 `layout_explicit` 限制拒绝）。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 `patches/0365`～`patches/0371`（含 [`patches/0369-sweet-gpu-a640-tex-sampler-cfg.patch`](patches/0369-sweet-gpu-a640-tex-sampler-cfg.patch)、[`patches/0370-sweet-gpu-a640-compute-smoke.patch`](patches/0370-sweet-gpu-a640-compute-smoke.patch)、[`patches/0371-sweet-gpu-a640-compute-ssbo.patch`](patches/0371-sweet-gpu-a640-compute-ssbo.patch)）；源码 [`src/nativemetal/a640_tri/`](src/nativemetal/a640_tri/)（含 `gen_a640_tex*.c`、`tex_ib.cpp`、`gen_a640_cs*.c`、`cs*_ib.cpp` 与生成元数据）。

## 历史状态（2026-12-28 阶段 398 · NativeMetal A640 实验路线 Stage 1c 实机 PASS）

- **NativeMetal A640（实验分支，不替换 HotMetal2 生产主线）**：Stage 1c（VS 输出 RGB varying → VPC 插值 → FS `bary.f` → MRT0）在 `xnu-334`（kernel 21,970,464 B，md5 `d2e29d9a0e25fac46a9c766204e41440`）/ `shim-398-a640vary-auto300.img`（md5 `dfadc69e11d5e4c98c502ae653a9127d`）实机 PASS：`log398.txt` 中 `copy` / `clear` / `tri` / `vary` 全 PASS（`vary rc=0 rendered=882 rgb_dom=229/229/228 gray=6 center=0xff83413b`），`GPU ready in 284 ms`，无 TIMEOUT / SMMU fault / GPU hang。
- **前置阶段**：Stage 1a（A640 PM4 copy/clear smoke）实机 PASS；Stage 1b（常量色 sysmem 三角形，修复 `PC_CCU_INVALIDATE_DEPTH` 误写 `0x1a`→`0x18`，xnu-328 / shim-397）实机 PASS；Stage 0 真实 iOS 26.5.2 metallib 前端验证 NRFV1 130/130 compute 可编译、QuartzCore explicit compute 11/11 可编译（13 条 implicit imageblock tile_* 被 `layout_explicit` 限制拒绝）。
- **代码/文档**：详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；补丁 [`patches/0363-sweet-gpu-a640-tri.patch`](patches/0363-sweet-gpu-a640-tri.patch)、[`patches/0364-sweet-gpu-a640-vary.patch`](patches/0364-sweet-gpu-a640-vary.patch)；源码 [`src/nativemetal/`](src/nativemetal/)（A640 PM4 emitter、Mesa NIR/IR3 VS/FS generator、IB builders）。



## 最新状态（2026-12-27 阶段 388 实测更新）

- **图标首启修复稳定**：387 生产版 43min 稳态日志（`log387b.txt` 2,587.8s）首启 iconservicesagent 50 个 surface create、SpringBoard 10 个（8×120x120+272x184+312x202+60x60）、`IconState.plist` 3,841 B 与两枚 hot0151 purge 标记保留、无 OOM/crash → 换 overlay 后首启图标恢复且布局保留。388 首启 iconservicesagent 1,840 ms OK（36 surface）、SpringBoard 4,905 ms（11 surface）。
- **VCM 自动对焦 / 0362 驻停已实机验证**（shim-388 auto300 5 分钟）：`fix_362: focus: low confidence ... holding at ..., no auto hunt` 7 次（0.0463@276、0.2676@243、0.0218@387、0.1761@339、0.0280@564、0.0578@579、0.0669@579），`re-arm` 6 次，`the lens at 540 after 15 moves (sharpness 0.406)` / `444 after 15 moves (0.448)`；单次对焦约 1.0–1.5 s（VCM 每帧 ≤32 DAC 斜坡跨越 399 范围约 13 帧 + 低光 66 ms 帧长）。
- **0363 预览延迟实测**：`fix_366: preview render pieces=32 build=-O3` 生效；HAL `outputs` 中位 19.7 ms / p90 30.2（385 为 20.8 / 32.2，小幅下降）。后摄低光 15.01 fps 的根因是 AE 曝光策略：`exposure 65.9 ms / gain 16x / frame_lines 6112`（32.8 ms/30 fps 与 65.9 ms/15 fps 两档），`read=41 ms` 是等 sensor 新帧而非渲染；亮场片段 total 30–37 ms、SecondaryScaler 27.74 fps、前摄 29.45 fps。流重启首帧延迟 1.0–1.9 s 仍待处理。
- **0364（已构建未刷）**：`AF_REARM_LEVEL` 2.0→3.0（commit `d7e5fbf`，CI camera-userland #208 SUCCESS），针对 AE 2x 步进导致 hold 后 level 比 2.03–2.33x 越过 2x 阈值立即重扫；未刷入设备。
- **当前设备 boot**：`shim-388-latency.img`（75,644,928 B，md5 `2accb5a2f859fd2b28b28221c7ed170e`，`flamereboot=0`，overlay stamp `redwood/fw/latency-overlay-388`，图标缓存保留 + camera 0363/0362），已刷入并重启进 iOS。

---

## 最新状态（2026-12-27 阶段 390）

### ✅ 桌面图标：换 overlay 首启图标全丢根因修复（`shim-387-iconkeep`，日志验证通过）

- **现象**：每次换 overlay stamp 后首启桌面图标全部不显示，二次启动才恢复；386 首启 `iconservicesagent` 建 Metal device 报 `OutOfMemory(Device) in 2670 ms`、0 个 icon surface，`hot-prime` 32.0 s；386b 二启 1709 ms OK、`hot-prime` 4.6 s。
- **根因**：overlay `.sweet-rm` 每次都删除 `private/var/local/.hot0151-iconscache-purged-v5` / `.hot0151-caches-purged-v4` 和 `SpringBoard/IconState.plist`（+ backup），`hot-bootprep` 发现标记缺失后清空 IconsCache、SpringBoard 重建全部图标；iconservicesagent 冷启与 shader 预热争 GPU，导致建 Metal device 失败。
- **修法**：`shim-387` 从 `.sweet-rm` 去掉上述 5 条删除项（96→91 条），保留图标缓存与桌面布局，其余 overlay 内容不变；`D:\hktmp\mk387.py` / `mk387prod.py`。
- **实机验证**（387 首启日志 `log387.txt` 4,089 行至 357 s）：`iconservicesagent` `Turnip Adreno (TM) 640 in 1206 ms` OK、创建 32 个 SWEET SURF、peak 143 MB；`SpringBoard` 创建 11 个 surface（含 8×120x120）；`hot-prime` 1.4 s；HFS 上 `IconState.plist` 3,841 B 与两枚 hot0151 标记保留。
- **镜像**：生产版 `shim-387-iconkeep.img`（75,636,736 B，md5 `4918c9aa220f5c6f48e8cba8e2217a92`，`flamereboot=0`，overlay stamp `redwood/fw/iconkeep-overlay-387`）已刷入设备并重启；测试版 `shim-387-iconkeep-auto300.img` md5 `925518c32846e0dd4c2426e08f4fdbaf`。

### 🟡 摄像头：DW9763 VCM 自动对焦 + 0362 驻停完成，预览延迟优化 0363 已出包待实测

- **VCM 自动对焦（xnu 0358 / xnu-320 + shim-382）**：按上游已验证 OEM DW9763 序列实现内核 VCM（I2C 0x0c、GPIO83 VAF 供电、DAC 180..579、每步 ≤32 + idle / 回读校验、deinit ramp 到 0；帧头回填 focus 与 range magic 0x41465231,180,579）。381 后摄拍照模糊根因是 VCM 未驱动（`HAKIOS_CAMERA_FOCUS` 返回 `ENOTSUP`，日志 0 条 focus/sweep）。
- **对焦驻停（camera 0362）**：低置信峰值进入 `AF_HOLD` 不再自动拉风箱；场景变化或手动对焦重新唤醒；冷/热启动全行程 sweep（180→372 五采样）后细扫。自动会话只维持约 5.2 s，尚需实际打开相机停留验证 `fix_362: focus:` 日志。
- **预览延迟（camera 0363，CI `camera-userland` run 207 SUCCESS）**：385 日志显示 HAL 单帧 `outputs` 中位 20.8 ms（p90 32.2 ms），偶发跨过 33 ms 帧边界 → 后摄约 18.5 fps。0363 把 `rch_render_into` 的 `dispatch_apply_f` 分片从 8 增至 32（大核可抢占更多分片、削减小核尾部），lib 编译改 `-O3 -fno-math-errno -fno-trapping-math`；新 `libhakios.media.dylib` 260,448 B md5 `7535bc70a09b1c07c48f51aed8def5fc`，含 `fix_366: preview render pieces=32` 标记。测试镜像 `D:\hktmp\k388\shim-388-latency-auto300.img`（75,644,928 B，md5 `450953287bae96dad03c07d4910df083`，overlay stamp `redwood/fw/latency-overlay-388`，保留 387 的图标缓存规则）待实机测试。
- **仍待**：① 0363 实机帧率/延迟收益（目标把 HAL outputs 压到 ~12 ms 以内、避免跨帧边界）；② 拍照收尾 `BWPhotoEncoderNode handleNodeError err:-16800` / `encoder controller cancel #3`；③ Photos 缩略图、连拍、前后摄拍照回归；④ 预览“抢画面”/撕裂与液态玻璃共存方案；⑤ 壁纸显示。

---

## 历史状态（2026-12-27 阶段 381）


### ✅ 摄像头：相机 HAL Phase 1 实机打通（`shim-381-camera-hal`）——后摄/前摄预览 + HEIC 拍照

- **架构**：把相机链路从「内核硬编码 + FigCapture 伪装 + 私有节点补丁」推进为 Android 式分层：内核通用 CAM + sensor 描述符 → 用户态 `raphael_camera_hal`（C ABI v1 / 3A / soft ISP / 渲染）→ 薄 `camera_device.c` FigCapture bridge（`fix_hal_bridge.py`）→ `inject_media.c` 仅留虚拟设备注册与兼容 fixup。Phase 1 由 `/redwood/fw/raphael-camera-hal` marker 门控，旧 worker 路径仍可回退；HAL sensor 表当前仍是编译期内置（Phase 2 再迁到运行时 JSON 描述符 + 内核通用 CAM）。
- **源码 / CI**：`saurora37/IOS-26-Hot` 分支 `ci/sb16` commit `9d92919`（`phone/camera/src/raphael_camera_hal.c`、`include/raphael_camera_hal.h`、`fix_hal_bridge.py`、`config/sensors/{schema.json,imx586.json,s5k3t2.json}`、`tools/check_sensor_descriptors.py`、`docs/camera-hal.md`）。CI `camera-userland` run 202 SUCCESS → release `camera-userland-202`，`libhakios.media.dylib` 244,032 B md5 `a420f5f0cdf5feb27b889e4c7c64a7f1`。本仓同步副本见 [`docs/CAMERA-HAL.md`](docs/CAMERA-HAL.md) 与 [`src/camera/`](src/camera/)。
- **镜像**：`D:\hktmp\k381\shim-381-camera-hal.img`（75,649,024 B，md5 `5289168d7dbff51d9062004ff2b332a6`，打包脚本 `D:\hktmp\mk381.py`，overlay 137 文件 verify ok）；已刷入 boot 分区。
- **实机日志**（`D:\hktmp\fetched\private_var_tmp_hakios_media.log`，351,489 B / 3706 行；旧 380 日志另存 `380_media.log`）：
  - `stream: HAL path active` 5 次、`Raphael delivery enter ... hal=1` 32 次、`the first picture given` 3 次、`the photograph is given ... hal=1` 5 次；`cameracaptured: library loaded` 仅 1 次，无 SIGSEGV/SIGABRT/DeviceLost/崩溃重启循环。
  - **后摄预览**：`SecondaryScaler: the first picture given (1504x1128 420f)`，`stream: stop (140 frames, 0 pictures given)`，`Raphael output rate: output=SecondaryScaler callbacks=135 elapsed=7253.78 ms fps=18.47`；`fix_375` 后摄 120 帧转正（18.8 fps）。
  - **前摄预览**：`stream: stop (98 frames, 0 pictures given)`，`callbacks=97 elapsed=3430.31 ms fps=27.99`；`fix_375` 前摄 90 帧转正（28.6 fps）。
  - **后摄拍照**：`StillImageCaptureNow: 5 frames to give (pre=1 unified=4)` → 5 张 StillImage 帧（4224×3168 420f）→ `a photograph of 4224x3168 encoded in 3845 ms`；`stream: stop (111 frames, 5 pictures given)`。HFS 新增 `/private/var/mobile/Media/DCIM/100APPLE/IMG_0018.HEIC`（721,406 B / 177 blocks，cnid 2334455），解码 3024×4032 HEIF，EXIF `iPhone 11 Pro` / `26.5.2`，画面为笔记本屏幕实景（非黑图/花屏，略虚焦），本地缩略图 `D:\hktmp\fetched\IMG_0018_preview.jpg`。
- **关键根因修复**：380 的 0 帧是 `fix_hal_bridge.py` 在 `stream_begin` 里把 `cfg.callback_ctx` 设成 `CMBaseObjectRef o`，而 `hal_acquire_buffers` / `hal_on_frame` 把它当 `struct stream *` 解引用，首帧即 SIGSEGV 导致 mediacaptured/mediaserverd 15 轮重启循环；381 改为 `cfg.callback_ctx = s`（`stream_of(o)` 派生存储指针）后一次通过。
- **残留 / 下一步**：① 清理拍照收尾 `stream: stop` 后 `BWPhotoEncoderNode handleNodeError ... err:-16800 captureID:29` / `encoder controller cancel #3`（照片已编码落盘，属收尾时序）；② 验证 Photos 图库缩略图、连拍与前后摄拍照；③ Phase 2：内核通用 CAM + 运行时 JSON sensor 描述符；④ 前摄 `camera-s5k3t2.isp` tuning、对焦与 fps 优化。详见 [`docs/CAMERA.md`](docs/CAMERA.md) 与 [`docs/CAMERA-HAL.md`](docs/CAMERA-HAL.md)。

## 2026-12-26 状态

### ✅ 摄像头：预览几何偏移修复（`fix_375`），后摄 / 前摄转正与切换实机通过

- **问题与根因**：预览出现「竖持手机拍到横画面」的偏移。`BWPreviewStitcherNode` 收到的 `_outputTransform` 已经是后摄 `0,90,1126,2500`、前摄 `1,270,1126,2500`，但输出 1126×2500 时把原始 1504×1128 帧未旋转拉伸成 1126×1504 band 贴在画布 y=336..1839，没有应用旋转。修复 `fix_375` 在 `BWNodeOutput emitSampleBuffer:` 出口拦截 `BWPreviewStitcherNode` 输出，原地重采样转正：后摄 `by=1202.7-xo*0.8021333`，前摄（rot=270/flipV=1）`by=300.3+xo*0.8021333`（顺时针 90°+水平镜像），`bx=(yo+0.5)*0.4504-0.5`。
- **源码 / 库**：`phone/camera/src/inject_media.c`，`saurora37/IOS-26-Hot` 分支 `ci/sb16` commit `df9fd8f`；CI `camera-userland` run 192 → release `camera-userland-192`，`libhakios.media.dylib` 210,080 B md5 `84817e4941b851c83745d671ab8dea16`。
- **实机结果**：`shim-354-camera-preview-release.img`（87,924,736 B，md5 `cc5f138c6cea9714dfb58924486d34d4`）实机 366s 完成 back→front→back 预览切换：后摄约 14.7–15.2 fps（低光段约 10 fps），前摄约 22–25 fps；`fix_375` 后摄与前摄均输出修复帧；`354_media.log` 0 CRASH / 0 DeviceLost / 0 GPU hang / 0 panic。354 将相机偏好恢复默认后摄（`CAMUserPreferenceCaptureDevice=0`）。
- **仍待**：Camera.app 桌面/搜索图标缺失（LaunchServices）；前摄 `camera-s5k3t2.isp` tuning；后摄朝上补拍实景确认。详见 [`docs/CAMERA.md`](docs/CAMERA.md)。

### ✅ 摄像头：Camera.app 端到端自动拍照打通（`shim-347f-camera-v49`）

- **镜像 / 库**：`D:\hktmp\k311\shim-347f-camera-v49.img`（87,699,456 B，md5 `1886710c80afe509f9732784604bb70f`）；`camera-userland-184`，libsbopen md5 `ae9e0524050bf1ac0699576fc011422a`；源码 `phone/camera/sbopen_v49.m`（`IOS-26-Hot` 分支 `ci/sb16` commit `159fc94`）。
- **激活修复**：每轮 keepalive 调 `SBBacklightController -preventIdleSleep` + `SBIdleTimerGlobalCoordinator -acquireIdleTimerDisableAssertionForReason:` 持有 `BSSimpleAssertion`（日志 `SBIDLE acquire ... cls=BSSimpleAssertion`、`idleDisabled=1`）。Camera 进程 `APPSTATE t6..t144 state=0 keywin=1`、`SCENE t6 cls=UIWindowScene act=0`、`STATE t6 preview_hidden=0 snapshot=0`；t40/t90/t134 三次 `TAPSHUTTER hit=CAMDynamicShutterControl`，t68/t112 两次 `TAPFLIP`。
- **照片落盘 / 入库**：DCIM 新增 `IMG_0006/0007/0008.HEIC`（1,217,814 / 5,739,546 / 1,221,588 B，解码 3024×4032，EXIF DateTime 11:22:06/11:22:55/11:23:39）；`Photos.sqlite` 的 `ZASSET` `Z_PK=6/7/8` 已注册，`ZWIDTH/ZHEIGHT=3024/4032`。
- **内容判定**：#2 Front 的 `IMG_0007` 为正常室内实景（RGB 均值 78/65/76、std 46/42/47、范围 0–255）；#1/#3 Back 全黑系手机平放桌面、后摄镜头被遮住（同期 IMX586 AE `mean=0.55 bright=8.00`），不是链路故障。
- **编码链**：`fix_369 inputForStill #1 Back / #2 Front / #3 Back` 的 stream 均非 nil；`a photograph of 4032x3024 encoded in 2542/3594/2823 ms`、`fix_364 encoder delegate finish #3 ... err=(nil)`。`fix_368` fallback 日志来自其它调用者枚举其它端口，#2 实际匹配 `PortTypeFront`。
- **前后摄预览/切换**：IMX586 1003 帧（14.77 fps）→ S5K3T2 606 帧（14.63 fps）→ IMX586 600+ 帧（14.54 fps），`stream: stop` 与 `frames begin` 交替正常，无 CRASH。
- **仍待**：后摄朝上补拍实景确认；Camera.app 桌面/搜索图标缺失未修；前摄 `camera-s5k3t2.isp` tuning 仍缺。详见 [`docs/CAMERA.md`](docs/CAMERA.md)。

### ✅ 组合镜像 `shim-342ai`：SIM/WiFi/BT + GPU allowlist + 震动 `/dev/hakios-haptic` 实机打通（2026-12-24 凌晨）

- **镜像**：`shim-342ai-gpu-haptic5.img`（87,711,744 B，md5 `6a661170d51a20412ea5e2b493f050f5`，脚本 `mk342ai_gpu_haptic5.py`，以相机实测通过的 `shim-342ac` 为底，合并 340 `btbridge`/`libbtvirt` + `cellulard`/`qmicli` + 7 个 BT 固件与真实 MAC + 中国区精简 `modem_pr` 43 文件 1.13MB、GPU Metal 白名单、签名 `hapticprobe`）。
- **实机结果**（启动约 366s 后正常回 fastboot）：`cellprobe` `sim_present=true, app_state=ready, radio_mode=online, reg_state=registered, rat=lte, mcc=460, mnc=01, operator_name=UNICOM, rsrp_dbm=-89, bars_0_to_4=3, ps_attached=true, voice_svc_ready=true, data_connected=false`；`wland` WPA2 keys installed 后 `joined '杂鱼~杂鱼~'`（57–87s）；`btbridge` `BD_ADDR 20:f4:78:01:4b:24`、NVM 4710B、`HCI Reset CC status=0`（`btvirt` 仍 1 次 `FATAL_HOOK reason=621 OI_DHCI_VENDOR_OPCODE`）。
- **GPU 优化**：`/private/var/local/mtl2-clients` 从 `*\n-PosterBoard` 改为显式白名单 `SpringBoard\ncameracaptured`（backboardd 始终放行）。`chronod`/`iconservicesagent` 不再初始化 Turnip（`not listed (/var/local/mtl2-clients): no Metal device`），342ad 的 `chronod: device refused: OutOfMemory(Device)` 消失；`backboardd hot-prime` 38.0s→15.7s，`cameracaptured` 仍成功得到 `Turnip Adreno (TM) 640`。剩余 `tile_downsample_*`/`tile_simd_blur_*`/`tile_average_luma*`（`Compile(NeedsInput(TileAttachments))`）与 `adjustEvmPyramidColor`（`Imageblocks NotImplemented`）被 Turnip 拒绝。
- **震动**：手写 ARM64 Mach-O `hapticprobe`（`mk_hapticprobe.py`，16,664 B）修正 `LC_LOAD_DYLINKER(0xe)` + `LC_LOAD_DYLIB libSystem` + `LC_CODE_SIGNATURE(0x1d)` ad-hoc CodeDirectory 签名后，实机 launchd `hapticprobe[66]` 正常 `exit(0)`；日志 `/private/var/local/hapticprobe.log` = `OK\nW1\n`，证明 `/dev/hakios-haptic` 打开成功、`write('t')` 返回 1（驱动已接受并触发一次 80ms click）。系统级 VibeSynth/AudioServices/HotAudio Actuator 仍未接（未 `start_io object=7`）。
- **壁纸未通**：PosterBoard 仍崩在 `PBFModalRootViewController initWithScene:dataStore:`，崩溃寄存器显示 `[sharedInstance dataStore]` 返回 nil（x25=0）；`PRBPosterExtensionDataStore/59` 为空，SpringBoard 壁纸仍 `none`。
- **踩坑**：fastboot boot 临时镜像上限约 84–85 MiB（89.36MB 版 Booting 后即回 fastboot，83.65MB 版可启动）；手写 Mach-O 无有效签名/load command 时 launchd 日志报 `OS_REASON_EXEC`（查 `/private/var/log/com.apple.xpc.launchd/launchd.log`）。

### ✅ 摄像头：Camera.app 前摄预览图完整打通并持续出帧（`shim-342ac`）

- **镜像 / 库**：`shim-342ac-audiopatch.img`（87,539,712 B，md5 `56cd946e7d6a09b7790ae28afac809fd`，脚本 `mk342ac_camera.py`）；`libhakios.media.dylib`（182,128 B，md5 `e6b7385fb2114ea9e059dc8b1d4168d6`）由 `camera-userland-111` 二进制 patch + `rcodesign 0.29.0` ad-hoc 重签得到。
- **实机证据（`private/var/tmp/hakios_media.log` 250,228 B）**：
  - `MTL2[58 cameracaptured]: device Turnip Adreno (TM) 640`；`probe previewInit ... name=Front Camera Preview Sink Pipeline`、`dev=2`
  - `BWAudioSourceNode errcode=0 (0x0)`；`graph commit ok=1` / `graph start ok=1`；全日志 `out=0x0` 计数 0、`graph stop` 计数 0、`firstFrame timedOut=0`
  - 连续约 2 分钟出帧：末条 `frame timing sequence=759 ... outputs=211.68 total=215.44 ms graph=1 delivered=721`，`output rate callbacks=600 elapsed=121007.71 ms fps=4.95`，无 `CRASH cameracaptured` / sflassert
- **修复链（342z → 342aa → 342ac）**：
  1. 342z（`camera-userland-109`，`fix_351` preview lookup fallback）让 graph=1 出帧 631，但 preview sink 对象字段全零、仍有 `connect out=0x0(nil)->BWPixelTransferNode`。
  2. 反汇编定位 `_buildVideoPreviewSinkPipeline` 因 `metalDevice` 为 nil 提前断言返回 0；根因是 `/private/var/local/mtl2-clients` 的 `-cameracaptured` 把相机排除在 HotMetal2 之外。342aa 改为 `*\n-PosterBoard\n` 后 Metal/Turnip 就绪，pipeline 所有连接边非零、`out=0x0`=0；但每 ~1s 被 `BWAudioSourceNode start errcode=561145203 (0x21726573)` 打停 graph（`graph stop` 20 次）。
  3. 342ac 将 `audio_source_start` 改为吞掉任意 start 失败并清 error 返回 YES（源码 `phone/camera/fix_353.py`，已推 `IOS-26-Hot` 分支 `ci/sb16` commit `56637ec1`）；因 GitHub macOS runner 排队 15min 超时（run 113/114），先用离线二进制补丁验证：文件 `0x7ac8` 的 `b.ne #0x7af8`（`81 01 00 54`）→ NOP（`1f 20 03 d5`）。
- **仍待做**：预览 fps 约 5 的优化（每帧 outputs ~212–239ms）；`adjustEvmPyramidColor` compute pipeline 被 Turnip `Imageblocks NotImplemented` 拒绝但不阻断预览；拍照快门（StillImage→JPEG/HEIC 落盘）、相机 UI 目视/长稳、前摄色彩 tuning `camera-s5k3t2.isp` 注入。详见 [`docs/CAMERA.md`](docs/CAMERA.md)。

### ✅ 摄像头：Camera.app 后置预览实机稳定出帧 180s（`shim-325` / `camera-userland-71`）

- **镜像 / 库**：`shim-325-cleanlog-auto180.img`（84,901,888 B，md5 `b30bcd24894e7d0fa8ecb81ea3a8c890`）；`libhakios.media.dylib` 来自 `camera-userland-71`（177,856 B，md5 `4987b63214990ddbe4c27a21727a751a`，CI release `camera-userland-71`）。
- **实机证据（clean boot 日志 3154 行，0 次 `Terminating app`、无 `Output can't be nil`）**：
  - `probe verifyAll bypass props=0 ids=SecondaryScaler,PrimaryScaler,StillImage`
  - `sourceStart ... node=BWMultiStreamCameraSourceNode errcode=0` ×2；`BWAudioSourceNode errcode=561145203`、`graphFinish ... errcode=561145203` 仅记录不崩
  - 双路 scaler 首帧：`PrimaryScaler 2212x1660 420f`、`SecondaryScaler 1504x1128 420f`
  - `output rate` 300/600/900 帧回调：9.68 fps（30.89s）→ 6.87 fps（87.13s）→ 5.90 fps（152.25s）；日志末 frame 972 / delivered 935 仍在出帧，180s 到点自动回 fastboot
- **本轮修复**：① `verifyAll` 旁路扩到所有进程（`cameracaptured` 也 inline patch）；② `probe_fig_graph_src_start` / `probe_fig_graph_finish` 的 error 参改为整数 `long/int error_code`，消除把 `0x21726573` 当 NSError 的 `EXC_BAD_ACCESS`（合并入 `phone/camera/ios26-srcstartfix.patch`，commit `0bd70c3595d940fb8b138b57d490aa4d19022dad`）；③ 移除旧的 `com.hakios.camsession` / `com.hakios.camprobe` 无预览诊断 job（它们会走 thumbnail sink 触发 `Output can't be nil`）；④ `com.hakios.camlaunch` 去掉 `StartInterval=30`，只 `RunAtLoad=True` 开一次 Camera.app；⑤ overlay `.sweet-rm` 加入 `private/var/tmp/hakios_media.log`，每次启动清空日志，避免跨启动旧日志污染排查。
- **仍待做**：拍照快门（StillImage→JPEG/HEIC 落盘）实测；预览 fps 5.9–9.7 优化；无预览第三方 App 的 `FigCaptureVideoThumbnailSinkPipeline` nil output 防护；镜头切换/色彩验收。前摄预览见上条 `shim-342ac`。详见 [`docs/CAMERA.md`](docs/CAMERA.md)。

### ✅ GPU SMMU fault / DeviceLost 修复（Turnip 0110 BO-finish 锁修复，实机启动 180s 验证）

- **根因**：① `userland.yml` 的 Turnip 缓存 key 只含 UniXNU Oct 26 `cd1b9757`，长期复用旧 `libvulkan_freedreno.dylib`（sha1 `92e9f25b...`）；② `darwin_bo_finish()` 解锁 `retire->lock` 后才 `memset(bo,0)`，期间另一线程可能复用同一 handle 并填入 BO 条目，随后被清零 → 命令流把 GPU 送到基址 0 + 偏移 `0x80`（log266 `far=0x120340c080`，log267 `far=0x80`、`l2/l3=0 pte=0 pt_next 222`、active 满 512），触发 SMMU fault → soft reset → SpringBoard/iconservicesagent/backboardd 批量 `DeviceLost`。
- **修法**：固定 UniXNU `cd1b9757` + Mesa `85fda3b3` 基线，从上游 Nov 16 `1ded1891` 移植 [`patches/0110-bo-finish-clears-under-lock.patch`](patches/0110-bo-finish-clears-under-lock.patch)：`darwin_bo_finish` 持 `retire->lock` 时先 `const struct tu_bo gone = *bo; memset(bo,0,sizeof(*bo));` 再 reaping，entry 用 `gone.*`，删除 unlock 后的 memset。专用 workflow `turnip-fix.yml`（run #10）产出 release `turnip-fix-10`，新 dylib 17,276,784 B sha1 `1B31F815E9FE7948BE0E07E0BA8280534DF9DD79`、md5 `fcc2109126cdcb1423a830c84158b008`。
- **实机证据（shim-268 auto180，log268）**：运行 1539→1758s（flamereboot=180 于 1719s 触发），`smmu fsr=0, fence wait=0, GPU hang=0, DeviceLost=0, fault-diag=0, commandBuffer refused=0, buffer refused=0, surface import refused=0, no-copy=0, assert=0`（log267 对照：1/2/—/17/2/5/7/1/1）。backboardd/SpringBoard/iconservicesagent 均成功建 `Turnip Adreno (TM) 640` 并正常提交（iconservicesagent 最高 662 submits/5s、GPU busy 27%），三进程零崩溃（仅 analyticsd 6、MessagesBlastDoo 9、bluetoothd 1 基线崩溃）。**启动/桌面渲染 180s 未再触发 SMMU fault/DeviceLost。**
- **状态**：stay 版 `shim-268-turnip-bolock-stay.img`（md5 `2d2efbb705b30ccd491e04b76235c8b4`）待交互长测（打开 App/滑动/多任务）确认长期稳定与 `ogl-context push_surface` 断言；完整证据与 CI 细节见 [`docs/GPU.md`](docs/GPU.md)。

### ✅ 音频打通：破音根因修复（`TIMESTAMP_PERIOD=1024`，用户实机确认正常）

- **根因**：CoreAudio 零时间戳周期原为 `TIMESTAMP_PERIOD=16384` 帧（341 ms），时钟同步未收敛；`mMasterHostTicksPerFrame=500`、HAL 每周期只写约 0.8–0.88 倍实时帧数（约 42k 帧/s < 48k），导致 `/tmp/hot-audio.shm` 真实欠载 → 破音。
- **修法**：`phone/audio/audio_plugin.c` 把 `TIMESTAMP_PERIOD` 从 `16384` 改为 `1024`（一个 21.33 ms IO buffer），让 CoreAudio 每周期看到 400 tick/frame 的斜率。补丁：[`patches/0342-audio-ts1024.patch`](patches/0342-audio-ts1024.patch)（`.b64` 供 CI 直接 apply）。
- **实机证据**：
  - `shim-262`（iodiag 诊断、旧 16384）：`tpf=500.000`、`fps=1024`/调用、约 42k 帧/s，真实播放期 `sound_und=2/3/4/1`、total 持续增长 → 欠载确证。
  - `shim-263`（ts1024 + iodiag）：全程 `tpf=400.000`、`fps=384`、`df/dt≈48k`，所有日志行 `und=0 sound_und=0 total=0`（含多次真实声音会话）；`RMX AUDIO` 2.50s written / 2.36s non-silent、4.25/4.11s 等一致。
  - `shim-264`（去掉 iodiag 的干净修复包，CI commit `0892323e`）：`adspd` md5 `c2c818f3e4d23c79664c1d40c1d24da4`、`HotAudio` md5 `1fea3c5f0df8b1f06ff1f73e0457ff92`；log264 播放段 2.27/2.14s、2.70/2.48s、2.64/2.51s 正常；**用户实机听感确认“正常”，破音消除**。
- 完整链路：`AudioQueue → CoreAudio VirtualAudio.plugin + HotAudio.driver → /tmp/hot-audio.shm + /dev/hakios-audio → RMX AUDIO → adspd(Q6ASM/Q6ADM/Q6AFE) → QUATERNARY_MI2S SD0 → TFA9874 → 扬声器`。详见 [`docs/AUDIO.md`](docs/AUDIO.md)。

### 其它方向当前状态

- **后置摄像头（IMX586）**：内核 `/dev/hakios-camera` RAW10 常驻会话（`0349 / kernel-261`）与 `camera_test` 已通；iOS 26.5.2 CMCapture/AVFoundation 经 `libhakios.media.dylib` 适配后，**Camera.app 后置预览（2212×1660 + 1504×1128 双路）连续 180s 稳定出帧**，见上。
- **GPU / 显示**：Adreno 640 bring-up、1008 MB pool + best-fit、GPU staging 双缓冲呈现（18–52 fps）；`0348` 给 `stage_copy_one()` memcpy 后补目标 dcache clean，白噪点带已消失。**Turnip 0110 BO-finish 锁修复（shim-268）实机启动/渲染 180s 无 SMMU fault、无 DeviceLost、无 commandBuffer refused**；剩余 `backboardd ogl-context.cpp:1186 push_surface` 断言待交互长测、60 fps 优化、Metal/Turnip 直通。详见 [`docs/GPU.md`](docs/GPU.md)。
- **蓝牙**：`btbridge + libbtvirt` 虚拟 HCI + WCN3990；**2026-12-23 实机（shim-340）：NVM tag2 写入真实 BD_ADDR `20:f4:78:01:4b:24` 并回读一致，launchd `BT_DEVICE_ADDRESS` 与 ADT `/chosen/mac-address-bluetooth0` 同步改真实 MAC；连续约 2 小时 `STATS ... client=8 drop=0` 稳定**；设置页开关/搜索真实 UI 验收仍待做。
- **Wi-Fi / 电量计 / 触摸**：Wi-Fi WCN3990 曾完成 WPA2 关联 + DHCP；`0341` 修 `btbridge/wland` RPMH 锁并发；PM8150B 电量计读数正常；Goodix GT9886/GT9889 触摸可用。
- **SIM 读卡 / 基带**：**2026-12-23 实机（shim-340）：补全 194 个 stock `modem_pr/**` MCFG 后 modem online，`cellulard` 自动置 DMS online；`cellprobe` 连续 6 轮 `sim_present=true, sim_slot=2, sim_state=present, app_type=usim, app_state=ready, reg_state=registered, rat=lte, mcc=460, mnc=01, operator_name=UNICOM, rsrp_dbm=-91, bars_0_to_4=3`**；`cellulard` 连续 2 小时 `sim=yes(slot 2,ready)`。详见 [`docs/RADIO.md`](docs/RADIO.md)。
- **未通**：语音通话/移动数据/短信、长焦/超广角应用接入、相机拍照落盘、系统级震动链/rdar、壁纸。前摄 S5K3T2 已通过 `shim-342ac` 实现 Camera.app 预览持续出帧；`shim-342ai` 已实机打通 SIM/WiFi关联/BT MAC/GPU allowlist/震动 `/dev/hakios-haptic` 写入（见上）。

## 硬件驱动状态（摘要）

| 子系统 | 状态 | 关键版本 / 证据 |
|---|---|---|
| CPU / 中断 / UFS / RPMh / SPMI / RTC / 电源键 | ✅ | XNU 12377.121.6；8 核 Kryo 485；UFS `darwin` 卷 |
| 显示 / 触摸 | ✅ | 1080×2340 AMOLED；Goodix GT9886/GT9889；`rmxhaptic=0` |
| 电池 / 电量计 | ✅ 读数 | PM8150B FG（`0330`）；充电输入只读 |
| Wi-Fi | 🟡 部分 | WCN3990 `shim-342ai` 实机 WPA2 keys + joined `杂鱼~杂鱼~`（57–87s）；DHCP/长期稳定性待验 |
| **音频** | **✅ 已打通** | **shim-264 clean，用户确认正常；`TIMESTAMP_PERIOD=1024`** |
| GPU / 帧合成 | 🟡 部分（重大进展） | GPU staging 18–52 fps；白噪点带已修；Turnip 0110 修复 shim-268 无 SMMU fault/DeviceLost；**shim-342ai `mtl2-clients` 白名单消 chronod OOM、hot-prime 38→15.7s**；tile pipeline 待做；**NativeMetal A640 实验线 Stage 1c varying 三角形实机 PASS（xnu-334/shim-398，非生产主线）** |
| 摄像头（IMX586 + S5K3T2 前摄） | 🟢 前后摄预览 + HEIC 拍照 + VCM 自动对焦 | **HAL Phase 1 实机通过（shim-381，后摄 18.5 fps / 前摄 28 fps，HEIC 3024×4032 落盘）；VCM DW9763 0358 + 0362 对焦驻停已合入；0363 32 分片预览延迟优化已出包（camera-userland-207 / shim-388）待实测；拍照 teardown、画质/FPS 待续** |
| 蓝牙 | 🟢 链路/地址打通 | **shim-340：真实 BD_ADDR `20:f4:78:01:4b:24`、`drop=0` 稳定 2h；UI 开关/搜索目视待做** |
| SIM 读卡 / 基带 | 🟢 SIM 读卡打通 | **shim-340：`sim_present=true/app_state=ready`、LTE UNICOM 460-01 已注册 3/4 格；通话/数据/短信待验** |
| 振动 / rdar | 🟡 驱动+节点已通 | **shim-342ai：`hapticprobe` 打开 `/dev/hakios-haptic` 且 `write(t)=1`（`OK/W1`）；系统 VibeSynth/UI 链待接** |
| 壁纸 HEIC | ⏳ 准备 | `heic_probe` 已构建进 shim-250/251，待实机 |

## 仓库结构

| 路径 | 说明 |
|---|---|
| `docs/AUDIO.md` | 音频全链路、log192 首次出声、shim-252→264 破音定位与 `TIMESTAMP_PERIOD=1024` 修复、日志判据 |
| `docs/GPU.md` | GPU SMMU fault 证据链（log266/267）、Turnip 旧缓存根因、0110 BO-finish 锁修复、`turnip-fix` CI、shim-268 log268 验证 |
| `docs/NATIVEMETAL.md` | NativeMetal A640 实验路线：Stage 0 真实 metallib 前端验证、Stage 1a PM4 copy/clear、Stage 1b 常量色三角形、Stage 1c RGB varying 插值三角形实机证据与寄存器/踩坑 |
| `patches/0363-sweet-gpu-a640-tri.patch` | Stage 1b A640 3D 常量色三角形（`sweet_gpu.c`，xnu-328） |
| `patches/0364-sweet-gpu-a640-vary.patch` | Stage 1c A640 3D RGB varying 插值三角形（`sweet_gpu.c`，xnu-334） |
| `src/nativemetal/` | A640 PM4 emitter（`a640_pm4`）与 Mesa NIR/IR3 VS/FS + IB 生成器（`a640_tri`）源码 |
| `docs/CAMERA.md` | IMX586 常驻相机会话、launchd 缓存坑、冷读对照、iOS 26 CMCapture 适配与 shim-325 预览验证 |
| `docs/RADIO.md` | 蓝牙真实 BD_ADDR/NVM 优化（shim-340）与 SIM 读卡/MCFG/`cellulard` 修复实机证据 |
| `docs/BRINGUP.md` | 显示/触摸 bring-up 顺序、黑名单与调试手法 |
| `patches/bt-raphael-021aa43.patch` | `ci/bt-raphael` 蓝牙 NVM/BD_ADDR 修改 + 专用 CI |
| `patches/camera-fix_353.py` | 摄像头 `audio_source_start` 吞掉任意失败（0x21726573 不再打断前摄预览图）；同内容在上游 `ci/sb16` `phone/camera/fix_353.py` |
| `patches/cellular-d2de41c.patch` | `ci/cellular` `qmicli --wait` 修改 + 蜂窝用户态 CI |
| `patches/0110-bo-finish-clears-under-lock.patch` | Turnip `tu_knl_darwin.cc` BO-finish 持锁清 BO 修复 |
| `patches/0342-audio-ts1024.patch` / `.b64` | 破音修复补丁（`phone/audio/audio_plugin.c`） |
| `patches/raphael-0325.patch.b64.part1` `.part2` | 早期显示偏移 + 触摸总补丁（gzip+base64 分片） |
| `src/raphael_touch.c` | Goodix 触摸驱动源码 |
| `tools/pack_sweetxnu.py` | 把裸 XNU Mach-O 塞进 Android boot v1 shim 的 `SWEETXNU` ramdisk |
| `tools/make_shim.py` | 往 shim 命令行追加 boot-args |
| `LICENSE` | MIT（沿用上游） |

## 复现与源码位置

> ⚠️ 系统文件请自行准备：本仓库不包含任何 iOS 系统文件、sysroot、System 镜像、dyld shared cache 或设备固件。

- 音频/摄像头/ADSP 用户态源码与 CI：`saurora37/IOS-26-Hot` 分支 `ci/0342-audio`，workflows `audio-ci.yml`、`camera-userland.yml`、`turnip-fix.yml`；release `audio-0342-ci`、`camera-userland-71`、`turnip-fix-10`。
- 蓝牙 / 蜂窝用户态：分支 `ci/bt-raphael`（workflow `bt-raphael.yml`，release `bt-raphael-2`）与 `ci/cellular`（workflow `cellular-userland.yml`，release `cellular-userland-1`）；改动补丁见 `patches/bt-raphael-021aa43.patch`、`patches/cellular-d2de41c.patch`。
- 摄像头用户态构建：`phone/camera/build.sh` 依次 apply inject_media、probes/status b64、camera_device、format-fix、colorinfo、colorprobe、colorbypass、srcstartfix patch，编 `libhakios.media.dylib` 发布到 release `camera-userland-<run>`。
- 音频构建：在 `phone/adsp/build.sh` 依次 apply 基础 `0342-audio.patch.b64`、`gz`、`fmt`、`dsp`、`sdl`、`nulltopo`、`tdmssize`、`shmprim`、`shmhold`、`tdm16`、`halprime`、`halclk`、`ts1024`；`ts1024` 把 `TIMESTAMP_PERIOD 16384 → 1024`。
- GPU Turnip 构建：`turnip-fix.yml` 固定 UniXNU `cd1b9757` + Mesa `85fda3b3`，apply UniXNU 9 个 Mesa patch + `phone/turnip/patches/0100-sweet-fetch-gmem-min-draws.patch` + `tools/turnip-patches/0110-bo-finish-clears-under-lock.patch`，用预编译 glslang 16.7.0 编译，strip+codesign 后发布 `turnip-fix-<run>`。
- 内核补丁（显示/触摸/GPU/相机/电池）都在上游 `ci/0342-audio` 的 `xnu/patches-26/`，按 `0325`..`0350` 顺序 apply；`kernel-262` / shim-267/268 为 GPU 基线，shim-325 为相机基线。
- 镜像打包：`tools/pack_sweetxnu.py` + `tools/make_shim.py`；raphael 需要 `sweetpanelh=2340` boot-arg。

## 踩坑（别重试）

- 内核里自建 DSI 全量 reinit、`sweetfb_pinit=9`、用 `/dev/mem` 摸寄存器、手调 DSI PHY timing、写 `0x0AC BIT24`、单次 >256 B FIFO 命令、`sweetfb_gpustride=4320`、用 SPMI 回读 LCDB、拿 RDPM 当唯一判据。
- 音频：`TIMESTAMP_PERIOD` 不要回到 16384；`hal_debug_patch.py` 的 `do_io` anchor 不能破坏诊断/新逻辑要放在 `shm_write_speaker()` 之后；TFA `0x22` 的 TDMSSIZE 语义见 `docs/AUDIO.md`。
- 相机：`/System/Library/xpc/launchd.plist` 缓存才会让 launchd 跑自定义 job，单放 LaunchDaemons plist 不生效；`probe_fig_graph_finish` 第三参是 error code 不是 NSError；不要在系统里启用无 preview layer 的 CLI 相机会话（`FigCaptureVideoThumbnailSinkPipeline` 会因 nil `videoSourceOutput` 抛 `Output can't be nil`）；日志文件要加 `.sweet-rm` 否则跨启动追加污染。
- GPU/Turnip：`userland.yml` 的 Turnip 缓存 key 只含 Oct 26 `cd1b9757`，不要假设它重编了 Turnip；`if ! cmd` 会吞失败码，必须 `set +e; cmd; rc=$?; set -e`；`glslangValidator` 在 Khronos zip 里是符号链接，`find -type f` 找不到；arm64 macOS runner 队列不可用，用 `macos-15-intel`；`brew install glslang spirv-tools` 源码编译极慢，用预编译 glslang 16.7.0。

## Credits / License

- 上游：[saurora37/IOS-26-Hot](https://github.com/saurora37/IOS-26-Hot)；前辈：ios-sweet（MIT）、xnu（APSL-2.0）、UniXNU、metal2vulkan、Turnip、ios-topaz、HackiOS。
- 本仓 README/工具脚本：MIT（见 `LICENSE`）；`patches/`、`src/raphael_touch.c` 源自 xnu，随 xnu 的 APSL-2.0。

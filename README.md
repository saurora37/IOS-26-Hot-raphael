# IOS-26-Hot · raphael

**把 Apple iOS 26（Darwin 25.5 / “Sweet” xnu，xnu-12377.121.6）往 Redmi K20 Pro 尊享版（raphael，SM8150-AC / 骁龙 855+ / Adreno 640）上搬的移植工作仓。**

上游：[`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)。本仓记录 raphael 支线的进展、补丁与工具：显示/触摸 → 桌面 → Wi-Fi/电量计 → 音频全链路 → 前后摄预览与 HEIC 拍照 → GPU SMMU fault 修复 → NativeMetal A640 实验线 Stage 19 → **Arcturus 原生 Metal 路线跑通（S27–S29：探针清零、S28 峰值 59.6 fps、S29 stay 版留机运行）**。

> ⚠️ 本仓库不包含任何 iOS 系统文件、sysroot、System 镜像、dyld shared cache 或设备固件，请自行准备。

## 状态快照（2027-01-02 · Arcturus 原生 Metal 诊断线 S26 收尾）

- **生产主线不变**：GPU 生产路线仍为 HotMetal2 + metal2vulkan + Turnip，正式镜像与正式 overlay 未改动；Arcturus 仅在独立分支 `arcturus-spike` / 诊断镜像中验证。
- **S21–S23 打通与稳定**：S20 修掉 dead 附件 GMEM tile Clear 掩码时机问题（零 SMMU fault）；S21 桌面/图标路径真实渲染，峰值 65.4 fps；S22 用 `/private/var/local/live-glass` 恢复 `CABackdropLayer` 实时 capture/blur；S23 修复“既写又 framebuffer fetch”附件漏判（`gmemFetched` 纳入 needs/dead 判定），活跃段 SMMU fault / recover / fence wait 全 0，GPU 池峰值 397 MB，活跃动画 19–20.8 fps。
- **S24–S26 修 shader 特化风暴**：S24 暴露玻璃 / Vfx shader 每帧生成新 fold key（backboardd 921 次特化/86s）；S25 过滤 fold mask 中的 float/half 字，玻璃 shader 特化 394→1、291→1，但误伤 `VfxXgh+A2Xghfc` 控制字节导致 34k-word 膨胀；S26 将浮点过滤限定到 `glass_` / `sdf_filter_` / `variable_blur_` shader 并用 `discrete-v3` 失效旧缓存，恢复 Vfx 完整 fold。
- **S26 产物与实机结果**：累计补丁 `src/arcturus-spike/arcturus-a640-rg16-clear.patch`，commit `acd78d32`；CI run 53284951980 SUCCESS；诊断镜像 `shim-445-arcturus-s26-foldscope-auto300.img` md5 `8e00f35324b4775762629fe48426dc74` 已刷入 boot 分区并回读一致。`logs26.txt`：SMMU / fence wait / recover / GPU hang / trigger reset 全 0，16 条 `SWEET GPU: 5s` 全 0 missed，无 refused / OOM；`instruction words` 特化编译 0 行，backboardd linked 340 次 / 0.849s（S25 1.28s），SpringBoard 0.120s（S25 0.17s，S24 19.24s），`VfxXgh+A2Xghfc` 恢复 40/52 字节路径选择且无 34k-word 膨胀；GPU 池峰值 579 MB，`pool: no` 0 次；活跃段连续 6 个 5s 窗口 41.0–52.8 fps，峰值 52.8 fps；图标路径 `ARCTURUS ICON` icons 515 行 / sb 303 行。诊断线暂止于此，图标/玻璃最终观感未目视验收，正式路线未动。详见 [`docs/ARCTURUS-SPIKE.md`](docs/ARCTURUS-SPIKE.md)。

## 最新状态（2027-01-02 20:18 · Arcturus S27–S29：原生 Metal 路线跑通，S29 stay 版留机）

- **S27（去 S12–S19 verbose 探针）**：两轮实机（锁屏静置 + 真实交互），探针行全部归零（`function constants probe` / `full words of` / `WATCH` / `ARCTURUS ICON` / `AIRFC` / `library classes` / `function created via` 均 0；S26 同段三进程数千行）；稳定性 0（54 条 `SWEET GPU: 5s` 全 0 missed，单窗最高 941 submits），交互段 45–57.6 fps，图标真实出图（`SWEET SURF: iconservicesagent` 56、icons 164 linked / 91 specialise）。
- **S28（删最后一个残留探针 `hm_describe_function`）**：`arcturus-spike` commit `cbb8d77f`，CI run `53293464315` SUCCESS，bundle 9,268,400 B md5 `76cb4a5c139a85efe2abbb4cc5152a1e`；镜像 `shim-445-arcturus-s28-formal-auto300.img` 85,295,104 B md5 `d0c9034e556503fcf704a772bdd2d907`。实机（含真实交互）：探针/ivar dump 全 0，43 条 GPU 5s 全 0 missed，`recover`/`hang`/`fault-diag`/`fence wait` 0，`hwfault 0`，iconservicesagent 0 CRASH；`SWEET FB: 5s` 活跃段 40–52，**峰值 59.6 fps**；GPU 池峰值 backboardd 840 MB、Spotlight 320 MB。
- **S29 stay（生产候选，已刷入留机）**：`shim-445-arcturus-s29-stay.img` 85,295,104 B md5 `5e3564e91a52b4856a9910703ebc9d03`；bundle 同 S28，cmdline 仅改 `flamereboot=300→0`、去掉 `metal_fps=1`（保留 `arcturus=1 metal_spec_defer=120`、live-glass）。20:11:26 重启进 iOS，>7 分钟未回落（同 bundle 的 auto300 版 ~378s 回落），确认 stay 生效——设备现以原生 Metal（ArcturusEngine）路线常态运行，不再 5 分钟自动回落。
- **已知问题（与 S27–S29 改动无关）**：Spotlight 打开后触达进程级 GPU 池上限（`holds 383 MB, 198 MB of the pool free: its cap`）导致 4 个纹理分配 `refused: Cannot allocate memory`；相机 `cameracaptured` 启动期崩溃 2 次（相机线已知范围）；`MessagesBlastDoo` sig 5 为既有基线。
- **生产主线**：正式镜像仍为 HotMetal2 + metal2vulkan + Turnip；Arcturus 目前只在本分支构建与本机 S29 stay 镜像验证。

## NativeMetal A640 实验线（2026-12-30 · Stage 19 实机 PASS）

- **生产主线不变**：GPU/显示继续走 HotMetal2 + metal2vulkan + Turnip；显示固定走借 ABL 面板 + 低 4GB staging 槽。NativeMetal A640 为诊断镜像实验线，仅 boot-arg `a640smoke=1` 门控，不进正式系统、不替换生产主线。
- **已完成**：Stage 12 A640 GMEM/CCU 参数与 sysmem↔gmem 切换 PASS；Stage 13 GMEM clear→store resolve PASS；Stage 14/15 排除 window_offset / 复用缓存 / `gmem_offset=0x4000`；Stage 17 确认 `RB_RESOLVE_CNTL_3` 64×64 bin 几何（raw `0x402`）是 GMEM LOAD→STORE resolve 的必要且充分条件；**Stage 18 打通完整 GMEM render-to-texture 3D 路径**：sysmem src → GMEM LOAD → bin markers `0x14`/`0x16`/`0x7` → 3D triangle draw → GMEM STORE → sysmem dst，64×64 RGBA8；**Stage 19 补齐 GMEM 4x MSAA render-to-texture**：GMEM CLEAR 4x → 4x MSAA 3D triangle draw → MSAA 4x resolve STORE → sysmem dst，64×64 RGBA8。
- **Stage 16 定位**：cs81 `base_bin0` FAIL `bad=3840/4096`，CS82–84 sentinel 全失败实为 harness 偏移错配；Stage 17 用全新独立池偏移修复后 cs85 精确复现 `bad=3840/4096`，cs86（仅 RC3 64×64）即 PASS `bad=0/4096`，cs87/88（full + LRZ2/0）均 PASS，根因闭环。
- **Stage 17（0406）**：xnu-411 / shim-441 实机 PASS；补丁 `patches/0406-sweet-gpu-a640-gmem-resolve-bin-stage17-fixoff.patch`。
- **Stage 18（0407）**：xnu-412 / shim-442 实机 PASS；补丁 `patches/0407-sweet-gpu-a640-gmem-rt-triangle-stage18.patch`；`A640SMOKE: cs89 rc=0 tag=gmem_rt_tri green=882 bg=3214 bad=0/4096 center=0xff00ff00 ... PASS`，`GPU ready in 316 ms`，无 GPU hang/SMMU fault/reset。
- **Stage 19（0408）**：xnu-413 / shim-443 实机 PASS；补丁 `patches/0408-sweet-gpu-a640-gmem-msaa4-rt-triangle-stage19.patch`；`A640SMOKE: cs90 rc=0 tag=gmem_msaa4_tri green=800 bg=3193 partial=103 gmin=0x3f gmax=0xbf bad=0/4096 center=0xff00ff00 ... PASS`，`GPU ready in 317 ms`，无 GPU hang/SMMU fault/reset。下一步：按 `docs/A650-PM4-DIFF.md` 迁 A6xx render pass/CCU/event/bindless 同步到 `pm4-a640`，推进 Stage 20（多附件 / depth-stencil / 多 tile VSC 或 blend 等 render pass 能力），并补 `sweet_gpu` ABI v2 后接 ObjC bundle。
- **参考路线**：`ye3912/NativeMetal-a650-ios16` 的 A6xx GMEM/CCU/VSC/PM4 可参考，但 A650 的 `num_ccu=3`/192 KiB CCU/TILE6_3/LRZ 参数须按 A640 替换；后续按 `rust/backend-xnu-adreno/src/abi.rs` 给 `sweet_gpu` 补最小 ABI v2（BO map/import、SubmitManifestFlex、fence/queue），再接 ObjC bundle 与 arm64e PAC。详见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)、[`docs/A650-PM4-DIFF.md`](docs/A650-PM4-DIFF.md)。

## NativeMetal A640 实验阶段摘要

| 阶段 | 内容 | 状态 |
|---|---|---|
| Stage 0 | 真实 iOS 26.5.2 metallib 前端验证：NRFV1 130/130 compute、QuartzCore explicit compute 11/11 可编译；13 条 implicit `tile_*` imageblock 被 explicit lowering 拒绝 | PASS |
| Stage 1a–1c | r2d copy/clear、sysmem 常量色三角形、RGB varying → VPC 插值 → `bary.f` → MRT0 | PASS |
| Stage 1d–1z/2a/2b | 纹理/采样器、bindless、UBO/SSBO、storage image、shared mem、显式 imageblock 与 AIR `imageblock` lowering 系列 | PASS |
| Stage 3–10 | 采样方式/格式/边界/比较/各向异性等扩展覆盖 | PASS |
| Stage 11 | sampler ANISO=4 等收尾 case（cs73） | PASS |
| Stage 12 | A640 CCU sysmem↔gmem 状态切换（cs74–cs75），Mesa A640 参数 | PASS |
| Stage 13 | A640 GMEM clear→store resolve 回 sysmem（cs76），64×64 RGBA8 | PASS |
| Stage 14 | A640 GMEM LOAD→STORE resolve 64×64 RGBA8（cs77），全量 4096 dword 校验 | FAIL，根因由 Stage 17 闭环 |
| Stage 15 | GMEM LOAD/STORE 诊断矩阵 reuse/fresh/gmem_off/clear（cs77–cs80） | 3 FAIL + cs80 PASS，排除 window/cache/gmem_off |
| Stage 16 | resolve bin geometry：GRAS_SC_BIN_CNTL/RB_CNTL/RB_RESOLVE_CNTL_3（cs81–cs84） | cs81 暴露地址别名；cs82–84 harness 偏移错配 |
| Stage 17 | 固定偏移重测 ctrl/RC3-only/full lrz2/full lrz0（cs85–cs88） | PASS：RC3 64×64 必需且充分，LOAD→STORE 打通 |
| Stage 18 | GMEM render-to-texture 3D triangle：LOAD→bin marker→draw→STORE（cs89，64×64 RGBA8） | PASS：green=882 bg=3214 bad=0/4096 center=0xff00ff00 |
| Stage 19 | GMEM 4x MSAA render-to-texture：CLEAR 4x→draw→resolve STORE（cs90，64×64 RGBA8） | PASS：green=800 bg=3193 partial=103 bad=0/4096 center=0xff00ff00 |

> 阶段细节与逐 case 日志判据见 [`docs/NATIVEMETAL.md`](docs/NATIVEMETAL.md)；A650 参考仓参数与本机差异见 [`docs/A650-PM4-DIFF.md`](docs/A650-PM4-DIFF.md)。A650 PM4 迁移进度：Stage 12 已吸收 CCU 切换，Stage 13 已打通 GMEM clear→store resolve，Stage 14–17 完成 GMEM LOAD→STORE 与 bin geometry 闭环（RC3 64×64 PASS）；Stage 18 完成 GMEM render-to-texture 3D 三角形（cs89 PASS）；Stage 19 完成 GMEM 4x MSAA CLEAR→triangle→resolve STORE（cs90 PASS）；后续推进多附件/depth-stencil/多 tile 等 render pass 能力，取 A6xx VSC/bindless 同步，并补 `sweet_gpu` ABI v2（BO map/import、SubmitManifestFlex、fence/queue），最后接 ObjC bundle；A740 的 DPU scanout/UBWC 4.0/120 Hz 不适用于本机显示路线。

## 主线功能当前状态

- **桌面 / 图标**：`shim-387-iconkeep` 修复换 overlay 首启图标全丢（保留 IconsCache 与 IconState）；`388` 首启 `iconservicesagent`、SpringBoard 正常建 surface，无 OOM/crash。
- **音频**：`TIMESTAMP_PERIOD=1024` 修复欠载破音，用户实机听感确认正常；详见 [`docs/AUDIO.md`](docs/AUDIO.md)。
- **摄像头（IMX586 后摄 + S5K3T2 前摄）**：HAL Phase 1（用户态 `raphael_camera_hal` + 薄 FigCapture bridge）实现后摄/前摄预览 + HEIC 拍照落盘；DW9763 VCM 自动对焦与驻停已实机验证（单次约 1.0–1.5 s）；`0363` 预览渲染 32 分片降延迟。仍待：拍照收尾 `BWPhotoEncoderNode err:-16800`、Photos 缩略图/连拍/前后摄回归、后摄对焦卡滞/延迟、壁纸显示。详见 [`docs/CAMERA.md`](docs/CAMERA.md)、[`docs/CAMERA-HAL.md`](docs/CAMERA-HAL.md)。
- **GPU / 显示（生产线）**：Adreno 640 bring-up、1008 MB pool + best-fit、GPU staging 双缓冲呈现（18–52 fps）；Turnip 0110 BO-finish 持锁清零修复后启动/渲染 180s 无 SMMU fault/DeviceLost/commandBuffer refused。剩余：`backboardd ogl-context push_surface` 断言交互长测、60 fps 优化、Metal/Turnip 直通。详见 [`docs/GPU.md`](docs/GPU.md)、[`docs/GPU-0361.md`](docs/GPU-0361.md)。
- **蓝牙 / SIM / Wi-Fi**：WCN3990 蓝牙真实 BD_ADDR `20:f4:78:01:4b:24`、`drop=0` 稳定 2h；补齐 MCFG 后 modem online，SIM 读卡 `app_state=ready`、LTE UNICOM 460-01 已注册；Wi-Fi 曾完成 WPA2 关联 + DHCP。详见 [`docs/RADIO.md`](docs/RADIO.md)。
- **其它**：PM8150B 电量计读数正常；Goodix GT9886/GT9889 触摸可用；`hapticprobe` 可写 `/dev/hakios-haptic`。麦克风/闪光灯/GNSS 见 [`docs/MIC.md`](docs/MIC.md)、[`docs/FLASHLIGHT.md`](docs/FLASHLIGHT.md)、[`docs/GNSS.md`](docs/GNSS.md)。
- **未通**：语音通话/移动数据/短信、长焦/超广角应用接入、系统级震动链、壁纸显示。

## 硬件驱动状态（摘要）

| 子系统 | 状态 | 关键版本 / 证据 |
|---|---|---|
| CPU / 中断 / UFS / RPMh / SPMI / RTC / 电源键 | ✅ | XNU 12377.121.6；8 核 Kryo 485；UFS `darwin` 卷 |
| 显示 / 触摸 | ✅ | 1080×2340 AMOLED；Goodix GT9886/GT9889 |
| 电池 / 电量计 | ✅ 读数 | PM8150B FG；充电输入只读 |
| Wi-Fi | 🟡 部分 | WPA2 关联 + DHCP 曾通；长期稳定性待验 |
| 音频 | ✅ | `shim-264` clean，用户确认正常；`TIMESTAMP_PERIOD=1024` |
| GPU / 帧合成 | 🟡 生产线可用 | GPU staging 18–52 fps；Turnip 0110 修复后无 SMMU fault/DeviceLost；**NativeMetal A640 实验线 Stage 19 PASS** |
| 摄像头 | 🟢 预览 + 拍照 | HAL Phase 1、VCM 对焦/驻停、HEIC 3024×4032 落盘；拍照收尾/画质/FPS 待续 |
| 蓝牙 | 🟢 链路/地址 | 真实 BD_ADDR、`drop=0` 稳定 2h；设置 UI 开关/搜索待目视验收 |
| SIM / 基带 | 🟢 读卡 | `sim_present=true/app_state=ready`，LTE UNICOM 已注册；通话/数据/短信待验 |
| 振动 / rdar | 🟡 驱动节点 | `hapticprobe` 可写 `/dev/hakios-haptic`；系统链待接 |
| 壁纸 HEIC | ⏳ | `heic_probe` 已内置，待实机 |

## 仓库结构

| 路径 | 说明 |
|---|---|
| `docs/NATIVEMETAL.md` | NativeMetal A640 实验路线全阶段、寄存器/踩坑与日志判据 |
| `docs/A650-PM4-DIFF.md` | `ye3912/NativeMetal-a650-ios16` → A640 参数差异与组件迁移表 |
| `src/nativemetal/a640_pm4/` | A640 PM4 emitter：r2d copy/clear、CCU transition、GMEM clear/store、LOAD/STORE resolve bin geometry、GMEM render-to-texture triangle 与 4x MSAA render-to-texture、主机测试与 IB 生成 |
| `src/nativemetal/a640_tri/` | Mesa NIR/IR3 VS/FS + IB 生成器、阶段预检脚本（`make0401.py`、`make0402.py` 等） |
| `patches/0363`～`0408` | NativeMetal A640 各阶段 `sweet_gpu.c` 补丁（按阶段顺序） |
| `docs/GPU.md`、`docs/GPU-0361.md` | 生产 GPU 路线：SMMU fault 证据链、Turnip 0110、staging 呈现 |
| `docs/CAMERA.md`、`docs/CAMERA-HAL.md` | IMX586 常驻会话、iOS 26 CMCapture 适配、相机 HAL Phase 1 |
| `docs/AUDIO.md` | 音频全链路与 `TIMESTAMP_PERIOD=1024` 破音修复 |
| `docs/RADIO.md` | 蓝牙 BD_ADDR/NVM 与 SIM MCFG/`cellulard` 修复 |
| `patches/0110-bo-finish-clears-under-lock.patch` | Turnip `tu_knl_darwin.cc` BO-finish 持锁清 BO 修复 |
| `patches/0342-audio-ts1024.patch` | 音频破音修复补丁 |
| `patches/bt-raphael-021aa43.patch`、`patches/cellular-*.patch` | 蓝牙 / 蜂窝用户态改动 |
| `src/raphael_touch.c` | Goodix 触摸驱动源码 |
| `tools/pack_sweetxnu.py`、`tools/make_shim.py` | XNU 打入 Android boot v1 shim、追加 boot-arg |
| `docs/BRINGUP.md`、`docs/PERFORMANCE.md`、`docs/MIC.md`、`docs/GNSS.md`、`docs/FLASHLIGHT.md` | 其它方向记录 |
| `LICENSE` | MIT（沿用上游） |

## 复现与源码位置

- **NativeMetal**：`src/nativemetal/a640_pm4/` 下 `build_and_test.sh` 生成并自测 IB；内核侧补丁按 `patches/0363`～`0408` 顺序 apply 到上游 `xnu/patches-26/`；诊断镜像需带 `a640smoke=1`。上游 CI 产物见 `saurora37/IOS-26-Hot` 的 `xnu-413` release。
- **相机/音频/蓝牙/蜂窝用户态**：均在上游 `saurora37/IOS-26-Hot` 对应分支与 workflow 构建（`camera-userland`、`audio-ci`、`turnip-fix`、`bt-raphael`、`cellular-userland`）；补丁与文档副本在本仓 `patches/`、`docs/`。
- **Turnip**：固定 UniXNU `cd1b9757` + Mesa `85fda3b3`，apply UniXNU Mesa patch + `0100-sweet-fetch-gmem-min-draws` + `0110-bo-finish-clears-under-lock`，预编译 glslang 16.7.0，strip+codesign。
- **内核与镜像**：内核补丁在上游 `ci/0342-audio` / `ci/sb16` 的 `xnu/patches-26/`；镜像用 `tools/pack_sweetxnu.py` + `tools/make_shim.py` 打包，raphael 需 `sweetpanelh=2340` boot-arg。

## 踩坑（别重试）

- **显示**：内核自建 DSI 全量 reinit、`sweetfb_pinit=9`、`/dev/mem` 摸寄存器、手调 DSI PHY timing、写 `0x0AC BIT24`、单次 >256 B FIFO 命令、`sweetfb_gpustride=4320`、SPMI 回读 LCDB、拿 RDPM 当唯一判据。
- **NativeMetal / A640**：不要套用 A650/A740 的硬编码参数（A650 gmem `0x120000`/num_ccu=3/tile 96×16；A640 gmem `0x100000`/usable `0xF8000`/num_ccu=2/tile 32×16）；A6XX CCU 切换必须「先 clean 再 invalidate」并 WFI 后再写 `RB_CCU_CNTL`；A640 A2D `op=0 FILL` 会挂，clear 用 `BLIT_OP_SCALE(3)+SOLID_COLOR`；`PC_CCU_INVALIDATE_DEPTH` 是 `0x18` 而非 `0x1a`；A640 `gmem_base=0x100000`，但 `RB_RESOLVE_GMEM_BUFFER_BASE` 写 GMEM 相对偏移（A650/A740 Mesa 均如此）。
- **音频**：`TIMESTAMP_PERIOD` 不要回到 16384；`hal_debug_patch.py` 的 `do_io` anchor 不要破坏诊断逻辑，新逻辑放在 `shm_write_speaker()` 之后。
- **相机**：`/System/Library/xpc/launchd.plist` 缓存才会让 launchd 跑自定义 job；`probe_fig_graph_finish` 第三参是 error code 不是 NSError；不要启用无 preview layer 的 CLI 相机会话（`FigCaptureVideoThumbnailSinkPipeline` 会因 nil `videoSourceOutput` 抛异常）；日志文件要加 `.sweet-rm` 否则跨启动追加污染。
- **GPU/Turnip**：`userland.yml` 的 Turnip 缓存 key 只含 Oct 26 `cd1b9757`，不要假设它重编了 Turnip；`if ! cmd` 会吞失败码，用 `set +e; cmd; rc=$?; set -e`；Khronos zip 的 `glslangValidator` 是符号链接；macOS 用 `macos-15-intel` runner，预编译 glslang 16.7.0。

## Credits / License

- 上游：[saurora37/IOS-26-Hot](https://github.com/saurora37/IOS-26-Hot)；前辈：ios-sweet（MIT）、xnu（APSL-2.0）、UniXNU、metal2vulkan、Turnip、ios-topaz、HackiOS。
- 本仓 README/工具脚本：MIT（见 `LICENSE`）；`patches/`、`src/raphael_touch.c` 源自 xnu，随 xnu 的 APSL-2.0。

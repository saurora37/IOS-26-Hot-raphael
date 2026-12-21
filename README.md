# IOS-26-Hot · raphael

**把 Apple iOS 26（Darwin 25.5 / “Sweet” xnu，xnu-12377.121.6）往 Redmi K20 Pro 尊享版（raphael，SM8150-AC / 骁龙 855+）上搬的移植工作仓。**

上游：[`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)（分支 `ci/0342-audio` 承载 raphael 的音频/摄像头/ADSP 用户态 CI 改动）。

本仓记录 raphael 支线的进展、补丁与工具：**显示/触摸 → 桌面 → Wi-Fi/电量计 → 音频全链路打通（破音修复）→ 后置 IMX586 常驻相机会话 → iOS 26 摄像头用户态适配 → GPU SMMU fault / DeviceLost 修复（Turnip 0110）**。



## 最新状态（2026-12-21）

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

- **后置摄像头（IMX586）**：`0349 / kernel-261` 常驻会话实机通过（`camera_test` 5/5 帧 RAW10、`written-rows=3000`）；`0347` 常驻会话、`0344/0346` 冷读缓存、`0343` stage-B 探针、`0348` 白噪点 dcache 修复见 [`docs/CAMERA.md`](docs/CAMERA.md)。iOS 26.5.2 CMCapture 的 8 个 hook 与 `initWithDefaultDeviceCreateFunction:` 已适配（`camera-userland-2/3`），Camera.app 预览/色彩/前摄仍待最终验收。
- **GPU / 显示**：Adreno 640 bring-up、1008 MB pool + best-fit、GPU staging 双缓冲呈现（18–52 fps）；`0348` 给 `stage_copy_one()` memcpy 后补目标 dcache clean，白噪点带已消失。**Turnip 0110 BO-finish 锁修复（shim-268）实机启动/渲染 180s 无 SMMU fault、无 DeviceLost、无 commandBuffer refused**；剩余 `backboardd ogl-context.cpp:1186 push_surface` 断言待交互长测、60 fps 优化、Metal/Turnip 直通。详见 [`docs/GPU.md`](docs/GPU.md)。
- **蓝牙**：`btbridge + libbtvirt` 虚拟 HCI + WCN3990；run167 后 `bluetoothd` 全程零崩溃、HCI 初始化完成、14 轮命令/响应正常；设置页开关/地址/搜索的真实 UI 验收仍待做。
- **Wi-Fi / 电量计 / 触摸**：Wi-Fi WCN3990 曾完成 WPA2 关联 + DHCP；`0341` 修 `btbridge/wland` RPMH 锁并发；PM8150B 电量计读数正常；Goodix GT9886/GT9889 触摸可用。
- **未通**：基带/移动数据/通话、前摄/长焦/超广角应用接入、振动/rdar、壁纸 HEIC 探针实机验证。

## 硬件驱动状态（摘要）

| 子系统 | 状态 | 关键版本 / 证据 |
|---|---|---|
| CPU / 中断 / UFS / RPMh / SPMI / RTC / 电源键 | ✅ | XNU 12377.121.6；8 核 Kryo 485；UFS `darwin` 卷 |
| 显示 / 触摸 | ✅ | 1080×2340 AMOLED；Goodix GT9886/GT9889；`rmxhaptic=0` |
| 电池 / 电量计 | ✅ 读数 | PM8150B FG（`0330`）；充电输入只读 |
| Wi-Fi | 🟡 部分 | WCN3990 关联 + DHCP 曾通；长期稳定性待验 |
| **音频** | **✅ 已打通** | **shim-264 clean，用户确认正常；`TIMESTAMP_PERIOD=1024`** |
| GPU / 帧合成 | 🟡 部分（重大进展） | GPU staging 18–52 fps；白噪点带已修；**Turnip 0110 修复 shim-268 启动 180s 无 SMMU fault/DeviceLost（log268），交互长测待做** |
| 摄像头（IMX586） | 🟡 内核/RAW 通 | 0349 / kernel-261 常驻会话 + `camera_test` 通过；iOS UI 待验收 |
| 蓝牙 | 🟡 部分 | run167 `bluetoothd` 稳定、HCI init 完成；UI 验收待做 |
| 基带 / 移动数据 / 通话 | ❌ | 基带资料已提取，MPSS/rmtfs 仅尝试 |
| 振动 / rdar | ❌ | PM8150B ERM / `/dev/hakios-haptic` 未接 |
| 壁纸 HEIC | ⏳ 准备 | `heic_probe` 已构建进 shim-250/251，待实机 |

## 仓库结构

| 路径 | 说明 |
|---|---|
| `docs/AUDIO.md` | 音频全链路、log192 首次出声、shim-252→264 破音定位与 `TIMESTAMP_PERIOD=1024` 修复、日志判据 |
| `docs/GPU.md` | GPU SMMU fault 证据链（log266/267）、Turnip 旧缓存根因、0110 BO-finish 锁修复、`turnip-fix` CI、shim-268 log268 验证 |
| `docs/CAMERA.md` | IMX586 常驻相机会话、launchd 缓存坑、冷读对照与镜像校验 |
| `docs/BRINGUP.md` | 显示/触摸 bring-up 顺序、黑名单与调试手法 |
| `patches/0110-bo-finish-clears-under-lock.patch` | Turnip `tu_knl_darwin.cc` BO-finish 持锁清 BO 修复 |
| `patches/0342-audio-ts1024.patch` / `.b64` | 破音修复补丁（`phone/audio/audio_plugin.c`） |
| `patches/raphael-0325.patch.b64.part1` `.part2` | 早期显示偏移 + 触摸总补丁（gzip+base64 分片） |
| `src/raphael_touch.c` | Goodix 触摸驱动源码 |
| `tools/pack_sweetxnu.py` | 把裸 XNU Mach-O 塞进 Android boot v1 shim 的 `SWEETXNU` ramdisk |
| `tools/make_shim.py` | 往 shim 命令行追加 boot-args |
| `LICENSE` | MIT（沿用上游） |

## 复现与源码位置

> ⚠️ 系统文件请自行准备：本仓库不包含任何 iOS 系统文件、sysroot、System 镜像、dyld shared cache 或设备固件。

- 音频/摄像头/ADSP 用户态源码与 CI：`saurora37/IOS-26-Hot` 分支 `ci/0342-audio`，workflows `audio-ci.yml`、`camera-userland.yml`、`turnip-fix.yml`；release `audio-0342-ci`、`camera-userland-2/3`、`turnip-fix-10`。
- 音频构建：在 `phone/adsp/build.sh` 依次 apply 基础 `0342-audio.patch.b64`、`gz`、`fmt`、`dsp`、`sdl`、`nulltopo`、`tdmssize`、`shmprim`、`shmhold`、`tdm16`、`halprime`、`halclk`、`ts1024`；`ts1024` 把 `TIMESTAMP_PERIOD 16384 → 1024`。
- GPU Turnip 构建：`turnip-fix.yml` 固定 UniXNU `cd1b9757` + Mesa `85fda3b3`，apply UniXNU 9 个 Mesa patch + `phone/turnip/patches/0100-sweet-fetch-gmem-min-draws.patch` + `tools/turnip-patches/0110-bo-finish-clears-under-lock.patch`，用预编译 glslang 16.7.0 编译，strip+codesign 后发布 `turnip-fix-<run>`。
- 内核补丁（显示/触摸/GPU/相机/电池）都在上游 `ci/0342-audio` 的 `xnu/patches-26/`，按 `0325`..`0350` 顺序 apply；`kernel-262` / shim-267/268 为当前基线。
- 镜像打包：`tools/pack_sweetxnu.py` + `tools/make_shim.py`；raphael 需要 `sweetpanelh=2340` boot-arg。

## 踩坑（别重试）

- 内核里自建 DSI 全量 reinit、`sweetfb_pinit=9`、用 `/dev/mem` 摸寄存器、手调 DSI PHY timing、写 `0x0AC BIT24`、单次 >256 B FIFO 命令、`sweetfb_gpustride=4320`、用 SPMI 回读 LCDB、拿 RDPM 当唯一判据。
- 音频：`TIMESTAMP_PERIOD` 不要回到 16384；`hal_debug_patch.py` 的 `do_io` anchor 不能破坏诊断/新逻辑要放在 `shm_write_speaker()` 之后；TFA `0x22` 的 TDMSSIZE 语义见 `docs/AUDIO.md`。
- 相机：`/System/Library/xpc/launchd.plist` 缓存才会让 launchd 跑自定义 job，单放 LaunchDaemons plist 不生效。
- GPU/Turnip：`userland.yml` 的 Turnip 缓存 key 只含 Oct 26 `cd1b9757`，不要假设它重编了 Turnip；`if ! cmd` 会吞失败码，必须 `set +e; cmd; rc=$?; set -e`；`glslangValidator` 在 Khronos zip 里是符号链接，`find -type f` 找不到；arm64 macOS runner 队列不可用，用 `macos-15-intel`；`brew install glslang spirv-tools` 源码编译极慢，用预编译 glslang 16.7.0。

## Credits / License

- 上游：[saurora37/IOS-26-Hot](https://github.com/saurora37/IOS-26-Hot)；前辈：ios-sweet（MIT）、xnu（APSL-2.0）、UniXNU、metal2vulkan、Turnip、ios-topaz、HackiOS。
- 本仓 README/工具脚本：MIT（见 `LICENSE`）；`patches/`、`src/raphael_touch.c` 源自 xnu，随 xnu 的 APSL-2.0。

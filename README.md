![cover](https://aka.doubaocdn.com/s/ULhEBUHoas)

# IOS-26-Hot · raphael

**把 Apple iOS 26（Darwin 25.5 / "Sweet" xnu，xnu-12377.121.6）往 Redmi K20 Pro 尊享版（raphael，SM8150-AC / 骁龙 855+）上搬的移植工作仓。**

上游：[`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)（分支 `ci/intel`，目标机 RMX1931 / 一加 7T "flame"）。
本仓记录 raphael 这一条支线的全部改动：**点亮显示 → 修显示偏移 → Goodix 触摸**，外加一份「到底驱动了哪些硬件」的现状盘点，方便别人直接 fork 上游 + 套上补丁复现或接着写。

> 一句话：**能开机进到 iOS 26 锁屏，1080×2340 出图（CPU 合成约 50 fps），Goodix 触摸可点且坐标不偏。** 其余硬件大半还没驱动，见下方状态表。

---

## 仓库结构

| 路径 | 说明 |
|---|---|
| `patches/raphael-0325.patch.b64.part1` `.part2` | 全部内核改动的总补丁（`0324` 显示偏移修复 + `0325` 触摸），gzip + base64 后切成两片纯文本，拼起来解码得 137,152 B，md5 `7a811b25406427f66c569ea9e939cd05` |
| `src/raphael_touch.c` | 补丁里新增的 Goodix 触摸驱动，单独抽出来方便阅读（与补丁内 `bsd/dev/raphael_touch.c` 完全一致） |
| `tools/pack_sweetxnu.py` | 把裸 XNU Mach-O（`kernel.bin`）塞进 Android boot v1 形态的 shim 镜像里的 `SWEETXNU` ramdisk |
| `tools/make_shim.py` | 往 shim 镜像的命令行里追加 boot-args（raphael 必须加 ` sweetpanelh=2340`） |
| `docs/BRINGUP.md` | 显示/触摸这条线的踩坑顺序、黑名单与调试手法 |
| `LICENSE` | MIT（沿用上游） |

---

## 硬件驱动状态（截至 2026-12-18，基于 `log87`）

### ✅ 已驱动

| 子系统 | 硬件 | 状态 / 日志证据 |
|---|---|---|
| CPU | Kryo 485：4×A55 + 3×A76 + 1×A76 prime，共 8 核 | `HOT CPU: cpu=0..7 ... came alive; SGI1 OK` |
| CPU 调频 | RPMh 电压/频率表决（CPR） | `pwrcl (A55 x4) index 15 -> 17 (1785 MHz)`，`perfcl 2419 MHz`，`perfpcl 2841 MHz` |
| 中断 | GICv3（`gic_timer_irq=19`） | SGI 正常，系统时钟中断正常 |
| 存储 | UFS 2.1，LUN 0 `darwin` 卷 | `65535 MiB, read-write, DMA at 0x104e00000` |
| RPMh | RSC `0x18220000` + TCS + cmd-db | `DRV=2 ... TCS=8 ncpt=16`，cmd-db `pa=0x85f20000` |
| SPMI / PMIC | PM8150 系列 | `SWEET RTC: PM8150 RTC ... (ctrl 80)`；`SWEET KEYS: pon-apid=249 gpio6-apid=262` |
| RTC | PM8150 RTC | 读回 `1801798553`（配合 `sweetrtcoff` 校时） |
| 电源键 | PM8150 PON | 已注册 |
| **显示** | Samsung AMOLED 1080×2340，DSI0 → mdss → sweetfb | `SWEET FB: AppleCLCD 1080x2340 stride 4320 ... presented as 1080x2340 (direct=1)`；`scaled 1125x2340 -> 1080x2340 at 0,0`；约 50 fps（含缩放的 CPU 拷贝） |
| **触摸** | Goodix GT9886 / GT9889（GTX8），I²C 地址 `0x5d`，bit-bang 在 TLMM GPIO57/58 | `RAPHAEL TOUCH: Goodix GT9888/GT9886 detected at 0x5d`；`first event read OK`；`SWEET HID: touch ... down/up`、`SweetHIDTouch open by IOHIDEventServiceUserClient -> 1` |
| 控制台日志 | 分区末尾 4100 KiB 环形日志 | `SWEET LOG: console log to the last 4100 KiB of the partition (block 0x75a63fa)` |

### 🟡 部分 / 半残

| 子系统 | 硬件 | 现状 |
|---|---|---|
| GPU | Adreno 640 | 只到 **bring-up**：GMU 7 个固件块加载、HFI perf vote 675 MHz、ZAP 认证+复位 rc=0、ring `me_init` 都过（285 ms）。但 present 仍走 CPU（`sweetfb_nogpu=1`），没接 Metal / 合成 |
| USB | DWC3 device 口 | 能看到规范请求（`SWEET USB: setup 80 06 0100 0000 len 64` 等），之后 `SWEET USB: busERR addr 0; SMMU cb fsr 400`，枚举不稳（107 条错误） |
| 帧率 | 合成路径 | 不走缩放时 60 fps / copy 4.9 ms；raphael 要 1125→1080 缩放，掉到 ~50 fps / copy 12.3 ms。算「能用不卡死」 |

### ❌ 未驱动 / 占位

| 子系统 | 硬件 | 现状 |
|---|---|---|
| 电池 / 电量计 | raphael 的 fuel gauge（未写） | stub 假数据：`static fallback, 100% 4200mV external=1 charging=0`（`RMX BATTERY: no BQ27541/BQ28Z610 at 0x55` 是 RMX 的探针，raphael 没有） |
| 振动马达 | raphael haptic | 走 RMX 老驱动且被 `rmxhaptic=0` 关掉：`RMX HAPTIC: disabled` |
| 音频 | WCD9340 codec + ADSP | 无。只有 RMX 的 `/dev/hakios-audio` 占位节点 |
| 音量键等按键 | — | 仅注册占位 `SWEET HID: buttons registered (test every 0 s)`，未接真实中断 |
| Wi-Fi / 蓝牙 | WCN3990 + QMI | 无驱动、无日志 |
| 指纹 / 摄像头 / 光感 / 传感器 | — | 无 |
| 充电管理 | PM8150B 等 | 无 |
| GPU 渲染直通 | MTL / Turnip 路径 | 未走通（见上 GPU 行） |

---

## 复现步骤（给 fork 的人）

> **⚠️ 系统文件请自行准备。** 本仓库只放补丁、驱动源码和工具脚本，**不包含任何 iOS 系统文件**（sysroot、System 分区镜像、dyld_shared_cache、设备固件等），也没有打包好的系统镜像。想真正跑起来，需要你用自有设备/自有途径准备与你的设备和签名匹配的系统文件（获取方式参考上游 IOS-26-Hot 的说明）。

前提：raphael 已解 Bootloader（fastboot 可用）；能按上游说明拿到一份可启动的 `kernel.bin` 与 shim 模板；并已按上面说的自行准备好 iOS 系统文件。

1. **Fork 上游** [`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)，切到分支 `ci/intel`。上游的 `xnu/patches-26/` 里有 `0003`…`0287` 一串 tag 补丁，`build.sh` 会按文件名顺序把 `*.patch` 全部打上。
2. **放入本仓补丁**，名字放在 `0287` 之后（如 `0325-raphael.patch`）：
   ```sh
   cat patches/raphael-0325.patch.b64.part* | base64 -d | gunzip > xnu/patches-26/0325-raphael.patch
   md5sum xnu/patches-26/0325-raphael.patch     # 应为 7a811b25406427f66c569ea9e939cd05
   ```
3. **构建**（按上游 README 的 Build 说明，走 CI 或本地 `shim/build.sh`）得到 `kernel.bin` 与一个 shim 镜像模板（本项目用的是 `shim-71b.img`，22,458,368 B，md5 `4ce18b78ab6ddaa5f43061f352d83de0`）。
4. **打包**：把内核塞进 shim 的 `SWEETXNU` ramdisk，再追加 `sweetpanelh=2340`：
   ```sh
   python3 tools/pack_sweetxnu.py shim-71b.img kernel.bin shim-packed.img
   python3 tools/make_shim.py shim-packed.img shim-raphael.img sweetpanelh=2340
   ```
   `sweetpanelh=2340` 是 raphael 特有的：告诉 SweetHID / 合成层面板高度是 2340（模板里原本是给 1080×2400 左右的 RMX/flame 写的），**不加就会偏**。
5. **刷机**：`fastboot boot shim-raphael.img`。
6. **核对命令行**里要有这些 raphael 相关的 boot-args（完整一行见下）：
   - 显示：`sweetfb_noconsole=0 sweetfb_native=1 sweetfb_direct=1 sweetfb_hz=60 sweetfb_nogpu=1 sweetfb_paint=0000000000 sweetfb_pixlog=1 sweetfb_dsiwatch=1 sweetfb_revote=1 sweetfb_dsikick=15 sweetfb_pfifon=1 sweetfb_pfifobg=2000 sweetfb_pwr=1 sweetfb_wake=1 sweetfb_ignorepower=1 sweetfb_mdsspower=0 sweetfb_kick=0 sweetfb_freeze=0 sweetfb_fwflip=0 sweetfb_push=0 sweetfb_pinit=0 sweetfb_arm=0 sweetfb_pfifoloop=0 sweetfb_clock=0`
   - 面板高度：`sweetpanelh=2340`
   - 触摸：`raptouch=1`（默认开）、`raptouchdelay=10`、`raptouchlog=1` 打每个事件、`raptouchswap=1` 交换 SDA/SCL（板子线序不同时用）
   - 其它沿用上游：`debug=0xc serial=3 cpus=8 keepsyms=1 -enable_kprintf_spam -noprogress rd=ufsroot0 ufsroot=darwin ufsrw=1 rootrw=1 gic_timer_irq=19 cs_integrity_skip=1 fips_mode=0x44 unentitled_ios_sim_launch=1 ignition_level=1 wdt_test=no_user_checkin launchd_unsecure_cache=1 wdt=-1 sweetiolog=- sweetgpu=1 hotmtl=2 sweetgpufreq=6 sweetusb=2 sweetusbframes=0 flamecpufreq=3 rmxtouchdelay=2 sweetrtcoff=1796640845 flamereboot=600 cont_splash=1 rmxhaptic=0`

   log87 里实测生效的完整命令行：
   ```
   debug=0xc serial=3 cpus=8 keepsyms=1 -enable_kprintf_spam -noprogress rd=ufsroot0 ufsroot=darwin ufsrw=1 rootrw=1 gic_timer_irq=19 cs_integrity_skip=1 fips_mode=0x44 unentitled_ios_sim_launch=1 ignition_level=1 wdt_test=no_user_checkin launchd_unsecure_cache=1 wdt=-1 sweetfb_noconsole=0 sweetfb_native=1 sweetfb_direct=1 sweetfb_hz=60 sweetiolog=- sweetgpu=1 hotmtl=2 sweetgpufreq=6 sweetusb=2 sweetusbframes=0 flamecpufreq=3 rmxtouchdelay=2 sweetrtcoff=1796640845 flamereboot=600 cont_splash=1 sweetfb_ignorepower=1 sweetfb_mdsspower=0 sweetfb_freeze=0 sweetfb_nogpu=1 sweetfb_paint=0000000000 sweetfb_pixlog=1 sweetfb_clock=0 sweetfb_kick=0 sweetfb_dsiwatch=1 sweetfb_revote=1 sweetfb_fwflip=0 sweetfb_dsikick=15 sweetfb_push=0 sweetfb_pinit=0 sweetfb_wake=1 sweetfb_arm=0 sweetfb_pfifoloop=0 sweetfb_pfifon=1 sweetfb_pfifobg=2000 sweetfb_pwr=1 rmxhaptic=0 sweetpanelh=2340
   ```

参考产物（CDN 可能过期，仅作校验对照）：
- `kernel-76.bin` 21,748,160 B md5 `52757b17cd6813abeed0ec8d46045315`
- `shim-87.img` 22,474,752 B md5 `c6119657addbb784fee32232b6ef74e6`

---

## 补丁 `0325` 里有什么

相对上游 `ci/intel`（`0287` 之后）的 diffstat：

| 文件 | 增 | 删 | 干了什么 |
|---|---:|---:|---|
| `iokit/Kernel/arm/SweetFramebuffer.cpp` | 1846 | 340 | 显示主战场：DSI0 探测/自愈、面板初始化序列与 kick ladder、`sweetfb_dsikick/dsiwatch/pfifo*/paint/pixlog/...` 一整套 boot-arg 开关、CPU present 的 1125→1080 缩放（修偏移） |
| `bsd/dev/raphael_touch.c` | 558 | 0 | **新增**：Goodix GT9886/GT9889 触摸驱动（bit-bang I²C，开 IRQ，读 0x4100 包，喂 `sweet_hid_touch()`） |
| `bsd/dev/sweet_spmi.c` | 220 | 4 | SPMI 诊断计数 + 单次写事务（RW channel、APID 校验）——显示/触摸调 PMIC 时用 |
| `bsd/dev/sweet_rpmh.c` | 125 | 3 | cmd-db 名字转储（`sweet_rpmh_dump_names`）与查表诊断 |
| `bsd/dev/sweet_spmi.h` | 9 | 0 | 上面用到的声明 |
| `iokit/Kernel/arm/hid/SweetHID.cpp` | 12 | 5 | 触摸坐标映射读 `sweetpanelh`（面板高）；开放 HID 给用户态 |
| `bsd/dev/sweet_ufs.c` | 2 | 0 | `extern void raphael_touch_init()` 并在 init 末尾调用 |
| `bsd/conf/files` | 1 | 0 | 编入 `raphael_touch.c` |

---

## 已知问题（下一步可接力的）

1. **`backboardd` 断言崩溃 → 自动重启/关机**（刷完屏、能摸之后，做手势或等一会触发）
   ```
   Assertion failed: (found != slist->end ()), function push_surface, file ogl-context.cpp, line 1186
   SWEET SURF: backboardd create id 14/23/32 1125x2340 fmt 0x42475241 ... -> 0x0
   launchd: rebooting due to critical process crashes: backboardd
   ```
   符号落在 QuartzCore `CA::OGL::Context::push_surface(CA::OGL::Surface*, bool, unsigned, unsigned)`。怀疑 surface 链表被撑爆，或和 `sweetfb_nogpu=1` 的 CPU 合成路径给出的 `-> 0x0` 返回有关。**未修**。
2. GPU present 走 CPU（~50 fps），接 Adreno 直通是下一大关。
3. USB 枚举 SMMU 故障。
4. 电量/振动/声音/Wi-Fi 全无（见状态表）。

---

## 踩过的坑（黑名单：别重试）

- 内核里自建 DSI **全量 reinit**（会把 ABL / cont_splash 留下的状态冲掉，直接黑屏）
- `sweetfb_pinit=9`
- 用 `/dev/mem` 去摸寄存器
- 手调 DSI PHY timing
- 写 `0x0AC BIT24`
- 一次塞 >256 B 的 FIFO 命令
- `sweetfb_gpustride=4320`
- 拿 RDPM 寄存器当唯一判据
- 通过 SPMI 回读 LCDB（不通）
- fast path 相关那套开关

更细的来龙去脉见 [`docs/BRINGUP.md`](docs/BRINGUP.md)。

---

## Credits / License

- 上游：[saurora37/IOS-26-Hot](https://github.com/saurora37/IOS-26-Hot)（`ci/intel`）
- 上游列出的前辈：ios-sweet（MIT）、xnu（APSL-2.0）、UniXNU、metal2vulkan、Turnip、ios-topaz、HackiOS
- 本仓 README / 工具脚本：MIT（见 `LICENSE`）；`patches/` 与 `src/raphael_touch.c` 源自 xnu，随 xnu 的 APSL-2.0。
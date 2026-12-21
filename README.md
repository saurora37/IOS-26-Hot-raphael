# IOS-26-Hot · raphael

**把 Apple iOS 26（Darwin 25.5 / “Sweet” xnu，xnu-12377.121.6）往 Redmi K20 Pro 尊享版（raphael，SM8150-AC / 骁龙 855+）上搬的移植工作仓。**

上游：[`saurora37/IOS-26-Hot`](https://github.com/saurora37/IOS-26-Hot)（分支 `ci/intel`，目标机 RMX1931 / 一加 7T “flame”）。
本仓记录 raphael 这一条支线的全部改动：**点亮显示 → 修显示偏移 → Goodix 触摸 → 桌面/控制中心 → Wi-Fi 关联 + 电量计/调度/稳定性 → 音频全链路 → 后置 IMX586 常驻相机会话（0349 / kernel-261）**

> 一句话：**能开机进到 iOS 26 锁屏/桌面，1080×2340 出图，Goodix 触摸可点且坐标不偏，Wi-Fi 可关联并拿到 DHCP，PM8150B 真实电量计已读数，音频（HotAudio + VirtualAudio + ADSP + TFA9874）已出声，后置 IMX586 常驻相机会话（0349）已在实机通过 `camera_test` 连续出 RAW10 帧。** 前摄/长焦/超广角、完整 iOS 相机 UI、蓝牙与 GPU 长期稳定仍在推进，见下方状态表。

![IOS-26-HOT · RAPHAEL — IMX586 camera online](https://aka.doubaocdn.com/s/A20pmizAg4)

### 最新状态（2026-12-21 10:55，后置 IMX586 常驻相机会话实机通过 · `log245` / kernel-261）

- **0349 修通常驻后摄会话**：`cam_session=1` 下内核 worker 保持 IMX586 / 时钟 / PHY0 / CSID0 / RDI0 / IFE0 / SMMU 常驻，30 fps 连续 RAW10 流入 3 个预留槽（池 45,121,536 B，每槽 `round_page(5008×3000)+16K`），读线程直接拷贝完整槽。
- **定位过程（实机）**：`shim-242` 证实 iOS 26 launchd 只认 `System/Library/xpc/launchd.plist` 缓存，单放 LaunchDaemons plist 不会自动跑 `camera_test`；`shim-243` 把 job 写进 launchd.plist 缓存后 `camera_test` 成功由 launchd 执行，但 0347 会话 `content drop=1..3 zero=0 written-rows=0`、`completed=11 delivered=0`；`shim-244` 冷读对照成功（`RAW DMA CANDIDATE changed=14996578 written-rows=3000`、`5 frames of 5 in 7.1 s`）证明 IMX586→CSID→IFE→SMMU→CPU 硬件链路正常，故障收敛到会话队列实现。
- **0349 修复**：会话改为在 **WM_DONE** 时切换下一槽（复用冷读已验证顺序，不再在 SOF 改 `WM0_IMAGE_ADDR`）；槽数据地址加 `CAM_HEADER_BYTES` 偏移（`0x40001000/0x40E59000/0x41CB1000`，与冷读首地址一致）；重写 `sweet_camera_queue.h` 为 WM_DONE 驱动队列；结束时输出每槽 `slotdata[] raw0/zero/written-rows` 诊断。补丁 7,494 B md5 `f5ba485d9cad9d73136e388627b78296`（CDN https://aka.doubaocdn.com/s/pIIiyXwUB9），`0349a-fetch-camera.sh` 已推上游 `ci/0342-audio` commit `5b6c51f8`，CI run261 SUCCESS → release `xnu-261`，kernel md5 `2af4072eb243e736afdeadc69d10c6b1`。
- **实机结果（`shim-245` / `log245`）**：`session=1 start=1 setup=159 ms`；`session read=1 seq=1 slot=1 total=666 ms`、`read=2/3` 28/38 ms；`end ok=1 stopped=1 cleanup=1 completed=77 delivered=6 elapsed=4231 ms`；三槽结束均 `written-rows=3000`（slot0 `raw0=f1010f70f0f100f`、slot1 `1010106010101010`、slot2 `1010100010101010`）；用户态 `camera_test` 输出 `5 frames of 5 (0 skipped) in 3.9 s`、`the picture (2000x1500 NV12) made in 340.3 ms`。`log245` 到 203 s **未再出现 GPU SMMU hang / fence fault**（242/244 在 41/44 s 即出现），白噪点带是否肉眼消失仍待用户看屏确认。
- **镜像**：`shim-245-cam5-sess-autocam-k261-auto150.img` 84,082,688 B md5 `256450de1f0d09bd9cd21a9f1fdb4245`（`flamereboot=150` 自动回 fastboot 取证）；`shim-246-cam5-sess-autocam-k261-stay.img` md5 `4613ec298235219573d954abe3f18a03`（仅 `flamereboot=0`，留在系统供看屏）。详见 [`docs/CAMERA.md`](docs/CAMERA.md)。

### 音频状态（2026-12-21，音频全链路打通 · `log192`）

- **音频整条链在实机跑通**：`AudioQueue → CoreAudio VirtualAudio.plugin + HotAudio.driver → /tmp/hot-audio.shm + /dev/hakios-audio → adspd(Q6ASM/Q6AFE) → TFA9874`。
  - `log192`：`50.047` VirtualAudio Info.plist 954 B / VirtualAudio 7,356,608 B 全部 `r=0`；`50.217 avsession cat=1 active=1`；`52.825` 默认输出 39、`VAD [vdef] AggDev 1` id=76；`52.860 AudioQueueNewOutput st=0`；`53.004 AudioQueueStart st=0`；`55.846 done frames=72000/72000`（1.5 s 立体声）；`53.191 tfa9874 amp enabled` / `57.605 amp disabled`；`63.954 RMX AUDIO: 8.56s written, 2.08s non-silent, peak 17%`（此前 `51.648` 为 `0.00s non-silent, peak 0%`）。
- **根因与修复**：实机根 HFS `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin` 目录记录被早期 tweaks 删成孤儿（文件在）→ 从 HFS 提取完整插件并在 overlay 恢复；探针把 AudioQueue `CurrentDevice` 强制设为 HAL 内部 UID `Speaker` 导致 `-66680` → 改回默认 `AQDefaultDevice`；探针 stat 改到实际存在的 `D421/VAD/graph_configurations.plist`；HAL `write_mix` 日志增加 `peak=`。
- **镜像与体积**：VirtualAudio.plugin 7.36 MB，加上 bluetoothd 12.15 MB 会使 boot 镜像到 91.8 MB（bootloader 秒回 fastboot）；当前音频可用镜像 `shim-193-audio-prod-k248.img`（78.88 MB）带 `--drop-bluetoothd` 且 cmdline `flamereboot=0`（不自动复位）。**代价：该镜像暂不含 bluetoothd/bluetoothuserd。**
- **源码**：`saurora37/IOS-26-Hot` 分支 `ci/0342-audio` commit `efb4db7d7892060ab594099996b364b97e4a4b4e`；细节见 `docs/AUDIO.md`。
- 历史状态（2026-12-19，`shim-111`/`log111`）：去绿屏；PM8150B fuel gauge 读数正常；GPU pool 1008 MB + best-fit；`CRASH backboardd/SpringBoard/iconservicesagent/PosterBoard` 全 0；当时音频/蓝牙/摄像头尚未通。

---

## 仓库结构

| 路径 | 说明 |
|---|---|
| `patches/raphael-0325.patch.b64.part1` `.part2` | 早期总补丁（`0324` 显示偏移修复 + `0325` 触摸），gzip + base64 后切成两片纯文本，拼起来解码得 137,152 B，md5 `7a811b25406427f66c569ea9e939cd05`。最新补丁已直接放在上游 `ci/intel` 的 `xnu/patches-26/`（`0326`..`0330`），见 `docs/BRINGUP.md` 与上方最新状态 |
| `src/raphael_touch.c` | 补丁里新增的 Goodix 触摸驱动，单独抽出来方便阅读（与补丁内 `bsd/dev/raphael_touch.c` 完全一致） |
| `tools/pack_sweetxnu.py` | 把裸 XNU Mach-O（`kernel.bin`）塞进 Android boot v1 形态的 shim 镜像里的 `SWEETXNU` ramdisk |
| `tools/make_shim.py` | 往 shim 镜像的命令行里追加 boot-args（raphael 必须加 ` sweetpanelh=2340`） |
| `docs/BRINGUP.md` | 显示/触摸这条线的踩坑顺序、黑名单与调试手法 |
| `docs/AUDIO.md` | 音频（HotAudio + VirtualAudio + ADSP + TFA9874）打通记录、log192 判据与镜像体积注意事项；源码见 `saurora37/IOS-26-Hot` 分支 `ci/0342-audio` 的 `phone/audio/` 与 `phone/adsp/` |
| `docs/CAMERA.md` | 后置 IMX586 常驻相机会话打通记录（0349 / kernel-261 / log245）、launchd.plist 缓存坑、冷读对照与镜像校验 |
| `LICENSE` | MIT（沿用上游） |

---

## 硬件驱动状态（截至 2026-12-21；摄像头基于 `log245`，音频基于 `log192`，其余沿用 `log111` + `log94` + `log87`）

### ✅ 已驱动

| 子系统 | 硬件 | 状态 / 日志证据 |
|---|---|---|
| CPU | Kryo 485：4×A55 + 3×A76 + 1×A76 prime，共 8 核 | `HOT CPU: cpu=0..7 ... came alive; SGI1 OK` |
| CPU 调频 | RPMh 电压/频率表决（CPR） | active 1786/2420/2842 MHz、sleep 576/711/826 MHz；`0330` 起屏幕常亮 idle 降为 `1036/1286/1497 MHz` |
| 中断 | GICv3（`gic_timer_irq=19`） | SGI 正常，系统时钟中断正常 |
| 存储 | UFS 2.1，LUN 0 `darwin` 卷 | `65535 MiB, read-write, DMA at 0x104e00000`；`0328` 起可从分区读 SWBLOB 铺系统 App |
| RPMh | RSC `0x18220000` + TCS + cmd-db | `DRV=2 ... TCS=8 ncpt=16`，cmd-db `pa=0x85f20000` |
| SPMI / PMIC | PM8150 系列 | `SWEET RTC: PM8150 RTC ... (ctrl 80)`；`SWEET KEYS: pon-apid=249 gpio6-apid=262`；`SWEET BATTERY: SPMI arb=0x50000000 APIDs=512, observer reads only` |
| RTC | PM8150 RTC | 读回 `1801798553`（配合 `sweetrtcoff` 校时） |
| 电源键 | PM8150 PON | 已注册 |
| **电池 / 电量计** | PM8150B fuel gauge（SPMI SID 2，`0x40/0x41` peripheral） | `0330`：`SWEET BATTERY: PM8150B FG / estimated SOC, 100% 4411mV external=1 charging=1`（log111）；SOC 255→100、0→0、其余线性映射；VBATT/IBATT/SOC 均读 CP/shadow 并最多重试 8 次；无 fallback |
| **Wi-Fi** | WCN3990（PCIe + MPSS/WLAN.HL.3.0 固件 + `wland`） | `radio: *** joined '***' ***`（WPA2-PSK 四步握手）→ `bridge: link up` → `SWEET NET: configd en0 add address 10.0.0.192`（DHCP）；wifid `gets SSID/STATE/BSSID/RSSI/CURRENT_NETWORK` 全应答（log93/94） |
| **音频** | HotAudio.driver + VirtualAudio.plugin + ADSP (adspd / Q6ASM / Q6AFE) + TFA9874 | `AudioQueueStart st=0`、`done frames=72000/72000`、`tfa9874 amp enabled`、`RMX AUDIO: 2.08s non-silent, peak 17%`（log192）；需从实机 HFS 恢复 `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin`，镜像里需 `--drop-bluetoothd` 控体积 |
| **显示** | Samsung AMOLED 1080×2340，DSI0 → mdss → sweetfb | `SWEET FB: AppleCLCD 1080x2340 stride 4320 ... presented as 1080x2340 (direct=1)`；`scaled 1125x2340 -> 1080x2340 at 0,0`；CPU present 静态界面 2–6 fps（早期简单界面 ~50 fps） |
| **触摸** | Goodix GT9886 / GT9889（GTX8），I²C 地址 `0x5d`，bit-bang 在 TLMM GPIO57/58 | `RAPHAEL TOUCH: Goodix GT9888/GT9886 detected at 0x5d`；`first event read OK`；`SWEET HID: touch ... down/up`、`SweetHIDTouch open by IOHIDEventServiceUserClient -> 1` |
| 系统 App / 桌面 | 离线 App Cryptex（`0327/0328`） | SWBLOB 写入 50 个系统 App（5951 文件 / 1.12 GB，0 err）；桌面图标/控制中心已出现（需自备 iOS 系统文件） |
| 控制台日志 | 分区末尾 4100 KiB 环形日志 | `SWEET LOG: console log to the last 4100 KiB of the partition (block 0x75a63fa)` |

### 🟡 部分 / 半残

| 子系统 | 硬件 | 现状 |
|---|---|---|
| GPU | Adreno 640 | 已做 bring-up（GMU 固件、HFI vote、ZAP、ring `me_init`）和 **1008 MB GPU pool + best-fit**（`0330`）。当前测试镜像（`shim-242..246`）启用 `sweetfb_gpustage=1` GPU staging blit 路径；0348 在 `stage_copy_one()` memcpy 到 `fPixels` 后补目标 dcache clean；`log245` 到 203 s 未见 SMMU hang/fence fault（242/244 在 41/44 s 出现）。白噪点带是否彻底消失、SpringBoard/MessagesBlastDoor 长期稳定仍待确认 |
| 后置摄像头 | Sony IMX586（CAMW，CSI0/IFE0/SMMU） | **0349 / kernel-261 常驻会话实机通过（`log245`）**：`session=1 start=1`，三槽 RAW10 常驻流，`camera_test` `5 frames of 5 (0 skipped) in 3.9 s`、`picture 2000x1500 NV12 340.3 ms`；三槽 `written-rows=3000`。仍是 RAW10→host 通路，iOS Camera UI / 前摄 / 长焦 / 超广角未接 |
| 充电管理 | PM8150B SMB5（只读） | `0330` 只读 `USBIN/status/status5/error` 上报 `external/charging/full`（log111 `external=1 charging=1`）；还没有充电电流/限压控制 |
| USB | DWC3 device 口 | 能看到规范请求（`SWEET USB: setup 80 06 0100 0000 len 64` 等），之后 `SWEET USB: busERR addr 0; SMMU cb fsr 400`，枚举不稳 |
| 帧率 | 合成路径 | CPU present 带 1125→1080 缩放，实机静态桌面 2–6 fps（avg copy ~12 ms）；早期空界面 ~50 fps；GPU present 能做到 60 fps 但当前花屏 |

### ❌ 未驱动 / 占位

| 子系统 | 硬件 | 现状 |
|---|---|---|
| 蓝牙 | WCN3990 BT + HCI/UART | 84 MB 测试镜像已带 `bluetoothd`，但 `log242` 仍观察 `bluetoothd` 约每 20 s 重新 exec、`btbridge` 在 18:02:19 后停止 TX/RX 计数；HCI/BT 固件链路仍未通 |
| 其余摄像头 | 前摄 S5K3T2、长焦 OV8856、超广角 S5K3L6 | 未驱动；主摄 IMX586 常驻 RAW10 会话已通（见上 🟡），但未接入 iOS 相机应用/ISP 出图 |
| 振动马达 | raphael haptic | 走 RMX 老驱动且被 `rmxhaptic=0` 关掉：`RMX HAPTIC: disabled` |
| 音量键等按键 | — | 仅注册占位 `SWEET HID: buttons registered (test every 0 s)`，未接真实中断 |
| 指纹 / 光感 / 传感器 | — | 无 |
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

   > 以上是 log87 的早期命令行。**shim-111（2026-12-19）** 的 cmdline 另含：`sweet-blob=0x740000 sweet_apps_force=1 disable_exc_resource=1 sweetgpucap=0 sweetgpureserve=64 sweetbattery=1`，`flamereboot=1200`；GPU present 仍保持 `sweetfb_nogpu=1`。

参考产物（CDN 可能过期，仅作校验对照；最新以 `kernel-82.bin` / `shim-111.img` 为准）：
- `kernel-82.bin` 21,765,336 B md5 `A458957C5935E3534E12949EA7F3DF16`（0330，2026-12-19）
- `shim-111.img` 61,607,936 B md5 `c74b1711348786704da47d27d9498ec4`（shim-110 + kernel-82 + `sweetbattery=1`）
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

1. **`backboardd` 断言崩溃 → 自动重启/关机**（历史上刷完屏、能摸之后，做手势或等一会触发）
   ```
   Assertion failed: (found != slist->end ()), function push_surface, file ogl-context.cpp, line 1186
   SWEET SURF: backboardd create id 14/23/32 1125x2340 fmt 0x42475241 ... -> 0x0
   launchd: rebooting due to critical process crashes: backboardd
   ```
   符号落在 QuartzCore `CA::OGL::Context::push_surface(CA::OGL::Surface*, bool, unsigned, unsigned)`。`0329/0330` 后用 `disable_exc_resource=1 sweetgpucap=0 sweetgpureserve=64` + 1008 MB GPU pool，log110/log111 各 20 分钟均 **0 次** backboardd/SpringBoard/iconservicesagent 崩溃；是否彻底解决仍需用户长时间交互验收。
2. GPU present 走 CPU（静态桌面 2–6 fps），`0326` 的 Adreno blit present 会花屏，已退回 `sweetfb_nogpu=1`；接 Metal / Turnip 直通是下一大关。
3. USB 枚举 SMMU 故障。
4. 蓝牙（`bluetoothd` 周期重启、`btbridge` 停流）、摄像头前端 UI/前摄/对焦、振动、指纹/传感器仍无；后置 IMX586 RAW10 常驻会话与音频已通（见状态表）；Wi-Fi / 触摸 / 显示 / 电量计已通。
5. 系统 App 需要自备 iOS 系统文件并依赖 `0328` 的 App SWBLOB 注入/布局（本仓不含任何 Apple 系统文件）。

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

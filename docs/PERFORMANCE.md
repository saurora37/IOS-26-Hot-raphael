# 系统进程与流畅性优化（342aj → 342an，2026-12-24）

## 结论
> **⚠️ 2026-12-25 方向修正**：用户明确否决“让硬件无法驱动”的进程优化。342an 清空 `com.apple.cameracaptured.plist` 的 `MachServices` 导致相机服务全程不启动，**不得作为交付底图或后续方向**。进程优化必须在保留全部硬件服务（相机 `cameracaptured` 的 MachServices、蓝牙、WiFi、GNSS、蜂窝、震动）可驱动的前提下进行，只精简非硬件后台任务。


`shim-342an-perfopt4.img`（85,471,232 B，81.51 MiB，md5 `dc17cd1c28c18a2fd6d544309abfadea`，构建脚本 `mk342an_perfopt4.py`，基于相机实测底图 `shim-342ac-audiopatch.img` 合并 342ai radio/BT/GPU/haptic 内容）实机运行 366s（31 次 `ps aux` 快照）：

- 稳态（第 5 个快照起）总 CPU：**中位 53.0% / 均值 54.5%**（基线 342aj 中位 184.5%），稳态序列 49–86%，仅开机快照 151%，**无 100%+ 尖峰**。
- 进程数：**中位 200（min 137）**，基线 291.5。
- `cameracaptured`：**全程 0 次出现**，`/private/var/tmp/hakios_media.log` NOTFOUND。
- 功能保持：`hapticprobe.log = OK\nW1\n`；`cellprobe` UNICOM LTE `sim_present=true, app_state=ready, reg_state=registered, rsrp=-92, bars=3/4`；`wland` WPA2 join 成功；`btbridge` 真实 BD_ADDR `20:f4:78:01:4b:24`、`STATS tx_pkts=67 rx_pkts=115`；`mtl2.log` backboardd 1224ms、SpringBoard 5337ms 取得 Turnip Adreno 640。

## 演进与判据

| 镜像 | md5 | 主要改动 | 进程中位 | 稳态总 CPU | cameracaptured |
|---|---|---|---:|---:|---|
| 342aj 基线 | `dfd3ce077ca56ab50a4d58766c6d02b2` | 仅 perfps 采样 | 291.5 | 184.5% | 26/26 快照，均值 92.3%，RSS 336MB |
| 342ak | `aa077f079d694288213e5c8a04f62b15` | 删 72 个后台 job；cameracaptured RunAtLoad=False/去 KeepAlive；btbridge/wland/gnssd Nice=10；bluetoothd ThrottleInterval=60 | 216 | 152.9% | 30/31 快照，均值 98.8%，RSS 519MB |
| 342al | `4b36f6db95ea441859521accc0fa8f46` | `.sweet-rm` 12,129→20 行，保留 IconsCache/m2v-cache；再删 cameracaptured 4 个 MachService | 211 | 151.6% | 25/25 稳态快照，均值 99.6%，RSS 521MB |
| 342am | `7d183f2488f6f83b9ff1a70b44a82e67` | cameracaptured `MachServices={}`；bluetoothd ThrottleInterval=300 | 211 | 54.6%（均值 77.5%） | 0 次，hakios_media.log NOTFOUND |
| **342an** | **`dc17cd1c28c18a2fd6d544309abfadea`** | 再删 networkserviceproxy/featureaccessd/mobileassetd/languageassetd/mobile.softwareupdated/softwareupdateservicesd（共 78 job）；akd/securityd/trustd Nice=10；bluetoothd ThrottleInterval=900 | **200** | **53.0%（均值 54.5%）** | **0 次** |

## 优化项清单（342an）

1. **后台 LaunchDaemon 精简 78 个**：Siri / Apple Intelligence / Health / Fitness / PhotoAnalysis / MediaAnalysis / Duet / Spotlight knowledge / analytics / UARP / continuity / 部分 asset 与软件更新维护任务（完整名单见 `mk342an_perfopt4.py` 的 `POP_LABELS`）。
2. **保留图标/着色器缓存**：`.sweet-rm` 仅保留 20 行临时日志清理，不再清 `IconsCache` 与 `private/var/local/m2v-cache`；`iconservicesagent` 启动期 176–192% 负载消失。
3. **cameracaptured 按需服务清空**：`com.apple.cameracaptured.plist` `RunAtLoad=False`、去 KeepAlive、`MachServices={}`。仅去掉 RunAtLoad/部分 MachService 仍会被系统 ~0.6s 的 `ipc (mach)` 请求拉起（342al），置空后完全不启动。
4. **崩溃循环节流**：`com.apple.bluetoothd.plist` `ThrottleInterval=900`。
5. **低优先级**：`akd` / `securityd` / `trustd` / `btbridge` / `wland` / `gnssd` 设 `Nice=10`（不降 adspd/cellulard 音频蜂窝优先级）。
6. **保留 `com.hakios.perfps` 采样 job**（每 10s `/bin/ps aux` 写入 `/private/var/local/perfps.log`，`.sweet-rm` 启动清空）。

## 副作用与注意事项

- **342am/342an 相机服务不可用**：cameracaptured 不会开机启动，Camera.app 需恢复 MachServices 或改用 LaunchEvents 按需触发；相机功能镜像仍为 342ac/342ai。
- 342al（保留 5 个 MachServices）实机 `hakios_media.log` 只有前摄 stream 35 帧、`graph=0 delivered=0`，是系统启动期客户端请求导致，不是 cameracaptured 自启；其 RSS 仍会从 49MB 涨到 521MB。
- 342an 稳态剩余 top：`btbridge` 27.9%（150us 轮询 WCN3990 UART，不能随意放大）、`adspd` 10.0%、`wland` 8.3%、`launchd` 3.4%；`MessagesBlastDoorService` 约每 45s spawn 一次、`gpsd` 偶发重试，为小头。

## 复现与证据

- 镜像：`D:\hktmp\k299\shim-342an-perfopt4.img`；脚本：`D:\hktmp\mk342an_perfopt4.py`。
- 运行/取数：`D:\hktmp\run_342an.py`（366s 自动回 fastboot 后 boot TWRP）、`D:\hktmp\fetch_342an.py`。
- 日志：`D:\hktmp\fetched\342an_perfps.log`、`342an_launchd.log`、`342an_hapticprobe.log`、`342an_cellprobe.log`、`342an_wland.log`、`342an_btbridge.log`、`342an_btvirt.log`、`342an_mtl2.log`；对照 342ak/342al/342am 同名文件。
- 设备：`2b9a8d7e`（raphael），实机验证后停在 TWRP（adb 默认 5037）。

## 硬件可驱动的进程优化准则（2026-12-25 起）

- **保留**：`com.apple.cameracaptured.plist` 的 `MachServices`/按需拉起；`com.apple.bluetoothd`、`btbridge`、`wland`、`gnssd`、`cellulard`、`cellprobe`、`SpringBoard` 的启动与优先级；相机相关 `mediaserverd/cameracaptured` 的媒体日志。
- **可继续精简**：`POP_LABELS` 中纯后台分析/遥测/Siri/Health/资产更新类 LaunchDaemon（但不要删 `com.apple.uarpd`/`accessoryupdaterd` 如果蓝牙固件需要，蓝牙已跑通则保留现状）；保留 `.sweet-rm` 只清理临时日志，不清 `IconsCache`/`m2v-cache`；`akd/securityd/trustd Nice=10` 可保留。
- **不要做**：`cameracaptured` `MachServices={}` / `RunAtLoad=False` 且无按需 MachService；给 `btbridge/wland/gnssd` 设 `Nice=10`（可能拖慢硬件轮询）；`bluetoothd ThrottleInterval=900`（HCI 重启后要等 15 分钟，建议 ≤60s）。
- 复测指标：在相机、SIM、蓝牙、WiFi、触控/震动均可用的基线上，仅统计剩余后台 job 的 CPU/进程数，不再以牺牲硬件启动换取 53% CPU。

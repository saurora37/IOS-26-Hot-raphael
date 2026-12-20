# 音频打通记录（raphael · 2026-12-21）

## 结论

`AudioQueue → CoreAudio（VirtualAudio.plugin + HotAudio.driver）→ /tmp/hot-audio.shm + /dev/hakios-audio → 内核 RMX AUDIO → adspd（Q6AFE/Q6ASM）→ TFA9874 功放` 整条链已在 Redmi K20 Pro 尊享版（raphael / SM8150）上实机跑通。

## log192 判据

| 时间 | 日志 | 含义 |
|---|---|---|
| 50.047 | `VirtualAudio.plugin/Info.plist r=0 954`、`VirtualAudio r=0 755 7356608`、`HotAudio 86128` | 恢复后的 HAL 文件可见可读 |
| 50.048 | `Library/Audio/Tunings/D421/VAD/graph_configurations.plist r=0 799` | 实际 tunings 路径 |
| 50.217 | `avsession cat=1 active=1` | AVAudioSession Playback 激活 |
| 50.355 | `HotAudio initialized pid=44` | HotAudio HAL 加载 |
| 52.825 | `default out=39`、`dev[0] id=76 uid='VAD [vdef] AggDev 1'` | VirtualAudio 聚合设备出现 |
| 52.860 | `AudioQueueNewOutput st=0` | AudioQueue 创建成功 |
| 52.871 | `CurrentDevice='AQDefaultDevice'` | 不再覆盖非法 UID |
| 53.004 | `AudioQueueStart st=0` | 播放启动成功 |
| 53.191 | `adspd: tfa9874[playing] ... amp enabled (PWDN=0 AMPE=1)` | 功放打开 |
| 55.846 | `probe: done frames=72000/72000` | 1.5 s 48 kHz 立体声全部提交 |
| 63.954 | `RMX AUDIO: 8.56s written, 2.08s non-silent, peak 17%` | 内核 sink 收到真实非静音 PCM（之前 51.648 为 `0.00s non-silent, peak 0%`） |

## 根因与修复

1. **VirtualAudio.plugin 目录记录成孤儿**：实机根 HFS 里 `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin` 的父目录项被早期 root tweaks 删掉，文件实体还在（Content CNID 22815：Info.plist 954 B、Localizable.loctable 37,246 B、VirtualAudio 7,356,608 B、_CodeSignature/CodeResources 2,467 B）。把完整插件从 HFS 提取出来并在 overlay 恢复后，CoreAudio 才能看到 HAL 聚合设备。
2. **AudioQueue CurrentDevice 非法 UID**：探针原先把 `kAudioQueueProperty_CurrentDevice` 强制设成 `Speaker`（HAL 内部 device UID，不是 CoreAudio 发布 UID），导致 `AudioQueueStart = -66680`。删除覆盖、保持默认 `AQDefaultDevice` 后返回 0。
3. 探针 stat 的 tunings 改成设备上实际存在的 `/Library/Audio/Tunings/D421/VAD/graph_configurations.plist`；启动时清空 `/tmp/hotaudio.log`；HAL 的 speaker `write_mix` 日志增加 `peak=`。

## 构建/打包要点

- 源码：`saurora37/IOS-26-Hot` 分支 `ci/0342-audio`（commit `efb4db7d7892060ab594099996b364b97e4a4b4e`），CI 发布 release `audio-0342-ci`（`adspd` / `hot_audio_probe` / `hot-audiotest` / `HotAudio.driver.tar.gz`）。
- 构建产物需把 `HotAudio.driver` 装到 `/System/Library/Audio/Plug-Ins/HAL/`；把实机提取的完整 `VirtualAudio.plugin` 放到 `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/`。
- **镜像体积**：VirtualAudio.plugin 7.36 MB 加入 overlay 后，如果同时保留 `usr/sbin/bluetoothd`（12.15 MB）和 `bluetoothuserd`（0.74 MB），boot 镜像约 91.8 MB，bootloader 会秒回 fastboot；去掉二者后 78.88 MB 可正常启动。因此当前音频可用镜像 `shim-193-audio-prod-k248.img` 暂时不含蓝牙用户态。
- 生产镜像把 cmdline `flamereboot=240` 改成 `flamereboot=0`（连续喂狗，不自动复位），`shim-193-audio-prod-k248.img` 78,876,672 B md5 `d9e2412402ca99f7043ae04e6575728a`。

## 关键源码位置

- `saurora37/IOS-26-Hot` 分支 `ci/0342-audio`：
  - `phone/audio/audio_plugin.c`：HotAudio CoreAudio HAL（Speaker 48 kHz 立体声输出到 `/tmp/hot-audio.shm` + `/dev/hakios-audio`）。
  - `phone/audio/hot_audio.h`：共享内存与 `/dev/hakios-audio` ABI。
  - `phone/audio/hot_audio_probe.c`：开机探针（AudioQueue 播放 1.5 s 523.25/659.25 Hz 正弦并 dump HAL 状态）。
  - `phone/adsp/hal_debug_patch.py`：CI 构建时对 `audio_plugin.c` 追加诊断日志（含 `write_mix peak=`）。
  - `phone/adsp/{adspd.c,adsp_q6.c,adsp_hw.c,tfa9874.c}`：ADSP/Q6/功放侧驱动。

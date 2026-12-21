# 音频打通记录（raphael · 2026-12-21）

> 当前状态：**✅ 已打通。** 系统外放正常，破音根因已定位并修复（`TIMESTAMP_PERIOD=1024`），用户实机确认正常。

## 结论与全链路

```
iOS App / SpringBoard
  → CoreAudio（VirtualAudio.plugin + HotAudio.driver，phone/audio/audio_plugin.c）
  → /tmp/hot-audio.shm + /dev/hakios-audio（16-bit stereo 48 kHz 环形缓冲）
  → 内核 RMX AUDIO（bsd/dev/rmx1931_audio.c）
  → adspd（Q6ASM PCM_V4 16-bit stereo 48k，8×20ms DMA；Q6ADM NULL COPP；Q6AFE QUATERNARY_MI2S_RX SD0）
  → TFA9874（I2C 0x34，16-bit TDM，1.536 MHz BCLK）
  → 扬声器
```

## log192：首次全链路出声

| 时间 | 日志 | 含义 |
|---|---|---|
| 50.047 | `VirtualAudio.plugin/Info.plist r=0 954`、`VirtualAudio r=0 755 7356608`、`HotAudio 86128` | 恢复后的 HAL 文件可见可读 |
| 50.048 | `Library/Audio/Tunings/D421/VAD/graph_configurations.plist r=0 799` | 实际 tunings 路径 |
| 50.217 | `avsession cat=1 active=1` | AVAudioSession Playback 激活 |
| 50.355 | `HotAudio initialized pid=44` | HotAudio HAL 加载 |
| 52.825 | `default out=39`、`dev[0] id=76 uid='VAD [vdef] AggDev 1'` | VirtualAudio 聚合设备出现 |
| 52.860 | `AudioQueueNewOutput st=0` | AudioQueue 创建成功 |
| 53.004 | `AudioQueueStart st=0` | 播放启动成功 |
| 53.191 | `tfa9874[playing] ... amp enabled (PWDN=0 AMPE=1)` | 功放打开 |
| 55.846 | `probe: done frames=72000/72000` | 1.5 s 48 kHz 立体声全部提交 |
| 63.954 | `RMX AUDIO: 8.56s written, 2.08s non-silent, peak 17%` | 内核 sink 收到真实非静音 PCM |

### 早期根因（log192 之前）

1. **VirtualAudio.plugin 目录记录成孤儿**：实机根 HFS 的 `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin` 父目录项被早期 root tweaks 删掉；从 HFS 提取完整插件并在 overlay 恢复后，CoreAudio 才看到 HAL 聚合设备。
2. **AudioQueue CurrentDevice 非法 UID**：探针强制设置 `Speaker` 导致 `-66680`；改回默认 `AQDefaultDevice` 后成功。
3. 探针 stat 改到实际存在的 `/Library/Audio/Tunings/D421/VAD/graph_configurations.plist`；HAL `write_mix` 增加 `peak=` 日志。

## shim-252→260：TFA9874 / TDM / ring 定位

| 版本 | 改动 | 结果 |
|---|---|---|
| shim-252 | Q6AFE/TFA 32-bit TDM slots（3.072 MHz BCLK，`0x20=2890 0x21=c1f1 0x22=047c`） | 首次出声，但约 53 s 后 ADSP `audio_process` PFR `ERR_FATAL` |
| shim-255 | `0342-audio-nulltopo`：`ADM_TOPOLOGY_NONE=0x10312` / `ASM_TOPOLOGY_NONE=0x10c68` | DSP 不再崩，系统可外放但破音 |
| shim-256 | `0342-audio-tdmssize`：TFA TDMSSIZE=23 | 仍破音；`underruns=418` |
| shim-257 | `0342-audio-shmprim`：ring 满 3 period 启动、裁剪回 4 period、不足 1 period 整段静音 | `underruns=53`，仍有一点破音 |
| shim-258 | `0342-audio-shmhold`：保持更深 ring、单周期欠载恢复 | 跨启动残留 shm 尾帧污染计数；仍破音 |
| shim-259 | `0342-audio-tdm16`：端到端 16-bit TDM（Q6AFE bit_width=16，BCLK 1.536 MHz，TFA `20=0890 21=c0f1 22=043c`） | 初始化正常、无 PFR，但播放期仍 72 次真实 underrun |
| shim-260 | `0342-audio-halprime`：HAL `start_io` 预填 6×960 帧静音 cushion | 仍未解决；后续定位到写入节拍本身 |

## 破音最终根因与修复：`TIMESTAMP_PERIOD=1024`（shim-262→264）

- **诊断补丁 `0342-audio-iodiag`**（commit `746c2fef`，CI run `50754551650`）：
  - HAL `do_io_operation` 在 `shm_write_speaker()` 后发布 `mMasterHostTicksPerFrame`、WriteMix 调用计数与 mach tick 间隔；
  - adspd `fill_period_pcm()` 每 500 ms 打印 `shm io: dt=... df=... fps=... ivl=... tpf=... avail=... und=... sound_und=... total=...`。
- **shim-262 实测（log262）**：`tpf=500.000`、`fps=1024`/调用、`ivl≈511570` mach ticks、约 38–42k 帧/s；真实播放期 `sound_und=2/3/4/1`、total 持续增长 → **HAL/CoreAudio 写入慢于 48k，shm 真实欠载**。
- **修复**：`phone/audio/audio_plugin.c` 的 `#define TIMESTAMP_PERIOD 16384` 改为 `1024`（`0342-audio-ts1024.patch`，commit `b8c3f2c9`，run `50755987727`）。
- **shim-263 实测（log263）**：`tpf=400.000`（偶发 400.001–400.017）、`fps=384`/调用、`ivl≈153k`≈8 ms、`df/dt≈48k`、`avail` 稳定 5568–6336；**所有日志行 `und=0 sound_und=0 total=0`**（含多次真实播放）；`RMX AUDIO 2.50s written/2.36s non-silent`、`4.25/4.11`、`2.72/2.60`。
- **shim-264 干净修复包（无 iodiag）**：
  - `D:\hktmp\i26fmt\phone\adsp\build.sh` 删除 iodiag apply、保留 ts1024；commit `0892323e`；CI SUCCESS；
  - release `audio-0342-ci`：`adspd` 339,200 B md5 `c2c818f3e4d23c79664c1d40c1d24da4`；`HotAudio` 86,128 B md5 `1fea3c5f0df8b1f06ff1f73e0457ff92`；
  - 镜像 `shim-264-ts1024-clean-auto150.img` 84,082,688 B md5 `541db9b7d41230921b5ce343ad0c74ef`；stay 版 `shim-264-ts1024-clean-stay.img` md5 `4f2977ad1f068f4b60f6bed7b1c8b680`；
  - log264：正常进桌面、TFA9874 正常；多次播放段 2.27/2.14s、2.70/2.48s、2.64/2.51s（约 93–95%），无 ADSP PFR/ERR_FATAL；
  - **用户实机听感确认“正常”，破音消除 → 音频方向收口。**

## 构建/打包要点

- 源码：`saurora37/IOS-26-Hot` 分支 `ci/0342-audio`，`phone/audio/` 与 `phone/adsp/`；CI release `audio-0342-ci`。
- 音频补丁顺序（`phone/adsp/build.sh`）：`0342-audio` 基础 → `gz` → `fmt` → `dsp` → `sdl` → `nulltopo` → `tdmssize` → `shmprim` → `shmhold` → `tdm16` → `halprime` → `halclk` → `ts1024`。
- **保留 `TIMESTAMP_PERIOD=1024`**；`hal_debug_patch.py` 的 `do_io` anchor 不能破坏，任何新增诊断/逻辑放在 `shm_write_speaker(buffer, frames);` 之后。
- 镜像打包：把 `HotAudio.driver` 放到 `/System/Library/Audio/Plug-Ins/HAL/`；恢复完整 `VirtualAudio.plugin` 到 `/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/`。

## 关键源码位置（CI 仓 `ci/0342-audio`）

- `phone/audio/audio_plugin.c`：HotAudio CoreAudio HAL（Speaker 48 kHz 立体声输出到 `/tmp/hot-audio.shm` + `/dev/hakios-audio`）。
- `phone/audio/hot_audio.h`：共享内存与 `/dev/hakios-audio` ABI。
- `phone/audio/hot_audio_probe.c`：开机探针（AudioQueue 播放 1.5 s 523.25/659.25 Hz 正弦并 dump HAL 状态）。
- `phone/adsp/hal_debug_patch.py`：CI 构建时对 `audio_plugin.c` 追加诊断日志（含 `write_mix peak=`）。
- `phone/adsp/{adspd.c,adsp_q6.c,adsp_hw.c,tfa9874.c}`：ADSP/Q6/功放侧驱动。
- `phone/adsp/0342-audio-ts1024.patch.b64`：破音修复补丁（同时复制到本仓 `patches/0342-audio-ts1024.patch`）。

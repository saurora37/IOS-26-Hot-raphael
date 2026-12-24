# 麦克风 / 录音（raphael）

> 状态：**未打通（本轮只完成根因定位与实现方案，尚无内核/ADSP 采集代码）。** 音频外放走 TFA9874（数字 TDM，不依赖 WCD934x），所以外放已通不代表麦克风可通。

## 现状链路

```
CoreAudio 输入（HotAudio Codec，4ch 48 kHz，'mc01'..'mc04'）
  → /tmp/hot-audio.shm `mic_pcm[]` 环形缓冲（phone/audio/hot_audio.h）
  → 无写入者（adspd 只做播放）
  → 回退设备 /dev/hakios-mic（不存在）
```

- `phone/audio/audio_plugin.c` 已把 `Codec` 暴露为 4 通道输入设备，`codec_read()` 先读 shm 的 `mic_pcm`，读不到再 `open("/dev/hakios-mic")`。
- `phone/adsp/adsp_q6.c` / `adsp_hw.c` / `adspd.c` 只有 Q6ASM/Q6AFE 播放与语音路由，**没有任何麦克风采集代码写 `mic_pcm`**。
- 内核 `rmx1931_audio.c` 只有 `/dev/hakios-audio` 播放 sink，没有 `/dev/hakios-mic`。
- 因此现在 App 录音只会拿到静音（或打不开输入）。

## 硬件通路（小米 `raphael-p-oss` DTS）

| 项 | 值 |
|---|---|
| Codec | WCD934x / Tavil（`qcom,tavil-slim-pgd`，`wcd934x_cdc`） |
| 控制 + 数字音频总线 | LPASS SLIMbus master：`slim_aud: slim@171c0000`，`reg = <0x171c0000 0x2c000>, <0x17184000 0x2c000>`；IRQ 163/164 |
| Codec SLIMbus 元素地址 | `00 01 50 02 17 02`（interface `00 00 50 02 17 02`） |
| 复位脚 | TLMM GPIO 143（`wcd_rst_gpio`） |
| 供电 | PM8150 S4 (1.8 V buck + sid）、PM8150L BOB (3.3 V) |
| MICBIAS | micbias1/3/4 = 2.7 V，micbias2 = 1.8 V |
| Q6AFE 端口 | `SLIMBUS_0_RX = 0x4000`（播放）、`SLIMBUS_0_TX = 0x4001`（录音） |

内置主麦克风是模拟麦克风，经 WCD934x 的 MICBIAS → 模拟 PGA → ADC → SLIMbus TX 到 LPASS（Q6AFE `SLIMBUS_0_TX`），再由 Q6ADM/Q6ASM 送到 AP 可读的 PCM 缓冲。这不是“配一个 GPIO + I2C 寄存器”就能通的设备。

## 为什么不能直接套用现成代码

- 本仓库 `hktmp/up-cam/kernel/bsd/dev/hakios.mic.c` 是 **redwood（POCO X5 Pro）WCD938x SoundWire** 方案：走 LPASS SWR master、GPIO/clock `0x30c/0x30d`、AFE port `0xB037`；raphael 的 WCD934x 在 **SLIMbus** 上，两者控制器、枚举、寄存器表完全不同，不能移植。
- WCD934x 的 Android 驱动 `audio-kernel/asoc/codecs/wcd934x/wcd934x.c` 约 1.1 万行，`wcd934x-regmap.c` 默认寄存器表约 1,957 行；初始化涉及代码复位、SLIMbus 枚举、class-H 电源、MICBIAS、ADC/PGA、时钟表、IRQ 等。
- LPASS SLIMbus master 驱动（`drivers/slimbus/slim-msm-ngd.c` + `slim-msm.c`）需要在 XNU 里从零实现命令队列/消息队列（NGA/NGD）、framing、枚举逻辑地址；Android 源码位于 `/tmp/xiaomi-raphael/drivers/slimbus`（仅参考，未移植）。

## 最小可行实施顺序（后续专题）

1. **XNU SLIMbus master 底座**（`bsd/dev/sweet_slim.c`）：
   - 映射 `0x171c0000/0x17184000`，读 version/capability 寄存器，确认 master 时钟（LPASS LNBB `audio` 时钟）与 reset 状态正常；
   - 驱动 NGD 消息队列：发送 enumerated/reboot/device-info 消息，分配 WCD934x 逻辑地址 `0x02`；
   - 最小验收：读 WCD934x 的 `CHIP_ID`/`TYPE` 寄存器返回 WCD934x 已知值，打印 `SLIMBUS: codec 0x... enumerated`。
2. **WCD934x 最小模拟录音初始化**：
   - 拉高 GPIO 143 释放复位 → 写入 `wcd934x-regmap.c` 中与复位/电源/时钟相关表；
   - 只配置 `AMIC1`（主麦）路径：MICBIAS1 2.7 V、ALC/PGA、ADC1、TX 通道 1 enable，48 kHz 16-bit；
   - 不启用 MAD/WDSP/耳机/扬声器，尽量缩小寄存器范围。
3. **ADSP 采集**：`adsp_q6.c` 增加 `Q6AFE` `SLIMBUS_0_TX` 端口与 Q6ADM/CAPTURE 会话（或 Q6ASM ENC_PCM），用独立的 DMA 缓冲把 16-bit mono 48k 采样写入 `/tmp/hot-audio.shm` 的 `mic_pcm[]`（按 `codec_mic_source` 复制到 4 通道），并在 `codec_read()` 中已有路径消费。
4. **内核可选节点**：若需给其他 daemon 用，再实现 `/dev/hakios-mic` 读端（`rmx1931_mic.c`），否则只走 shm 即可满足 HotAudio。

## 当前结论

麦克风是三个目标里工作量最大的一项：需要新增 SLIMbus 控制器驱动 + WCD934x 寄存器初始化 + ADSP 录音端口，且当前云主机无法上机，无法安全盲写。本轮没有伪造“能录到声音”的补丁；把 GPS / 手电筒两处确定性修复先落地，麦克风按上述顺序作为下一个独立专题推进。
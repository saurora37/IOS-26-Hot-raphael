# 手电筒 / 闪光灯（raphael）

> 状态：**驱动补丁已完成，待实机验证。** 之前的 `/dev/hakios-torch` 继承自 RMX1931，只打开 PM8150L LED1；raphael 后摄闪光灯实际同时接 LED1+LED2。

## 硬件事实（小米开源内核 `raphael-p-oss` DTS）

`arch/arm64/boot/dts/qcom/raphael-sm8150-camera-sensor.dtsi`：

```dts
led_flash_rear: qcom,camera-flash@0 {
    flash-source  = <&pm8150l_flash0 &pm8150l_flash1>;
    torch-source  = <&pm8150l_torch0 &pm8150l_torch1>;
    switch-source = <&pm8150l_switch2>;   /* led-mask = <3> */
};
```

- PM8150L：SPMI SID 5，基址 `0xd300`，PPID `0x5d3`，flash-led-v2（type `0x18` / subtype `0x04`）。
- `torch0` / `torch1` 默认各 300 mA，`ires-ua = 12500`。
- 当前驱动位于 `xnu/patches-26/0138-*.patch` 的 `bsd/dev/rmx1931_torch.c`，只碰到通道 0。

## 根因：只使能了 LED1

旧代码只写：

| 操作 | 旧驱动 | raphael 需要 |
|---|---|---|
| `EN_LED_CTRL (0x4c)` | `0x01`（仅 LED1） | `0x03`（LED1+LED2） |
| `TGR_CURRENT0/1` | 只写 `0x43` | `0x43` 与 `0x44` |
| `SAFETY_TMR0/1` | 只写 `0x40` | `0x40` 与 `0x41` |
| `IRES (0x47)` | 仅 `[1:0]` | `[1:0]` LED1 + `[3:2]` LED2 |
| `STROBE_CTRL (0x49/0x4a)` | 仅 `0x49` | 两路都清 bit2，并清 `STROBE_CFG (0x48)` |
| 故障检测 | 只读 `INT_RT_STS/STATUS2` | 增加 `STATUS1 (0x08)` 短路/开路判断 |

这解释了为何即便 `/dev/hakios-torch` 打开、写入成功，后摄手电筒也可能偏暗/只亮一路。

## 修复：`0358-raphael-torch-dual-led.patch`

- 新增 `xnu/patches-26/0358-raphael-torch-dual-led.patch`（排在 0357 之后，CI 自动应用）。
- 双路对称开/关：每路 13–125 mA，满亮总电流 250 mA（低于原厂 300+300 mA，保留温控/电池 45°C 保护与 30 s 上限）。
- 关断顺序：先清 `EN_LED_CTRL=0x03`，再清两路电流、两路安全定时器、模块使能。
- `STATUS1 != 0` 或 `INT_RT_STS bit0` 立即判短路/开路，自动熄灭。
- 启动日志会打印 `dual-LED max=2x125mA`。

## 用户态链路（已核对，无需改动）

- Control Center / AVFlashlight → `FigFlashlight` → `phone/media/inject_media.c`：`TorchLevel` 通过 `/dev/hakios-torch` 写入 0..1000（binary u32），驱动 `torch_write` 接收。
- 实机验证判据：
  1. 启动日志出现 `RMX TORCH: /dev/hakios-torch ready (... dual-LED max=2x125mA/30s)`；
  2. 在控制中心打开手电筒，日志出现 `RMX TORCH: level 1000/1000`，后摄补光 LED1/LED2 同时亮；
  3. 关闭后出现 `level 0/1000`，两路全灭；30 s 后自动熄灭并打印 `safety limit reached`。
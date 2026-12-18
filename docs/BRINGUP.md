# raphael bring-up 笔记（显示 → 触摸）

这份文档不是教程，是踩坑记录：做过什么、哪些是死路、下次该从哪查。日期范围为 2026-12-17 ~ 12-18 的最后一波调试。

## 0. 基线

- 上游 `saurora37/IOS-26-Hot` `ci/intel`：xnu-12377.121.6 + `patches-26/0003..0287`，原目标 RMX1931 / flame（SM8150）。
- raphael 差异：SM8150-AC（855+）、Samsung AMOLED **1080×2340**（DSI0）、Goodix **GT9886/GT9889** 触摸（0x5d）、无 RMX 的 BQ fuel gauge、haptic 也不是 RMX 那颗。
- 起手时上游的 sweetfb 已经能点亮 RMX/flame 的屏；raphael 这条线全部在 `SweetFramebuffer.cpp` 里加 boot-arg 开关矩阵探出来。

## 1. 症状编年（显示）

| 阶段 | 现象 | 结论 |
|---|---|---|
| 早期 | 控制台刷完日志后黑屏；有些镜像「瞬间全黑」 | 面板没被真正点亮；内核自建 DSI 全量 reinit 会把 cont_splash/ABL 状态冲掉 → 黑。不要再做全量 reinit |
| 中期 | 刷完「绿色闪过」→ 黑 | 说明 DSI 已经能出至少一帧（绿 = 探测色），后面时序/推帧没持续 → 改由 `sweetfb_dsikick=15`（kick ladder）+ `sweetfb_dsiwatch=1`（每秒巡检）+ `sweetfb_revote=1` 自愈把链路续住 |
| 拐点 | **跑通了，出现显示**：能进 iOS 26 锁屏，每秒变一次颜色（自检色循环） | sweetfb present 通了。随后进入「有显示但有偏移 + 没触摸」 |
| 偏移 | 图像整体只占屏一部分/错位 | present 把 1125×2340 的 surface 缩放写回 1080×2340，偏移来自缩放没对齐。0324 在 CPU present 里做 `scaled 1125x2340 -> 1080x2340 at 0,0`，位置就正了 |
| 触摸 | 看到锁屏但点不动 | 0325 新写 `raphael_touch.c`（GT9886）+ `SweetHID.cpp` 支持 `sweetpanelh`，触摸和坐标映射一起好 |

> 关键：raphael 面板高度 2340 必须通过 **`sweetpanelh=2340`** 告诉 HID/合成层（模板默认为 RMX 的 2400 一类）。这一条是在 `make_shim.py` 阶段往命令行里追加的，不在 kernel 里。

## 2. 显示相关的 boot-arg（`SweetFramebuffer.cpp` 新增/使用的）

- `sweetfb_native=1` `sweetfb_direct=1` `sweetfb_hz=60`：直接送给面板、native 分辨率、60Hz 目标
- `sweetfb_nogpu=1`：present 走 CPU memcpy（GPU 只到了 bring-up，不能拿来 present）
- `sweetfb_paint=0000000000`：探测时铺的底色（全黑）；自检色循环阶段是另外的值
- `sweetfb_dsikick=15`：DSI kick ladder 档位
- `sweetfb_dsiwatch=1` + `sweetfb_revote=1`：每秒巡检 DSI 并投票/自愈
- `sweetfb_pfifon=1` `sweetfb_pfifobg=2000` `sweetfb_pwr=1` `sweetfb_wake=1` `sweetfb_ignorepower=1` `sweetfb_mdsspower=0`
- `sweetfb_pixlog=1`：逐像素/逐帧日志（调通后可以关）
- 其余 `=0 / =""` 的开关（`sweetfb_kick` `sweetfb_freeze` `sweetfb_fwflip` `sweetfb_push` `sweetfb_pinit` `sweetfb_arm` `sweetfb_pfifoloop` `sweetfb_clock`）是探路时留下的，**保持 0 / 默认**，不要重新打开实验。

## 3. 触摸驱动速记（`src/raphael_touch.c`）

```
Goodix GT9886 / GT9889 (GTX8), I2C 7-bit 0x5d（bit-bang，不占 QUP）
TLMM SOUTH 0x03d00000：SDA=GPIO57, SCL=GPIO58（qup19）
RST=GPIO54(低有效)  IRQ=GPIO122(低有效)  VDD=GPIO98  AVDD=GPIO100
寄存器地址 16-bit 大端，数据 8-bit
数据：预读 0x4100 起 12 字节；[0] event state (0x80=touch)，[1]&0x0f=touch count
     point i at 0x4100+2+8*i: [0]=id, le16 x, le16 y, [5]=w
     checksum：(u8)(touch_num*8 + 4 字节之和) == 0；读后向 0x4100 写一个 0 字节清除
```

boot-args：
- `raptouch=0` 关驱动（默认 1 开）
- `raptouchdelay=N` 启动延时秒数（默认 10，等 rmx1931 探测跑完）
- `raptouchlog=1` 打每个触摸事件
- `raptouchswap=1` 强制 SDA=GPIO58 / SCL=GPIO57（线序对不上时用）

调用链：`sweet_ufs_init()` 末尾 → `raphael_touch_init()` → 内核线程轮询 IRQ 读包 → `sweet_hid_touch(finger, down, x, y)`。
HID 侧 `SweetHID.cpp` 用 `sweetpanelh` 做 Y 方向映射，并开放 `IOHIDEventServiceUserClient`（日志里 `open -> 1`）给用户态。

## 4. 取证 / 调试手法

- **日志**：内核把控制台写到分区末尾 4100 KiB 环形区（`block 0x75a63fa`）。刷机后从 `shell`/`edl` 或已 root 环境 `dd` 出来（我们是 `fastboot` 刷完重启前在另一台机器把分区拉出来解码成大文本；在 log 里 grep `SWEET` / `RAPHAEL` / `HOT CPU` 即可）。
- **改一个变量刷一次**：每个疑问都开一个新的 boot-arg 档位（`sweetfb_pinit=` `sweetfb_dsikick=` 等），一次只动一个，坏结果记黑名单。
- **打包链路**：`kernel.bin`（Mach-O）→ `pack_sweetxnu.py` 重写 shim 的 `SWEETXNU` ramdisk → `make_shim.py` 追加命令行 → `fastboot boot`。
- **探针静音**：RMX 的 haptic / battery 探针在 raphael 上会拖时间或打印噪声，`rmxhaptic=0`、`rmxtouchdelay=2`。
- **控制台开关**：`sweetfb_noconsole=0` 才把内核日志打到屏上（早期靠它看「跑到哪一步黑掉」）。

## 5. 黑名单（试过、坏的）

| 做法 | 为什么坏 |
|---|---|
| 内核自建 DSI 全量 reinit | 冲掉 ABL/cont_splash 的面板状态 → 黑 |
| `sweetfb_pinit=9` | 黑 |
| `/dev/mem` 摸寄存器 | 不可用/不安全，已弃 |
| 手调 PHY timing | 越调越黑 |
| 写 `0x0AC BIT24` | 黑 |
| >256 B 的 FIFO 命令一次发 | 丢/挂 |
| `sweetfb_gpustride=4320` | 不对 |
| RDPM 寄存器当唯一判据 | 读回值会和实际状态脱节 |
| SPMI 回读 LCDB | 不通 |
| fast path 那套开关 | 黑 |

## 6. 还没做完的

- `backboardd` → `ogl-context.cpp:1186 push_surface` 断言（QuartzCore `CA::OGL::Context::push_surface`）→ launchd 判关键进程崩 → 重启。见 README 已知问题 1。
- GPU present 直通、USB SMMU、电量计、音频、haptic、WLAN。

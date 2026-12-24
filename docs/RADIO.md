# 蓝牙优化与 SIM 读卡（raphael / WCN3990 + SM8150 MPSS）

> 实机验证：2026-12-23，镜像 `shim-340-radio-bt-sim.img`（33,132,544 B，md5 `bce3e165cf5190980f76d311aebd6759`），日志连续运行约 2 小时（16:23→18:25）。

## 1. 蓝牙：真实 BD_ADDR + NVM/电源策略

### 问题
- 旧 `btbridge` 直接加载通用 `crnv21.bin`，其中 NVM tag 2 (BD_ADDR) 是默认值 `00 07 74 21 90 39`；HCI `Read BD_ADDR` 返回 `39:90:21:74:07:00`（日志按字节倒序显示），host launchd 的 `BT_DEVICE_ADDRESS` 也写死该值，与机器真实蓝牙 MAC 不符。

### 修改（`saurora37/IOS-26-Hot` 分支 `ci/bt-raphael`，commit `021aa43` + `f485403`）
- `phone/bt/btbridge.c`：
  - `parse_mac6` / `load_bt_mac`：优先读取 `/private/var/local/bt/bdaddr`（或 `/var/local/bt/bdaddr`）文本，否则用默认 `20:f4:78:01:4b:24`；
  - `qca_read_board_id`：经 EDL `0xFC00` cmd `0x23` 询问 WCN3990 board id，兼容 vendor event `0xff` 与 command-complete `0x0e`；
  - `load_nvm_file`：若拿到合法 board id 优先加载 `crnv21.bXX`，否则回退 `crnv21.bin`；
  - NVM TLV 遍历时把 tag 2（6 字节 BD_ADDR）改写为真实 MAC 小端 `24 4b 01 78 f4 20`，保留原 tag 17 HCI / tag 27 deep sleep 策略修改与 IBS off。
- `.github/workflows/bt-raphael.yml`：新增专用蓝牙用户态 CI（runner `macos-15-intel`），直接编译 repo 内 `phone/bt/btbridge.c` 与 `btvirt.c`，发布 release `bt-raphael-2`（`btbridge` 103,872 B，`libbtvirt.dylib` 105,600 B）。
- overlay 注入：`/private/var/local/bt/{crbtfw21.tlv,crnv21.bin,crnv21.b44,b46,b47,b55,b71,bdaddr}`；同时把 launchd plist 中 `com.apple.bluetoothd.plist` 的 `BT_DEVICE_ADDRESS` 和 ADT `/chosen/mac-address-bluetooth0`（原 `02PIXEM`）改成真实 MAC `20:f4:78:01:4b:24`。

### 实机证据（`/private/var/local/btbridge.log`）
```
BOARD_ID(vendor_evt) bid=0x0000
NVM board file crnv21.b00 not present, fallback crnv21.bin
NVM generic file crnv21.bin (4710 bytes)
BD_ADDR source /private/var/local/bt/bdaddr -> 20:f4:78:01:4b:24
NVM tag BD_ADDR old=00 07 74 21 90 39
NVM tag BD_ADDR new=24 4b 01 78 f4 20
HCI Read BD_ADDR
BD_ADDR status=0 mac=20:f4:78:01:4b:24
STATS tx_pkts=65 tx_bytes=920 rx_pkts=78 rx_bytes=693 client=8 drop=0   # 连续约 2 小时
```
说明：本机模组对 `0x23` 返回 `04 ff 05 00 23 02 00 00`，当前解析得 `bid=0x0000`，因此回退通用 `crnv21.bin`，链路稳定；板型 NVM 选择留作可选优化。设置页蓝牙开关/搜索/地址显示尚未目视验收。

## 2. SIM 读卡：补全 MCFG + `cellulard` / `qmicli`

### 问题
- `wland` 已拉起 MPSS，但 modem 通过 TFTP 请求 `/readonly/firmware/image/modem_pr/mcfg/configs/mcfg_hw/mbn_hw.dig` 与 `mcfg_sw/mbn_sw.dig` 时返回 `not found`，导致 UIM/蜂窝未就绪；同时镜像未包含 `cellulard` 与启动探测。

### 修改（`saurora37/IOS-26-Hot` 分支 `ci/cellular`，commit `d2de41c`）
- `phone/cellular/qmicli.c`：新增 `--wait SEC`（0–300），启动时循环连接 `/var/run/hot-qrtr.sock` 并 `qmi_sync_servers`，直到 socket 可用且出现 `QMI_SVC_UIM` 或超时，供 launchd 开机早期采样；新增 `.github/workflows/cellular-userland.yml`（`macos-15-intel`），发布 release `cellular-userland-1`（`cellulard` 233,168 B、`qmicli` 108,192 B）。
- overlay：
  - 注入 stock 全部 194 个 `modem_pr/**`（8,371,139 B）到 `/private/var/local/fw/modem/modem_pr/...`（内核 overlay 解包器 `sweet_ov_mkdirs_parent()` 自动建父目录）；
  - 注入 `/private/var/local/bin/{cellulard,qmicli}`；
  - launchd 缓存新增 `org.iosonpixel.cellulard`（`RunAtLoad`+`KeepAlive`，XPC MachServices `com.apple.commcenter.coretelephony.xpc` / `com.apple.commcenter.xpc`）与 `org.iosonpixel.cellprobe`（`/var/local/bin/qmicli --wait 120 --online`，`RunAtLoad` + `StartInterval 60`）。

### 实机证据
- `wland.log`：`mbn_hw.dig` / `mbn_sw.dig` TFTP 读取成功，不再出现 `not found`。
- `cellulard.log`：`cellulard starting` → 监听两条 CoreTelephony XPC → `DMS non-online: shutting_down` 后自动 `SET_OPERATING_MODE(ONLINE) attempt 1/6 -> rc=0` → 约 2 s 后状态：
```
state: imei=1 sim=yes(slot 2,ready) mode=online(0,off=0x0000,hw=0)
  reg=registered(rej=2) rat=lte plmn=460-01 op='UNICOM' rsrp=-92 bars=3/4
  voice=1(cs=0,ltev=0,imsv=0,calls=0,idle) ps=1 data=0
```
连续运行 2 小时无崩溃。
- `cellprobe.log`：6 轮 JSON 均为：
```json
{"qrtr_connected":true,"imei_present":true,"sim_present":true,"sim_slot":2,"sim_state":"present",
 "app_type":"usim","app_state":"ready","gw_provisioned":true,"radio_mode":"online",
 "reg_state":"registered","rat":"lte","mcc":"460","mnc":"01","operator_name":"UNICOM",
 "rsrp_dbm":-91,"bars_0_to_4":3}
```
- 待验：语音通话、移动数据、短信尚未实测。

## 3. 复现要点 / 踩坑
- 真实 BT MAC 来自 `/data/misc/bluedroid/bt_config.conf` `[Adapter] Address`；NVM tag2 必须写小端。
- base 镜像中 `02PIXEM` 出现 2 次：只替换紧跟 `address-bluetooth0\0` 后的 ADT `/chosen` 那一处，另一处在 ramdisk 数据区，不能全局替换。
- 只注 `modem.mdt`/NV 不够；必须注完整 `modem_pr/**`（194 文件 8.37 MB）modem 才会 online。
- TWRP 下 adb 端口可能漂移：默认 5037 为空时先 `adb kill-server`，再试 `adb -P 5039 devices`。

## 4. 2026-12-25：当前相机测试镜像无 SIM 的根因

- `shim-345g-camera-v31.img` 以及后续 `345w/345x/345y/345z/346a` 都继承自 `shim-339t-front0355-frontasback-touch0-sbopenv9.img`（前摄预览图），**日期早于 340 的 SIM/MCFG/cellulard 改动**。
- 相机镜像的 overlay 只覆盖了相机/GPU/media/SpringBoard/wland/gnssd 等文件，**没有** `private/var/local/bin/cellulard`、`qmicli`、`private/var/local/fw/modem/modem_pr/**`，也没有 launchd 的 `org.iosonpixel.cellulard` / `org.iosonpixel.cellprobe`。因此 QMI 层从未启动，`/private/var/local/cellulard.log` 与 `cellprobe.log` 不存在，表现就是 SIM 卡读不到；这不是 340 的 QMI 修复失效。
- 修复路线：下一个相机镜像须把 342ai/342ad 的 radio 部分合入相机底图，至少包含：
  - `/private/var/local/bin/{cellulard,qmicli}`；
  - `/private/var/local/fw/modem/modem_pr/**`（342ad 实测保留 `mcfg_hw` 全部 + `mcfg_sw` 根文件 + `generic/china/**` 的 43 个文件即可让 UNICOM 注册；若体积允许可注 stock 全量 194 文件）；
  - launchd 的 `org.iosonpixel.cellulard`（MachServices 两条 CoreTelephony XPC）与 `org.iosonpixel.cellprobe`；
  - 验证：`cellulard.log` 出现两条 XPC 监听、`sim=yes(slot 2,ready)`、`reg=registered rat=lte plmn=460-01`；`cellprobe.log` JSON `sim_present:true,gw_provisioned:true`。
- 同时不得采用 342an 的 `cameracaptured` MachServices 清空方案（相机服务会被系统禁用）；相机底图保留 342ac/342ai 的 `com.apple.cameracaptured.plist`。

## 5. 2026-12-25 源码补强（`ci/cellular`）

- `qmi_cellular.c`：修正 QMI UIM `application_state=5` 被误标为 `subscription_ready` 的问题，按 libqmi 枚举改为 `pin1_blocked`（`sim_state=pin_locked`）；自动 `CHANGE_PROVISIONING_SESSION` 绑定失败后改为 5s 退避重试，不再因一次超时永久放弃；仅 `ready/detected` 状态尝试绑定。
- `cellulard.m`：`CTXPCServiceSubscriptionContext` 优先走 iOS 26 的 `-initWithUUID:andSlot:` 构造（避免直接 KVC 写只读 `slotID/uuid`）；补 `CTXPCGetSimDeactivationInfoRequest`、`CTXPCSelectNetworkRequest`、`CTXPCSetSimLabelRequest`、`CTXPCAllowSimLockRequest` 响应，避免 UI 正常请求被 `ENOTSUP` 拒绝。
- 尚未实机验证；下次上机重点看 `cellulard.log` 里是否出现 `unhandled CTXPCRequestMessage:` / `unhandled XPC selector:`，以及设置页 SIM 信息显示。

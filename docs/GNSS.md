# GPS / GNSS（raphael）

> 状态：**QMI_LOC 协议链路已通，但实机 0 卫星；本轮已加全 NMEA 诊断与有限次自恢复，待带日志复测。**

## 已有实机证据（log341d，2026-12-22 23:01）

```
[gnssd] connected to wland QRTR mux
[gnssd] LOC server node=... port=0x... ver=... inst=...
[gnssd] start configured sid=1 op=STANDALONE interval=1000ms
[gnssd] injected UTC (assist-req) utc_ms=...
[gnssd] engine state=1
[gnssd] SV visible=0 tracking=0 max_snr=0 eng=1      # 连续约 5 分钟
STATUS tx_err=0 rx_bad=0 loc=0:0x4b active=1 eng=1 fix=0
       pos_ind=163 sv_ind=162 nmea_ind=163 utc_ok=2 pos_ok=0
       started=1 sim_push=0 assist=0/0/0
```

结论：

- `gnssd`、QRTR mux、QMI_LOC 服务发现、`START`、UTC 注入都正常；引擎每秒产生位置/SV/NMEA 指示，**不是服务没起来**。
- 位置/SV/NMEA 的 TLV 解析已对照 libqmi `qmi-service-loc.json`（Position Report `0x0024`、GNSS Sv Info `0x0025`，每 SV 28 字节），解析格式一致。
- `SV visible=0 tracking=0 max_snr=0` 且 `assist=0/0/0`：MPSS GNSS 引擎在跑，但一个卫星都没看见；不是缺少星历协助（modem 根本没发协助请求）。
- 旧代码只请求 `GGA`（`nmea_mask = RW_GPS_NMEA_GGA`），没有 GSV/GSA，因此无法用 NMEA 交叉验证“0 卫星”是 QMI 事件问题还是真的没收到 RF。

## 本轮改动（`phone/cellular/gnssd.c`）

1. **NMEA 全开**：`nmea_mask = RW_GPS_NMEA_DEFAULT_MASK`（GGA + RMC + GSV + GSA + VTG + GNGGA/GNRMC/GBGSV/GNGSA）。
2. **NMEA 诊断落日志**：新增 `gnssd_drain_nmea()`，解析并打印：
   - `NMEA GSV talker=GP msgs=1/2 sats=07`：卫星总数变化或每 15 s 打印；
   - `NMEA GGA quality=1 sats=07`：定位质量变化时打印；
   - `NMEA GSA fix=3 (1=none 2=2D 3=3D)`：fix 状态变化时打印。
3. **零卫星有限自恢复**：当 `stage2_active` 且 QMI 持续报告 `visible=0 tracking=0` 满 45 s 时，发一次 `STOP -> 1.5 s -> START`，最多 2 次；两次后仍为 0 只打印一次 RF/天线诊断告警并保持引擎运行，不再无限重启。看到任意卫星后计数器清零。
4. **STATUS 扩展**：新增 `nmea_types gsv_max gga gsa restarts nmea_ok nmea_bad`，一眼区分 QMI SV 与 NMEA GSV；`nmea_types` 应回显 `0x24071f`（全量掩码），`nmea_bad` 为校验失败计数。
5. **相机+radio 合并镜像自动注入新 gnssd**：`tools/mk_camera_radio_merge.py` 现在从 `D:\hktmp\cellular_out\gnssd` 覆盖 `private/var/local/bin/gnssd`，并检查二进制里是否含 `NMEA GSV talker` 诊断标记；没有新构建产物会直接拒绝打包，避免相机镜像继续带只开 GGA 的旧版。

## 实机复测判据

```sh
log show --last 3m 2>/dev/null | grep '\[gnssd\]'
# 或旧日志通道：
grep '\[gnssd\]' /var/log/...   # 按现有取 log 方式
```

把手机放在**户外或窗边空旷处**，冷启动等待 2–3 分钟：

| 日志表现 | 结论 / 下一步 |
|---|---|
| `NMEA GSV ... sats > 0`，但 `SV visible=0` | 天线/RF 有信号，问题在 QMI `SV_INFO` 事件订阅或解析，转查 QMI 事件 mask/TLV |
| `nmea_ok=0` 且 `nmea_bad` 持续增长 | QMI NMEA 指示已到但校验失败：查 `rw_gps_parse_nmea_ind`/ring 长度截断，而不是射频 |
| `NMEA GSV ... sats=0`、`GSA fix=1` 持续，且 `restarts=2` 后告警 | 射频侧未收到卫星：重点查后盖/主板 GNSS 天线小同轴连接、天线/LNA 供电，或与 Android 同位置对比（刷回 Android 用 GPSTest 看可见星数） |
| `GGA quality=1` / `GSA fix=3` / `FIX #1` | 问题只是之前室内无信号，链路已正常；继续看系统位置服务（`CLSimulationManager` 注入 `sim_push` 计数） |

> 注意：目前云主机离线，以上改动只做了 Linux stub 语法检查与 NMEA 解析单测（GGA/GSA/GSV 通过），**尚未构建新镜像、尚未实机验证**。

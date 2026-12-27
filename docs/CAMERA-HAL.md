# Raphael 相机 HAL 架构（v1）

更新：2026-12-27

## 1. 目标

把相机栈从“贴着苹果 CMCapture/FigCapture 内部节点补丁”改成 Android 式的分层：

- **内核通用 CAM 驱动**：只做供电/时钟/CCI/CSID/VFE/DMA 等通用动作，sensor 差异由描述符驱动。
- **raphael_camera_hal**：用户态稳定 ABI，负责 sensor 管理、模式、request/result、3A、soft ISP、格式/旋转/缩放、buffer 环。
- **FigCapture bridge**：保留在 `camera_device.c`，只做 `BWFigCaptureDeviceVendor` 虚拟设备/流与 CFDictionary 元数据适配，不写 ISP/传感器逻辑。
- **inject_media.c**：只保留虚拟设备注册和跨 iOS 版本必要的兼容 fixup；逐步删掉 `BWPreviewStitcherNode`、`BWPhotoEncoderController` 等下游内部节点的补丁。

目标不是重写 Camera.app，而是让 Camera.app、第三方 App、录像/无预览 `AVCaptureVideoDataOutput` 都从同一套标准相机源拿帧。

## 2. 现状与目标边界

现状（shim-354 基线）：

```
Camera.app
  └─ cameracaptured / FigCapture
       ├─ inject_media.c：大量 Fig* / BW* 私有类 hook
       └─ camera_device.c：CMDerivedObject 虚拟 FigCaptureDevice/Stream
            ├─ 直接读 /dev/hakios-camera (RAW10)
            ├─ camera_isp.c：CPU 版 AE/AWB/LSC/CCM/gamma/缩放/旋转
            └─ 直接把图交给 FigCapture 的 VideoOutputHandlers
内核 sweet_camera.c：IMX586/S5K3T2 的供电、I2C 表、PHY/CSID/IFE 全写死在补丁里
```

问题：

- `camera_device.c` 同时混合 FigCapture 属性适配、sensor 选择、3A/ISP、buffer 渲染；
- `inject_media.c` 依赖大量苹果私有类和方法偏移（`BWPreviewStitcherNode`、`BWPhotoEncoderController` 等），换 iOS 版本或新增拍摄模式容易断；
- sensor 参数（I2C、寄存器表、供电、MCLK、CSI PHY）散落在内核补丁，加一颗 sensor 要改多个 patch。

目标：

```
Camera.app / 第三方 App / 录像 / 扫码
        │ AVFoundation / AVCaptureSession
        ▼
cameracaptured / FigCapture（不改内部）
        │ 标准 FigCaptureDevice / FigCaptureStream / CVPixelBuffer + metadata
        ▼
FigCapture bridge（camera_device.c 精简版）
        │ rch_* ABI (raphael_camera_hal.h)
        ▼
raphael_camera_hal
  ├─ sensor manager + descriptor loader
  ├─ stream / request-result + control queue
  ├─ 3A（AE/AWB/AF）与 soft ISP（当前 CPU，后续 GPU compute）
  ├─ CVPixelBuffer/IOSurface 输出（420f/420v/BGRA/RAW10）
  └─ 时间戳、序号、错误/恢复事件
        │ 稳定 ioctl ABI（/dev/hakios-camera v2，兼容 v1）
        ▼
XNU 通用 CAM 驱动 + board profile
  ├─ sensor descriptor（上电/时钟/I2C 16/8-bit/PHY/CSID/IFE）
  ├─ 通用 RAW10/RAW12 抓帧、DMA/SMMU、3A 寄存器写入
  └─ actuator（VCM / 前摄 DRV8846 升降电机）/ flash / EEPROM
```

## 3. 模块与文件布局

| 路径 | 作用 | 现状/计划 |
|---|---|---|
| `phone/camera/include/raphael_camera_hal.h` | HAL C ABI v1 | Phase 1 已接编译；追加 pull acquire 回调与 `rch_stream_set_control()` |
| `phone/camera/config/sensors/schema.json` | sensor 描述符 JSON Schema v1 | 本次新增 |
| `phone/camera/config/sensors/imx586.json` / `s5k3t2.json` | 现有两颗 sensor 描述符 | 本次新增，作为迁移源 |
| `phone/camera/tools/check_sensor_descriptors.py` | 描述符校验器（stdlib） | 本次新增，可用 |
| `phone/camera/src/raphael_camera_hal.c` | HAL 实现 | Phase 1 已实装：sensor/3A/AF/soft ISP/渲染/控制 |
| `phone/camera/src/camera_device.c` | FigCapture 虚拟设备/流 bridge | Phase 1 新增 marker 门控的薄 bridge；旧 worker 保留为默认路径 |
| `phone/camera/fix_hal_bridge.py` | 给下游 `camera_device.c` 打薄 bridge 的后处理脚本 | Phase 1 新增 |
| `phone/camera/src/camera_iso.c` → `camera_isp.c` | soft ISP，挂在 HAL 内部 | Phase 1 保持算法不变 |
| `phone/camera/src/inject_media.c` | 虚拟 vendor 注册 + iOS 兼容 fixup | Phase 1 起不再加新下游 hook |
| `xnu/patches-26/0357+`（后续） | 内核通用 CAM + descriptor 支持 | Phase 2 |

## 4. HAL ABI v1 关键约定

头文件：`phone/camera/include/raphael_camera_hal.h`

### 4.1 对象模型

- `rch_hal`：一个相机服务实例，加载描述符、管理 sensor 和独占内核设备。
- `rch_sensor_info` / `rch_mode_info`：枚举物理 sensor 和模式（描述符向 HAL 的只读映射）。
- `rch_stream`：一次配置的流；绑定 `sensor_id`、`mode_id`、旋转/镜像、若干输出 `rch_output_cfg`。
- `rch_request`：调用者提交的一帧请求；携带控制参数和每个输出对应的 `CVPixelBufferRef`。
- `rch_frame`：HAL 在 `on_frame` 回调里交付的帧；包含 `pixel_buffer` 和 metadata。

### 4.2 请求/结果模型

- 每帧一个 `rch_request`；`request_id` 由调用者分配，在 `rch_frame.request_id` 回显。
- 预览/录像：调用者保持 `max_inflight`（1–4）个在途请求，`rch_stream_submit()` 不阻塞。
- 拍照：`RCH_REQUEST_FLAG_STILL` + `RCH_CTRL_STILL_CAPTURE`，HAL 在该请求用全分辨率模式重渲染后交付 Still 输出。
- 控制：
  - 曝光/帧长：`RCH_CTRL_EXPOSURE_LINES` / `RCH_CTRL_FRAME_LINES`；AE 自动时用 `RCH_CTRL_AE_ENABLE`。
  - 增益：Q16 定点（`gain * 65536`），避免浮点 ABI 差异。
  - AF：`RCH_CTRL_FOCUS_MODE` + `RCH_CTRL_FOCUS_POSITION` / `RCH_CTRL_AF_WINDOW`。
  - 变焦/方向：`RCH_CTRL_ZOOM`、`RCH_CTRL_ORIENTATION`、`RCH_CTRL_MIRROR`；由 HAL 在渲染时应用，不再绑 `BWPreviewStitcherNode`。
- `rch_stream_submit()` 的 buffer 生命周期：调用者保证传入的 `CVPixelBufferRef` 已 retain；HAL 在入队时 retain，在 `on_frame` 回调返回前 release；调用者在回调内可借用，不能保存到回调外（除非自己 retain）。
- Phase 1 追加的可选 `rch_stream_cfg.acquire_buffers` pull 回调：请求队列为空时由 HAL 工作线程每帧向 bridge 拉取 graph pool buffer；bridge 返回已 retain 的 `CVPixelBufferRef`，HAL 渲染/回调后 release。这样 FigCapture 的 `CVPixelBufferPool` 不必迁进 HAL。
- Phase 1 追加 `rch_stream_set_control()`：供 bridge 属性 setter 立即应用持久控制（变焦、AF 窗口/触发/锁定、方向等），等价于只带控制项的请求。

### 4.3 输出与格式

- 逻辑输出由 `rch_output_cfg.usage` 标记：`PREVIEW` / `STILL` / `VIDEO` / `ANALYSIS` / `DEPTH` / `RAW`，不暴露 Apple 的输出名给 HAL。
- 支持格式：`RCH_PIXEL_420F`（CoreVideo 420f）、`420V`、`BGRA8`、`RAW10`。
- FigCapture bridge 负责把 Apple 的 `PrimaryScaler`、`SecondaryScaler`、`StillImage`、`IntermediateTap`、`Depth` 映射成对应的 `rch_output_cfg`，输出尺寸/格式由 FigCapture 的 `VideoOutputConfigurations` 决定。
- 所有缩放、裁剪、90°/180°/270° 旋转、镜像、色彩空间转换在 HAL 内做；bridge 不做像素搬运。

### 4.4 时间戳与 metadata

- `rch_frame.timestamp_ns`：采集完成时刻，`mach_absolute_time` 换算为纳秒（单调，从 boot 起）。
- `sequence`：流内单调递增；丢帧通过 `RCH_FRAME_FLAG_DROPPED` 显式标记（后续扩展）。
- metadata 至少包含：曝光行数、帧长、模拟/数字增益 Q16、曝光纳秒、lux index、CCT、对焦位置、zoom、flags。
- FigCapture bridge 把 `rch_frame` 映射成 `kFigCaptureStreamMetadata_*` 和 `CMTime`，字段名表继续沿用 `camera_device.c` 现有映射。

### 4.5 错误语义

- 无帧/暂时失败返回 `RCH_ERR_TIMEOUT`/`RCH_ERR_BUSY`，不终止流。
- sensor/I2C/CSI/IFE 致命故障返回 `RCH_ERR_DEVICE` 并触发 `on_error`，由 HAL 负责一次重初始化；连续失败才置流为停止。
- ABI 不匹配由 `RCH_ERR_ABI` 返回；结构体全部以 `struct_size` 开头，后续只追加字段。

## 5. Sensor 描述符格式 v1

Schema：`phone/camera/config/sensors/schema.json`
示例：`imx586.json`、`s5k3t2.json`

### 5.1 字段说明

- `schema`：固定 `raphael-camera-sensor/1`。
- `name` / `display_name` / `id` / `position` / `status`：sensor 身份；`id` 沿用内核现有编号（1=IMX586，2=S5K3T2），后续 OV8856/S5K3L6/GC02M1 依次分配，避免改旧值。
- `i2c`：bus、7-bit 地址、寄存器地址宽度、数据宽度。IMX586 是 16-bit reg addr + 8-bit data（`0x1a`）；S5K3T2 是 16-bit reg addr + 16-bit data（`0x56`）。
- `ident`：上电后读芯片 ID 的寄存器、字节序、mask、期望值。
- `csi`：PHY 编号、lane 数、data type、virtual channel。
- `bayer` / `bit_depth` / `orientation_deg` / `mirror` / `pixel_pitch_um`：物理安装和 RAW 属性；`orientation_deg` 只描述安装方向，不做 iPhone 格式伪装。
- `power`：`sequencer` 指向 board profile 名称；`rails` 列出 RPMh regulator 请求约束；`mclk` 指定 MCLK 序号/频率/GPIO。内核通用 CAM 驱动按 `sequencer` 调用板级上电序列，不再为每颗 sensor 写一份。
- `capabilities`：`ae/awb/af/ois/torch/flash/popup_motor/raw10/raw12`。
- `modes[]`：
  - `width`/`height`/`capture_format`/`bayer`/`bit_depth`/`max_fps`：物理模式；
  - `line_ns`、`frame_lines_min/max`：曝光时序；迁移初期允许 `null`，Phase 2 从内核现有表填入；
  - `gain`：`unity`、`max`、`step`、换算类型（如 `imx_analog_1024`）；
  - `exposure`：`max_lines`、`margin`；
  - `table`：当前指向内核既有表（`source: kernel:sweet_camera_imx586_table` 等），Phase 2 导出为独立寄存器表文件（`raphael-reg-table-v1`）并校验 `sha256`。
- `tuning`：`/redwood/fw/camera-<sensor>.isp` 的路径与格式（`camtuning.py`）。
- `actuator`：`lens_af`（raphael-vcm，0..1023）或 `popup_motor`（DRV8846）。

### 5.2 寄存器表文件（Phase 2 落地）

- 格式版本 `raphael-reg-table-v1`：头部含 magic/版本/stage 数量/条目数；条目 `{uint32 addr, uint32 value, uint32 delay_us, uint8 addr_bits, uint8 data_bits, uint8 stage}`。
- stage 固定为：`power_on`、`mode_init`、`stream_on`、`stream_off`、`power_off`。
- 由 `tools/camtables.py`（待写）从现有内核 C 表/Android OEM blob 导出；内核只保留通用解析器和 `stage` 执行器。
- 校验器：`python tools/check_sensor_descriptors.py`（当前已验证 imx586/s5k3t2 两个描述符通过 schema 校验）。

## 6. 迁移步骤与验收标准

### Phase 0（本次完成）

- 冻结 ABI v1 头文件与传感器描述符 schema v1。
- 生成 imx586/s5k3t2 描述符初稿，标注了未知时序字段为 `null`，避免编造。
- 不改现有构建和镜像，不改变当前 shim-354 行为。

### Phase 1：提取 HAL（用户态重构，不改内核）— 已实装，2026-12-27 实机通过

1. `raphael_camera_hal.c` 已接管：
   - sensor/mode 表（镜像 `config/sensors/*.json`；内核仍按现有 id 1/2 编译期表）；
   - `/dev/hakios-camera` 完整帧读取/prefetch、sensor 选择；
   - AE/AWB/AF + `camera_isp.c` 调色/渲染到调用方 `CVPixelBufferRef`；
   - zoom/rotation/AF window/torch 等持久控制。
2. `camera_device.c` 通过 `fix_hal_bridge.py` 增加薄 bridge：
   - marker `/redwood/fw/raphael-camera-hal` 存在时启用 HAL 路径；缺省仍走旧 worker，避免未验证镜像回归；
   - FigCapture 属性/格式/输出配置、graph pool 获取、handler、metadata 与 still 序列仍在 bridge；
   - HAL 路径保留 `fix_354/357/358/359/360/361/375` 的协议/元数据/几何修复，不改变 Camera.app 侧行为。
3. 测试镜像：`D:\hktmp\k381\shim-381-camera-hal.img`（75,649,024 B，md5 `5289168d7dbff51d9062004ff2b332a6`，基于 379，加入 `camera-userland-202` 的 `libhakios.media.dylib` md5 `a420f5f0cdf5feb27b889e4c7c64a7f1` 与 marker；commit `9d92919`）。
   - 380 首次上机 0 帧根因：bridge `cfg.callback_ctx = o` 传了 `CMBaseObjectRef`，HAL 回调当 `struct stream *` 解引用触发首帧 SIGSEGV；381 改为 `cfg.callback_ctx = s`（`stream_of(o)` 派生存储）后修复。
4. 验收结果（2026-12-27 实机通过，日志 `/private/var/tmp/hakios_media.log` 351,489 B / 3706 行）：
   - `stream: HAL path active` 5 次、`Raphael delivery enter ... hal=1` 32 次、`the first picture given` 3 次、`the photograph is given ... hal=1` 5 次；`cameracaptured` 仅加载 1 次，无崩溃循环；
   - 后摄预览 140 帧 / 18.47 fps；前摄预览 98 帧 / 27.99 fps；`fix_375` 前后摄均转正；
   - 后摄拍照 5 张 StillImage 帧（4224×3168 420f）→ 编码 3845 ms → `DCIM/100APPLE/IMG_0018.HEIC`（721,406 B，解码 3024×4032，笔记本实景非黑图）；
   - 残留：拍照编码完成后 teardown 阶段出现 `BWPhotoEncoderNode handleNodeError err:-16800 captureID:29` / `encoder controller cancel #3`，待下一步清理；
   - 现有 `fix_375` 几何修复先保留作双保险，验证 HAL 等价后再决定是否删除下游 hook。

### Phase 2：内核通用 CAM + 描述符

1. 内核新增 `hakios_camera_desc` 加载器（启动时从 `/redwood/fw/camera/` 读描述符/表，或编译期生成只读表）。
2. 把 `0342–0355` 中 IMX586/S5K3T2 的上电、I2C、PHY、CSID、IFE、前摄电机代码收敛到通用驱动 + board profile。
3. 验收：
   - 不改用户态 ABI，IMX586/S5K3T2 抓帧行为与当前一致；
   - 增加第三颗 sensor 只需新增一个 JSON + 一张寄存器表，不改内核 C 代码（以 OV8856 为试点）。
   - 保持原有恢复/降级路径：任何新描述符解析失败时仍能走旧的静态构建路径（编译开关或保留旧函数）。

### Phase 3：统一预览/拍照/录像并去掉下游 hook

1. 预览、StillImage、录像走同一 HAL stream/request 管线；不同输出只是 `rch_output_cfg` 不同。
2. 让无预览的 `AVCaptureVideoDataOutput`/CLI 会话也能工作：HAL 不依赖 FigCapture 的 preview sink pipeline 存在。
3. 验收：
   - Camera.app 预览、拍照、录像模式均可工作；
   - 第三方 `AVCaptureVideoDataOutput` 测试 App 能拿到帧，无 `Output can't be nil`；
   - `inject_media.c` 中 `BWPreviewStitcherNode`、`BWPhotoEncoderController`、`BWUBNode` 等补丁可作为可选兼容层默认关闭；
   - 所有输出尺寸由 HAL 标准 stream 配置产生，Camera.app 不再触发不支持模式。

### Phase 4：多摄与画质/性能

1. 在描述符体系加入 OV8856（2x tele）、S5K3L6（超广角）、GC02M1（景深/微距）并定义设备角色/逻辑多摄映射。
2. 把 soft ISP 热点（demosaic、缩放、CCM/LSC、YUV 转换）逐步移到 Adreno 640 的 Turnip compute；CPU 版作为 fallback。
3. 前摄 `camera-s5k3t2.isp` tuning 从 Android persist 校准数据生成；补 LSC/CCM，再验收前后摄画质/FPS。

## 7. 迁移原则

- 每阶段独立可回滚：可用 boot-arg/overlay marker 在旧路径与 HAL 新路径间切换。
- 不把测试/诊断代码放进正式 overlay；调试日志继续走 `/private/var/local/hakios.debug` 门控。
- 任何阶段都不能破坏已打通的相机/音频/蓝牙/SIM/Wi-Fi 等硬件服务；不自动重启设备。
- 每次实机验收只改一个变量，日志保留最少必要信息。

## 8. 后续进展（2026-12-27 阶段 382–390）

- **VCM 自动对焦**：内核补丁 `0358-sweet-raphael-camera-vcm.patch`（xnu-320）驱动 DW9763（I2C 0x0c、GPIO83 VAF、DAC 180..579、步进 ≤32 + 回读校验、deinit ramp 到 0），帧头回填 focus/range magic；HAL `position_feedback` 对齐。381 拍照模糊根因是 `HAKIOS_CAMERA_FOCUS` 返回 `ENOTSUP`、VCM 未驱动。
- **AF 驻停（camera 0362）**：低置信峰值进 `AF_HOLD` 不再自动拉风箱，场景变化/手动对焦重新唤醒；冷/热启动全行程 sweep 后细扫。自动恢复会话仅约 5.2 s，`fix_362: focus:` 仍需实际打开相机停留才能观测。
- **预览延迟（camera 0363）**：385 日志 HAL `outputs` 中位 20.8 ms（p90 32.2 ms），处理时间偶发越过 33 ms 帧边界导致掉帧（后摄 ~18.5 fps）。`rch_render_into` 的 `dispatch_apply_f` 分片 8→32，库编译加 `-O3 -fno-math-errno -fno-trapping-math`；CI `camera-userland` run 207 产出 `libhakios.media.dylib` 260,448 B md5 `7535bc70a09b1c07c48f51aed8def5fc`（含 `fix_366: preview render pieces=32`），测试镜像 `shim-388-latency-auto300.img` md5 `450953287bae96dad03c07d4910df083`（保留 387 图标缓存规则，overlay stamp `redwood/fw/latency-overlay-388`）。
- **首启图标缓存**：`shim-387` 让 overlay `.sweet-rm` 保留 `hot0151` purge 标记与 `SpringBoard/IconState.plist`，避免每次换 stamp 触发 IconsCache 清空 / SpringBoard 重建图标导致 `iconservicesagent` 建 Metal device `OutOfMemory(Device)`；实机首启 32+11个 surface、hot-prime 1.4 s。
- **待办**：0363 实机帧率验证、拍照收尾 `-16800`、`fix_375` upright 开销与预览“抢画面”/撕裂、液态玻璃共存、壁纸、Photos 缩略图/连拍回归。

## 9. 阶段 388 实测（2026-12-27）

- **0362 对焦驻停**：5 min 实测命中 7 次低置信 hold（不再自动连扫）、6 次 re-arm、118 行 sweep 采样；`the lens at 540/444 after 15 moves` 触达清晰峰值。多数 hold 后立即 re-arm 来自 AE 在 32.8 ms/30 fps 与 65.9 ms/15 fps 间的 2x brightness 步进，使 level 比达到 2.03–2.33x 越过 `AF_REARM_LEVEL=2.0`。0364 放宽到 3.0x（`d7e5fbf`，CI #208 SUCCESS）尚未刷机。
- **0363 预览渲染**：`dispatch_apply_f` 分片 32 + `-O3` 生效（`fix_366` 日志 1 条），HAL outputs 中位 19.7 ms / p90 30.2（385：20.8/32.2）。低光 15 fps 主因 AE `exposure 65.9 ms`、`frame_lines 6112`、`gain 16x`，并非渲染；亮场 27–30 fps。流重启首帧 1.0–1.9 s 待优化。
- **设备**：`shim-388-latency.img`（md5 `2accb5a2f859fd2b28b28221c7ed170e`，flamereboot=0，保留 387 图标缓存/IconState 规则）已刷入。


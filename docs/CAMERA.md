# 摄像头：IMX586 后摄 + S5K3T2 前摄会话与 iOS 26 CMCapture 预览

Redmi K20 Pro 尊享版（raphael / SM8150-AC）后置主摄 Sony IMX586（CAMW，CSI0 / IFE0 / SMMU）已打通内核 RAW10 常驻会话，并完成 iOS 26.5.2 CMCapture 用户态适配；**2026-12-22 实机验证 Camera.app 后置预览连续 180s 稳定出帧**。前摄 Samsung S5K3T2（CAMF，升降电机 DRV8846）也已完成设备层、front-as-back 与预览链路，**2026-12-24 凌晨实机验证 Camera.app 前摄预览图完整建立并持续出帧（`shim-342ac`）**。**2026-12-27 相机 HAL Phase 1（`shim-381-camera-hal`）实机打通后摄预览 140 帧 / 前摄预览 98 帧 / 后摄拍照 5 帧 StillImage 并编码落盘 `IMG_0018.HEIC`（3024×4032）**。多摄（超广角/长焦/景深）、前摄 tuning、对焦与 fps 优化、录像模式尚待继续。

## 最新进展（2026-12-27）：相机 HAL Phase 1 实机打通（`shim-381-camera-hal`）✅

- **架构**：Android 式分层——内核通用 CAM + sensor 描述符 → 用户态 `raphael_camera_hal`（C ABI v1：sensor/mode、`/dev/hakios-camera` 完整帧/prefetch、AE/AWB/AF/tuning、soft ISP 渲染到 `CVPixelBufferRef`、请求队列与 metadata）→ 薄 `camera_device.c` FigCapture bridge（`phone/camera/fix_hal_bridge.py`）→ `inject_media.c` 仅保留虚拟设备注册与兼容 fixup。Phase 1 用 `/redwood/fw/raphael-camera-hal` marker 门控，缺 marker 时仍走旧 worker；HAL 默认编译期内置 IMX586/S5K3T2 表（`src/camera/raphael_camera_hal.c`），运行时 JSON 描述符与内核通用 CAM 属 Phase 2。
- **源码 / CI**：`saurora37/IOS-26-Hot` 分支 `ci/sb16` commit `9d92919`（`dedac94`/`4d65aa2`/`58bd843` 为 Phase 1 主体）；CI `camera-userland` run 202 SUCCESS → release `camera-userland-202`，`libhakios.media.dylib` 244,032 B md5 `a420f5f0cdf5feb27b889e4c7c64a7f1`。设计文档与源码副本见本仓 [`docs/CAMERA-HAL.md`](CAMERA-HAL.md) 与 [`src/camera/`](../src/camera/)。
- **镜像**：`D:\hktmp\k381\shim-381-camera-hal.img`（75,649,024 B，md5 `5289168d7dbff51d9062004ff2b332a6`，`D:\hktmp\mk381.py`，基于 379 替换 media dylib 并加 HAL marker 与 stamp `redwood/fw/camera-hal-overlay-381`，overlay 137 文件 verify ok）；已 `fastboot flash boot` 刷入。
- **关键根因（380 → 381）**：shim-380 首次上机出现 `HAL path active` 但 0 帧、mediaserverd 15 轮重启循环；日志停在 `frame 1 output gate: graph=255 (hal)` 后 `cameracaptured: library loaded`。根因是 `fix_hal_bridge.py` 在 `stream_begin` 里写 `cfg.callback_ctx = o`（`CMBaseObjectRef` 对象指针），而 `hal_acquire_buffers` / `hal_on_frame` 直接把它当 `struct stream *` 解引用，首帧 `pthread_mutex_lock(&s->lock)` / `output_state()` 读错位内存触发 SIGSEGV。旧 worker 入口本有 `struct stream *s = stream_of(o)`，迁移时漏传派生存储指针；381 改为 `cfg.callback_ctx = s` 后一次通过。
- **实机日志**（`D:\hktmp\fetched\private_var_tmp_hakios_media.log`，351,489 B / 3706 行；旧 380 日志另存 `D:\hktmp\fetched\380_media.log`）：
  - `HAL path active` 5 次、`Raphael delivery enter ... hal=1` 32 次、`the first picture given` 3 次（后摄 SecondaryScaler 1504×1128 420f、前摄 SecondaryScaler 1504×1128 420f、StillImage 4224×3168 420f）、`the photograph is given ... hal=1` 5 次；`cameracaptured: library loaded` 仅 1 次，无 `CRASH`/`SIGSEGV`/`SIGABRT`/`DeviceLost`/panic，无 HAL 控制失败。
  - **后摄预览**：`stream: frames begin (format 0)` → HAL sensor 1（IMX586 4000×3000，prefetch 15,024,120 B）→ `frame 1 output gate: graph=1 (hal)`（PrimaryScaler/SecondaryScaler/StillImage 均 `handler=1 config=1 fields=2 pool=CVPixelBufferPool enabled=1`）→ `Raphael delivery enter: frame=36 output=SecondaryScaler graph=1 hal=1` → `SecondaryScaler: the first picture given (1504x1128 420f)` → `stream: stop (140 frames, 0 pictures given)`；`Raphael output rate: output=SecondaryScaler callbacks=135 elapsed=7253.78 ms fps=18.47`；`fix_375: back 120 frames upright, avg 53.3 ms/frame (18.8 fps)`。
  - **前摄预览**：HAL sensor 2（S5K3T2 2592×1940，prefetch 6,301,240 B）→ `SecondaryScaler: the first picture given (1504x1128 420f)` → `stream: stop (98 frames, 0 pictures given)`；`callbacks=97 elapsed=3430.31 ms fps=27.99`；`fix_375: front 90 frames upright`（约 28.6 fps）。
  - **后摄拍照**：`StillImageCaptureNow: fix_360: the photograph: 5 frames to give (pre=1 unified=4)` → `StillImage: graph pool buffer 4224x3168 420f planes=2 row-bytes=6340` → 5 帧 StillImage 交付（frame 378–382，`the photograph is given` 计数 1→5）→ `fix_366 controller requestForInput #1 ... err=0` → `fix_364 encoder delegate finish #1 ... err=(nil)` → `fix_359: big picture out of BWPhotoEncoderNode (4224x3168) ... dst=BWStillImageSampleBufferSinkNode` → `a photograph of 4224x3168 encoded in 3845 ms` → `stream: stop (111 frames, 5 pictures given)`。`fix_375: back 150/180/210/240 frames upright`。
  - **照片落盘**：HFS `/private/var/mobile/Media/DCIM/100APPLE/IMG_0018.HEIC`（721,406 B / 177 blocks，cnid 2334455）→ `D:\hktmp\fetched\private_var_mobile_Media_DCIM_100APPLE_IMG_0018.HEIC`；HEIF 解码 3024×4032，EXIF `Make=Apple` / `Model=iPhone 11 Pro` / `Software=26.5.2` / `LensModel=iPhone 11 Pro back camera`；缩略图 `D:\hktmp\fetched\IMG_0018_preview.jpg` 可见笔记本屏幕实景（非黑图/花屏，略虚焦）。
  - **残留错误**：日志尾部 `fix_362: BWUBNode bypass #5 skips seq=4 pre=0` 后 5 次 `fix_366: BWUBNode handleNodeError ... err:-16800 captureID:29, captureType=10`、`fix_365: BWPhotoEncoderNode handleNodeError ... err:-16800 captureID:29` 与 `encoder controller cancel #3`；照片已在 3845 ms 编码完成并落盘，判断为拍照完成/graph teardown 后二次请求或收尾时序问题，下一步排查清理。
- **状态**：设备 `2b9a8d7e` 在 TWRP（adb 5039），boot 为 shim-381。下一步：① 清 `-16800` 收尾；② 验证 Photos 图库缩略图、连拍、前后摄拍照；③ Phase 2（内核通用 CAM + 运行时 JSON sensor 描述符）；④ 前摄 tuning / 对焦 / 录像模式。

## 历史进展（2026-12-24）：Camera.app 前摄预览图完整打通 + 持续出帧（`shim-342ac`）✅

- **镜像 / 库**：`shim-342ac-audiopatch.img`（87,539,712 B，md5 `56cd946e7d6a09b7790ae28afac809fd`，打包脚本 `mk342ac_camera.py`，overlay 55 文件）；`libhakios.media.dylib`（182,128 B，md5 `e6b7385fb2114ea9e059dc8b1d4168d6`）由 `camera-userland-111`（193,536 B）二进制 patch + `rcodesign 0.29.0` ad-hoc 重签：文件 `0x7ac8` 的 `b.ne #0x7af8`（`81 01 00 54`）改为 NOP（`1f 20 03 d5`），让 `audio_source_start` 任意失败都清 `*error` 并返回 YES。
- **实机日志（`D:\hktmp\fetched\private_var_tmp_hakios_media.log`，250,228 B；`private_var_local_mtl2.log` 4,005 B）**：
  - `probe metalDevice cls=FigMetalContext -> CMMTLDevice`、`probe MTLCreateSystemDefaultDevice -> NativeBridgeMetalDevice (matched=1)`；`MTL2[58 cameracaptured]: device Turnip Adreno (TM) 640`
  - `probe previewInit ... name=Front Camera Preview Sink Pipeline`、`dev=2`；所有 `connect` 输出非零（`BWPixelTransferNode` / `BWPreviewStitcherNode` / `BWImageQueueSinkNode` 等），全日志 `out=0x0` 计数 **0**
  - `BWAudioSourceNode errcode=0 (0x0)`；`graph commit ok=1` / `graph start ok=1`；`graph stop` 计数 **0**；`firstFrame timedOut=0`
  - 持续出帧约 2 分钟：末条 `frame timing: sequence=759 ... outputs=211.68 total=215.44 ms graph=1 delivered=721`；`output rate callbacks=600 elapsed=121007.71 ms fps=4.95`；无 `CRASH cameracaptured` / sflassert；`stream: stop` 仅启动前 `0/0/36 frames` 过渡
- **修复链（342z → 342aa → 342ac）**：
  1. **342z（`camera-userland-109`，`fix_351` preview lookup fallback）**：`previewSinkPipelineWithSourceID:sourceDeviceType:` 找不到时回退到 `last_added_preview`，`graph=1` 出帧 631、burst 5.9–11.9 fps；但 `FigCapturePreviewSinkPipeline` 字段 `q[0x28..0xf8]` / `_videoThumbnailSinkOutput(+0xb8)` 全零，仍有 `connect out=0x0(nil)->BWPixelTransferNode`。
  2. **342aa（`camera-userland-111` + `mtl2-clients` 允许 cameracaptured）**：反汇编定位 `_buildVideoPreviewSinkPipeline` 因 `metalDevice`/command queue 为 nil 提前断言返回 0；根因是 `/private/var/local/mtl2-clients` 旧值 `*\n-cameracaptured\n-PosterBoard\n` 把相机排除在 HotMetal2 外。改为 `*\n-PosterBoard\n` 后 Metal/Turnip 就绪、pipeline 连接全部建立、`out=0x0`=0、`firstFrame timedOut=0`；但每约 1s 被 `BWAudioSourceNode start errcode=561145203 (0x21726573)` 打停（`graph stop` 20 次，burst 内 9–12fps、整体 ~2.5fps）。
  3. **342ac（吞掉音频源启动失败）**：`audio_source_start` hook 由只吞 `ERROR_NO_SUCH_THING` (`'nope'`) 改为吞任意 start 失败（清 error 返回 YES）。源码补丁 `phone/camera/fix_353.py` + `build.sh` 已推 `saurora37/IOS-26-Hot` 分支 `ci/sb16`（commit `56637ec1`）；因 GitHub macOS runner 连续 15min 未分配（run 113/114 超时，workflow 改 `macos-15` commit `5af08ba9` 仍排队），先用上述离线二进制 patch + 重签实机验证。
- **前摄设备层历史（0352–0355 / shim-333 / shim-339d–g）**：S5K3T2 上电/升降电机 DRV8846 打通（shim-333 16/16 轮 `motor-up/down/restore=1`）；Camera.app 偏好 `CaptureDevice=1` 触发 SpringBoard SIG5，改走 front-as-back marker（`/redwood/fw/raphael-camera-front-as-back`）；339f `_Block_copy` trampoline 栈槽修复后无 `cameracaptured` SIGBUS。
- **仍待做**：预览 fps 约 5 优化（每帧 outputs ~212–239ms）；`adjustEvmPyramidColor` compute pipeline 被 Turnip `Imageblocks NotImplemented` 拒绝但不阻断预览；拍照快门（StillImage→JPEG/HEIC 落盘）、相机 UI 目视/长稳、前摄色彩 tuning `camera-s5k3t2.isp` 注入；等 runner 恢复后重跑 `camera-userland` 验证 `fix_353` 源码构建。

## 历史进展（2026-12-22）：Camera.app 后置预览稳定出帧 ✅

- **镜像 / 库**：`shim-325-cleanlog-auto180.img`（84,901,888 B，md5 `b30bcd24894e7d0fa8ecb81ea3a8c890`）；`libhakios.media.dylib` 来自 `camera-userland-71`（177,856 B，md5 `4987b63214990ddbe4c27a21727a751a`，CI run 71 / release `camera-userland-71`）。
- **实机日志**：clean boot `/private/var/tmp/hakios_media.log` 3154 行（overlay `.sweet-rm` 每次 boot 清空旧日志），全程 0 次 `Terminating app`、无 `Output can't be nil`。
  - `verifyAll bypass props=0 ids=SecondaryScaler,PrimaryScaler,StillImage`
  - `sourceStart node=BWMultiStreamCameraSourceNode errcode=0 (0x0)` ×2；`BWAudioSourceNode errcode=561145203 (0x21726573)` 与 `graphFinish ... errcode=561145203` 只记录不崩溃
  - `PrimaryScaler: the first picture given (2212x1660 420f)`、`SecondaryScaler: the first picture given (1504x1128 420f)`
  - `Raphael output rate`：300 帧 9.68 fps（30.89s）→ 600 帧 6.87 fps（87.13s）→ 900 帧 5.90 fps（152.25s）；日志末 frame 972、delivered 935 仍在出帧，180s 到点自动重启
- **修复链**：
  1. `verifyAll` 旁路从只打 `mediaserverd` 扩到所有进程（`cameracaptured` 的 `verifyColorSpaceAll` 内联 patch 生效），graph 能构建并 commit。
  2. `probe_fig_graph_src_start` 第三参是整数 errorcode，不是 NSError；`probe_fig_graph_finish` 同理。改为 `long/int error_code` 后 `0x21726573` 不再被当对象调用 `description`（旧崩溃 `EXC_BAD_ACCESS at 0x21726573` / 线程 `com.apple.bwgraph.start-sources`）。两个修复合并进 `phone/camera/ios26-srcstartfix.patch`（commit `0bd70c3595d940fb8b138b57d490aa4d19022dad`，已推 `IOS-26-Hot` 分支 `ci/0342-audio`）。
  3. `Output can't be nil` 根因是**无预览 sink 的 AVCaptureSession**（旧诊断 job `com.hakios.camsession` / `com.hakios.camprobe`）走 `thumbnailSinkConfiguration` 时 `[previewSinkPipeline videoThumbnailSinkOutput]` 为 nil，`-[FigCaptureVideoThumbnailSinkPipeline initWithGraph:name:videoSourceOutput:...]` 断言。移除这两个 job 后 Camera.app 全程无该异常。
  4. `com.hakios.camlaunch` 只保留 `RunAtLoad=True`、去掉 `StartInterval=30`（避免每 30s 重开 Camera.app 只跑 24–52 帧就打断预览）。
- **待做**：① 拍照快门（StillImage→JPEG/HEIC 落盘）实测；② fps 5.9–9.7 优化（关闭每帧高频日志/缩输出尺寸 A/B）；③ 无预览第三方 App 的 `FigCaptureVideoThumbnailSinkPipeline` nil output 防护；④ 前摄/镜头切换/色彩验收。

## 实机结果（`shim-245` / `log245`：内核常驻 RAW10 会话）

- 内核：`raphael-camera: persistent rear session enabled; pool=45121536, slot=15040512 bytes`
- 启动：`session=1 start=1, persistent sensor/PHY, three reserved slots; setup=159 ms`
- 读帧：`session read=1 seq=1 slot=1 total=666 ms`、`read=2 seq=2 slot=0 total=28 ms`、`read=3 seq=3 slot=1 total=38 ms`
- 收尾：`session=1 end ok=1 stopped=1 cleanup=1 completed=77 delivered=6 elapsed=4231 ms`
- 三槽内容：`slotdata[0] at=0x40001000 raw0=f1010f70f0f100f zero=74007 written-rows=3000`、`slotdata[1] at=0x40e59000 raw0=1010106010101010 zero=73560 written-rows=3000`、`slotdata[2] at=0x41cb1000 raw0=1010100010101010 zero=73771 written-rows=3000`
- 用户态 `camera_test raw 5 noae noawb`：`5 frames of 5 (0 skipped) in 3.9 s`、`the picture (2000x1500 NV12) made in 340.3 ms`
- 同轮 `log245` 到 203 s 未出现 GPU SMMU hang / fence fault（旧 242/244 在 41/44 s 出现）。

## 定位过程：冷读对照 → 0349 修复

1. `shim-242`（kernel-260）证实 **iOS 26 launchd 只认 `/System/Library/xpc/launchd.plist` 缓存**：只在 `/System/Library/LaunchDaemons/` 放 `com.hakios.cameratest.plist` 不会执行 `camera_test`。
2. `shim-243` 把 `com.hakios.cameratest` 写入 launchd.plist 缓存后 launchd 成功执行 `camera_test`，但 0347 常驻会话失败：`session content drop=1..3 zero=0 written-rows=0`、`completed=11 delivered=0`，三槽全是 0xa5 哨兵。
3. `shim-244` 冷读对照（无 `cam_session`）：`real RAW DMA CANDIDATE ... changed=14996578 zero=77380 written-rows=3000 ... export frames=1`、`5 frames of 5 (0 skipped) in 7.1 s`、`picture 455.2 ms`。证明 **IMX586→CSID→IFE→SMMU→CPU** 底层链路可用，问题在 0347 会话实现。
4. 0349 改法：会话改为在 **WM_DONE** 时切换下一槽（复用冷读已验证的顺序，不在 SOF 改 `WM0_IMAGE_ADDR`）；槽数据地址加 `CAM_HEADER_BYTES`（`0x40001000/0x40E59000/0x41CB1000`，与冷读首地址一致）；重写 `sweet_camera_queue.h` 为 WM_DONE 驱动队列；结束时输出每槽 `slotdata[]` 诊断。

## 补丁 / CI / 镜像校验（0349 / kernel-261 阶段）

- 补丁：`0349-sweet-raphael-camera-session-wmdone.patch`，7,494 B，md5 `f5ba485d9cad9d73136e388627b78296`，CDN https://aka.doubaocdn.com/s/pIIiyXwUB9
- fetch 脚本：`xnu/patches-26/0349a-fetch-camera.sh`，已推 `saurora37/IOS-26-Hot` 分支 `ci/0342-audio` commit `5b6c51f8d2c63ccc9caaea4d250ff644dc44a49d`
- CI run261 SUCCESS → release `xnu-261`：`kernel.development.sweet` 21,875,144 B md5 `2af4072eb243e736afdeadc69d10c6b1`
- `shim-245-cam5-sess-autocam-k261-auto150.img`：84,082,688 B md5 `256450de1f0d09bd9cd21a9f1fdb4245`（`cam_session=1`、launchd 自动 `camera_test raw 5 noae noawb`、`flamereboot=150`）
- `shim-246-cam5-sess-autocam-k261-stay.img`：84,082,688 B md5 `4613ec298235219573d954abe3f18a03`（同 245，仅 `flamereboot=0`，留在系统供看屏）
- `shim-243` / `shim-244` 与 `log243/244/245` 均归档在 `03-iOS26镜像/raphael-camera-k261/`（本地工作区，不含 Apple 系统文件）。

## 仍待做

- 实测 Camera.app 拍照快门（StillImage→JPEG/HEIC 落盘）；注意不要再启用无预览 CLI 会话（会触发 `Output can't be nil`）。
- 优化预览 fps（后摄 5.9–9.7、前摄约 5 → 目标 15–30 fps）。
- 若需支持第三方/无预览相机 App，修 `FigCaptureVideoThumbnailSinkPipeline` 对 nil `videoSourceOutput` 的处理。
- 前摄色彩 tuning（`camera-s5k3t2.isp` 注入）、长焦 OV8856、超广角 S5K3L6、对焦/曝光闭环与色彩验收；前摄预览链路已通（见上 `shim-342ac`）。

---

## 2026-12-25 深夜：Camera.app 端到端自动拍照打通（shim-347f / sbopen v49）✅

- **结果**：Camera.app 自动拉起并保持 `UIApplicationStateActive`（`APPSTATE state=0`、`UIWindowScene act=0`、`preview_hidden=0`、`snapshot=0`）；t40/t90/t134 三次快门 + t68/t112 两次前后摄切换均执行；StillImage 链编码 HEIC 并落盘 + Photos 入库。
- **镜像/源码**：`shim-347f-camera-v49.img`（87,699,456 B，md5 `1886710c80afe509f9732784604bb70f`，`camera-userland-184`，libsbopen md5 `ae9e0524050bf1ac0699576fc011422a`），源码 `phone/camera/sbopen_v49.m`（`saurora37/IOS-26-Hot` 分支 `ci/sb16` commit `159fc94`）。
- **激活关键（v49）**：每轮 keepalive 调 `SBBacklightController -preventIdleSleep` 并调 `SBIdleTimerGlobalCoordinator -acquireIdleTimerDisableAssertionForReason:` 持有 `BSSimpleAssertion`（日志 `SBIDLE acquire assertion=... cls=BSSimpleAssertion`、`idleDisabled=1`）。v48 只点亮屏幕、不持 idle assertion 时 Camera 仍是 `state=1 (Inactive)`。
- **照片**：DCIM 新增 `IMG_0006/0007/0008.HEIC`（1,217,814 / 5,739,546 / 1,221,588 B，解码 3024×4032，EXIF `iPhone 11 Pro`，DateTime 11:22:06/11:22:55/11:23:39）；`Photos.sqlite` `ZASSET Z_PK=6/7/8` 已注册。
- **画面**：#2 Front `IMG_0007` 为正常室内实景（RGB 均值 78/65/76、std 46/42/47、范围 0–255）；#1/#3 Back `IMG_0006/0008` 全黑是手机平放桌面、IMX586 被遮住（同期 `Raphael AE ... mean=0.55 bright=8.00`），不是编码/传感器链路故障。
- **编码链日志**：`fix_369 inputForStill #1 Back / #2 Front / #3 Back` stream 均非 nil；`a photograph of 4032x3024 encoded in 2542/3594/2823 ms`；`fix_364 encoder delegate finish #3 ... err=(nil)`。`fix_368` 的 fallback 日志来自其它调用者枚举其它端口；#2 实际匹配 `PortTypeFront`。
- **前后摄预览/切换**：IMX586 1003 帧（14.77 fps）→ S5K3T2 606 帧（14.63 fps）→ IMX586 600+ 帧（14.54 fps），无 CRASH。
- **仍待**：后摄朝上补拍实景确认；Camera.app 桌面/搜索图标缺失；前摄 `camera-s5k3t2.isp` tuning。


---

## 2026-12-26：预览几何偏移修复 `fix_375`（后摄 / 前摄转正）✅

- **现象**：Camera.app 预览出现明显偏移，像竖着手机拍的横画面。
- **根因**：`BWPreviewStitcherNode` 收到原生 pipeline transform（后摄 `0,90,1126,2500`、前摄 `1,270,1126,2500`），但输出 1126×2500 画布时把原始 1504×1128 帧未旋转拉伸成 1126×1504 band 贴在 y=336..1839，其余为黑；像素未按 `_outputTransform` 旋转。
- **修复**：`phone/camera/src/inject_media.c` 的 `fix_375_stitcher_fixup` 在 `BWNodeOutput emitSampleBuffer:` 出口拦截 `BWPreviewStitcherNode` 输出原地重采样：后摄 `by=1202.7-xo*0.8021333`，前摄（rot=270/flipV=1）`by=300.3+xo*0.8021333`（顺时针 90°+水平镜像），`bx=(yo+0.5)*0.4504-0.5`；Y 3 线程、UV 主线程。注意 `by` 是 band 内行号（0..1503），不要再加减画布偏移 336。
- **源码/CI**：`saurora37/IOS-26-Hot` 分支 `ci/sb16` commit `df9fd8f`；CI `camera-userland` run 192 → release `camera-userland-192`，`libhakios.media.dylib` 210,080 B md5 `84817e4941b851c83745d671ab8dea16`。
- **实机验证**：
  - 352 后摄修复帧对参考 mean abs diff 2.21 / rms 3.93；
  - 353（临时把相机偏好设为 1 前摄）实机 366s：back→front→back，前摄 1050+ 帧（约 25 fps）、后摄 1620 帧；`fixed_front` 与离线公式随机 5000 点 mean abs diff 0.74/255；
  - 354 收尾镜像 `shim-354-camera-preview-release.img`（87,924,736 B md5 `cc5f138c6cea9714dfb58924486d34d4`）：实机 366s back（~14.7–15.2 fps，低光段 ~10 fps）→ front（~22–25 fps）→ back，0 CRASH / 0 DeviceLost / 0 GPU hang / 0 panic；恢复 `CAMUserPreferenceCaptureDevice=0`。
  - 旧记录「`CAMUserPreferenceCaptureDevice=1` 会触发 SpringBoard 崩溃风暴」在 334/337 旧栈出现；当前 sbopen v49 组合下偏好 1 可正常前摄启动。
- **仍待**：Camera 图标/LaunchServices、前摄 tuning `camera-s5k3t2.isp`、后摄朝上实拍。

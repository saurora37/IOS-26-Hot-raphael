# 摄像头：IMX586 常驻后摄会话 + iOS 26 CMCapture 预览

Redmi K20 Pro 尊享版（raphael / SM8150-AC）后置主摄 Sony IMX586（CAMW，CSI0 / IFE0 / SMMU）已打通内核 RAW10 常驻会话，并完成 iOS 26.5.2 CMCapture 用户态适配；**2026-12-22 实机验证 Camera.app 后置预览连续 180s 稳定出帧**（见下）。拍照快门/JPEG 落盘、前摄 / 长焦 / 超广角 / 对焦尚待接通。

## 最新进展（2026-12-22）：Camera.app 后置预览稳定出帧 ✅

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
- 优化预览 fps（5.9–9.7 → 目标 15–30 fps）。
- 若需支持第三方/无预览相机 App，修 `FigCaptureVideoThumbnailSinkPipeline` 对 nil `videoSourceOutput` 的处理。
- 前摄 S5K3T2、长焦 OV8856、超广角 S5K3L6、对焦/曝光闭环与色彩验收。

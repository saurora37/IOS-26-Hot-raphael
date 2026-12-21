# 摄像头：IMX586 常驻后摄会话（0349 / kernel-261）

![IOS-26-HOT · RAPHAEL — IMX586 camera online](https://aka.doubaocdn.com/s/A20pmizAg4)

Redmi K20 Pro 尊享版（raphael / SM8150-AC）后置主摄 Sony IMX586（CAMW，CSI0 / IFE0 / SMMU）已在实机跑通 **常驻会话 RAW10 采集**：内核 worker 保持 sensor、时钟、PHY0、CSID0、RDI0、IFE0、SMMU 常驻，连续 30 fps RAW10 写入 3 个预留槽，用户态 `/dev/hakios-camera` 每次 read 直接拷贝完整槽。当前仍是 RAW10→host 通路，iOS Camera 应用 UI、前摄 / 长焦 / 超广角 / 对焦尚未接通。

## 实机结果（`shim-245` / `log245`）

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

## 补丁 / CI / 镜像校验

- 补丁：`0349-sweet-raphael-camera-session-wmdone.patch`，7,494 B，md5 `f5ba485d9cad9d73136e388627b78296`，CDN https://aka.doubaocdn.com/s/pIIiyXwUB9
- fetch 脚本：`xnu/patches-26/0349a-fetch-camera.sh`，已推 `saurora37/IOS-26-Hot` 分支 `ci/0342-audio` commit `5b6c51f8d2c63ccc9caaea4d250ff644dc44a49d`
- CI run261 SUCCESS → release `xnu-261`：`kernel.development.sweet` 21,875,144 B md5 `2af4072eb243e736afdeadc69d10c6b1`
- `shim-245-cam5-sess-autocam-k261-auto150.img`：84,082,688 B md5 `256450de1f0d09bd9cd21a9f1fdb4245`（`cam_session=1`、launchd 自动 `camera_test raw 5 noae noawb`、`flamereboot=150`）
- `shim-246-cam5-sess-autocam-k261-stay.img`：84,082,688 B md5 `4613ec298235219573d954abe3f18a03`（同 245，仅 `flamereboot=0`，留在系统供看屏）
- `shim-243` / `shim-244` 与 `log243/244/245` 均归档在 `03-iOS26镜像/raphael-camera-k261/`（本地工作区，不含 Apple 系统文件）。

## 仍待做

- 用户肉眼确认 0348 + kernel-261 下底部/偶发白噪点带是否消失；继续 GPU / SpringBoard 长期稳定。
- 把 IMX586 RAW10 接入 iOS 摄像头栈（ISP 调色 `/redwood/fw/camera-imx586.isp`、mediaserverd / camera_avtest、Camera UI）。
- 前摄 S5K3T2、长焦 OV8856、超广角 S5K3L6、对焦/曝光闭环。

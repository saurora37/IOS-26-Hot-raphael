# GPU / Turnip（raphael）

> 更新：2026-12-21。对应实验仓 `saurora37/IOS-26-Hot` 分支 `ci/0342-audio` commit `a1ae3abb`，CI workflow `turnip-fix.yml`，release `turnip-fix-10`。

## 问题

- 历史现象：SpringBoard / iconservicesagent / backboardd 反复 `DeviceLost`，`backboardd ogl-context.cpp:1186 push_surface` 断言；0348 已修复白噪点带（staging memcpy 后目标 dcache clean）。
- log266（旧 Turnip）：`fence 285, done 269, smmu fsr 2 far 120340c080 fsynr0 70003`，随后批量 `DeviceLost`。
- log267（0350 诊断内核，71.535s）：`fence 662, done 651, smmu fsr 2 far 80 fsynr0 70002`，`fault-diag: far 80 l1[0]=108b01003 l2[0]=0 l3[0]=0 pte=0 pt_next 222`，`window 0 active 0 n 512`（active 槽满），随后批量 `DeviceLost`。故障地址都以 `0x80` 结尾，符合 BO/描述符基址为 0 或已失效 + 偏移 `0x80`。

## 根因与修法（turnip 0351）

- **CI Turnip 缓存过旧**：`userland.yml` 的 Turnip 缓存 key 只含 UniXNU Oct 26 `cd1b9757`，不含后续 UniXNU 版本变化，长期复用旧 `libvulkan_freedreno.dylib`（sha1 `92e9f25b36b35c8382d8a22d984cf3f2fabf68e4`）；当前 UniXNU main 的 39 个 patch 与旧 `phone/turnip/NativeAdrenoABI.h` 不兼容。
- **BO 生命周期竞态**：`darwin_bo_finish()` 解锁 `retire->lock` 后才 `memset(bo, 0, sizeof(*bo))`；在此期间另一线程可能通过 BO cache 或内核 `BoAlloc` 复用同一 handle 并填充同一 BO 条目，随后被旧 finish 的 memset 清零 → 提交的命令流把 GPU 送到 `0 + offset`。
- **修法**：固定 UniXNU `cd1b9757fd5d730bf85aabb37a4bce729ede9e58` + Mesa `85fda3b36405bcaea8bffc64aa4f2651dc90770d` 基线，从上游 Nov 16 `1ded1891` 后移植 [`0110-bo-finish-clears-under-lock.patch`](../patches/0110-bo-finish-clears-under-lock.patch)：`darwin_bo_finish` 在持 `retire->lock` 时先 `const struct tu_bo gone = *bo; memset(bo, 0, sizeof(*bo));`，再做 `darwin_reap_locked`；retire entry 用 `gone.*`；删除 unlock 后的 `memset`。

## CI 构建（`turnip-fix.yml`）

- `runs-on: macos-15-intel`（arm64 macOS runner 队列基本不可用，不要用）；`timeout-minutes: 60`，`concurrency` cancel-in-progress。
- 工具链：brew 仅装 `ninja bison flex`；glslang 用 Khronos 预编译 `glslang-16.7.0-macos-universal-release.zip`（zip 内 `bin/glslangValidator` 是指向 `bin/glslang` 的符号链接，需 `find \( -type f -o -type l \)` 并同时 `chmod +x glslang glslangValidator`；`brew install glslang spirv-tools` 会源码编译 >20 分钟卡 setup）。
- 流程：fetch pinned UniXNU + Mesa（优先 GitHub `mirror/mesa`）→ apply UniXNU 9 个 Mesa patch（`scripts/data/adreno-compiler-inputs.json`）+ `phone/turnip/patches/0100-sweet-fetch-gmem-min-draws.patch` + `tools/turnip-patches/0110-bo-finish-clears-under-lock.patch` → venv `meson mako pyyaml packaging` → `sh tools/build-turnip-ios.sh ios` → `strip -x` + `codesign -f -s -` → release `turnip-fix-${GITHUB_RUN_NUMBER}` 资产 `libvulkan_freedreno.dylib`。
- run #10 SUCCESS：`libvulkan_freedreno.dylib` 17,276,784 B，sha1 `1B31F815E9FE7948BE0E07E0BA8280534DF9DD79`，md5 `fcc2109126cdcb1423a830c84158b008`。
- 失败排障：job 页 HTML 自带 annotations（`turnip-build-fail` / `turnip-script-fail` 摘要含 `configure-ios.log`/`build-ios.log` 末尾 3500 字符）；build 脚本必须 `set +e; cmd; rc=$?; set -e` 捕获 rc，`if ! cmd` 会吞掉失败码。

## 实机验证（shim-268，2026-12-21）

- 镜像：`shim-268-turnip-bolock-auto180.img` 84,082,688 B md5 `703e432a6ee1f1e67ed56cc154368118`（模板 shim-267：high GPU pool + MTL2 console + 音频/相机/蓝牙 overlay + 0350 诊断内核）；`fastboot boot` 后 180s 自动回 fastboot，再 boot `rec-12.img` 进 TWRP（adb 5037）拉 ring268/log268。
- log268 运行 1539.137→1758.598s（`flamereboot=180` 于 1719.339s 触发）：

| 关键字 | log267（旧 Turnip） | log268（新 Turnip 0110） |
|---|---:|---:|
| `smmu fsr` | 1 | **0** |
| `fence wait` | 2 | **0** |
| `DeviceLost` | 17 | **0** |
| `fault-diag` | 2 | **0** |
| `commandBuffer refused` | 5 | **0** |
| `buffer refused` | 7 | **0** |
| `surface import refused` | 1 | **0** |
| `no-copy` | 1 | **0** |

- MTL2 显示 backboardd / SpringBoard / iconservicesagent 均加载 `libvulkan_freedreno` 并建 `Turnip Adreno (TM) 640`；iconservicesagent 最高 662 submits/5s、GPU busy 27%，backboardd present 正常；三进程零崩溃、`assert=0`（仅 analyticsd 6、MessagesBlastDoo 9、bluetoothd 1 基线崩溃）。**启动/桌面渲染 180s 未再触发 SMMU fault/DeviceLost。**
- stay 版 `shim-268-turnip-bolock-stay.img`（md5 `2d2efbb705b30ccd491e04b76235c8b4`，`flamereboot=0`）已打包待交互长测（打开 App/滑动/多任务），确认长期稳定及 `ogl-context push_surface` 断言是否复现。

## 待办

1. stay 版交互长测：复测取日志后看 `smmu fsr`/`fence wait`/`DeviceLost`/`push_surface`/`assert`；若稳定则 GPU 方向收口。
2. 若交互后仍 fault：先确认新 dylib 真被加载（sha1/strings/MTL2 日志），再扩展 0350 诊断（打印 `ib1` 窗口 active/trace、`gpu_active` 扩容 >512、dump IB）。
3. 60 fps 呈现优化（当前 GPU staging 18–52 fps）；`backboardd ogl-context.cpp:1186 push_surface` 断言任务 #43。
4. 新 dylib 仅替换 `HotMetal2.bundle` 内单成员，bundle `_CodeSignature/CodeResources` 未重签；shim-268 实测 dyld 正常加载，后续重打镜像保留注意。
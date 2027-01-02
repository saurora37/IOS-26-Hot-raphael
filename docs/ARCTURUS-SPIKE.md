# Arcturus Engine 移植评估（限时 spike）

> 状态：2026-12-31 · 评估分支 `arcturus-spike` · **S1/S2/S3 实机通过（probe 226 ok / 4 FAIL，0 GPU hang/fault/reset）** · 不修改正式镜像 / 不改生产 GPU 路线；最新实机结果见第 8 节
>
> 目标：判定 HakiOS 的 Arcturus Engine（原生 Metal 驱动）能否接到 raphael 现有 `SweetAccelerator` 上，先产出编译依赖清单与 `BoardGPU` ↔ `SweetAccelerator` 对照表，再用最小代价做编译/运行时/离屏验证。

## 1. 结论先行

- **方向可行，先做用户态薄 shim，不先动内核。** Arcturus 核心只通过 `Transport` 抽象发 12 个 `BoardGPU` 请求（另加可选的 `0x7a BootProgress`），与 IOKit 的唯一接触点在 `src/iokit_transport.cpp`；把这一层换成 `src/sweet_transport.cpp`，用现有 `SweetAccelerator` 的 NativeAdreno ABI v1（`IOServiceOpen` type `0x4147` / `2`）即可启动，不需要等 NativeMetal 的上游 ABI v2（3104 B submit / 17–21 号方法）。
- **关键缺口在 IOSurface。** `kHakiosSurface` 在 HakiOS 里由内核直接拿 IOSurface 的 memory descriptor，带 header 偏移、`offset` 元数据、尾部多映射 `4*rowBytes + PAGE_SIZE` 防止 GPU 越界读；Sweet 的 `BoImport` 只能钉住调用者自己的地址区间。第一版 shim 用 `IOSurfaceLookup` + `BoImport` 做探针/离屏验证；SpringBoard 真正的窗口表面若触发越界读或 import 失败，再加一个内核侧 `IOSurfaceID → BO` 适配请求作为兜底。
- **A640 参数补丁已有现成答案。** HakiOS 上游 `af2c289` 的 Arcturus 仍是 A635 表（`kChipId=0x06030500`、512 KiB GMEM、LPAC 开启）；hotdogb 的 A640 补丁序列在**同一 upstream pin**上逐一 clean apply，包含 `kChipId=0x06040001`、1 MB GMEM、`kGmemBase=0x100000`、`RB_CCU_CNTL=0x7c400000`、无 LPAC、fibers 8192、cubic 回退、GMEM blur 阈值 9、shader 控制流折叠/异步编译等。
- **VM 不能编 iOS bundle。** 当前 Linux VM 只有 `g++/make/meson/ninja/python3`，缺 Xcode clang、iPhoneOS SDK、`xnu-deps` 的 `xnu-clang`、`ldid`、`llvm-ar/llvm-objcopy`、`pacstrip`；iOS 26 arm64e 编译应放 macOS-15 runner（hotdogb CI 同款）或等价 macOS 环境。

## 2. 上游与验证基线

| 项 | 值 |
|---|---|
| HakiOS 上游 | `oosexgang/hakios-xnu-kernel` 分支 `common`，pin `af2c28996adea7dabcc63fe323a8170e1e8b9dd3`（2026-12-19） |
| hotdogb 参考仓 | `mingmingzhichu/hackios-hotdogb`，`8d167a043d2fb306832676e1eb96a7ebd5cd2663`（2026-12-30），其 `devices/hotdogb/UPSTREAM` 同为 `af2c28996...` |
| Arcturus 路径 | `graphics/arcturus/`，MIT，272 个文件约 11 MB（不含构建输出） |
| 本机 host 自测（未打补丁） | `make test CXX=g++ -j4` → **324 tests, 0 failed checks**（fake GPU，无 Mesa） |
| 本机可复现性 | `g++/make/meson/ninja/python3` 可用；`clang/clang++/ld64.lld/llvm-ar/ldid/pacstrip/theos/xnu-deps` 均无 |

### 2.1 A640 补丁序列（hotdogb，按此顺序）

在 `graphics/arcturus` 树上对 `af2c289` 逐一 `git apply` 验证：

| 顺序 | 补丁 | SHA-256 | 作用 |
|---|---|---|---|
| 1 | `arcturus-a6xx-fui.patch` | `3d4f8036…c95ef` | clang `constexpr fui()` 改用 `__builtin_bit_cast`（Xcode clang 必需） |
| 2 | `arcturus-a640.patch` | `122c0ddc…ce683` | A640 全量常量：chip id/GMEM 1 MB/无 LPAC/fibers/指令缓存/cubic 回退/设备名 |
| 3 | `arcturus-spec-defer.patch` | `c396374c…2106` | shader specialization 延迟（40 ms 内第二次才编译，最多 8 个） |
| 4 | `arcturus-gmem-base.patch` | `338a60b0…cca5` | framebuffer fetch 的 GMEM bin 地址加 `kGmemBase=0x100000` |
| 5 | `arcturus-gmem-blur.patch` | `e794ab03…8267a` | 大目标 tile 的 GMEM 最小 draw 阈值 12→9 |
| 6 | `arcturus-fs64.patch` | `4dfb87c8…c95f98` | `metal_fs64=1` 可选（默认关） |
| 7 | `arcturus-spec-parallel.patch` | `820f11ec…e9e81` | uber shader clone 移出锁 |
| 8 | `arcturus-spec-fast.patch` | `74416d64…a61b95` | 死分支折叠 + 阶段耗时日志 |
| 9 | `arcturus-spec-more.patch` | `9367bb8d…53d054` | 6 编译 lane / 24 pending（依赖前序补丁） |
| 10 | `arcturus-macos-arch.patch` | `cc142f9b…95f98` | `darwin/userland/arcturus.sh`：macOS 无 cctools 时 `IOS_ARCH` 跟随 `DARWIN_LLD`（arm64 + fixup_chains） |

注意：

- 第 10 个补丁作用于 `darwin/userland/`（本精简 clone 未 checkout，未做 apply 验证；hotdogb CI 在同一 upstream pin 上使用）。
- 打完 A640 补丁后**不要**拿上游 `make test` 当门槛：验证 fixture 仍按 A635（`kHasLpac`/GMEM/指令缓存/fibers）写死，本机实测 `compute_test` 等失败并段错误；需要先把 host fixture 参数化或接受“未打补丁 host 自测通过、A640 参数靠 hotdogb 同 pin 验证+实机探针验证”。

## 3. Arcturus iOS 26 runtime 编译依赖清单

### 3.1 源文件与产物

| 层 | 文件/产物 | 说明 |
|---|---|---|
| 核心静态库 | `src/{pm4,gpu,command,compute,texture,render,link,compiler,metallib,c_api,fake_gpu}.cpp` → `out/ios/libarcturus-engine.a` | Makefile 还会编 `src/iokit_transport.cpp`；spike 替换为 `src/sweet_transport.cpp`（实现同一 `openKernelGpu` 符号） |
| Metal 编译前端 | `tools/mk-mesa.sh` → `xnu-deps/build/mesa/` 中 `libair.a` + NIR/ir3/util 等 archives | Mesa **25.0.7**，SHA-256 `592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6`；7 个补丁：`air-frontend/air-ir3/freedreno-darwin/darwin-sdk/ir3-round-default/ir3-shift-split/ir3-ssbo-subdword` |
| Runtime bundle | `runtime/ArcturusEngineCA.m`（576 KB，手动引用计数，直接子类化 `_MTLDevice`）、`runtime/ca_paths.c`、`out/ios/libarcturus-engine.a`、Mesa archives → `ArcturusEngine` | 链接：`-bundle -framework Foundation -framework IOKit -framework IOSurface -framework Metal -lobjc … -lc++` |
| Bundle 描述 | `runtime/ArcturusEngine.plist` | `CFBundleIdentifier=org.arcturus.engine`，`CFBundleExecutable=ArcturusEngine`，`NSPrincipalClass=ArcturusDevice` |
| 诊断工具（可选） | `out/ios/arcturus-engine-probe`、`out/ios/arcturus-engine-tests` | 链接 `IOKit/CoreFoundation/IOSurface`；probe 可用于先验证 shim 的 BO/提交路径 |

### 3.2 工具链与依赖矩阵

| 依赖 | 版本/来源 | 用途 | VM 现状 |
|---|---|---|---|
| Xcode clang / ld64 | macOS-15 runner 自带（或 Linux Theos cctools） | 编译 arm64e 或 arm64 Mach-O | ❌ |
| iPhoneOS 16.5 SDK | `theos/sdks` sparse checkout `iPhoneOS16.5.sdk`（或 `DARWIN_SDK`） | `-isysroot`；与 iOS 26 兼容按项目既有约定 | ❌ |
| `xnu-deps/host/bin/xnu-clang{,++}` | HakiOS `kernel/build.sh` 生成，或轻量 macOS spike 用 Xcode clang 包装脚本 | `mk-mesa.sh` 交叉编译和（无 cctools 时）`$DYN` 链接 | ❌ |
| `meson` / `ninja` | ≥ 可用版（brew 或系统） | Mesa 交叉构建 | ✅ |
| `bison` / `flex` | brew keg-only 版（macOS 自带 bison 2.3 不够） | Mesa NIR parser | ❌ |
| Python 3.12+ venv | `mako pyyaml packaging` | Mesa 生成 | ✅（需建 venv） |
| `llvm-ar` / `llvm-ranlib` / `llvm-strip` | brew `llvm` 或系统 LLVM | Mesa 归档；Linux `IOS_AR=llvm-ar --format=darwin rcs` | ❌ |
| `ldid` | brew 或 Procursus/Theos | bundle ad-hoc 签名 | ❌ |
| `pac_strip` | `arch/arm64/tools/pacstrip.c` 现场编译，依赖 `libcrypto`（openssl@3） | 去掉/改写 PAC；无 cctools 时把 arm64 CPU subtype 改 arm64e | ❌ |
| `nproc` | macOS 无，hotdogb CI 用 `sysctl -n hw.ncpu` 写一个 PATH shim | `make -j$(nproc)` | — |
| `xnu` 完整构建产物 | 仅当走 hotdogb CI 全量 `kernel/build.sh` 路线 | 提供 `xnu-clang`、`XNUDEPS` | ❌ |

### 3.3 构建路径

**A. 与 hotdogb CI 同款（成功率先高，成本高）**

1. macOS-15 checkout HakiOS `af2c289`，应用 `devices/hotdogb/hakios/patches.list` 中 A640/Arcturus 相关补丁（含 `gpu_a640.patch` 内核侧、`arcturus-*.patch`）。
2. `kernel/build.sh` 生成 `xnu-deps` 与 `xnu-clang`，随后 `bash darwin/userland/arcturus.sh`（`IOS_ARCH=arm64e`，`MESA=1`）。
3. 输出 `$OBJ/ArcturusEngine`，`pac_strip` + `ldid -S`；hotdogb CI 之后还会跑 `fix-dylibs.py` 作为兜底。

**B. 轻量 macOS spike（推荐先试，省掉整内核构建）**

1. macOS-15 runner 只 checkout `graphics/arcturus/`（上游 pin）并应用 §2.1 补丁（含 `arcturus-macos-arch.patch`）。
2. 合成 `XNUDEPS/host/bin/xnu-clang`（shell wrapper 调 `xcrun clang -target arm64-apple-ios16.0 -isysroot iPhoneOS16.5.sdk`，其余参数透传；`++` 版本加 `-fno-use-cxa-atexit`）与 `THEOS/sdks` 或 `DARWIN_SDK`。**这一步尚未实测**；若 wrapper 在 Mesa 配置阶段报错，退回路径 A。
3. `brew install meson ninja bison flex llvm lld ldid openssl@3`，建 Mesa venv，执行 `make ios MESA=1` + `tools/mk-mesa.sh`，再按 `arcturus.sh` 的 `$DYN -bundle …` 链接 `ArcturusEngine`。
4. 先用 `out/ios/arcturus-engine-probe`（连 fake/真 Sweet shim）验证，再装 bundle 到测试 overlay。

> 生产主线不因 spike 改动：`SweetMetal`/`HotMetal2` + `metal2vulkan` + Turnip 保持默认；任何 Arcturus bundle/kernel 属性开关只在诊断镜像验证。

## 4. `BoardGPU` ↔ `SweetAccelerator` 对照

### 4.1 Arcturus 实际调用面（已全量 grep `src/ runtime/ include/`）

`include/arcturus-engine/gpu.hpp` 的 `Request` 枚举只有 12 个：`0x09, 0x40, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x4a, 0x4b, 0x7e`；`c_api.cpp` 另用可选 `0x7a kBootProgress`。**`0x7b UserMemory`、`0x7c Host`、`0x7d GPUWorked`、`0x7f Show` 未被 Arcturus 核心/runtime 调用**，第一版 shim 不需要实现。

### 4.2 请求映射表

| 请求（selector） | HakiOS `BoardGPU` 语义 | 现有 `SweetAccelerator` v1（`0x4147`/`2`） | 用户态 shim 做法 | 风险/差异 |
|---|---|---|---|---|
| `0x09 GEM_CLOSE` | 释放 buffer（surface 引用同时释放） | `method 4 BoFree(handle)` | 查 handle 表，释放 CPU 映射/IOSurface 引用后调 `BoFree` | 无 |
| `0x40 GET_PARAM` | 返回 chip/gmem/faults 等，核心只实际用 `ChipId`、`Faults` | `method 1 Query` + `method 15 GetDeviceInfo` + `method 8 GetStatus` + `method 7 GetTimestamp` | 把参数缓存到 `GetParam` 分支：ChipId=`0x06040001`、GmemSize=`0x100000`、GmemBase=`0x100000`、HBMM=`15`、UBWC swizzle=`6`、Macrotile=`0`、Faults=Status.faults、Timestamp=GetTimestamp | `chipKnown()` 需要 A640 补丁，否则 `arcturus_engine_open` 直接拒绝 |
| `0x42 GEM_NEW` | 分配 buffer，4 KiB 对齐，最大 4 GiB | `method 2 BoAlloc`（返回 handle）+ `method 3 BoMap`（客户端给 iova）+ `method 13 BoCpuMap`（取 token） | shim 维护 iova 分配器（窗口取 `DeviceInfo.va_start/va_size`，默认按 64 KiB 对齐）；`BoAlloc` 后 `BoMap(iova, 读/写权限, WB, inner/outer)`，再 `BoCpuMap` 获取 token；`map()` 用 `IOConnectMapMemory64(c, token)` | **单 BO 上限 256 MiB**（`NativeAdrenoAbiMaxBoBytesShift=28`），HakiOS 允许 4 GiB；大 heap 需拆分或后续扩内核 ABI。Sweet 无 flags 语义（只读标志忽略） |
| `0x43 GEM_INFO` | `GET_OFFSET/GET_IOVA/SET_NAME/SET_IOVA/GET_FLAGS` | 无对应方法，纯 shim 状态 | GET_IOVA 返回映射时记录的 iova；GET_OFFSET=0；GET_FLAGS 返回缓存 flags；SET_* 忽略 | Arcturus 只实际发 `GET_IOVA`；保持 `kHakiosDescribe` 的只取描述行为在 `0x7e` 处理 |
| `0x44 GEM_CPU_PREP` | 等待引用该 buffer 的提交完成，含 surface drawn fence | `method 6 WaitFence`（无 per-BO fence 查询） | shim 在每次 submit 记录每个 `bos[]` 的最后 fence；`cpuPrep` 对句柄的 last fence 调 `WaitFence(相对超时)`，成功且写标志存在时对 import/surface 页做 `sys_dcache_invl` | 核心当前未调用 `cpuPrep`，最低优先级；`MsmTimespec` 是绝对时钟，需转相对 ns |
| `0x45 GEM_CPU_FINI` | 空操作 | 无 | 直接返回 0 | 无 |
| `0x46 GEM_SUBMIT` | 1..128 条 IB、最多 8192 BO；校验 cmd 对齐/范围/无 relocs；`copyin` 用户数组；逐 BO flush dcache；submit 返回 32-bit fence；`fence_fd=-1` | `method 5 Submit(NativeAdrenoAbiSubmit)`（固定 **416 B / 最多 16 个 IB**，返回 fence） | shim `copyin` 用户数组，校验后把每条 `type==1` 的 cmd 翻译成 `{commands.handle, commands.iova + offset, size}`；`nr_cmds<=16` 一次 Submit，`>16` 分块多次 Submit 取最后 fence；`uses`（BO 读/写表）用于提交前 flush 与记录 last fence；回填 `MsmGemSubmit.fence`、`fence_fd=-1` | 1) 16 IB 上限通常不触发（`ibRuns` 按 1M words 才切段，一般 1 条）；2) 无 relocs/syncobjs（Arcturus 实际不用）；3) **Sweet v1 内核提交路径不做逐 BO cache flush，shim 必须自己做**；4) 所有 submit 都进同一 ring，多 queue 仅逻辑编号 |
| `0x47 WAIT_FENCE` | 等 fence 到 deadline，超时 `kIOReturnTimeout` | `method 6 WaitFence(fence, timeout_ns)` | 相对超时=绝对 deadline-nowNs（>=0）；忽略 flags/queueid | fence 是 32-bit；Sweet 内部 fence 0 表示提交失败，shim 需映射为错误 |
| `0x4a QUEUE_NEW` | 仅分配递增队列号，无真实调度 | `method 11 CreateQueue`（固定返回 1） | 直接转发；本地记录单队列 | 单 ring，多队列不并行；初期足够 |
| `0x4b QUEUE_CLOSE` | 空操作 | `method 12 CloseQueue` | 返回 0 | 无 |
| `0x7a BOOT_PROGRESS` | 窗口 server shader 预热进度条 | 无 | 返回 `kIOReturnUnsupported`（`ENOSYS`），`c_api.cpp` 会自动关闭 `gBootTransport` | 仅功能可选；不影响打开/绘制 |
| `0x7e HAKIOS_SURFACE` | 按 IOSurface ID 取/描述表面内存；普通 surface 取 `IOSubMemoryDescriptor(s->memory, PAGE_SIZE, round_page(allocSize))`，额外映射 `round_page(size + 4*bytesPerRow) + PAGE_SIZE`；返回 `size/offset/rowBytes/width/height/pixelFormat/planes`；同一 client 复用 handle | `method 16 BoImport(address, bytes)` + `BoMap`；无 IOSurface-ID 接口 | `IOSurfaceLookup(id)` 得到表面（持引用保活），`IOSurfaceGetBaseAddress` + `allocSize/width/height/bytesPerRow/pixelFormat/planeCount`；页对齐后 `BoImport` + `BoMap`；`map()` 返回已持有的 base 指针；`kHakiosDescribe` 只返回元数据 | **最大风险点**：① 无尾部多映射页，GPU 按 4 行对齐读可能越界；② 内核可跳过 IOSurface header 页，用户态 base 已偏移，需正确算 `offset`；③ 程序自有内存创建的 surface（iconservicesagent/SpringBoard 常用）可能非页对齐或有尾部约束；④ `withAddressRange` 对 IOSurface 映射页是否可 pin 需实机/探针确认；⑤ 缺内核 flush surface 的语义。若失败，兜底：在 SweetAccelerator 增加内核侧“按 surface ID 取 BO”适配（参考 `BoardGPU::surfaceBuffer`） |
| `0x41/0x48/0x4c/0x7b/0x7c/0x7d/0x7f` | SET_PARAM/MADVISE/QUEUE_QUERY/UserMemory/Host/GPUWorked/Show | 无/不适用 | 第一版返回 `kIOReturnUnsupported` 或不处理 | **确认 Arcturus 当前未调用**；显示呈现仍走 raphael 既有显示路径，不依赖 `kHakiosShow` |

### 4.3 打开方式与内核属性

- **服务名**：HakiOS 匹配 `IOServiceMatching("HakiosGPU")`，`IOServiceOpen(s, task, 0, &c)`；Sweet 对应 `IOServiceMatching("IOAcceleratorES")`，`IOServiceOpen(s, task, 0x4147, &c)`（type `2` 同效，进入 v2 NativeAdreno ABI 分发）。shim 的 `openKernelGpu()` 负责换名和打开类型。
- **调用方式**：Sweet `externalMethod` 在 v2 客户端上支持“selector=method 号直接结构方法”，不需要 `'NTNL'` 隧道（`IOConnectCallStructMethod(c, method, data, size, data, &outSize)`）。
- **Metal 插件属性**：当前 `SweetAccelerator::start()` 按 `sweetmtl` 发布 `MetalPluginName=SweetMetal/SweetMetal2`、`MetalPluginClassName=SweetMTLDevice/SweetMTL2Device`。Arcturus runtime 要求发布 `MetalPluginClassName=ArcturusDevice`，且 `MetalPluginName` 指向可加载的 `ArcturusEngine.bundle`（HakiOS 用 `HakiosMetal.bundle` 符号链接）。spike 应加独立 boot-arg（例如 `sweetmtl=3` 或 `arcturus=1`）只在诊断内核启用，不改默认值。
- **Bundle 安装位置**：`/System/Library/Extensions/<MetalPluginName>.bundle`（`ArcturusEngineCA.m` 头注释明确 Metal.framework 读 `MetalPluginName` 后按该路径开 bundle）；HakiOS 安装到 `/hakios/lib/ArcturusEngine.bundle` 并建 `HakiosMetal.bundle` 链接。raphael 测试 overlay 需要放入 `/System/Library/Extensions/ArcturusEngine.bundle` 或让属性指向现有路径。

## 5. 第一版 shim 设计（下一步实现）

新增 `src/sweet_transport.cpp`（替代 Makefile 中的 `src/iokit_transport.cpp`，保持 `openKernelGpu()` 符号不变）：

1. **打开**：`IOServiceGetMatchingService(IOAcceleratorES)` → `IOServiceOpen(..., 0x4147, &c)`；`Query`/`GetDeviceInfo` 拿 `va_start/va_size`、`chip_id`、`gmem`、`ubwc`；建 64 KiB bump iova 分配器（映射失败回滚）。
2. **BO 表**：`handle → {size, iova, flags, imported, cpu, token, iosurface, lastFence, writeSeen}`；`map()` 对自分配 BO 调 `IOConnectMapMemory64(c, token)`（WC），对 imported/surface 直接返回已映射 base；`unmap()` 释放 CWASM/IOSurface 引用。
3. **Cache 维护**：提交前对 command BO 与 `bos[]` 全部 `sys_dcache_flush`（`<libkern/OSCacheControl.h>` 或等价物）；`cpuPrep`/读取前对写过的 imported/surface `sys_dcache_invl`。自分配 WC 命令 BO 至少执行 `__builtin_arm_dmb(ishst)`；若 probe 出现“GPU 读到旧 IB/旧纹理”，优先升级为逐 BO 显式 flush/invalidate。
4. **提交**：`copyin` `bos[]`/`cmds[]` → 校验 → 翻译 `NativeAdrenoAbiSubmit`；`nr_cmds>16` 分块；记录每 BO lastFence；返回最后 fence。失败映射 errno（`ENOMEM/EINVAL/ETIMEDOUT/EBUSY/ENOENT/ENOSYS/EIO`）。
5. **Surface**：`IOSurfaceLookup` → 元数据 → `IOSurfaceGetBaseAddress` 页对齐导入/映射；先只支持普通 IOSurface + 页对齐/整页 alloc，探测 `BoImport` 是否接受 IOSurface 页。失败记录 errno 并降级到“拒绝表面”（CoreAnimation 会报错但不污染内核）。

## 6. 验收门（每步都不碰正式镜像）

| 阶段 | 内容 | 通过标准 |
|---|---|---|
| S0（已完成） | 上游审计、host fake GPU 自测、A640 补丁 apply 验证 | 324/324 host 测试通过；10 个补丁顺序 clean apply（macos-arch 为未 checkout 文件） |
| S1 | macOS runner 编出 `libarcturus-engine.a` + Mesa archives + `ArcturusEngine` bundle（方案 A 或 B） | `file` 为 arm64/arm64e Mach-O；`pac_strip` + `ldid -S` 成功；bundle plist 完整 |
| S2 | 实现 `sweet_transport.cpp`；在 `sweetmtl=1` 诊断镜像里同时放 `ArcturusEngine.bundle`，先用独立 probe（不替换 SpringBoard 插件）打开 `IOAcceleratorES` | probe 能 `arcturus_engine_open`（chip ID 0x06040001 通过 `chipKnown`）；`GEM_NEW`→清 4 KiB→`GEM_SUBMIT`→`WAIT_FENCE`；CPU 读回目标字正确，无 SMMU fault/GPU hang |
| S3 | 用 `kHakiosSurface` + `BoImport` 做 IOSurface 清屏/读回探针（先应用自建 surface） | 能 wrap 表面、GPU 写像素、CPU 读到预期 BGRA；记录是否需要尾部 padding 兜底 |
| S4 | 诊断内核属性切到 `MetalPluginName=ArcturusEngine`/`MetalPluginClassName=ArcturusDevice`，测试 overlay 放 bundle，小范围验证 SpringBoard/单 App clear 或 triangle | 不崩溃、日志无批量拒绝、无 fault；与 `SweetMetal` 生产镜像完全隔离，可一键回退 |

**硬约束**：不自动重启/强制重启设备（需要重启时由 Seia 手动执行）；不把测试二进制/测试 bundle 放入正式 overlay；正式默认 boot-arg 仍走 HotMetal2 + metal2vulkan + Turnip；任何新 boot-arg 默认关闭且只在诊断镜像开启。

## 7. 待确认问题（按优先级）

1. **macOS 轻量构建能否不建整个 HakiOS 内核**：合成 `xnu-clang` wrapper 是否足以让 `mk-mesa.sh` 的 meson 交叉配置和 `make ios MESA=1` 通过；不行就切 hotdogb 全量 CI（多花时间但路径已验证）。
2. **`BoImport` 是否接受 `IOSurfaceGetBaseAddress` 的页**：若 `IOMemoryDescriptor::withAddressRange` 对 IOSurface 映射失败，S3 直接失败，需要在内核 `SweetAccelerator` 加 surface-ID 导入（约 100–200 行，参照 BoardGPU）。
3. **surface 尾部越界读**：iOS 26 的 CoreAnimation 渲染色器是否按 4 行对齐读超过 `allocSize`；若触发 SMMU fault，只能走内核 surface 描述符映射（重复最后一页）而不是用户态 BoImport。
4. **cache 维护**：Sweet v1 的 SMMU 页默认属性 + shim 显式 flush 是否足够；先以 S2 清屏读回和 S4 首帧为准。
5. **`ArcturusEngine.bundle` 路径**：raphael 的系统卷/overlay 是否允许新增 `/System/Library/Extensions/ArcturusEngine.bundle` 且不改系统卷完整性；若不行则把 `MetalPluginName` 指向已有可写路径或使用类似 `HakiosMetal` 的符号链接方案。


## 8. 实机探针结果（2026-12-31，Sweet v2 transport 验证）

### 8.1 构建链修复（A640 fixtures + LLVM 18）

- 首轮 probe 使用上游预编译 fixtures 时实机日志 28 ok / 41 FAIL：所有 AIR shader dispatch 从首个 compute 起触发 `SWEET GPU: v2 fence wait: GPU hang or fault ... reset`，另有 7 个前端编译测试报 `reader: unsupported module record 20`。
- 根因：上游 `validation/fixtures/*_air.hpp` 默认按 A635（chip id `0x06030500`，a6xx gen4）生成，实机 raphael 是 A640（`0x06040001`，gen2）；gen4 IR3 在 gen2 上会写错寄存器/越界。`*_bc.hpp` 由 LLVM 23 生成，HakiOS `air_module.c` 仅接受 module records 1/2/3/5/7/8/11/13/16/17。
- 修复：`.github/workflows/arcturus-spike-build.yml` 拆成两个 job：
  - Linux `build-fixtures`：Ubuntu 安装 `llvm-18`，`tools/mk-mesa-host.sh` 构建 host Mesa（`xnudeps` 缓存），按 `CHIP_ID=0x06040001` 重新生成 59 个 `_air.hpp` + 2 个 raw + 36 个 LLVM 18 `_bc.hpp`（fixture 头 `FD640 (chip id 0x6040001, gen 6)`）。
  - macOS `build-arcturus`：下载 `arcturus-a640-fixtures` 覆盖后编译 `ArcturusEngine.bundle`/`libarcturus-engine.a`/`arcturus-engine-probe`，并 `codesign --force --sign -` 签名 probe。
- 提交 `dfa6e8b0`，GitHub Actions run `52890790011` SUCCESS；新 artifact `arcturus-engine-bundle`（ID `18298409338`）与 `arcturus-a640-fixtures`（ID `18299061722`）。

### 8.2 新 probe 镜像与实机日志

- 镜像 `shim-444-arcturus-probe-llvm18-auto60.img`：85,938,176 B，md5 `218f77f7a7b5f6c03c3e06a77cd8d19f`，由 `mk_arcturus_probe.py --probe ... --out ...` 基于 `shim-444-a640stage20-auto60.img` 生成，仅新增 probe 与 launchd job；TWRP `dd` 写入 `/dev/block/sde49` 后整镜像回读 md5 一致。
- 实机：2026-12-31 11:14 手动重启进入诊断镜像，11:16 回落 fastboot，11:18 进 TWRP 后回收日志：`D:\hktmp\fetched\at2_private_var_local_arcturus-probe.log`（旧 at1 日志为前缀，新 run 从第二个 `probe: GPU 0` 起）与 `at2_private_var_local_mtl2.log`。
- 新 run：**226 ok / 4 FAIL**，`mtl2.log` 显示 GPU 0 faults 0，**无 GPU hang / SMMU fault / reset**。Sweet v2 transport 基础链路（GPU 识别 `0x6040001` 675MHz、BO alloc/map/import/cpu map、fence/status/timestamp、40 command buffers in flight、16MB CP_MEMCPY ~858MB/s）、raw `fill_id`、所有 `_air.hpp`/`_bc.hpp` compute dispatch、纹理 copy/sample/fill、MSAA、mipmap、sampler、depth/stencil、triangle/quad、200 draws、UBWC、GMEM binned 与 5 blended triangles 全部通过。

### 8.3 剩余 4 项 FAIL（均非 transport 故障）

| 项 | 实际输出 | 原因 / 判定 |
|---|---|---|
| `bicubic over a step` | 与 linear filter 无超舍入差异、alpha 无异常 | A640 gen2 没有 cubic filter，hotdogb `arcturus-a640.patch` 在 `src/texture.cpp` 显式把 cubic 回退为 linear；已知 A640 硬件/回退差异，非 shim 问题 |
| `a depth test with no depth attachment: ACCEPTED` | runtime 接受该 draw | runtime 按 Metal 语义在无 depth attachment 时不执行 depth test（`src/render.cpp` 注释明确），探针负向断言仍期待拒绝；属上游探针过期断言 |
| `GMEM: 5 blended triangles ... in 12 tiles` | 与 sysmem 逐像素差 0；无 load 的 twin 差 2,740,432；tiles=12（预期 24） | A640 1MB GMEM 的 bin 计划为 12 tiles；探针硬编码 24（A635 512KB GMEM）。像素结果正确，属探针参数假设过期 |
| `compile tex_fill.ll on the phone` | 96 words，与 host fixture 不同；layout 与 texture fields 相同 | host Linux Mesa（`debugoptimized`）与 iOS Mesa/clang 构建代码生成词差异；fixture 路径的 `tex_fill` dispatch 已通过，属待查的 host/device 编译一致性小项 |

### 8.4 结论与下一步（S4）

- **S2/S3 验收通过**：Arcturus Engine 经 `SweetAccelerator` v2 transport shim 已在 raphael A640 实机完成全量探针（226/230），运输层、BO/import/fence/cache、compute/render/纹理/采样/MSAA/GMEM 均无 hang/fault/reset。阶段结论为**路线级可行**，下一步进入 S4 集成验证。
- **S4 计划**：在独立诊断 overlay 放入 `ArcturusEngine.bundle`（`/System/Library/Extensions/` 或 `MetalPluginName` 指向路径），用独立 boot-arg（默认关闭）在诊断内核里把 `SweetAccelerator` 发布的 `MetalPluginName`/`MetalPluginClassName` 切到 `ArcturusEngine`/`ArcturusDevice`，先小范围验证 SpringBoard/单 App clear 或 triangle；生产默认仍保留 HotMetal2 + metal2vulkan + Turnip，正式 overlay 保持干净，不自动重启设备。

## 9. S4 实机集成结果（2026-12-31，SpringBoard/backboardd 全链路出图）

### 9.1 内核与镜像

- 新增生产内核补丁 `xnu/patches-26/0410-sweet-accel-arcturus-plugin-switch.patch`：`SweetAccelerator::start` 解析 boot-arg `arcturus=1`，非零时发布 `MetalPluginName=ArcturusEngine`、`MetalPluginClassName=ArcturusDevice`、`IOGLBundleName=ArcturusEngine`；默认（含生产 `hotmtl=2`）保持 `HotMetal2`/`HotMTL2Device` 不变。
- 补丁提交至 `saurora37/IOS-26-Hot` 分支 `ci/sb16`（commit `969df15385aae01e6194180965f1857f9732d303`）；GitHub Actions xnu run `52894072126`（run_number `415`）SUCCESS，release `xnu-415` 的 `kernel.development.sweet`（asset id `975794319`，22,277,200 B，md5 `f8eb0f3a207337822d12cb0ee2eb5f89`）含 `ArcturusEngine`/`ArcturusDevice`/`arcturus`。
- 诊断镜像由 `shim-392-sweetshot.img` 生成：嵌入新内核，overlay 增加 `System/Library/Extensions/ArcturusEngine.bundle`（`ArcturusEngine` + `Info.plist` + `_CodeSignature/CodeResources`），修改 `System/Library/xpc/launchd.plist` 为 SpringBoard/backboardd 增加 `StandardOutPath`/`StandardErrorPath`（`/private/var/local/arcturus-{sb,bb}.{out,err}.log`），cmdline 追加 `arcturus=1`（保留 `hotmtl=2 sweetgpu=1` 等诊断参数）。正式 overlay/生产路线未改动。
- `shim-445-arcturus-s4.img`（`flamereboot=0`，md5 `d6308df43af7e3695347c81e98067a1b`）、`shim-445-arcturus-s4-auto60.img`（md5 `69ce6625232dfa662ed4b00cc4257b5e`）、`shim-445-arcturus-s4-auto300.img`（md5 `5edfcc9e69aa82ad6452ca223f9a31ef`），均 85,282,816 B，TWRP `dd` 写入 `/dev/block/sde49` 后整镜像回读 md5 一致。

### 9.2 S4 auto60 首轮（加载成功，启动早期被看门狗截断）

- 实机 ring：`SWEET MTL: IOAcceleratorES published (MetalPluginName ArcturusEngine)`；SpringBoard 与 backboardd 均成功打开 `IOAcceleratorES v2`，ArcturusEngine 报告 `device: Adreno 640 (Arcturus Engine 2.0, chip 0x6040001) on IOAcceleratorES`，feature profile 1（Apple1/Apple2/Common1），机内编译并特化 `siriChipVert`、`VfxXgh` 等管线；backboardd 提交 1 个 command buffer，GPU 5 ms 完成，无 hang/fault/reset。
- 但 `flamereboot=60` 在启动约 78 s 触发时 SpringBoard 刚建立 surface，30 s 后回落 fastboot；slot0 抓帧仍为内核日志文本，UI 帧尚未画出。因此生成 300 s 看门狗版本继续验证。

### 9.3 S4b auto300 完整结果（核心目标达成）

镜像 `shim-445-arcturus-s4-auto300.img` 实机运行约 318 s（`FLAME WDT: flamereboot=300 reached` 后回落 fastboot），全程无 GPU hang / SMMU fault / reset / panic（`SMP --- sample` 为每 120 s 调试栈采样，非 panic）。

- **插件加载**：`SpringBoard`、`backboardd`、`iconservicesagent`、`WidgetRenderer_Default` 均加载 `ArcturusEngine`，设备均为 `Adreno 640 (Arcturus Engine 2.0, chip 0x6040001)`，`maxCommandBufferCount=64`，feature profile 1。
- **真实 shader 编译**：`fa16dhmha4`、`siriChipVert`、`VfxXgh` 等 iOS 26 SpringBoard/backboardd shader 由 Arcturus 在机内完成 AIR→IR3 编译与函数常量特化，无预编译 binary archive 命中。
- **持续出图**：
  - `SWEET GPU: present: 1500 frames, avg cache clean 565 us, GPU blit 15 us`（统计至 1500 帧；`avg cache clean` 565–836 us）。
  - `SWEET GPU: stage: 300 copies x 4`，`avg flush 2208–2740 us`，`dropped total 89`。
  - `SWEET FB: 5s` UI 活跃窗口出现 `37.2 fps`、`50.4 fps`、`30–32.8 fps` 等，`avg panel copy 0.8–2.7 ms`；静态/待机窗口 0.2–7 fps。
  - `SWEET GPU: 5s` 活跃窗口每 5 s 提交数百个 command buffer（如 493 / 242 / 515 / 315 / 329），`0 missed`；平均 GPU 时间约 2–5 ms，最长 47 ms，GPU busy 常见 1%–26%。GPU pool peak 320 MB（backboardd 256 MB）。
- **交互**：ring 中 `RAPHAEL TOUCH: slot=0 down/up` 40 组事件、touch heartbeat `events=10408`，SpringBoard 持续存活到看门狗复位。
- **首轮对比**：60 s 版本只完成加载和 1 次 backboardd 提交；300 s 版本完成完整 SpringBoard 启动、图标服务、WidgetRenderer、桌面帧呈现与触摸交互。**S4 目标“SpringBoard/backboardd 能否加载并由 Arcturus 驱动出图”已通过。**

### 9.4 S4b 遗留问题

1. **RG16Uint clear/blur 被拒（液态玻璃）**：backboardd 本轮 `refused` 共 248 次 = 124 次 pass-only clear + 93 次 `variable_blur_vert_lph+brim_jump_lph` draw + 31 次 `std_vert1_lph+brim_init_lph` draw；原因均为 `a Clear of RG16Uint: the 2D engine's intermediate format for it is not worked out here`。基础 UI 仍正常出图/交互，但 blur/液态玻璃相关 pass 未执行；下一步在 Arcturus 2D clear/blur 路径补 `RG16Uint` 中间格式支持并复测 `refused` 归零。
2. **iconservicesagent 反复 SIGTRAP**：约每 10–50 s 崩在同一 `pc 0x1c04d31c0`（`bt 0x1c04d2494 ...`），随即被 launchd 重启；需结合崩溃日志符号化定位是否由 Arcturus 缺少的纹理/格式能力或既有图标缓存问题触发。
3. **提示级/既有问题**：`MessagesBlastDoorService` 每 10–30 s SIGTRAP 与 GPU 无关（既有）；`luma_boost: left out`（2 次）、`memoryless colour attachment store not stored`（2 次）、`480-byte IOSurface rows copied`（1 次）为信息级提示，不阻塞出图。

### 9.5 下一步

1. 在 Arcturus 2D/clear/blur 路径实现 `RG16Uint` 中间格式，消除 backboardd 248 次 refused，补齐液态玻璃。
2. 符号化 `iconservicesagent` 的 `pc 0x1c04d31c0` 崩溃栈并确认与 Arcturus 的关系。
3. 上述收尾后评估 DCVS、shader cache、UBWC 等性能项，再决定是否将 Arcturus 替换生产 GPU 路线（当前生产仍保持 HotMetal2 + metal2vulkan + Turnip）。



## 10. S5/S6 实机结果：RG16Uint 与 w30r 修复生效，GPU 侧 refused 归零（2026-12-31）

### 10.1 S5：RG16Uint clear 修复生效，暴露 w30r IOSurface 拒绝

- **代码修复**（`src/arcturus-spike/arcturus-a640-rg16-clear.patch`，CI run `52913136241` SUCCESS，artifact `18307289626`）：
  - `render.cpp`: `channelsOf()` 识别 16 位整数格式；`clearWords()` 为 `FMT6_16_UINT`/`FMT6_16_16_UINT`/`FMT6_16_16_16_16_UINT` 与对应 SINT 格式选择 `R2D_INT16`，按 Turnip `r2d_clear_value()` 语义把每通道放入独立 SOLID word 的低 16 位，并校验整数范围。
  - `fake_gpu.cpp`: `execFill` 接受 `R2D_INT16` 并复用 16 位 little-endian 通道打包。
  - `validation/render_test.cpp`: 增加 `kR16Uint`、`kRG16Uint`、`kRGBA16Uint`、`kRG16Sint` clear 打包用例；主机 `out/host/tests clear` 11 项全通过。
- **S5 镜像**：`shim-445-arcturus-s5-auto300.img`（85,282,816 B，md5 `0239138ab89002d3e54080be06a0ef5a`，由 S4 auto300 替换 New bundle 生成）。
- **S5 实机日志**：`D:\hktmpetched\s5_private_var_local_arcturus-{sb,bb}.err.log`、`D:\hktmp\logs5.txt`。
  - 最后一段启动 bb.err 中 **`RG16Uint` refused = 0**（S4b 为 248 次），证明 RG16Uint clear/blur 拒绝已消除。
  - 暴露下一层拒绝：`pixelFormat = MTLPixelFormatBGR10_XR` 的纹理包裹 `'w30r'` IOSurface 失败，格式为 `1999843442`（`0x77333072`，`'w30r'`）；整个 S5 日志共 604 次（最后一段启动 164 次）。
  - ring：`flamereboot=300` 于 318.339s 触发，present 3000 帧，活跃 20–50 fps，无 GPU hang/SMMU fault/reset/panic；iconservicesagent 仍反复 SIGTRAP。

### 10.2 S6：w30r IOSurface 修复生效，GPU 侧 refused 归零

- **代码修复**（沿用同一补丁，CI run `52935003294` SUCCESS，artifact `18318170785`）：`texture.cpp` 的 `kFourCCs` 表加入 `{0x77333072u, 4}`（`'w30r'` 32-bit XR colour，按 4 字节 BGRA8 读取）。这与 HakiOS 内核 `MiniIOSurface.cpp` 将 `'w30r'` 改写为 `'BGRA'` 等价；我们的 `SweetIOSurface` 原样上报 `'w30r'`，故在 Arcturus 运行时侧对齐。新 bundle sha256 `1e78a18f6dd6176a92518af71619dae264dcf119ae8f33af64982970c9df3b95`。
- **S6 镜像**：`shim-445-arcturus-s6-auto300.img`（85,282,816 B，md5 `9ab0dd7e71e0ed95105cbec946d78eba`）。
- **S6 实机日志**：`D:\hktmpetched\s6_private_var_local_arcturus-{sb,bb}.err.log`、`D:\hktmp\logs6.txt`（13070 行）。
  - **本次启动 bb.err 最后一段（行 936–953，17 行）`refused` = 0；sb.err 最后一段（行 165–203，38 行）`refused` = 0。** `RG16Uint` 与 `w30r` 均归零，液态玻璃/backdrop pass 不再被 Arcturus 拒绝。
  - ring：`FLAME WDT: flamereboot=300 reached` 于 318.312s；present 统计到 3300 frames（avg cache clean 493–781 us、GPU blit 10–77 us）；37 条 `SWEET FB: 5s` 活跃窗口最高 43.6 fps；触控心跳 events 到 10913（errors=2）；全程无 GPU hang / SMMU fault / trigger reset / panic。
  - **遗留**：`iconservicesagent` 仍以相同 SIGTRAP（`sig 5 code 0x600000001`，相对共享缓存偏移 `0x1b322b1c0`，slide `0xffb4000`）反复重启（S6 ring 中约 14 次）；`MessagesBlastDoorService` 旧 SIGTRAP 保持。

### 10.3 当前结论与下一步

- Arcturus Engine 在 raphael 上已完成：SweetAccelerator v2 transport（probe 226/230）→ SpringBoard/backboardd 实际出图与触控 → RGB16/RG16Uint blur/backdrop 与 `w30r` 广色域 IOSurface 修复；GPU 侧当前无 refused、无 GPU hang/fault/reset。诊断镜像仍是独立 `arcturus=1` 门控，正式镜像与生产 HotMetal2 + metal2vulkan + Turnip 路线未改动。
- 下一步：符号化 `iconservicesagent` 的 `0x1b322b1c0` 崩溃栈（确认是否与 Arcturus 纹理/格式能力或既有图标缓存有关）；随后做正式切换评估与回归（不直接改正式默认）。


## 11. S7 实机结果：iconservicesagent SIGTRAP 归零，buffer-backed texture 修复生效（2027-01-01）

### 11.1 根因定位（S6 后符号化）

- S6 的 `iconservicesagent` SIGTRAP 固定落在 `pc - slide = 0x1b321b1c0`，位于 IconRendering `__TEXT` 函数内；指令为 `brk #1`，前一条 `0x1b321b138: cbz x0, #0x1b321b1c0`。
- 该函数从 `x22+0x58` / `x22+0x50` 取源并读取 `bufferBytesPerRow` / `height`，然后对 `x22+0x60` 的 weak 引用执行 Swift weak load/CAS（stub `0x1b8cac3d0` → `libswiftCore 0x18027a974`），成功才调用 `objc_msgSend$setBuffer:`；返回 NULL 触发 `cbz` → `brk`。
- 解析 `__swift5_types` / `__swift5_fieldmd` 确认对象是 IconRendering `HardwareTexture`（descriptor `0x1b3228524`，field descriptor `0x1b322bc48`），字段偏移：`+0x50`=`mtlTexture`、`+0x58`=`sourceTexture`、`+0x60`=weak `_buffer`、`+0x68`=`tracker`。
- Arcturus 原实现 `runtime/ArcturusEngineCA.m` 中 `ArcturusTexture -buffer` 恒返回 `nil`、`-bufferOffset` 恒返回 0；`ArcturusBuffer -newTextureWithDescriptor:offset:bytesPerRow:` 虽然通过 `arcturus_engine_texture_new_buffer` 创建了 buffer-backed texture，但返回的 `ArcturusTexture` 没有保存源 buffer/offset，也没有覆盖 `-buffer`。因此 `HardwareTexture._buffer` weak 引用恒空并强制解包 trap，同时存在生命周期风险。

### 11.2 S7 修复与构建

- **代码修复**（`src/arcturus-spike/arcturus-a640-rg16-clear.patch`，commit `abc18aee70fb1d824fc44fe5f1a83a3bb746a6d0`）：
  - `ArcturusTexture` 增加 `ArcturusBuffer *_backingBuffer`、`NSUInteger _backingBufferOffset` 与 `- (void)hakiosSetBuffer:(ArcturusBuffer *)buffer offset:(NSUInteger)offset`。
  - `newTextureWithDescriptor:offset:bytesPerRow:` 增加 `BOOL overBuffer = YES`；只有走非 64 对齐 copy fallback 时置 `NO`；成功创建 `made` 后 `if (overBuffer) [made hakiosSetBuffer:self offset:offset];`。
  - `-buffer` 返回 `_backingBuffer`，`-bufferOffset` 返回 `_backingBufferOffset`；`dealloc` 释放 `_backingBuffer`；setter 做 retain/release（同指针仅更新 offset）。copy fallback 路径仍保持 buffer-less。
- **CI**：run `52945882374` SUCCESS，artifact `18321917414`（`arcturus-engine-bundle`）。bundle 内 `ArcturusEngine` 9,267,232 B，md5 `2cd66c427400478f864512185c0b09c3`，sha256 `e0d7fe1c32b837815a955c9cb0bdcb32af8644d19eeeda167a82a96c2e10bc44`。
- **S7 镜像**：`shim-445-arcturus-s7-auto300.img` 85,282,816 B，md5 `41d7a0be04b25b8d619aa7a8dd61727e`，sha256 `924ae5370ba9e1f7b714d08c4b1301cde62ac5078b54b99a54585e3d80b4cf0a`；cmdline 保持 `arcturus=1 flamereboot=300 hotmtl=2 sweetfb_native=0 ...`；TWRP dd 刷入 `/dev/block/sde49` 并回读 85,282,917 B 前缀 md5 一致。

### 11.3 S7 实机验证

- **拉取日志**：kernel ring `D:\hktmp\logs7.txt`（3,792 行）、`D:\hktmp\rings7.bin`，HFS `s7_private_var_local_arcturus-{bb,sb}.{err,out}.log`、`...mtl2.log`。
- **本次启动段 GPU refused = 0**：
  - `s7_private_var_local_arcturus-bb.err.log` 973 行，按 `arcturus-sweet: opened IOAcceleratorES v2` 标记分为多段；本次启动段为行 958–973（16 行），`refused` = 0。
  - `s7_private_var_local_arcturus-sb.err.log` 243 行，本次启动段为行 209–243（35 行），`refused` = 0。
  - 文件前部 39–95 行等的 `Clear of RG16Uint ... refused` 属于旧 boot 段历史（S5/S6 前），不是 S7 回归；本次启动段无 RG16Uint、w30r 或其他 `refused`。
- **iconservicesagent SIGTRAP 归零**：ring 中 `CRASH iconservicesagen` = 0（S6 为 14 次 / 56 行），仅保留既有 `MessagesBlastDoorService` 8 次 SIGTRAP（与 S6 相同，非 GPU 引入）。`ArcturusEngine[iconservicesagent 198]` 于 34.091s 正常加载 device（Adreno 640, Arcturus Engine 2.0, chip 0x6040001），38.415s 输出 `SWEET MTL: v2 iconservicesagent peak 64 MB of GPU pool`，此后无 `closed` / 崩溃；94.276s GPU 5s 统计仍包含 `iconservicesagen 143/353ms`，说明进程继续存活。
- **GPU 与稳定性**：ring 中 `SMMU fault` = 0、`trigger reset` = 0、`panic` = 0；`FLAME WDT: flamereboot=300 reached` 于 318.312s 正常触发回落。ring 可见 `SWEET MTL: IOAcceleratorES published (MetalPluginName ArcturusEngine)`、GPU bring-up 284ms、`93 submits (0 missed)`（37.592s）与 `192 submits (0 missed)`（94.276s）。
- **屏幕/活跃度**：27.627s `display on`，36.522s 起 GPU present surface slot 0/1，37.592s 的 GPU 5s 统计显示 SpringBoard/iconservicesagent/backboardd/present 均有提交；41.575s `display off` 后本轮未再亮屏，后续只有触摸轮询和看门狗到 318s，无 SpringBoard/backboardd 崩溃，判断为未交互下正常息屏/空闲（S6 期间因 iconservicesagent 反复重启及/或用户交互保持活跃）。本轮日志因此不能用于评估亮屏长期帧率/液态玻璃视觉，需下一次亮屏交互验收。

### 11.4 当前结论与下一步

- S7 修复 buffer-backed texture 的 `-buffer` / `-bufferOffset` 后，`iconservicesagent` SIGTRAP 归零，SpringBoard/backboardd/iconservicesagent 均无 GPU refused。Arcturus 诊断镜像已知 GPU 侧阻塞项（RG16Uint、w30r、iconservicesagent weak `_buffer`）均已清除。
- 下一步：1) 诊断镜像上机亮屏交互验证图标、桌面、液态玻璃/模糊与帧率；2) 确认非 64 对齐 copy fallback 路径是否仍有 `buffer == nil` 风险（S7 实机日志未出现 copy fallback 提示）；3) 通过后评估 Arcturus 替换生产 HotMetal2 + metal2vulkan + Turnip 的正式镜像切换与全硬件回归。生产默认与正式镜像目前仍未改动，设备处于 TWRP，boot 分区为 S7 auto300 镜像。


## 12. S7b 亮屏交互验证与 S8 zero-length compressed texture 修复（2027-01-01）

### 12.1 S7b 第二轮亮屏交互（S7 auto300）

- **日志**：`logs7b.txt`（12,871 行 / 982,994 字符）、`rings7b.bin`、`fetched\s7b_private_var_local_arcturus-{bb,sb}.err.log`（`bb.out/sb.out/mtl2.log` 空）、`watch_arcturus_s7b.log`、`wrightpull_s7b.txt`。
- **活跃度与性能**：19.267s `SWEET MTL: IOAcceleratorES published (MetalPluginName ArcturusEngine)`；26.877s `display on`；`SWEET GPU: present` 18 次快照累计 **5400 帧**（43.694s 300 帧 → 148.222s 5400 帧）；`SWEET FB: 5s` 24 条，39.519s 30.0fps，活跃窗口最高 **60.0 fps**（144.974s），最后 154.095s 42.8fps；`SWEET GPU: 5s` 24 条，最后 146.440s `807 submits (0 missed), GPU busy 3031 ms (60%)`；149.296s `display off`（亮屏交互约 122s）；`RAPHAEL TOUCH: hb` 到 357.132s events 11294 errors 1。
- **稳定性**：`iconservicesagent` 无 SIGTRAP（`SWEET MTL: v2 iconservicesagent peak 64 MB` 38.616s、`peak 128 MB` 41.757s），ring `CRASH iconservicesagen` = 0；`CRASH` 36 行全部是既有 `MessagesBlastDoorService` SIGTRAP；`SMMU fault` = 0、`trigger reset` = 0、`panic` = 0；`FLAME WDT flamereboot=300` 于 319.264s 正常回落。
- **新暴露问题（桌面图标纹理）**：`sb.err` 本次启动段（行 288–411，124 行）**`refused=82`**，全部同一句 `refused: a no-copy compressed texture of WxH, 1 levels over 0 bytes: its layout takes N`；涉及 102x102（layout 10816）、154x154（24336）、47x47（2304）、71x71（5184）、65x54（3808）、156x156、72x73 等尺寸。`bb.err` 本次末段（行 996–1013，18 行）`refused=0`。锁定屏空闲（S7 第一轮 41.575s display off）未触发，进入桌面加载图标纹理才触发，直接解释“桌面图标图案缺失”。

### 12.2 根因与 S8 修复

- `runtime/ArcturusEngineCA.m` 的 `-newTextureWithBytesNoCopy:length:descriptor:deallocator:` 对 compressed/mipmapped 纹理先以 `hm_tight_level` 计算 tight layout 总大小 `offset`，随后判断 `if (bytes == NULL || length < offset)` 拒绝并返回 nil；S7b 日志显示 SpringBoard/ImageIO ASTC staging 传入 `length=0`（`over 0 bytes`）、`bytes` 指针存在。
- 检查 Apple MTLDebugDevice 字符串只校验 pointer 非空/对齐，未见 length 非零校验；上游拆分仓库 `oosexgang/hxnu-metal-engine` commit `0781ac663a2fa6d7e955ced1c78a17da7304c817` 中也仍是原逻辑未修。
- **S8 补丁**（commit `1a428284c45c08f4255904f3c8e8c405d19bb43a`，`src/arcturus-spike/arcturus-a640-rg16-clear.patch` 12,503 B，5 文件 74 insertions/8 deletions）：
  - 保留 `const NSUInteger given = length;`；若 `length == 0 && bytes != NULL`，用布局 `offset` 作为有效长度，并 `HM_ONCE("a no-copy compressed texture over 0 bytes is read as its layout's %lu bytes\n", ...)`。
  - 拒绝日志增加 `(pointer %p)` 打印 `given` 与 `bytes`；`hakiosSetDeallocator:` 仍传原始 `given`。
- **CI**：run `53015472357` SUCCESS；artifact `arcturus-engine-bundle` ID `18351580589`（4,733,404 B zip，sha256 `28d1116f5b80cf43ee8a314f1f17e4a05aba37f538d98ba9672131c24f0c8ecd`）；`ArcturusEngine` 9,267,328 B，md5 `0f63b1f0f22d39c0f2825ff446b6c39f`，sha256 `29325322c0d604856e7427be9b6c098723a032159d856284b9be3446f4fe7110`；二进制含上述新提示串。
- **S8 镜像（已生成，尚未跑机）**：`shim-445-arcturus-s8-auto300.img` 85,282,816 B，md5 `b2c16752eca039deaebeca9472cfda36`，sha256 `e263edbce8d337bfabed8b42b61294107a0aab6b32f7ef93b76b8e28011e357c`；由 S7 auto300 仅替换 overlay 内 `ArcturusEngine.bundle` 3 个成员，cmdline `arcturus=1 flamereboot=300 hotmtl=2`/launchd 重定向/kernel 不变，脚本回读校验一致。`flash_arcturus_s8.py`/`pull_arcturus_s8.py`/`watch_arcturus_s8_return.py` 已准备，按用户“先出镜像晚点跑机”尚未刷入。

### 12.3 后续参考方向（Seia 2027-01-01 汇总）

- 同 SoC A640 的 nabu（小米平板 5，iPadOS 27.2）已跑通原生 HakiosMetal + HakiosGPU（不经过 Vulkan/Turnip，Mesa 只做 AIR→NIR→ir3），支持 UBWC、shader cache、compute/render/blit、GMEM/sysmem、CoreAnimation，1600×2560@120Hz 正常；DPU 支持 direct scanout，`fb_flip=1` 时整屏 BGRA 直接上屏。其 21 步 GPU bring-up 参数与我们已验证的“无 LPAC/cubic、64 预取、8192 fibers、2 CCU/SP、32 KiB shared、1 MiB GMEM”一致，可用于交叉核对。
- hotdogb（一加 7T，同 SM8150-AC）：Arcturus 原生 Metal 使用 GMEM，90Hz 实测 79–86 fps；已移植 `adreno_dcvs=1`；仍在修 shader specialization/function constants、Airc 去重、图标发淡、display low-memory scanout、1080 宽 DSC 双 pipe、display vsync，剩约 11ms CPU 合成拷贝。
- 可借鉴项：HakiosGPU ABI 兼容 shim（`GEM_NEW/INFO`→BoAlloc/BoMap、`CPU_PREP/FINI`→BoCpuMap/Unmap、`GEM_SUBMIT`→Submit、`WAIT_FENCE`→WaitFence、`HAKIOS_SURFACE`→IOSurface import）；低 4GB 整屏 BGRA 缓冲池 + `SSPP_SRC0_ADDR`/`CTL_FLUSH` + apps-SMMU CB2 identity map 直出（EA8076 是 ABL 遗留 cmd mode + autorefresh，寄存器路径需适配）；`metal_a640_retile=1`、`metal_gmem_draws=20` 等 A640 参数。
- **下一步**：晚点跑 S8 时刷入 `shim-445-arcturus-s8-auto300.img` 并挂只读 watcher；手动重启进 iOS 后亮屏交互，核对 S8 `sb.err` 是否出现 `a no-copy compressed texture over 0 bytes is read as its layout's ...`、82 次 refused 是否归零、桌面图标图案是否恢复，以及帧率/液态玻璃视觉；通过后再向 nabu/hotdogb 的 HakiosGPU ABI 与低 4GB 直出方向推进。正式镜像与生产 HotMetal2+metal2vulkan+Turnip 路线未改动。

## 13. S9：hotdogb fc-fallback + metal_spec_defer=0（2027-01-01）

### 13.1 修复与来源

- 对齐 hotdogb 最新 `main`（`38c47cc`，2027-01-01）的两项活跃修复：
  - **function constants 回退**（对应 `arcturus-fc-fallback.patch`）：`runtime/ArcturusEngineCA.m` 的 `hm_function_constants` 在 specialization script 解析出的常量数 `n` 小于 `hm_function_constants_declared` 声明的 `d` 时，改用函数声明的 base values，并用 `HM_ONCE` 打印 `function constants: %s's script gave %u of %u declared values: the base values instead`；解决分层图标 uber shader `fa16dhipa4` 只拿到 1/24 常量导致纹理读取折叠消失、图标发淡。完整 script（`n >= d`）仍采用 script values。
  - **`metal_spec_defer=0`**：放 S9 cmdline，首次 draw 即特化，不再被 spec-defer 的 seen-twice 40ms 门控延迟。
- 仍包含 S8 的 zero-length no-copy compressed texture 修复（layout-sized bytes）。
- 补丁文件 `src/arcturus-spike/arcturus-a640-rg16-clear.patch` 14,674 B（5 文件 106 insertions/10 deletions），commit `fe21fcb544b776b068f5bca0182b87878b54b0bc`。

### 13.2 CI 与产物

- CI run `53084356732` SUCCESS；artifact `arcturus-engine-bundle` ID `18379187405`（zip 4,733,505 B sha256 `bd7701d9f50e79f3ed7689b210f7e46f41030f3006bca112a76d783121453def`），fixtures ID `18379552407`。
- `ArcturusEngine` 9,267,424 B，md5 `0f5b2805b31e40a456f377e5bcfec24c`，sha256 `e117de7560d55efdb3888a477d9c52e7b3b2c1ee8aa1225e18e2a1cc8858d27f`；二进制同时含 `read as its layout` 与 `base values instead`。

### 13.3 S9 诊断镜像（已生成，尚未跑机）

- `shim-445-arcturus-s9-auto300.img` 85,282,816 B，md5 `c9c905a63bacf49c424f39035fe46cf5`，sha256 `cdd1bdcdde2da4b41d0bba6fa14e237e4da07d1087bcb12ea2603a03969c5c68`。
- 由 S7 auto300 替换 overlay 内 `ArcturusEngine.bundle` 3 个成员并调整 cmdline：追加 `metal_spec_defer=0`，因原 cmdline 1016/1023 字节删掉 0 值调试 token `sweetusbframes=0`（新长度 1018/1023）；保留 `arcturus=1`、`flamereboot=300`、`hotmtl=2`、`sweetgpu=1` 等。脚本回读校验 cmdline、overlay 成员与 launchd 重定向一致。
- `flash_arcturus_s9.py` / `pull_arcturus_s9.py` / `watch_arcturus_s9_return.py` 已准备未执行；按用户要求仅出镜像，未刷入、未重启设备，正式镜像与生产 HotMetal2+metal2vulkan+Turnip 路线未改动。
- **下一次跑机核对**：`sb.err` 是否出现 `no-copy compressed texture over 0 bytes is read as its layout's ...`、82 次 refused 是否归零、`function constants: ... base values instead` 是否命中 `fa16dhipa4`、桌面图标图案/发淡是否恢复、液态玻璃与帧率。

### 13.4 S9 实机结果（2027-01-01）

- 回收 `D:\hktmp\logs9.txt`（13,103 行 / 1,002,602 B）、`rings9.bin`（4,198,498 B）、`fetched\s9_private_var_local_arcturus-{sb,bb}.err.log`；当前启动段 `sb.err` 行 416–456、`bb.err` 行 1017–1033，**refused = 0**（S7b 为 82 次），无 panic，无 SpringBoard/backboardd/iconservicesagent 崩溃。
- **更正（12:25 从 TWRP 5033 重新拉取最新 ring/HFS 日志后）：本轮有 2 次 GPU SMMU CB1 translation fault + fence hang + 自动软恢复**，此前“无 SMMU fault/trigger reset”的记录不准确：
  - **134.653s**（`exec MobileSafari` 后约 0.6s）：`v2 fence wait: GPU hang or fault (fence 2555, done 2553, smmu fsr 2 far 204200 fsynr0 70002): reset`；`fault-diag: far 204200 l1[0]=108f01003 l2[1]=0 l3[4]=0 pte=0 pt_next 398`、`window 0 active 0 n 512 below 0 above 0`；`clearing smmu cb1 fault: fsr 2 far 204200 fsynr0 70002`（同次另清 `far 102cfc9180`）；随后 `zap: resume rc 0`、`recover: soft reset + CP init -> 0` 恢复。
  - **249.034s**（Measure 启动后，`backboardd peak 519 MB of GPU pool` 后约 4.5s）：`v2 fence wait: GPU hang or fault (fence 6520, done 6517, smmu fsr 2 far 236200 fsynr0 70002): reset`；`fault-diag: far 236200 l1[0]=108f01003 l2[1]=0 l3[36]=0 pte=0 pt_next 509`、`window 0 active 0 n 479 below 0 above 0`；同样 `recover: soft reset + CP init -> 0` 恢复。
  - 初步研判（未证实）：两次 FAR 都紧邻 GMEM aperture 上界 `0x200000` 之上（GMEM 有效 `0x100000–0x1fffff`，越出 0x4200 / 0x36200），且 fault-diag 在低 4GB 窗口无任何 active 映射；优先怀疑 GMEM 越界（bin/附件实际 footprint 超过计划的 1 MiB）或描述符基址缺失，需下一诊断镜像区分。两次均软恢复成功并继续出帧/触控到 WDT，recovery 有效但 fault 是真实 GPU 问题。
- `SWEET GPU: present` 3600 帧；`SWEET FB: 5s` 最高 **53.6 fps**（140.116s）；`SWEET GPU: 5s` 32 窗口 **missed 0**、最高 GPU busy **49%**；触控 events 11167 errors 0；WDT 318.301s 回落 fastboot，watcher 12:19:11 自动 boot TWRP 拉日志。
- 本轮未出现 `over 0 bytes is read as its layout`、`base values instead`、`fa16dhipa4` 日志；iconservicesagent 首次 function constants 为 `fa16dhmha4`（136 B script giving 1 values），fc-fallback 分支未命中。S7b 82 次 compressed texture refused 已消失。
- `SWEET SHOT` 128.751s 字符画显示 4×6 图标网格且各图标图案有差异（S7b 两张快照均为全亮无图标网格）；判断桌面图标图案已绘出，发淡/液态玻璃最终视觉需实屏确认。设备现处 TWRP，正式路线未动。

## 14. S10/S11：S9 SMMU fault 根因（dead 附件 Clear 越界 GMEM）与修复验证（2027-01-01）

### 14.1 根因

- S9 两次 GPU SMMU CB1 translation fault + fence hang（`far 0x204200 / 0x236200`，均在 GMEM 1 MiB 窗口上界 `0x200000` 之上）由代码审计定位为 GMEM tile pass 越界写：
  - `CommandBuffer::draw` 在 GMEM tuning 下把 “dead” 颜色附件（i≥1、`store DontCare`、无 resolve、从未被读或 fetch）从 `likely` 中剔除（`GmemPlan::dead`），`gmemPlan` 将其标为 unplanned、`base[i]=0`；
  - 但 `gmemClears_` 仍保留该附件的 `LoadAction::kClear` 位，`open_->clears` 原样传给 `encodeGmem`；tile 内 Clear 以 `RB_BLIT_BASE_GMEM=plan.base[i]=0`、该附件自身格式及 `binW×binH`（由 planned 附件大小决定）填充；
  - dead 附件为 8bpp 而 planned 附件仅 4bpp 时，最多从 `0x100000` 写到 `0x100000+0x1F0000=0x2F0000`，越过 `0x200000` 后被 SMMU 当系统地址翻译产生 fault（正好略高于上界）；即使未越界也会从 GMEM 原点覆盖 attachment 0 的 bin。
- 修复（`src/render.cpp`，plan 选定后）：`if (gmem) gmemClears_ &= ~uint32_t(plan.dead);` —— dead 附件的写已被丢弃，其 Clear 一并跳过。

### 14.2 补丁与 CI

- rg16work 累计补丁 `src/arcturus-spike/arcturus-a640-rg16-clear.patch` 更新为 5 文件 111 insertions/10 deletions，15,401 B sha256 `22de4f5654126035c267f096108bc195c2355a1a1cddf9a861f2fa905fa30bea`；commit `0dedcbf9fa2bd875189ea4fe17ccb4a4606f658d`。
- CI run `53123917751` SUCCESS（build-fixtures + build-arcturus）；artifact `arcturus-engine-bundle` ID `18395503041`（zip 4,733,620 B sha256 `5ab279a500ea2ec3580bc3c40be1b34ff1a4f3d410d229388027e04711805ca4`），`ArcturusEngine` 9,267,424 B md5 `d291bea48c5e0af56da8a4f06eeced3b` sha256 `e57b629021807c9db29089736fef543450473487ca9a3f8d8c5ce6be94c95faa`。

### 14.3 诊断镜像

- **S11（dead-clear 修复，已刷入验证）**：`shim-445-arcturus-s11-deadfix-auto300.img` 85,282,816 B md5 `6bb4addefa965c92b9dbaa7c9ff54ef6` sha256 `04b5d6d8c4cb077e58b4c21627606927d953dce2c22c08716f123406949d2be2`；基于 S9 仅替换 `ArcturusEngine.bundle` 3 个成员，cmdline 保持 S9（`arcturus=1 metal_spec_defer=0 flamereboot=300`、未加 `metal_gmem=0`，GMEM 默认开启）。
- **S10（关 GMEM A/B 对照，备用未刷）**：`shim-445-arcturus-s10-gmemoff-auto300.img` 85,282,816 B md5 `7f858d1458d6067451821f0604d97f05` sha256 `74235d91ebb9b58a9efe4092f580ce47d3eafadc2401c97abbe6fa4d736992db`；基于 S9 仅改 cmdline `metal_spec_defer=0`→`metal_gmem=0`（1018→1012/1023）。

### 14.4 S11 实机结果（修复确认）

- 18:37 前经 TWRP 端口 5037 dd 写入 `/dev/block/sde49` 并回读 md5 一致；18:38:25 离开 TWRP，18:44:28 回落 fastboot，watcher 自动 boot TWRP 后 18:45:25 拉取完成。日志 `logs11.txt` 3,803 行 / 333,072 B、`rings11.bin` 4,198,498 B、`fetched\s11_private_var_local_arcturus-{sb,bb}.err.log`（sb 497 行 / 67,102 B，bb 1,053 行 / 336,103 B；out/mtl2 0 B）。
- **零 SMMU fault**：`smmu cb1`=0、`clearing smmu`=0、`v2 fence wait`=0、`recover:`=0、`soft reset + CP init`=0；S9 的 `far 0x204200 / 0x236200` 与 fence hang 在活跃段（27.269s display on → 219.388s display off）未再出现。`SWEET GPU: 5s` 21 窗口全部 `0 missed`，最高 GPU busy 29%（40.687s，494 submits，1488 ms，longest 20,740 us）；GPU pool peak backboardd 132 MB（157.873s）。
- **本次启动段 refused=0**：sb.err 行 457–497（41 行）、bb.err 行 1034–1053（20 行）`refused` 均为 0（文件前部 82/852 条为旧启动段历史）。`arcturus-sweet: opened IOAcceleratorES v2 ... gmem=0x100000@0x100000 window=0x1100000000+0x100000000`（sb）/`0x1000000000+0x100000000`（bb）。SpringBoard/backboardd/iconservicesagent 无崩溃；CRASH 仅既有 MessagesBlastDoo 8 次。
- **帧率/显示**：`SWEET FB: 5s` 23 窗口、总 1425 swaps；最高 33.2 fps（83.572s，166 swaps），43.562s 28.6 fps，158.571s 27.4 fps，稳态 10 fps（50 swaps/5s）；219.388s `SWEET FB: display off` 后无 swap（息屏空闲，非 GPU 停顿），318.325s `FLAME WDT: flamereboot=300 reached` 约 357s 正常回落。触摸心跳 `events=9389 errors=10`（S9 11167/errors 0，后续留意）。
- **结论**：S11 活跃段零 SMMU fault、零 fence hang/软恢复，dead 附件 Clear 越界 GMEM 根因与修复成立，GMEM 保持开启可稳定工作；性能与 S9 不可直接对比（S11 219s 即息屏、交互少，最高 33.2 vs S9 53.6 fps）。下一步按需验证 UI/图标发淡与性能，再评估 GMEM 性能与正式路线切换。


## 15. S12–S18：图标 uber function constants 探测（2027-01-01）

- 目标：定位分层图标 uber shader（`fa16dhipa4` 等）function constants / base values 读取与特化输入问题，为后续 fc-fallback 做准备。该阶段均为诊断探针，不改生产路线。
- S12：探测图标 uber 的 function constant base values 与 script entries（`fix(arcturus): S12 probe function constant base values and script entries for icon uber`）。
- S13：捕获 `setFunctionConstants`，检查 `_MTLFunction` 的 constant ivars。
- S14：hook `_MTLLibraryInternal`，打印 `setFunctionConstants` 数组内容。
- S15：hook function descriptor / completion 创建路径，dump `_functionData` / `_programObject` / `_libraryData`。
- S16：枚举 `MTLFunctionConstantValuesInternal` 存储与 indexed / named constant 数组。
- S17：打印 AIR 声明的 function constant 数量与 initializer bits。
- S18：直接读取 `MTLIndexedConstantValue` 字节并打印完整向量 constant words。
- 上述探针均累积在 `src/arcturus-spike/arcturus-a640-rg16-clear.patch`；S9 已合入的 hotdogb fc-fallback（script 常量数不足时改用声明的 base values）在此阶段继续保留。

## 16. S19–S26：Arcturus A640 诊断线修复与性能收敛（2027-01-02）

### 16.1 S19/S20：dead 附件 GMEM tile Clear 掩码时机修复

- **S19 实机**：completion block 存活修复后 iconservicesagent 不再 `pc=0` 崩溃（图标显示仍异常，暂缓）；活跃段 165.995s / 168.970s 仍出现 2 次 CB1 SMMU fault（far `0x204f00` / `0x200240`，刚过 GMEM 1 MiB 上界 `0x200000`），soft reset + CP init 均恢复；`SWEET FB: 5s` 峰值约 41–56 fps。
- **S20 根因**：S11/S19 在 `CommandBuffer::draw` 的 `if (!joins)` 收集 Clear 位之前就执行 `gmemClears_ &= ~plan.dead`，随后 `LoadAction::kClear` 又把 dead 附件位加回 `gmemClears_` 并写入 `open_->clears`；dead 附件 `base=0` 且无 bin，tile Clear 按 planned 附件尺寸的 bin 从 GMEM 原点填充，越过 1 MiB 窗口触发 SMMU fault。
- **S20 修复**（`src/render.cpp`）：Clear 位收集后统一用 `deadClears = gmem ? plan.dead : 0`，`open_->clears = gmemClears_ & ~deadClears`，`codeBegin` 传 `gmemClears_ | deadClears` 跳过 dead 附件的 2D 兜底 Clear；`gmemClearWords` 增加 `FMT6_16_16_FLOAT`（RG16Float 4bpp）打包。回归测试新增 `_dead_attachments_clear_is_not_run_in_the_tiles` 与 RG16Float clear 校验。
- **S20 实机**：`logs20.txt` 中 `smmu cb1` / `fault-diag` / `clearing smmu` / `v2 fence wait` / `recover:` / `trigger reset` / `gpu hang` / `refused:` 全 0；29 条 `SWEET GPU: 5s` 全部 0 missed；峰值 26.2 fps（本轮停在锁屏，未覆盖图标路径）。

### 16.2 S21：进入桌面、图标真实渲染与性能

- **进展**：`logs21.txt` 确认进入桌面并触发图标渲染，iconservicesagent `ARCTURUS ICON` 516 行（draw #0–#95），SpringBoard 72 行；`SWEET FB: 5s` 活跃窗口峰值 **65.4 fps**，多窗口 40–56 fps，`SWEET GPU: 5s` 全部 0 missed。
- **仍阻塞**：
  1. 3 次 CB1 SMMU fault（118.713s far `0x221280`、120.400s far `0x200600`、209.315s far `0x201a00`，均越过 `0x200000`）；前两次软恢复成功，第三次 `recover -1` 后 cameracaptured SIGSEGV；
  2. GPU 池峰值 896 MB 触顶，backboardd 当前段 2021 次 `refused: ... Cannot allocate memory`；
  3. iconservicesagent / SpringBoard 部分 shader 链接编译耗时长（如 `VfxXgh+A3Xghfc` 单条 15.3s）。

### 16.3 S22 live-glass 与 S23 fetched-mask 修复

- **S22 live-glass**：定位通知栏下拉透明/无液态玻璃的直接原因为 `phone/media/inject_sysfix.c` 的 `hot_try_hook_backdrop_layer` 默认把 SpringBoard/backboardd 的 `CABackdropLayer` 强制 `setEnabled:NO`，仅当 `/private/var/local/live-glass` 存在时恢复实时 capture/blur。S22 overlay 增加该文件后，`glass_background` / `glass_foreground` / `variable_blur` / `sdf_filter` 管线运行，`refused` / `Cannot allocate` 归 0；GPU 池峰值 849 MB，`SWEET FB: 5s` 最高约 40.6 fps，后期 30–38 fps。
- **仍复现 2 次 CB1 SMMU fault**（far `0x221e00` / `0x236600`，均越过 `0x200000`，均软恢复）。
- **S23 根因**：`src/render.cpp` 原 `fetched = needs & ~drawnAttachments(program, pass)` 把“既写又 framebuffer fetch”的附件从 fetched 掩码漏掉，dead 判定排除不了它；narrow pass 不给它 bin（base=0），`stageTextures` 仍按附件自身 bpp（RGBA16F 8bpp）生成 TILE6_2 fetch 描述符，以 `0x100000` 为基按 8bpp 读取按 BGRA8 4bpp 分配的 576×416 bin，越过 1 MiB GMEM 窗口（9 个 far 地址均落在该 bin 几何内）。
- **S23 修复**：新增 `render::gmemFetched(program)` 独立遍历 `fs.k.textures` 的 `fbTarget`；`gmemNeeds = drawnAttachments | gmemFetched`，`fetched = gmemFetched`；`wanted = (needs & ~deadNow) | fetched`，dead 判定包含写+fetch 附件。新增回归测试 `a_fetch_of_a_written_attachment_is_not_dead_or_missed`，并修正 fake GPU 的 GMEM fetch 上界校验（`kGmemBase + CCU_COLOR_OFFSET`）。
- **S23 实机**：`logs23.txt` 中 `SMMU cb` / `fault-diag` / `recover:` / `GPU hang` / `fence wait` 全 0，所有 `SWEET GPU: 5s` 为 `0 missed`，GPU 池峰值 397 MB，无 refused/CRASH；活跃动画 19.0–20.8 fps，静态 10.0 fps；图标路径本轮未触发。
- **补丁与 CI**：补丁 `arcturus-a640-s23-fetched.patch` 69,651 B；commit `d63b1c533fac05662ff0586ab56ce55f48d7c2de`；CI run 53266922245 SUCCESS，artifact 18452977303；`ArcturusEngine` 9,286,512 B md5 `1b46118004c3610bc6d754830b776003`。

### 16.4 S24–S26：shader 特化编译风暴与 fold mask 浮点范围修复

- **S24（`metal_spec_defer=40` 诊断）**：S23 中 backboardd 84 次特化共 24.85s，其中 `VfxXgh+A2Xghfc` 74 次；S24 用 `metal_spec_defer=40` 未压住特化，反升至 backboardd 921 次特化共 86.045s（平均 93.4ms，最大 1146ms）——`variable_blur_vert_lph+glass_background_no_bleed_lph` 394 次、`sdf_filter_vert_lph+glass_foreground_sdf_lph` 291 次、`VfxXgh+A2Xghfc` 234 次；SpringBoard 149 条 linked 共 19.24s（含 `VfxXgh+A3Xghfc` 单条 16.6s）；GPU 池峰值 1035 MB，`pool: no ... bytes free` 22 次；`SWEET FB: 5s` 峰值 55.8 fps 但停顿明显。
- **根因**：`knownBufferControlBytes()` 把进入分支/地址的 UBO 字节都标为控制字节，CoreAnimation 玻璃 shader 的浮点/半浮点动画坐标、半径、矩阵也被当作控制常量参与折叠，动画每帧生成新 key。
- **S25（`hm_fold_drop_float_words()`）**：对 fold mask 中 float32（指数 `0x6c–0x92` / `0xff`）、packed half（指数 `0x06–0x1b`）及 ±0 的 4 字节 word 清零，只保留离散整数/标志；新 fold 与缓存加载 fold 都过滤；`hm_fold_key` 加 `discrete-v2` salt。
- **S25 实机**：玻璃 shader 特化风暴被压住——`variable_blur...+glass_background_no_bleed_lph` 394→1 次、`sdf_filter...+glass_foreground_sdf_lph` 291→1 次；热缓存命中使 backboardd 416 次/1.28s（S24 857/4.18s）、SpringBoard 55 次/0.17s（S24 149/19.24s，`VfxXgh+A3Xghfc` 7ms vs 16.6s）、iconservicesagent 221 次/0.46s（S24 513/7.08s）；GPU 池峰值 873 MB，`pool: no` 4 次；图标渲染 `ARCTURUS ICON` icons 522 行 / sb 225 行。但新回归：`VfxXgh+A2Xghfc` 的 52B UBO 中整数/标志字节被浮点过滤误伤（变化 byte 位置 21→8），通用分支全活导致 shader 膨胀到 192–36,480 words（平均 16,525），backboardd 73 次编译共 286.7s（Vfx 71 次/286.4s，平均 4.03s，最大 10.27s）。
- **S26 修复**：`runtime/ArcturusEngineCA.m` 仅对名字含 `glass_` / `sdf_filter_` / `variable_blur_` 的 shader 应用浮点过滤（缓存加载与新生成 fold 都用 `foldFloat` 门控），`VfxXgh+A2Xghfc` 等 VFX uber 保留完整 fold mask；`hm_fold_key` salt 升为 `discrete-v3`，使 S25 坏 fold 缓存失效。
- **S26 补丁/CI**：完整累计补丁 74,858 B，commit `acd78d323141da802b8c5f2c8dedef56f871b97b`；CI run 53284951980 SUCCESS，artifact 18460178338；`ArcturusEngine` 9,286,560 B md5 `bd8bcb301cdbbdc6336d676dde9bdcdf` sha256 `c4eff23a539f8c32c26d938df53a508ffaf5b0cdc479284bebcebaa5c7561065`；镜像 `shim-445-arcturus-s26-foldscope-auto300.img` 85,303,296 B md5 `8e00f35324b4775762629fe48426dc74` sha256 `f4e1bcf9a4552319e9007af87b9f6cc21dd5d6012dcfb7cea5612065c7d7f2d8`；cmdline 保持 `arcturus=1 metal_spec_defer=120 metal_fps=1`（含 `flamereboot=300`，保留 `private/var/local/live-glass`）。
- **S26 状态与实机结果**：已通过 TWRP 写入 `/dev/block/sde49`（20,826 块），回读前缀 md5 一致；已回收 `logs26.txt` / `fetched/s26_*` / `s26_summary.txt`。本次启动段（截至 318.291s WDT）稳定性：`fault-diag` / `SMMU` / `fence wait` / `recover:` / `GPU hang` / `trigger reset` 全 0，`hwfault 0`；16 条 `SWEET GPU: 5s` 全 `0 missed`；sb/bb/icons 当前段 `refused` / `Cannot allocate` / `CRASH` 均 0，无 OOM 或 `exceeded mem limit`；kernel CRASH 仅既有 MessagesBlastDoo 8 次 + MobileSMS 1 次（与 S25 持平）。特化/链接：本次启动段 0 行 `instruction words` 特化编译日志（`specialise` 统计均为 0 compiled），backboardd 340 次 linked / 0.849s（S25 416 次 / 1.28s，S24 857 次 / 4.18s），SpringBoard 93 次 / 0.120s（S25 55 次 / 0.17s，S24 149 次 / 19.24s），iconservicesagent 238 次 / 0.388s（S25 221 次 / 0.46s，S24 513 次 / 7.08s）；`VfxXgh+A2Xghfc` 恢复 40/52 字节参与路径选择、8 条 linked 为 0.8–6.0ms，无 S25 的 34k-word 膨胀与 286.7s 编译回归；浮点过滤日志仅出现在 `sdf_filter...+glass_foreground_sdf_lph`（48 字节）与 `variable_blur...+glass_background_no_bleed_lph`（96 字节）。资源/帧率：GPU 池峰值 579 MB（S25 873 MB，S24 1035 MB），`pool: no` 0 次（S25 4 次，S24 22 次）；`SWEET FB: 5s` 17 窗口中活跃段连续 6 个窗口 41.0–52.8 fps，峰值 52.8 fps，整体均值 24.4 fps（含低活跃/静态窗口），无 `refused`。图标路径活跃：iconservicesagent `ARCTURUS ICON` 515 行（draw #0–#95），SpringBoard 303 行（draw #0–#56）。结论：S26 已达到“压住玻璃 shader 特化风暴、恢复 Vfx fold、降低编译与 GPU 池压力、稳定性不回归”的目标，诊断线暂止于此；图标/液态玻璃最终观感未做目视验收，后续是否替换生产路线另行评估。生产主线 HotMetal2 + metal2vulkan + Turnip 与正式镜像未改动。

---

## 9. S27–S29（2027-01-02 · 原生 Metal 路线跑通，stay 版留机）

- **S27（去探针）**：commit `4529f790`，CI run `53289929773`，bundle 9,268,512 B md5 `c3afaba7c0c1fe4ceeaddc9e2c12a7ab`；镜像 `shim-445-arcturus-s27-formal-auto300.img` md5 `5efcf8f200647ab69feabdffcc8ad2e7`。两轮实机：run1 锁屏静置（探针全 0、稳定 0、51.8 fps、池 453 MB），run2 真实交互（`SWEET GPU: 5s` 54 条全 0 missed、45–57.6 fps、iconservicesagent 56 surface / 164 linked / 91 specialise、池峰值 backboardd 961 MB）。残留 `hm_describe_function`（`metal_fps=1` 门控）。
- **S28（删 `hm_describe_function`）**：commit `cbb8d77f`，CI run `53293464315`，bundle 9,268,400 B md5 `76cb4a5c139a85efe2abbb4cc5152a1e` sha256 `e77a8962848cc5471533ab028d97cfd01392fc74d961a574879a369c055e3a5c`；镜像 `shim-445-arcturus-s28-formal-auto300.img` md5 `d0c9034e556503fcf704a772bdd2d907` sha256 `672d7554f302c202826736d7ffabd2508a0e36fca3666046912f8db5f69b3a8d`。实机：探针/ivar dump 全 0、43 条 GPU 5s 0 missed（最高 699 submits）、0 recover/hang/fault-diag/fence wait、`hwfault 0`、iconservicesagent 0 CRASH、`exceeded mem` 0；`SWEET FB: 5s` 峰值 59.6 fps（40–52 多窗）；池峰值 backboardd 840 MB / Spotlight 320 MB / icons 128 MB。
- **S29 stay（生产候选）**：`shim-445-arcturus-s29-stay.img` 85,295,104 B md5 `5e3564e91a52b4856a9910703ebc9d03` sha256 `e2b63f10a9da8e6f91c52b88447d87abe151d1bbe77e3145c27fe2a2b107270f`；bundle 同 S28；cmdline `flamereboot=0`、去 `metal_fps=1`，保留 `arcturus=1 metal_spec_defer=120` 与 live-glass；stamp `redwood/fw/arcturus-stay-29`。20:11:26 重启进 iOS 后 >7 分钟未回落，stay 生效，设备留机。
- **观察**：Spotlight 触达进程级 GPU 池 cap（2 MB buffer refused，holds 383 MB / pool free 198 MB）→ 4 个 RG16 纹理 `Cannot allocate memory`；相机 `cameracaptured` 2 次崩溃（相机线既有问题）。日志：`D://hktmp//logs27r1/r2//*.txt`、`logs28.txt`、`fetched\s27*/s28_*`、`s27r2_summary.txt`、`s28_summary.txt`；watcher `watch_arcturus_s29_nosleep.py` 监听回落自动回收 `logs29.txt`。


### S30 (2027-01-02 21:01): one-variable GPU pool headroom experiment, prepared offline

- **Device state**: adb ports 5039/5037/5036/5038/5035/5034/5033 and fastboot all empty; S29 stay has been running normally in iOS for >50 min with no `flamereboot` watchdog and no `metal_fps` diagnostics. iOS exposes no adb, so the stay state was deliberately NOT interrupted.
- **Image**: `shim-445-arcturus-s30-pool-auto300.img` 85,295,104 B md5 `7459a494613d045b5403e51d03413fe7` sha256 `3be6d5dc344458ac0ec3bd24e0c38ed88cfb54badc52b85bcc73e9d7363a1568`. Built from the S28 formal auto300 image with exactly ONE change: `sweetgpuhigh=1024` -> `sweetgpuhigh=1536`. Bundle identical to S28 (`76cb4a5c...`), all other cmdline tokens asserted equal, all 153 pre-existing overlay members byte-identical, only new stamp `redwood/fw/arcturus-pool-30`; image size unchanged, headroom 2,416,640 B under the 87,711,744 B limit.
- **Question / goal**: S28 showed `SWEET MTL: v2 Spotlight: 2 MB buffer refused (holds 383 MB, 198 MB of the pool free): its cap` plus 4 texture `Cannot allocate memory` refusals. One run answers (1) whether `its cap` is a fixed 384 MB per-process ceiling or scales with the high-pool size, (2) whether `Cannot allocate memory` / `pool: no` drop, (3) whether peak fps (S28 59.6), `SWEET GPU: 5s` 0 missed, zero SMMU/fence/recover, and `exceeded mem limit` stay regression-free.
- **Auto-advance**: `watch_arcturus_auto30.py` (task `2tLrZM`, pid 50948) replaces the s29 return watcher. Silent while the handset is in iOS; on a natural fall back to fastboot/TWRP it runs: boot `rec-12.img` -> pull the S29 long-run logs + `s29_summary.txt` -> flash S30 with md5 readback -> `adb reboot` into the auto300 run -> on return pull S30 logs + `s30_summary.txt` -> flash S29 stay back and reboot into iOS -> exit. Any failure still attempts to restore stay. Helpers `flash_arcturus_s30.py`, `pull_arcturus_s30.py`; all four scripts pass `py_compile`.
- **Rollback**: S30 changes one cmdline token only; the auto-advance watcher restores S29 stay (`5e3564e9...`) after the run, so no manual intervention is needed.

- **Reproducible baseline (21:05)**: `arcturus_compare.py` judges on the kernel ring (current boot only); HFS-fetched per-process logs are cumulative across boots and reported separately (they contain 2022 `Cannot allocate memory` / 2955 `refused:` from older boots). `s28_baseline.txt`: `high GPU pool fallback 1024 MB enabled` (S30 must read 1536 MB, the direct proof the token took effect), 43 `SWEET GPU: 5s` windows all 0 missed (max 699 submits / 74% busy), `SWEET FB: 5s` peak 59.6 / mean 22.3 fps, >=40 fps 10 windows, <=10 fps 19 windows, GPU pool peak 859 MB (backboardd 840 / Spotlight 320 / iconservicesagent 128), `pool: no` 8, `its cap` 1, `Cannot allocate memory` 4, `refused:` 4, hard-fault keywords 0 (`SMMU` 11 / `hwfault` 2 are init-diagnostic strings). After the S30 run, `s30_baseline.txt` and `s30_vs_s28.txt` are generated automatically with per-metric BETTER/WORSE verdicts, plus the evidence for whether `its cap` is a fixed 384 MB per-process ceiling or scales with `sweetgpuhigh`.
- **Watcher update (21:06)**: auto-advance watcher now runs `arcturus_compare.py` right after pulling S30 logs; restarted as pid 44560 (task `JJOUA8`), state `none` (handset in iOS), silent until return. Five new scripts pass `py_compile`.


## S28 fluency bottleneck analysis + S31 closed-loop landing (2027-01-02 21:2x)

No handset interruption: the device stays in iOS on the S29 stay image. Stale watcher notifications (`0qYw2o`, `2tLrZM`) were superseded processes (exit 127, no error output); a wide adb port probe confirmed there is no host-side channel to trigger a return from iOS, so the auto-advance watcher must wait for a natural fallback.

**Bottleneck analysis** (`D:/hktmp/fluency_s28_analysis.txt`): 46 `SWEET FB: 5s` windows aligned with 43 `SWEET GPU: 5s` windows (1.6 s offset, 44 valid pairs). <=10 fps group (17 windows): GPU busy median 87 ms/5 s (~1.7%), submits median 101, avg panel copy 476 us. >=40 fps group (10 windows): busy median 2355 ms, submits 468, copy 1808 us. Frame rate correlates positively with GPU submit volume, i.e. low fps means the upstream compositor/backboardd produces no frames - not an Adreno 640 compute limit, not the 10 MB CPU panel copy, and not the 1024 MB high-pool exhaustion. Exact 10.0 fps windows (t=53.6/58.6/88.6/128.6 s; 50 swaps, busy 87 ms, 101 submits) coincide with `SWEET CPUFREQ: tier 2 -> 1 (touch_age~4.5 s swaps=0)` from the dynamic OSM governor (tick=100 ms, flamecpufreq=3): an idle power-saving throttle, not an interaction stall. `sweetfb_hz=60` is full-speed present per patch `0056-sweet-fb-throttled-present.patch` (`fFlushTicks=(hz==0||hz>=60)?1:60/hz`), so it can only lower the fps ceiling. All 8 `pool: no` events sit in two late clusters (292.9 s / 325.0 s), and `its cap` + 4 ENOMEM texture refusals at 353-355 s - far later than most low-fps windows. Conclusion: S30's 1536 MB high pool mainly removes pool exhaustion / ENOMEM / the per-process cap, and should not be expected to raise mean fps. Further fluency work needs the CPUFREQ governor tier throttle and upstream swap cadence, but `flamecpufreq` / `gpuflip` / `pfifo` kernel implementations are not in the locally visible xnu patches (only up to 0063), so they are not changed blindly.

**S31 landing image**: `shim-445-arcturus-s31-pool-stay.img`, 85,295,104 B, md5 `5a33b5942716dd1c63fb9919d5ddc899`, sha256 `2ca84a33255d81676933b455e7d91715edbb860491bbb8a1fb72982f990c4d73`. Based on the S29 stay image with the single variable `sweetgpuhigh=1024 -> 1536`, keeping `flamereboot=0` and no `metal_fps`; all 154 pre-existing overlay members are byte-identical, plus stamp `redwood/fw/arcturus-pool-stay-31`. Scripts: `mk_arcturus_s31_pool_stay.py`, `flash_arcturus_s31.py`.

**Closed-loop watcher** `watch_arcturus_auto31.py` (pid 52508, log `watch_arcturus_auto31.log`) replaces auto30: on a natural fallback it pulls the S29 long-run logs, flashes S30 (md5 readback), runs auto300, pulls S30 logs, runs `arcturus_compare.py`, then decides: if the ring shows `high GPU pool fallback [1536] MB enabled`, no critical metric (stability / missed / CRASH / exceeded mem / refused / ENOMEM) regressed, no >=10% fps regression, and at least one pool-pressure metric is BETTER, it flashes **S31 pool-stay** and leaves the handset in iOS; otherwise it restores **S29 stay**. Any failure still attempts a stay restore. The decision logic was tested with synthetic verdicts covering GOOD / FPS-VETO / CRITICAL-VETO / NOT-EFFECTIVE paths (a column-slice parsing bug was found and fixed). All 5 new scripts pass `py_compile`. Device state at 21:20:59 is `none` (iOS), watcher silent.


## S29 stay 103-minute long run + S30 result + comparability gate (2027-01-02 22:09)

**The closed loop ran end to end, untouched.** At 21:55:45 the handset naturally fell back to TWRP; `watch_arcturus_auto31.py` pulled the S29 long-run logs (21:57:02), flashed S30 with md5 readback (`7459a494...`, 21:57:13), rebooted, caught the 22:03:24 fastboot return, booted TWRP, pulled S30 logs (22:05:18), ran the comparison (22:05:23), decided S29 STAY, and restored `5e3564e9...` + rebooted into iOS (22:05:35).

**S29 stay long-run acceptance** (`D:/hktmp/stay_longrun_s29_report.txt`): `logs29.txt` is a single continuous boot from 18.1 to 6238.6 s = **103.7 minutes**, matching the 20:11:26 -> 21:55:45 wall clock. `metal_fps` / `flame wdt` 0 occurrences; 52 `SWEET GPU: 5s` windows all 0 missed (max 560 submits / 42% busy); fault-diag / recover / GPU hang / fence wait / trigger reset / exceeded mem limit all 0; CRASH only MessagesBlastDoo x15 + homed x1; final window still 560 submits / 33.0 fps. backboardd pool peak reached 787 MB at 4076.989 s with 2 `pool: no` (876 MB in use) and one `high GPU pool fallback in use (22 MB request)`, but `its cap` / ENOMEM / `refused:` all 0 -> the 1024 MB high pool does get pushed near its limit in long real use, yet never causes a functional failure.

**S30 surface result**: `high GPU pool fallback 1536 MB enabled` (token effective), zero stability regression (6 GPU 5s windows all 0 missed, stability 0, CRASH 45 -> 32), and every pool-pressure metric zeroed (`pool: no` 8->0, `its cap` 1->0, ENOMEM 4->0, `refused:` 4->0, GPU pool peak 859 -> 322 MB). But FB peak fps 59.6 -> 21.6, mean 22.3 -> 12.1, >=40 fps windows 10 -> 0. The landing logic vetoed on fps and restored S29 stay - a safe decision.

**Verdict review: this round is INCONCLUSIVE** (`D:/hktmp/s30_verdict_review.txt`). Both rings span 18.1-357.8 s, but S30/S28 ratios are: ring lines 24.8%, FB 5s windows 19.6%, GPU 5s windows 14.0%, RAPHAEL TOUCH 52.8%, Spotlight **7.4%**, cameracaptured 24.1% - while `SWEET SURF` 95.5% and `exec` 85.0% show comparable overall load. S28's 59.6 fps / 10 fast windows and its `its cap` / ENOMEM came from the user actually opening Spotlight/camera; the S30 round barely did. Also the S30 pool peak (322 MB) is only 31% of the 1024 MB baseline high pool, so no pool limit was ever approached: the clean pool metrics cannot be credited to 1536 either. The mechanism question (is `its cap` a fixed 384 MB per-process ceiling or scaled by `sweetgpuhigh`) remains unanswered (`S30 cap line: none`). The fps difference is NOT evidence of a 1536 regression, and the pool improvement is NOT evidence of a 1536 benefit.

**Scientific fix**: `arcturus_compare.py` now has `comparability()` (ring lines, FB/GPU heartbeat coverage, scene keywords, and whether the round's pool peak reached >=70% of the baseline high pool) and `landing_decision()` returning `s31` / `s29` / `retest`, writing `s30_landing_decision.txt`. On the current data it reports `COMPARABILITY: INCONCLUSIVE` -> `retest` (5 low-coverage checks, pool stress 31% NOT STRESSED), so future rounds cannot mistake interaction noise for a causal result.

**Automatic retest queue** `watch_arcturus_auto32.py` (pid 60220, MAX_ROUNDS=3): archived the 103.7-minute log and all r1 artifacts (`logs29_longrun_103min.txt`, `logs30_r1.txt`, `s30_vs_s28_r1.txt`, ...), then silently waits for the next natural fallback. Each round re-runs S30 (md5-verified flash, auto300, log pull, new gated decision); only a comparable passing round lands S31 pool-stay, a confirmed regression stops the queue, and `retest` restores S29 stay and queues another round. The handset is in iOS on S29 stay, undisturbed.

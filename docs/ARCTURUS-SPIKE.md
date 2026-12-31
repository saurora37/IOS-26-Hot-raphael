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

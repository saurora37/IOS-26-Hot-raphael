# A640 PM4 Stage 1 smoke (NativeMetal A640 移植第一步)

独立于 `cpp/pm4-a740`（A740 CommandBatch 发射器）的最小 A640 PM4 发射器：

- `a640_pm4.h/.cpp`：`pkt4`/`pkt7` 头（与 `sweet_a6xx.c` 相同 parity 编码）、A640 Turnip r2d 初始化序列（截自 `sweet_a6xx.c` 的 `blit_init[]`，已在 raphael A640 验证）、CP_BLIT copy/scale、CP_BLIT SOLID_COLOR clear、`validate_ib()` 结构校验。
- `test_a640_pm4.cpp`：主机自测，生成 `out/a640_copy_64x64.ib`（173 dwords，692B）与 `out/a640_clear_64x64.ib`（163 dwords，652B），以及源/目标 host 缓冲与 `a640_layout.txt`。
- 复制路径直接复用 A640 已验证的 Turnip `vkCmdBlitImage` r2d 寄存器序列（BGRA/RGBA8 linear，pitch 64B 对齐，1:1 `CP_BLIT` op=3）；clear 路径在相同状态上把 `RB/GRAS_A2D_BLT_CNTL` 加 `SOLID_COLOR`(bit7)，写 `RB_A2D_CLEAR_COLOR_DW0..3 = R,G,B,A`，发 `CP_BLIT` op=0（BLIT_OP_FILL）。clear 的寄存器组合来自 freedreno `crash_prefetch.log` 中 blob 的 8888 SOLID_COLOR 参考，尚未在实机激励。

## 构建与运行

```bash
cd /home/user/nmwork/a640_pm4
g++ -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter \
  -I. -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/include \
  -I/home/user/nmwork/NativeMetal/cpp/pm4-a740/third_party/mesa-registers/generated \
  a640_pm4.cpp test_a640_pm4.cpp -o test_a640_pm4
./test_a640_pm4
```

## 下一步（需要设备时）

1. 把 `out/a640_copy_64x64.ib` / `a640_clear_64x64.ib` 按 `a640_layout.txt` 的 IOVA 布局放入 GPU 可见 BO：`src@0x10000000`（`src_64x64_rgba8.bin`）、`dst@0x10010000`（`dst_zero_64x64_rgba8.bin`）、`scratch@0x10020000`（≥ 0x1000，zero），通过现有 `sweet_gpu` ring 提交；或打包进 393 诊断内核开机自测（不替换正式系统）。
2. 实机读回 `dst` 比对：copy 应与 `src` 逐字节相等；clear 应为 0xFF0000FF × 1024 像素（RGBA 字节序 R=FF,G=00,B=00,A=FF；若通道顺序反了需按 8888 格式调整 DW 顺序）。
3. 通过后进入 Stage 1b：三角形 3D 断言（需要 VS/FS IR3 + 3D 状态；不是 r2d 能覆盖）。
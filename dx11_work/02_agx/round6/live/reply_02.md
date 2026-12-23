生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写修复补丁来解决代码中的性能问题
模型输出:
### 结论与裁决

1. **① 非索引 CT32 纹理 `bothDiffColor=547, bothSame=0` 根因与裁决**
   - **失败点定位**：错位同时存在于上传侧与采样侧。上传侧若把 `hostVram + tbp0 * 256` 按线性行跨度直接镜像到 `g_texTex`，会跳过 PS2 VRAM 的 **64×32 页 / 8×8 块（`BlockTableC32`）/ 8×8 列（`ColumnTable32`）三层 swizzle** 与非页对齐块进位，且若未在纹理上传前同步已脏页或格式误用 `B8G8R8A8_UNORM`，所有纹理命中像素均偏色；采样侧 `SampleTex`（`gs_uav_ps.hlsl:111-116`）使用 `(float2(tc) + 0.5f) / float2(dim)` + `SampleLevel`，在 `g_texTex` 为复用槽位（物理尺寸大于 `dim`）时会发生 UV 缩放错位，且线性过滤因先 `floor()` 成整数 `tc` 而退化为点采样并丢失 `REGION_CLAMP/REGION_REPEAT` 语义。
   - **裁决**：选**上传侧在 C++ 经 `GSMem::ReadCT32/ReadCT24/ReadCT16/ReadCT16S` 解 swizzle 为行优先 `DXGI_FORMAT_R8G8B8A8_UNORM` + 采样侧改用整数 `g_texTex.Load(int3(tc, 0))` 与 4-tap `ClampWrap` 双线性**。理由：与现有 CLUT `g_idxTex` 同源，HLSL 不重复维护纹理 swizzle 表；`Load` 消除复用槽位尺寸错位；Haswell HD 4400 走只读纹理 L1 缓存，比每像素 4 次 `RWStructuredBuffer` 散射读更省 DDR3-1333 UMA 带宽。门控开关 **`PS2X_DX11_TEX_MIRROR_LAYOUT`**（默认 `0`）。

2. **② CT16 / CT16S / Z32 swizzle 移植裁决**
   - `gs_uav_common.hlsl` 补齐 `AddrC16Swizzle`、`AddrC16SSwizzle`（64×64 页、16×8 块、2×16 列折叠表，2 字节对齐返回并掩码 `0x3FFFFFu`）与 `AddrZ32Swizzle`（64×32 页、8×8 块 `kZ32BlockTable`、复用 `kC32ColTable`，4 字节对齐）。
   - 16 位像素在 `RWStructuredBuffer<uint> g_vram` 中按**32 位字内双半字**排布：`byteAddr & 2u == 0` 落低 16 位（`shift = 0`），`byteAddr & 2u == 2` 落高 16 位（`shift = 16`），与 `WriteVram16Atomic` 严格一一对应；门控开关 **`PS2X_DX11_SWIZZLE_C16`** 与 **`PS2X_DX11_SWIZZLE_Z32`**（均默认 `0`，关时沿用 `AddrLinearBytes`）。

3. **③ 自检扩展裁决**
   - 在 `dx11_compare_selfcheck.cpp` 拆出独立计数指标 **`edgeDiff`（`cpuOnly + dxOnly`）** 与 **`colorDiff`（`bothDiffColor`）**，并单独记录首次颜色差异坐标 `firstColorDiff`；新增 **`G_Solid_CT16`**、**`H_Solid_CT16S`**、**`I_Z32_WriteTest`** 三个用例。

4. **④ 准入风险核对结论**
   - `gs_dx11_eval.cpp` 的 `M1Uav` 路径**当前已放行 `CT16` 与 `CT16S` 颜色目标**，但在 `PS2X_DX11_SWIZZLE_C16=0` 时 PS 仍走 `AddrLinearBytes`，**一旦准入即全盘地址错位**；`Z32/Z24` 虽在 `IsSupportedZPsm` 白名单内，目前被 B1 深度门控（`!zmask || ztst != 1` 拒绝）暂时遮蔽，放开 Z 测试/写回前必须先验证 `PS2X_DX11_SWIZZLE_Z32=1`。

---

## ① 非索引 CT32 纹理镜像布局差异表与对齐方案

### PS2 VRAM CT32 逐块映射与差异表

| 维度 | CPU Oracle（`GSMem::ReadTexture` / `PixelStorageTraits<C32>::Read`，`ps2_gs_memory.cpp:45-51, 130-140, 223-229`） | 现状线性镜像 / `SampleTex` 偏差 |
| --- | --- | --- |
| 页几何与 `tbw` 行跨度 | 1 页 = **64×32 像素**（8192B），`tbw` 单位为 64px（1 页宽）；`page = (tbp0 >> 5) + (y >> 5) * max(tbw, 1) + (x >> 6)` | 若按 `y * tbw * 64 * 4 + x * 4` 线性拷贝，跨页与跨 32 行边界完全错位 |
| 页内 32 块排布（8×8 像素/块） | `BlockTableC32[4][8]`：行 0 `{0,1,4,5,16,17,20,21}`、行 1 `{2,3,6,7,18,19,22,23}`、行 2 `{8,9,12,13,24,25,28,29}`、行 3 `{10,11,14,15,26,27,30,31}`；非页对齐 `tbp0 & 31` 叠加后进位到下一页 | 线性读取把块 2/3 当成 `x=16..31, y=0..7`，实际位于 `x=0..15, y=8..15` |
| 块内 64 像素列序 | `ColumnTable32[8][8]`：每 2 行 16 像素（1 column = 64B），2×2 quad 交错（行 0 `{0,1,4,5,8,9,12,13}`，行 1 `{2,3,6,7,10,11,14,15}`） | 线性读取在 8×8 块内逐像素错位，2×2 子块完全打乱 |
| 行列翻转关系 | PS2 GS 原点为左上角（`v=0` 顶行，向下递增），与 D3D11 `Texture2D` 左上原点一致，**无需 Y 翻转** | 若复用 OpenGL 翻转逻辑或槽位尺寸 `> dim` 用 `uvNorm` 采样，会导致坐标拉伸/翻转 |
| 通道字节序 | 小端 `uint32_t` = `0xAABBGGRR`（内存字节序 `R, G, B, A`），对应 `DXGI_FORMAT_R8G8B8A8_UNORM` | 若误绑 `B8G8R8A8_UNORM` 会导致 R/B 互换，所有非灰像素 `bothDiffColor` |
| 采样侧 `SampleTex`（111–116 行） | `uC/vC` 先 `ClampWrap`，线性模式对 4 个经 `ClampWrap` 后的 texel 双线性插值 | 现状 `uvNorm = (tc + 0.5) / dim` 依赖 `g_texTex` 尺寸恰等于 `dim`，且线性模式先 `floor()` 导致插值退化 |

---

## ② CT16 / CT16S / Z32 swizzle 寻址与半字回写说明

1. **页/块/列换算口径**
   - **`AddrZ32Swizzle`（Z32 / Z24）**：与 C32 同为 **64×32 像素/页**、**8×8 像素/块**（256B），`page = (baseBlocks >> 5) + (y >> 5) * max(bw64, 1) + (x >> 6)`，块表改用 `kZ32BlockTable[4][8]`（`ps2_gs_memory.cpp:53-59`），列表复用 `kC32ColTable[8][8]`，字节偏移 `((page * 2048 + ((baseBlocks & 31) + blockId) * 64 + colId) * 4) & 0x3FFFFFu`。
   - **`AddrC16Swizzle` / `AddrC16SSwizzle`（CT16 / CT16S）**：参照 `ps2_gs_psmct16.h:58-72`，**64×64 像素/页**（4096 像素 = 8192B），**16×8 像素/块**（128 像素 = 256B），`page = (baseBlocks >> 5) + (y >> 6) * max(bw64, 1) + (x >> 6)`（注意 `y >> 6`），块坐标 `yBlock = (y >> 3) & 7`、`xBlock = (x >> 4) & 3`，列内偏移由 `((y >> 1) & 3) * 32 + kC16ColTable[y & 1][x & 15]` 给出（与 8×16 `ColumnTable16` 逐位等价），字节偏移 `((page * 4096 + ((baseBlocks & 31) + blockId) * 128 + colPx) * 2) & 0x3FFFFFu`。
2. **16 位单元与 `WriteVram16Atomic` 对应关系**
   - HLSL 统一按**字节地址**计算，`g_vram` 以 32 位 `uint` 寻址：`wordIdx = byteAddr >> 2u`，`shift = (byteAddr & 2u) * 8u`。
   - 因 `kC16ColTable` 将 `(x, y)` 与 `(x + 8, y)` 映射到相邻的偶/奇像素编号（如 `(0,0)->0` 占低 16 位，`(8,0)->1` 占高 16 位），同一三角形内相距 8 像素的两条 PS 线程会并发命中同一 `wordIdx` 的高低半字；`WriteVram16Atomic` 通过 `InterlockedAnd(~(0xFFFFu << shift))` + `InterlockedOr((val16 & 0xFFFFu) << shift)` 在互不相交的高低半字上可交换执行，无半字撕裂；回读侧 `(fbWord >> ((fbAddr & 2u) * 8u)) & 0xFFFFu` 与之完全对称。
3. **调用点与同步点**
   - HLSL：`psMain` 颜色读取/写回（`AddrColorBufferBytes`）、Z 读取/写回（`AddrZBufferBytes`）；当前 M1 UAV 路径无 CS 光栅化，后续若增补 Clear/Copy CS，直接 `#include "gs_uav_common.hlsl"` 复用同一组函数。
   - C++：`gs_dx11_vram.cpp`（506–583 行 `ComputePixelOffset` / `ReadVram` / `WriteVram`）同步按 `enableSwizzleC16` / `enableSwizzleZ32` 分派到 `GSMem::TargetPixelOffset(psm)`，保证 CPU 侧页号估算、回读与 HLSL 字节偏移一致。

---

## ④ Oracle 与准入现状核对（`gs_dx11_eval.cpp`）

### CPU 端逐位对照 Oracle 清单
- `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp`：`GSMem::
WebChannel 会话已建立并关闭 (SID=bAm3ME...O1Vg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_13d6846aea8df2a6 requestId=r_bf12fb8f94f0a4d5 responseId=rc_823471a859da0e87
生成遥测: 出 2.2K tok · 解码 18.5 t/s (峰值 109) · 端到端 7.0 t/s · 首字 158.6s · 总 322.2s

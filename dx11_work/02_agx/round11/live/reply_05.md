生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 排查 CT16/CT16S 地址布局及渲染差异
[Agent 状态] 排查 CT16/CT16S 线性布局与 Swizzle 地址差异
[Agent 状态] 实现 CT16 布局不支持的回退逻辑
[Agent 状态] 校验 DX11 纹理格式与 PS2 语义对齐
[思考] 分析您提供的架构文件
模型输出:
### 结论与裁决

**定性：第 1 类（HEAD DX11 默认关下 CT16/CT16S 走 linear 占位）叠加第 3 类（`hwEvaluate` 缺少 `enableSwizzleC16` 拒收门，导致未开启 swizzle 的 GPU 路径被静默放行并产生脏 diff），不是自检期望或阈值错误。**

- **核心失败点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp:154` 默认 `enableSwizzleC16 = false`（环境变量名为 **`PS2X_DX11_SWIZZLE_C16`**，注意非 `PS2X_GS_SWIZZLE_C16`），但 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp:25-29, 186` 在 M1 UAV 模式下无条件放行 `GS_PSM_CT16` / `GS_PSM_CT16S`。结果 `G_Solid_CT16` 与 `H_Solid_CT16S` 在日志中均以 `accepted=1 fallback=0` 进入 GPU，HLSL `AddrColorBufferBytes`（`gs_uav_common.hlsl:331-344`）因 `FLAG_SWIZZLE_C16==0` 按 **linear 字节偏移**写入 `g_vram`，而 CPU 后端与读回接口（`GSDx11Backend::ReadVram` 委托 `GSMem::ReadCT16/ReadCT16S`）始终按 **PS2 GSMem swizzle** 读出，造成像素错位与脏页漏拉回。
- **附带诊断现象（非主因）**：`G_Solid_CT16` 日志中出现 `cpu=0x0000B000`（而非 `PackBg16(0xFF604020)=0xB104`），进而把 1126 个错位像素全部分类为 `colorDiff` 而 `edgeDiff=0`，原因是 `MakeCt16Batch()` 设置了 `fbmsk=0x00070707u`，而 `ClearFramebuffer` 对 16 位背景色做了 `0xB104 & ~0x0707 = 0xB000`（未按 PS2 32-bit `FBMSK` 有效掩码 `0x80F8F8F8u` 过滤）。该现象不影响默认关回退 CPU 后的逐像素一致（`diff=0`），但已单列为 `ClearFramebuffer` 待核查项。
- **本轮保守裁决**：保持 `enableSwizzleC16` 默认 `0`，不修改 `dx11_compare_selfcheck.cpp` 断言与阈值；在 `hwEvaluate` 新增 `GSDx11RejectReason::UnsupportedC16Layout` 门控，默认关时显式拒绝 CT16/CT16S 并回退 CPU 精确路径。round10 抽取的 `gs_dx11_q5_compare_test.cpp` 仅测了 CT16 作为纹理采样源（`frame.psm=CT32`），未包含 CT16/CT16S 帧缓冲门控补丁，无重复补丁冲突。

### 1. CT16 / CT16S 存储语义与实测差异像素分布证明

#### 1.1 存储格式、Swizzle 与掩码对照
- **像素位域与字节序**（小端 16-bit **RGBA5551**，非 RGB565 / 非 BGRA）：
  - `bits[4:0] = R5 = (R8 >> 3) & 0x1F`、`bits[9:5] = G5`、`bits[14:10] = B5`、`bit[15] = A1 = (A8 >= 0x80) ? 1 : 0`。
  - 对应源码：`dx11_compare_selfcheck.cpp:25-32`（`PackBg16`）、`gs_uav_common.hlsl:166-178`（`PackPsmColor`）、`gs_dx11_non_indexed_tex.cpp:17-24`（`ExpandCt16ToRgba8`）。
  - 自检常量验证：`kBg = 0xFF604020` → `0xB104`；三角顶点 `(255,60,60,255)` → `0x9CFF`（与日志 `dx=0x00009CFF`、`H_Solid_CT16S cpu=0x0000B104` 完全吻合）。
- **页 / 块 / 列 Swizzle 公式**（`ps2_gs_psmct16.h:9-82`、`ps2_gs_memory.h:274-326, 398-409`、`ps2_gs_memory.cpp:63-85, 142-152`）：
  - 页尺寸 `64×64` 像素 = `4096` 像素 = `8192 B`（32 块/页）；块排布 `4 列 × 8 行`，每块 `16×8` 像素 = `128` 像素 = `256 B`；块内 4 列（`((y>>1)&3) * 32` 像素），每列 `16×2` 像素由 `columnTable16[y&1][x&15]` 映射。
  - 字节地址公式（`ps2_gs_psmct16.h:58-72` 与 `ps2_gs_memory.h:398-409` 逐位等价）：
    $$\text{page} = \lfloor \text{bp}/32 \rfloor + \lfloor y/64 \rfloor \cdot \max(\text{bw}, 1) + \lfloor x/64 \rfloor$$
    $$\text{byteAddr} = \big(((\text{page}\ll 12) + ((\text{bp}\bmod 32) + \text{BlockTable}[(y\gg 3)\&7][(x\gg 4)\&3])\cdot 128 + ((y\gg 1)\&3)\cdot 32 + \text{Col16}[y\&1][x\&15]) \ll 1\big) \ \&\ \text{0x3FFFFE}$$
  - **CT16 vs CT16S 唯一布局差异**：仅在 `blockTable16`（`ps2_gs_psmct16.h:9-18`）与 `blockTable16S`（`ps2_gs_psmct16.h:20-29`，与 32-bit 兼容的块序重排）不同，页/列/位域完全相同。
- **Alpha / Color Mask 与纹理采样差异**：
  - 帧缓冲写入时，PS2 `FBMSK` 对 CT16/CT16S 按 32-bit 通道高位映射，仅 `0x80F8F8F8u` 有效（低 3 位 RGB 与 bit[30:24] 无效，`gs_dx11_eval.cpp:60-65` `EffectiveFbMask` 已按此实现）。
  - 纹理采样时，1-bit Alpha 依据 `TEXA(ta0, ta1, aem)` 动态展开为 8-bit：`A1==1 ? ta1 : ((aem && rgb==0) ? 0 : ta0)`；深度缓冲不支持 CT16/CT16S（深度使用独立 `Z16/Z16S/Z24/Z32` 与 `BlockTableZ*`）。

#### 1.2 与实测像素分布的精确数学对应（`round10_reg_dx11_compare_selfcheck.txt`）
以 `fbp=0, fbw=4`（行宽 256 px = 512 B/行）、三角 `(100,100)-(140,100)-(120,140)`（CPU 精确覆盖 800 像素）为例：
1. **日志首错点 `firstDiff=(162,70), dx=0x00009CFF` 的反推**：
   - `x=162=2\times 64+34`（`px>>4=2, px&15=2`），`y=70=1\times 64+6`（`py>>3=0, (py>>1)&3=3, py&1=0`），`page = 1\times 4 + 2 = 6`（基址 `49152 B`）。
   - **CT16**：`blockTable16[0][2]=8`，`addr = 49152 + 8\times 256 + 3\times 64 + 8\times 2 = 51408 B`；除以 2 得线性像素 `25704 = 100\times 256 + 104` → 恰好是 DX11 linear 写入的三角顶边像素 `(104,100)`。
   - **CT16S**：`blockTable16S[0][2]=16`，`addr = 49152 + 16\times 256 + 3\times 64 + 8\times 2 = 53456 B`；除以 2 得线性像素 `26728 = 104\times 256 + 104` → 恰好是 DX11 linear 写入的三角内部像素 `(104,104)`。
2. **为何 `H_Solid_CT16S` 为 `cpuOnly=795, dxOnly=373, bothSame=5, dxOnlyBbox=[128,70..191,121]`（总 diff=1168，边缘变体 ~1198）**：
   - CPU 精确三角 800 像素位于 `[100,100..139,138]`，与 linear 错位落点仅巧合重叠 5 像素，故 `cpuOnly=795, bothSame=5`。
   - DX11 linear 写入字节区间 `[51400, 71408]` 跨 Page 6/7/8，但后端 `preciseDirtyPages` 按 CT16 64×64 页估算三角 `[100..140, 100..140]` 仅标记了 Page `{5, 6, 9, 10}`；因此回读只拉回了 **Page 6**（`x∈[128..191], y∈[64..127]`），Page 7/8 的 linear 写入未被拉回，导致 `dxOnly` 精确落在 Page 6 内的 `[128,70..191,121]`（373 像素；开启 `EDGE_COVERAGE` 补齐右边 ~30 像素后即对应 ~1154/1198 量级）。
3. **为何 `G_Solid_CT16` 表现为 `colorDiff=1126, edgeDiff=0, cpu=0xB000`**：
   - `MakeCt16Batch()` 将 `fbmsk=0x00070707u` 传入 `ClearFramebuffer`，导致背景写成 `0xB104 & ~0x0707 = 0xB000 != ExpectedBgForPsm(0xB104)`，使 `CompareCase` 判定全部 65536 像素均为 `cpuNonBg && dxNonBg`，把 1126 个错位像素计入 `colorDiff` 而非 `edgeDiff`。

### 2. DX11 全路径逐文件核查与格式一致性

| 模块 / 文件 | CT16 / CT16S 现状 | D3D / DXGI 格式与 PS2 位域一致性 | 是否存在缺陷 |
| :--- | :--- | :--- | :--- |
| `gs_dx11_config.cpp:154` | `enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16", false)` | 默认关；未兼容 `PS2X_GS_SWIZZLE_C16` 别名 | 可选补别名，默认保持 `false` |
| `gs_dx11_eval.cpp:25-29, 186` | `IsSupportedFbPsm` 在 M1 UAV 无条件放行 CT16/CT16S（HW_RT 已只放行 CT32） | 未检查 `ctx.enableSwizzleC16` | **主缺陷：缺默认关拒收门** |
| `gs_dx11_vram.cpp:31-56, 445-463` | VRAM 为 4 MiB `RWStructuredBuffer<uint>`（`DXGI_FORMAT_UNKNOWN`, stride=4）；`ComputePixelOffset` 在 `enableSwizzleC16_==false` 时走 linear | 不使用 `B5G6R5`/`B5G5R5A1`，无 R/B 通道反序风险；`ReadVram` 实际由后端委托 `cpu_` swizzle | 占位本身符合默认关设计，需靠 `eval` 隔离 |
| `gs_uav_common.hlsl:166-189, 291-344` 与 `gs_uav_ps.hlsl:257-291` | `PackPsmColor`/`UnpackPsmColor` 手动打包 RGBA5551；`AddrC16Swizzle`/`AddrC16SSwizzle` 已与 `ps2_gs_psmct16.h` 逐位对齐；`WriteVram16Atomic` 做 16-bit 原子 RMW | **与 PS2 RGBA5551 完全一致**；但 `FLAG_SWIZZLE_C16==0` 时 `AddrColorBufferBytes` 回落 `AddrLinearBytes` | 需由 `eval` 阻止 `enableSwizzleC16==false` 进入 GPU |
| `gs_v2_common.hlsl:112-135, 206-253` 与 `gs_v2_ps.hlsl:140-175` | 同上（`V2Addr16Swizzle` + `V2AddrColorBytes` + `V2WriteVram16Atomic`），V2 默认关 | 与 PS2 一致；受同一 `eval` 门控保护 | 同上 |
| `gs_dx11_non_indexed_tex.{h,cpp}` | CPU 经 `GSMem::ReadCT16/ReadCT16S` 解 swizzle 并展开至 `DXGI_FORMAT_R8G8B8A8_UNORM`（`t1`），HLSL `ApplyNonIndexedTexAlpha` 实时展开 `ta0/ta1/aem` | **与 PS2 完全一致** | 无缺陷（受 `enableTexMirrorLayout` 门控） |
| `gs_dx11_clut_state.cpp:25-33, 152-168` | CPU 经 `GSMem::ReadCT16/ReadCT16S` 打包到 `DXGI_FORMAT_R32_UINT`（`t0`）+ `R8_UINT` 索引（`t2`），HLSL 实时展开 `ta0/ta1/aem` | **与 PS2 完全一致** | 无缺陷（受 `enableClutSample` 门控） |

### 3. 最小增量修复补丁（默认关显式回退 CPU，零改动其他 PSM / Z32 / CLUT）

修复策略：
1. 在 `GSDx11RejectReason` 末尾追加 `UnsupportedC16Layout`（名称 `"UNSUPPORTED_C16_LAYOUT"`），在 `GSDx11EvalContext` 增加 `bool enableSwizzleC16 = false;`。
2. 在 `gs_dx11_eval.cpp::hwEvaluate` 中：当 `gs.frame.psm` 为 `GS_PSM_CT16` 或 `GS_PSM_CT16S` 且 `!ctx.enableSwizzleC16` 时，直接返回 `Reject(GSDx11RejectReason::UnsupportedC16Layout)`，由既有 `GSDx11Backend::Submit` 回退 `GSCpuBackend` 并计入 `FallbackCount()` 与拒收原因统计。
3. 在 `gs_dx11_backend.cpp` 构造 `GSDx11EvalContext` 处透传 `cfg_.enableSwizzleC16`。
4. 在 `gs_dx11_config.cpp` 保留 `enableSwizzleC16` 默认 `false`，同时兼容 `PS2X_DX11_SWIZZLE_C16`（优先）与 `PS2X_GS_SWIZZLE_C16`（别名）。

#### 补丁 1：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`（函数级/结构体增量）
- **落点 A**：`enum class GSDx11RejectReason` 末尾（`XyOffset` 之后）追加枚举项；
- **落点 B**：`struct GSDx11EvalContext` 中 `enableZ32Depth` 附近追加 `enableSwizzleC16` 字段（默认 `false`）。

```cpp
// 落点 A：enum class GSDx11RejectReason 末尾（紧跟 XyOffset 之后）
    XyOffset,
    // 默认关（enableSwizzleC16=false）时拒收 CT16/CT16S 帧缓冲，显式回退 CPU 精确 swizzle 路径
    UnsupportedC16Layout,
};

// 落点 B：struct GSDx11EvalContext 成员列表（紧跟 enableZ32Depth 之后）
    bool enableZ32Depth = false;
    // 默认 0：对应 GSDx11Config::enableSwizzleC16（PS2X_DX11_SWIZZLE_C16 / PS2X_GS_SWIZZLE_C16）
    bool enableSwizzleC16 = false;
```

#### 补丁 2：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`（完整文件）

=== FILE: src/lib/gs/dx11/gs_dx11_eval.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
// 版本：v2（来源：第 29 轮结论 r_c5f0a34c1f2f41a6/rc_a37b293a1fad4530，4 Neon；按 B1/B2/B3/B4 落地）
// 相对 v1：
//   B1(A5) 深度门收窄：M1/HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)；
//   B2(A6) M1 UAV 不写深度；写 Z 收窄到二期 HW_RT（PS 输出 SV_Depth=float(zv)/16777216.0）；
//   B3     alphaOver128 初值由 tme 误取改为 false，逐顶点判 a>128；
//   B4     A2 tme 早拒保留；dual-source 单 RTV、ATST 整数比较口径保留。
// Round11 Q5 增量：默认关（enableSwizzleC16=false）时以 UnsupportedC16Layout 显式拒收 CT16/CT16S 帧缓冲，
//                  避免 UAV 侧 linear 占位布局被放行参与渲染与逐像素比较。
// v1 来源：reply_08（r_38d48eb1817d208b/rc_75565f37b87333d6）+ reply_26（A2，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "gs_dx11_depth_target.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
    "UNSUPPORTED_C16_LAYOUT",
};

bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental) return psm == GS_PSM_CT32;
    return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
}

bool IsSupportedZPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsSupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsIndexedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
{
    if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return fbmsk & 0x80F8F8F8u;
    return fbmsk;
}

GSDx11PageSet EstimateTexPages(const GSTex0Reg &tex0, uint16_t texW, uint16_t texH) noexcept
{
    const uint32_t baseByte = tex0.tbp0 * 256u;
    const uint32_t stridePx = std::max<uint32_t>(static_cast<uint32_t>(tex0.tbw) * 64u, texW);
    const uint32_t totalPx = stridePx * static_cast<uint32_t>(texH);
    uint32_t sizeBytes = totalPx * 4u;
    if (tex0.psm == GS_PSM_T4) sizeBytes = (totalPx + 1u) / 2u;
    else if (tex0.psm == GS_PSM_T8) sizeBytes = totalPx;
    else if (tex0.psm == GS_PSM_CT16 || tex0.psm == GS_PSM_CT16S) sizeBytes = totalPx * 2u;
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept { return {false, r}; }
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    return idx < std::size(kReasonNames) ? kReasonNames[idx] : "UNKNOWN";
}

GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11Bbox box{};
    if (batch.vertexCount < 3u) return box;
    // 【实现待定】核实 gs_frontend 是否已对 GSVertex::x/y 减去 xyoffset
    const auto &v0 = batch.vertices[0];
    const auto &v1 = batch.vertices[1];
    const auto &v2 = batch.vertices[2];
    if (!std::isfinite(v0.x) || !std::isfinite(v0.y) ||
        !std::isfinite(v1.x) || !std::isfinite(v1.y) ||
        !std::isfinite(v2.x) || !std::isfinite(v2.y)) return box;

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.x, v1.x, v2.x}))), sc.x0);
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.x, v1.x, v2.x}))), sc.x1);
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.y, v1.y, v2.y}))), sc.y0);
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.y, v1.y, v2.y}))), sc.y1);
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    return a.valid && b.valid && a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1 || a.hasZ != b.hasZ)
        return false;
    return !a.hasZ || (a.zbp == b.zbp && a.zpsm == b.zpsm);
}

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128) noexcept
{
    GSDx11BlendMapping out{};
    if (!prim.abe)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::One;
        out.destBlend = GSDx11BlendFactor::Zero;
        return out;
    }

    // C==1(Ad)、选择子==3、FIX>0x80、As>128 均强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u) return out;
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    const auto make = [&](GSDx11BlendOp op, GSDx11BlendFactor src, GSDx11BlendFactor dst,
                          float factor, bool dual) noexcept {
        out.supported = true;
        out.blendOp = op;
        out.srcBlend = src;
        out.destBlend = dst;
        out.blendFactor = factor;
        out.dualSource = dual;
        return out;
    };

    const float fixF = static_cast<float>(alpha.fix) / 128.0f;
    const auto srcA = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 要求双源能力
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        return supportsDualSource
                   ? make(GSDx11BlendOp::Add, GSDx11BlendFactor::Src1Alpha, GSDx11BlendFactor::InvSrc1Alpha, 0.0f, true)
                   : out;
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::InvBlendFactor, fixF, false);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    return out;
}

GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept
{
    // 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
    switch (ztst)
    {
    case 0u: return GSDx11ComparisonFunc::Never;
    case 1u: return GSDx11ComparisonFunc::Always;
    case 2u: return GSDx11ComparisonFunc::GreaterEqual;
    case 3u: return GSDx11ComparisonFunc::Greater;
    default: return GSDx11ComparisonFunc::Always; // 非法 ztst 保守回落 Always
    }
}

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU，
    // 避免 TRIANGLELIST 拓扑下把非三角图元当三角发射产生杂散三角形。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4：纹理采样只读副本路径未解锁（enableTextureSample=false）时，带纹理图元早拒并完整
    // 回退 GSCpuBackend，避免采样黑块；下方纹理 PSM/配置/页重叠检查保留为路径放开时的判定。
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    // P1-1：CLUT 索引采样未解锁（enableClutSample=false）时，T8/T4 继续回退 CPU。
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    // agx round5 复核（P0-1）：xyoffset 须在变换层按减号扣减；该扣减未实现前，
    // 非零 xyoffset 图元回退 CPU，避免顶点未平移导致出 NDC / 越界污染。
    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    // Round11 Q5：C16 swizzle 默认关时，HLSL 侧 CT16/CT16S 仅走线性地址占位，与 CPU GSMem swizzle 不一致；
    // 显式以 UnsupportedC16Layout 拒收并回退 CPU 精确路径，不得放行产生错位脏 diff。
    if ((gs.frame.psm == GS_PSM_CT16 || gs.frame.psm == GS_PSM_CT16S) && !ctx.enableSwizzleC16)
        return Reject(GSDx11RejectReason::UnsupportedC16Layout);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // Q5-②：统一走 GSDx11DepthTarget::EvaluateDepthGate（对齐 zte/ztst/zmask/date/datm）。
    // enableZ32Depth=false 时与旧口径逐项一致；开启后 M1 UAV 放行 Z32/Z24 ALWAYS 写，
    // HW_RT DSV 仅放行 Z24（D32_FLOAT 有损拒收 Z32），反深度未完成前禁止 GEQUAL/GREATER。
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    GSDx11DepthGateInput depthIn{};
    depthIn.mode = ctx.mode;
    depthIn.enableZ32Depth = ctx.enableZ32Depth;
    depthIn.depthTargetReady = ctx.depthTargetReady;
    depthIn.supportsD24S8 = ctx.supportsD24S8;
    depthIn.zpsm = gs.zbuf.psm;
    depthIn.zte = ((gs.test >> 16u) & 1u) != 0u; // TEST.zte（bit16）
    depthIn.ztst = test.ztst;
    depthIn.zmask = gs.zbuf.zmask;
    depthIn.date = test.date;
    depthIn.datm = test.datm;
    const GSDx11EvalResult depthRes = GSDx11DepthTarget::EvaluateDepthGate(depthIn);
    if (!depthRes.accepted) return depthRes;
    // B2(A6)：M1 UAV 路径不写深度（PS 只写颜色 UAV）。写 Z 仅在二期 HW_RT 开放：
    //   PS 必须输出 SV_Depth = float(zv)/16777216.0；VS bbox 四边形 z 不得取 0.0，
    //   否则整批像素被系统性错拒。整数 Z 归一化 / 反深度翻转在 HW_RT 未完成前，
    //   mapDepthFunc 不套用深度比较。

    if (test.date) return Reject(GSDx11RejectReason::Date);
    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false; // B3：初值不取 tme；逐顶点判 a>128
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        // 待实测风险：TEX1.mmin、HIGHLIGHT(tfx>=2) 归一化、VS 齐次除法
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u
WebChannel 会话已建立并关闭 (SID=yWAHh3...JQ8w)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_b43862adff959330 requestId=r_848f1f8b5962f0b4 responseId=rc_1de13e74fae2dcfa
生成遥测: 出 7.6K tok · 解码 24.7 t/s (峰值 159) · 端到端 16.7 t/s · 首字 105.3s · 总 454.2s

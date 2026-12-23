生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 分析DirectX批处理代码以生成补丁
模型输出:
### 结论与裁决

1. **r3code batcher 失败点定位（4 处实质缺陷）**：
   - **拓扑违规**：`gs_dx11_backend.r11.cpp` 的 UAV 软路径仍绑定 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP` 并调用 `DrawInstanced(4u, instCount, 0u, 0u)`；且未将 `uavBoxes_` 上传绑定到实例槽，跨图元或直接 `Draw` 时会触发 strip 桥接伪影，违背 P0-2 保序口径。
   - **保序假阳性拆批**：`GSDx11BatchAccumulator::CanMerge` 仅用批并集包围盒 `batchBox_.Overlaps(newBox)` 判冲突——虽不会漏拆 A-C 跨接，但对角分布的非重叠图元会因 Union AABB 膨胀产生大量无谓拆批；改为 **Union AABB $O(1)$ 快速放行 + 相交时全对 `primBoxes_` 精确检测**，兼顾不漏拆与低假阳性。
   - **状态键漂移与布局不兼容**：r3code 的 `GSDx11BatchKey` 缺少仓库 `DrawStateSig`（round3 B4 已补齐）中的 `texclut(cou/cov/cbw)`、`tex0.cld`、`tex1` 全字段、`xyoffset(ofx/ofy)`、`prim.ctxt`；同时 r3code 使用 48B `GSDx11BatchVertex` + 80B `GSDx11BatchConstants`，与现有仓库已编译 HLSL 的 56B `VsInputCpu` + 416B `GsDrawCbCpu` 布局不同。
   - **DeviceLost 丢图元**：r3code `FlushMergedBatchLocked()` 在上传/常量失败进入 `OnDeviceLost` 后仅执行 `batcher_.Reset()`，未把当前批原始 `GSPrimitiveBatch` 按序回退给 `cpu_->Submit()`。

2. **拓扑与带宽取舍裁决（HD 4400 / i3-4170 / DDR3-1333 UMA 20.8 GB/s 口径）**：
   - **全路径统一为 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST`**，彻底移除 `TRIANGLESTRIP`（无桥接、无退化顶点开销）。
   - **普通三角形（3 顶点无共享）**：采用**非索引 `TRIANGLELIST` + `Draw(vertexCount, 0u)`**。PS2 GS 提交的独立三角形在平直着色（`iip=0`）或独立 UV 下顶点不共享，建动态 IB 反增 `6B/图元` 写读带宽与 CPU 填表成本，属净负收益。
   - **纯 Sprite 批（2 顶点→4 角点→2 三角形）**：提供可选**静态预烘焙 `D3D11_USAGE_IMMUTABLE` 16-bit IB**（`useBatcherV2SpriteIb`，24 KiB 驻留，零每帧 Map）。单 Sprite 展开 6 顶点占 `6 × 48B = 288B`，改 4 顶点 + 6 索引仅 `4 × 48B + 12B = 204B`（降约 29% UMA 带宽）；三角形与 Sprite 混排时自动拆批或回退非索引 `Draw`。
   - **UAV 实例化盒（若启用 `DrawInstanced` 路径）**：由 `TRIANGLESTRIP` + `DrawInstanced(4u, instCount, ...)` 修正为 **`TRIANGLELIST` + `DrawInstanced(6u, instCount, 0u, 0u)`**（VS 按 `SV_VertexID` 0..5 映射 `0-1-2, 0-2-3`），并通过 `UploadUavInstances` 显式上传至 slot 1。

3. **与现有 `FlushPending` 合入裁决：选择方案 ②（共存 + `useBatcherV2` 默认 OFF 的 kill-switch）**：
   - 保留现有 `FlushPending` / `BindAndDrawGroup` 为默认稳定路径（零回归风险，完全符合默认保守口径）。
   - 新增 `GSDx11Config::useBatcherV2 = false`（`PS2X_DX11_BATCHER_V2=0|1`）及 `useBatcherV2SpriteIb = false`（`PS2X_DX11_BATCHER_V2_SPRITE_IB=0|1`）。
   - 若 v2 管线资源（`batchRing_` / 对应 v2 InputLayout 与 Shader）未就绪或初始化失败，自动降级回现有 `FlushPending`，绝不静默丢绘制。

---

### 一、受影响常量与换算口径（STRIP → LIST）

| 项目 | r3code 原口径（含 STRIP） | LIST 改造后口径 | 说明（HD4400 / DDR3-1333） |
| :--- | :--- | :--- | :--- |
| 三角形顶点数 | `3u` | `kTriangleVertexCount = 3u` | 非索引 `Draw(vertCount, 0)` |
| Sprite 非索引顶点数 | `6u` | `kSpriteListVertexCount = 6u` | 展开为 `(tl,tr,br), (tl,br,bl)` |
| Sprite 静态 IB 顶点/索引数 | 无 | `4u` 顶点 / `6u` 索引（`R16_UINT`） | 仅纯 Sprite 批启用，`kMaxIndexedSprites = 2048u`（8192 顶点 < 65535，避开 `0xFFFF` restart） |
| UAV 实例盒顶点数 | `4u`（`TRIANGLESTRIP`） | `kUavQuadListVertexCount = 6u`（`TRIANGLELIST`） | `DrawInstanced(6u, instCount, 0u, 0u)` |
| 单批最大顶点数 | `12288u`（按 3 对齐） | `AlignDown(maxV, 6u)`（默认 `12288u`，为 3 与 6 公倍数） | 防止 Sprite 展开到一半被截断 |
| 单批最大图元数 | 无显式上限 | 绑定 `config_.batchMaxPrims`（clamp `[1, 256]`） | 最坏全 Sprite 仅 `256 × 6 × 48B = 72 KiB`，减少 ring 回绕 |
| Ring / Spill 溢出字节 | `verts.size() * 48B` | 非索引 `verts.size() * 48B`；IB 批 `spriteVerts * 48B`；实例 `uavBoxes.size() * 16B` | 单次超主环容量显式返回 `Overflow` 走 `drawSpillVb_`（64 KiB 向上对齐） |

---

### 二、重叠评估、开关真值表与保序复核

#### 1. batcherV2 与现有 `FlushPending / BindAndDrawGroup` 重叠对比

| 维度 | 现有 `FlushPending / BindAndDrawGroup` | 改造后 `batcherV2` | 结论 |
| :--- | :--- | :--- | :--- |
| 状态键 | `DrawStateSig`（含 B4 补齐字段，缺 `clutEpoch`/`texCacheEpoch`/`alphaKind`） | `GSDx11BatchKey`（补齐 B4 全部字段 + epoch） | V2 更全 |
| 拆批规则 | 同签名连续合批；UAV 全对 `bboxIntersects`；HW_RT 不拆批 | Union AABB $O(1)$ 快筛 + 全对 `primBoxes_` 精确检测；HW_RT 不拆批 | 等价且 V2 更快 |
| 顶点/常量上传 | `GSDx11RingBuffer`（每批 1 次 CB + `3*n` 顶点，`VsInputCpu` 56B） | `GSDx11BatchVertexRing`（`NO_OVERWRITE`/`DISCARD` + 独立 Spill VB + 静态 Sprite IB，48B） | V2 抗溢出与 UMA 带宽更优 |
| API 状态去重 | 无（每组重复 `SetShaders`/`SetViewport`/`SetLayout`） | `GSDx11ParamDedup` 参数级单 setter 去重 | V2 降 i3-4170 驱动 CPU 开销 |
| 失败回退 CPU | 按 `pending_[j..end]` 顺序回退 `cpu_->Submit` | 补齐 `pendingV2Source_` 镜像，失败按序回退 `cpu_->Submit` | 已对齐保序红线 |

#### 2. 开关优先级与组合关系

- `useBatcherV2 == false`（默认）：完全走现有 `FlushPending` / `BindAndDrawGroup` 路径，受原有 `enableBatching`、`sameStateBatching`、`enableHwRt` 控制，行为 100% 不变。
- `useBatcherV2 == true`：
  - 若 `batcherV2Ready_ == false`（如初始化失败或 v2 专用 Shader/Layout 尚未创建），静默降级回现有 `FlushPending` 路径并记录原因。
  - 若 `batcherV2Ready_ == true`：`Submit` 直接入 `EnqueueBatcherV2Locked`，不再向 `pending_` 追加；此时**单图元/合批上限**由 `batchMaxPrims`（`enableBatching == false && sameStateBatching == false` 时强制 `maxPrims = 1` 退化为逐图元保序发射）控制；`enableHwRt` 决定 `activeRasterPath_` 为 `HwRt` 还是 `UavSoft`。

#### 3. 保序口径复核

- **UAV 软路径（`GSDx11RasterPath::UavSoft`）**：
  - 改 `TRIANGLELIST` 仅消除跨图元拓扑桥接，**不改变 UAV 无硬件 ROP 序列化的本质**。因此全对 bbox 相交拆批（防止 A-C 跨接写后写/读改写乱序）**必须继续保留且仍然成立**。
  - Sprite 展开为两三角形 `(tl,tr,br)` 与 `(tl,br,bl)` 共享内部对角线，受 DX11 top-left fill rule 约束不重复覆盖同一像素，以单个 Sprite 的裁剪 bbox 作为冲突检测单位严格安全。
- **HW_RT 路径（`GSDx11RasterPath::HwRt`）**：
  - 跨重叠合批不因 bbox 拆批的三个前提：① 绑定真实硬件 RTV（及启用深度时的 DSV），由固定功能 OM/ROP 严格按输入顶点流保序；② 不存在帧内 RT→纹理自采样反馈环（仍由页集冲突在 `hwEvaluate` / `Flush` 边界强制排空）；③ 严格遵守仓库当前 ZMSK/ZTST 极性门禁（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），反深度归一化未完成前不放行 `GEQUAL/GREATER`。

---

### 三、完整文件补丁

=== FILE: include/runtime/gs/dx11/gs_dx11_config.h ===
```h
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础结构
//       + reply_21（补读同步追加字段，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
//       + Q3（新增 batcherV2 共存开关，默认 OFF 保持旧路径保守口径）
#pragma once

#include <cstdint>

enum class GSDx11BackendChoice : uint8_t
{
    Cpu = 0,
    Dx11 = 1,
};

enum class GSDx11FailTestMode : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
};

struct GSDx11Config
{
    GSDx11BackendChoice backend = GSDx11BackendChoice::Cpu; // PS2X_GS_BACKEND: "cpu"|"dx11"
    bool enableCompare = false;                             // PS2X_GS_COMPARE: 0..1
    uint32_t compareTolerance = 0;                          // PS2X_GS_COMPARE_TOLERANCE: 0..255
    GSDx11FailTestMode failTest = GSDx11FailTestMode::None; // PS2X_GS_FAIL_TEST: ""|"context"|"shaders"

    // 未验证路径，默认全部 OFF
    bool enableHwRt = false;                                // PS2X_GS_DX11_HW_RT: 0..1
    bool enableBatching = false;                            // PS2X_GS_DX11_BATCH: 0..1
    bool enableRingReuse = false;                           // PS2X_GS_DX11_RING_REUSE: 0..1
    bool enableD1D2 = false;                                // PS2X_GS_DX11_D1D2: 0..1
    bool enableGpuTiming = false;                           // PS2X_GS_DX11_GPU_TIMING: 0..1

    uint32_t clutSlots = 64;                                // PS2X_GS_DX11_CLUT_SLOTS: [8,256] pow2
    bool enablePerfProbe = false;                           // PS2X_GS_DX11_PERF_PROBE: 0..1
    uint32_t diagIntervalFrames = 60;                       // PS2X_GS_DX11_DIAG_INTERVAL: [1,3600]
    uint32_t errCheckBudget = 64;                           // PS2X_GS_DX11_ERR_CHECK_BUDGET: [1,4096]

    bool enablePerfLadder = false;                          // PS2X_GS_DX11_PERF_LADDER: 0..1
    uint32_t targetFps = 60;                                // PS2X_GS_DX11_TARGET_FPS: [15,240]
    bool enableCpuAsync = false;                            // PS2X_GS_DX11_CPU_ASYNC: 0..1
    bool useWarpAdapter = false;                            // PS2X_GS_DX11_WARP: 0..1

    // ---- 补读同步追加（reply_21；上游 sec_4.1/4.2 开关口径，一期默认 OFF）----
    uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX: clamp [1,256]（BATCH=0 时不生效）
    uint32_t skipEmptyMask = 0u;       // PS2X_DX11_SKIP_EMPTY: 0..15 (b0:sprOut b1:sprEmp b2:triDeg b3:triBox; 一期默认0只计数)
    bool enableDynamicRing = false;    // PS2X_DX11_DYNAMIC_RING: primsBuf DYNAMIC+DISCARD 替代 UpdateSubresource
    uint8_t perfProbeMode = 0u;         // PS2X_DX11_PERF_PROBE(0|1|2) / PS2X_DX11_NULL_PS=1(=1); 1/2态【实现待定】
    // 一期诊断开关（默认 OFF，关闭时零 QPC；具体采样字段【实现待定】）
    bool enableFrameDiag = false;       // PS2X_DX11_FRAME_DIAG（增 prims/draws/coveredPx/area/kicks/64哈希/>500ms尖刺）
    bool enablePrimDiag = false;        // PS2X_DX11_PRIM_DIAG（每60帧 Top-3(type,fb,zb,tex)与邻帧顶点哈希）
    bool enableCoveredPx = false;      // PS2X_DX11_COVERED_PX（CPU 几何覆盖估计计入 coveredPx_）
    bool enableHwRtSurvey = false;     // PS2X_DX11_HW_RT_SURVEY（纯计数调研：ZTST/zmask/ABE/ALPHA/ATST/AFAIL/PSM/页重叠）
    uint32_t surveyEvery = 60u;        // PS2X_DX11_SURVEY_EVERY: [1,3600]
    bool enableUpdDiag = false;        // PS2X_DX11_UPD_DIAG（上传路径 QPC 分解）
    uint32_t updEvery = 60u;           // PS2X_DX11_UPD_EVERY: [1,3600]
    // PS2X_DX11_INST_SLOT：一期不做；PS2X_DX11_PRESENT_INTERVAL：二期交换链【实现待定】

    // ---- v2 第二轮补读同步（第 29 轮口径）----
    bool enableShaderCache = false;       // PS2X_DX11_SHADER_CACHE: 0..1（DXBC 磁盘缓存，默认 OFF）
    bool presentFallback = true;          // PS2X_GS_PRESENT_FALLBACK: 非黑像素≤256 时用上下文帧
    bool skipVk = false;                 // PS2X_DX11_SKIP_VK: 本项目无 VK，仅记录口径，不接 Vulkan
    uint32_t ringBytes = 32u * 1024u * 1024u; // PS2X_DX11_RING_BYTES: clamp 16..64 MiB，320B 对齐

    // ---- round2 增量（digest R2-21..R2-81）：新行为默认 ON，env 可回退旧行为 ----
    // R2-1：不在每图元 Flush/Sync/PushGpu，排空只在批边界做一次。
    //       PS2X_DX11_BATCH_DRAIN=0 回退到旧的每图元排空（旧代码保留）。
    bool batchFlushDrain = true;
    // R2-2：脏页按 bbox 像素区间逐行估算，不再整行 fbw*64*bpp 标脏。
    //       PS2X_DX11_PRECISE_PAGES=0 回退整行估算（旧 EstimateTargetPages 保留）。
    bool preciseDirtyPages = true;
    // R2-3：同状态键连续图元合批进一次 Draw(3*n)，状态变化才 flush。
    //       PS2X_DX11_SAME_STATE_BATCH=0 回退逐图元 Draw。
    bool sameStateBatching = false;   // PS2X_DX11_SAME_STATE_BATCH: 0..1（回放验证前保守默认关）
    // R2-4：纹理采样只读副本（SRV）路径；round2-fix 默认 ON，关闭时 tme 仍回退 CPU。
    bool enableTextureSampling = true;  // PS2X_DX11_TEXTURE_SAMPLE: 0..1
    // R2-4：CLUT 256×1 查找表采样（T8/T4 索引）；round2-fix 仍默认 OFF（调色板路径未验）。
    bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1
    // R2-4：放开混合门（走已有 mapBlend/blend state）；round2-fix 默认 ON，不支持组合仍回退。
    bool hwBlendOpen = false;           // PS2X_DX11_HW_BLEND: 0..1（混合未实测前保守默认关）
    // R2-5：Present 仅回拷显示区域/无 GPU 脏页时跳过 PullGpu；PS2X_DX11_REGION_PULL=0 恢复整块回拷。
    bool regionPresentPull = true;
    // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
    bool statsLogging = false;

    // ---- Q3 合入：batcherV2（全 TRIANGLELIST + Spill VB + 参数级去重）共存开关 ----
    // 默认 OFF：继续走现有 FlushPending / BindAndDrawGroup 稳定路径；
    // PS2X_DX11_BATCHER_V2=1 启用 batcherV2（v2 管线未就绪时自动回退现有路径）。
    bool useBatcherV2 = false;          // PS2X_DX11_BATCHER_V2: 0..1
    // 仅在 useBatcherV2=true 且整批均为 Sprite 时启用静态 IMMUTABLE 16-bit IB（省约 29% UMA 带宽）。
    bool useBatcherV2SpriteIb = false;  // PS2X_DX11_BATCHER_V2_SPRITE_IB: 0..1
};

const GSDx11Config &LoadGSDx11ConfigFromEnv();

inline bool IsDx11BackendRequestedFromEnv() noexcept
{
    return LoadGSDx11ConfigFromEnv().backend == GSDx11BackendChoice::Dx11;
}

inline const char *FailTestModeName(GSDx11FailTestMode mode) noexcept
{
    switch (mode)
    {
    case GSDx11FailTestMode::Context: return "context";
    case GSDx11FailTestMode::Shaders: return "shaders";
    case GSDx11FailTestMode::None:
    default: return "none";
    }
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.h ===
```h
#pragma once

#include "runtime/gs/gs_types.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <wrl/client.h>
#endif

#include <array>
#include <cstdint>
#include <vector>

enum class GSDx11RasterPath : uint8_t
{
    UavSoft = 0, // UAV 软件光栅路径：无 ROP 保序，保留全对 bbox 冲突拆批，统一 TRIANGLELIST
    HwRt = 1,    // 硬件 RTV 光栅路径：ROP/Early-Z 严格保序，不因 bbox 重叠拆批，统一 TRIANGLELIST
};

// LIST 拓扑下受影响顶点数/索引数常量集中定义（彻底消除 TRIANGLESTRIP 魔数 4u）
struct GSDx11ListGeometryLimits
{
    static constexpr uint32_t kTriangleVertexCount = 3u;
    static constexpr uint32_t kSpriteListVertexCount = 6u;     // 非索引 LIST：2 三角形共 6 顶点
    static constexpr uint32_t kSpriteIndexedVertexCount = 4u;  // 静态 IB 模式：4 角点
    static constexpr uint32_t kSpriteIndexedIndexCount = 6u;   // 静态 IB 模式：{0,1,2, 0,2,3}
    static constexpr uint32_t kUavQuadListVertexCount = 6u;    // UAV 实例盒：由原 STRIP 4 顶点改为 LIST 6 顶点
    static constexpr uint32_t kMaxIndexedSprites = 2048u;      // 2048*4 = 8192 < 65535，安全避开 R16_UINT 0xFFFF
    static constexpr uint32_t kDefaultMaxVertices = 12288u;    // 3 与 6 的公倍数（4096 三角形或 2048 Sprite）
    static constexpr uint32_t kDefaultMaxPrims = 256u;         // 对齐 config_.batchMaxPrims 上限
};

// 16B 对齐批顶点（禁止拿 sizeof(Vertex) 当 alignment；对齐量固定为 2 的幂 16B）
struct alignas(16) GSDx11BatchVertex
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float q = 1.0f;

    float s = 0.0f;
    float t = 0.0f;
    uint32_t rgba = 0u;
    uint32_t fogAndFlags = 0u;

    float uvScaleX = 1.0f;
    float uvScaleY = 1.0f;
    uint32_t pad0 = 0u;
    uint32_t pad1 = 0u;
};

static_assert(alignof(GSDx11BatchVertex) == 16u, "GSDx11BatchVertex must be 16-byte aligned");
static_assert(sizeof(GSDx11BatchVertex) == 48u, "GSDx11BatchVertex size must be 48 bytes");

// UAV 非重叠实例数据（若启用实例盒发射，配合 TRIANGLELIST DrawInstanced(6, instanceCount, 0, 0)）
struct alignas(16) GSDx11UavInstanceBox
{
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
};

static_assert(alignof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox must be 16-byte aligned");
static_assert(sizeof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox size must be 16 bytes");

struct GSDx11ClippedBox
{
    bool valid = false;
    int32_t minX = 0;
    int32_t minY = 0;
    int32_t maxX = 0;
    int32_t maxY = 0;

    bool Overlaps(const GSDx11ClippedBox &o) const noexcept
    {
        if (!valid || !o.valid)
        {
            return false;
        }
        return !(maxX < o.minX || o.maxX < minX || maxY < o.minY || o.maxY < minY);
    }

    void Expand(const GSDx11ClippedBox &o) noexcept
    {
        if (!o.valid)
        {
            return;
        }
        if (!valid)
        {
            *this = o;
            return;
        }
        minX = (o.minX < minX) ? o.minX : minX;
        minY = (o.minY < minY) ? o.minY : minY;
        maxX = (o.maxX > maxX) ? o.maxX : maxX;
        maxY = (o.maxY > maxY) ? o.maxY : maxY;
    }
};

// 完整合批状态键（与仓库 DrawStateSig B4 口径完全对齐，并保留 epoch 字段防止两套键漂移）
struct GSDx11BatchKey
{
    // Frame / Scissor / XYOffset / Misc
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint16_t xyOffX = 0u;
    uint16_t xyOffY = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // Depth（仓库 ZMSK 极性：zmask=1 允许写入；键原样记录，门禁由 hwEvaluate 裁决）
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha test / DATE / PABE
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // Alpha blend / Fog / Color clamp / Dither
    uint8_t abe = 0u;
    uint8_t alphaKind = 0u;
    uint8_t csel = 0u;
    uint8_t bsel = 0u;
    uint8_t asel = 0u;
    uint8_t dsel = 0u;
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // Primitive & Texture configuration（补齐 texclut/cld/tex1/ctxt，含 CLUT 与纹理失效序号）
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
    uint8_t ctxt = 0u;
    uint8_t linearFilter = 0u;
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t tpsm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint8_t cld = 0u;
    uint8_t cbw = 0u;
    uint8_t cou = 0u;
    uint16_t cov = 0u;
    uint64_t clamp = 0u;
    uint32_t tex1Mmin = 0u;
    uint32_t tex1Pack = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
};

// 单批共享常量槽（16B 对齐，整批所有图元复用同一槽位）
struct alignas(16) GSDx11BatchConstants
{
    float rtWidth = 640.0f;
    float rtHeight = 448.0f;
    float xyOffsetX = 0.0f;
    float xyOffsetY = 0.0f;

    uint32_t fst = 0u;
    uint32_t tme = 0u;
    uint32_t tfx = 0u;
    uint32_t tcc = 1u;

    uint32_t ate = 0u;
    uint32_t atst = 1u;
    uint32_t aref = 0u;
    uint32_t afail = 0u;

    uint32_t fge = 0u;
    uint32_t colclamp = 1u;
    uint32_t alphaKind = 0u;
    uint32_t alphaFix = 0u;

    float fogR = 0.0f;
    float fogG = 0.0f;
    float fogB = 0.0f;
    float zScale = 1.0f;
};

static_assert((sizeof(GSDx11BatchConstants) % 16u) == 0u, "CB must be 16-byte multiple");

enum class GSDx11RingStatus : uint8_t
{
    Ok = 0,
    Overflow = 1,
    DeviceLost = 2,
    InvalidRequest = 3,
};

struct GSDx11BatchStats
{
    uint64_t batchesSubmitted = 0u;
    uint64_t indexedSpriteBatches = 0u;
    uint64_t primsMerged = 0u;
    uint64_t verticesSubmitted = 0u;
    uint64_t indicesSubmitted = 0u;
    uint64_t culledByScissor = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t uavOverlapSplits = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t spillDraws = 0u;
};

#ifdef _WIN32
// -----------------------------------------------------------------------------
// 安全动态顶点环 + 溢出 Spill VB + 静态 Sprite IB（2 的幂对齐、显式溢出、不越界回绕）
// -----------------------------------------------------------------------------
class GSDx11BatchVertexRing
{
public:
    static constexpr uint32_t kMinAlignment = 16u;

    bool Initialize(ID3D11Device *device, uint32_t capacityBytes);
    void Shutdown() noexcept;

    // 写入动态环：段内 WRITE_NO_OVERWRITE，回绕时 WRITE_DISCARD；超容量显式返回 Overflow
    GSDx11RingStatus Upload(ID3D11Device *device,
                            ID3D11DeviceContext *ctx,
                            const void *data,
                            uint32_t byteSize,
                            uint32_t alignmentBytes,
                            ID3D11Buffer *&outBuffer,
                            uint32_t &outByteOffset);

    // 溢出通道：按需扩容独立的 drawSpillVb_，与主环完全隔离
    GSDx11RingStatus UploadSpill(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 const void *data,
                                 uint32_t byteSize,
                                 ID3D11Buffer *&outBuffer,
                                 uint32_t &outByteOffset);

    // UAV 实例盒上传辅助（16B 对齐；若超主环容量自动走独立 spill，避免破坏主顶点流）
    GSDx11RingStatus UploadUavInstances(ID3D11Device *device,
                                        ID3D11DeviceContext *ctx,
                                        const GSDx11UavInstanceBox *boxes,
                                        uint32_t instanceCount,
                                        ID3D11Buffer *&outBuffer,
                                        uint32_t &outByteOffset,
                                        bool &outUsedSpill);

    // 上传本批共享常量槽（整批 1 次 Map(DISCARD)）
    bool UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb);
    ID3D11Buffer *ConstantBuffer() const noexcept { return batchCb_.Get(); }
    ID3D11Buffer *StaticSpriteIndexBuffer() const noexcept { return staticSpriteIb_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> drawSpillVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticSpriteIb_;
    uint32_t capacityBytes_ = 0u;
    uint32_t cursorBytes_ = 0u;
    uint32_t spillCapacityBytes_ = 0u;
};

// -----------------------------------------------------------------------------
// 参数级状态与绑定去重器（只比较单个 setter 参数，不做整管线跳过）
// -----------------------------------------------------------------------------
class GSDx11ParamDedup
{
public:
    void InvalidateAll() noexcept;

    void SetShaders(ID3D11DeviceContext *ctx, ID3D11VertexShader *vs, ID3D11PixelShader *ps) noexcept;
    void SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                   ID3D11InputLayout *il,
                                   D3D11_PRIMITIVE_TOPOLOGY topo) noexcept;
    void SetVertexBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *vb, uint32_t stride, uint32_t offset) noexcept;
    void SetIndexBuffer(ID3D11DeviceContext *ctx, ID3D11Buffer *ib, DXGI_FORMAT fmt, uint32_t offset) noexcept;
    void SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept;
    void SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept;
    void SetScissorRect(ID3D11DeviceContext *ctx, int32_t left, int32_t top, int32_t right, int32_t bottom) noexcept;

private:
    ID3D11VertexShader *vs_ = nullptr;
    ID3D11PixelShader *ps_ = nullptr;
    ID3D11InputLayout *il_ = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11Buffer *vb0_ = nullptr;
    uint32_t vbStride_ = 0u;
    uint32_t vbOffset_ = 0xFFFFFFFFu;
    ID3D11Buffer *ib_ = nullptr;
    DXGI_FORMAT ibFmt_ = DXGI_FORMAT_UNKNOWN;
    uint32_t ibOffset_ = 0xFFFFFFFFu;
    ID3D11Buffer *cb0_ = nullptr;
    bool vpValid_ = false;
    float vpW_ = 0.0f;
    float vpH_ = 0.0f;
    bool scValid_ = false;
    int32_t scL_ = 0;
    int32_t scT_ = 0;
    int32_t scR_ = 0;
    int32_t scB_ = 0;
};
#endif

// -----------------------------------------------------------------------------
// 同状态图元合批累积器（全 TRIANGLELIST；HW_RT 不拆批；UAV 软路径全对 bbox 精确拆批）
// -----------------------------------------------------------------------------
class GSDx11BatchAccumulator
{
public:
    explicit GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch = GSDx11ListGeometryLimits::kDefaultMaxVertices,
                                    uint32_t maxPrimsPerBatch = GSDx11ListGeometryLimits::kDefaultMaxPrims);

    void ConfigureLimits(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch) noexcept;
    void Reset() noexcept;
    bool Empty() const noexcept { return !active_ || vertices_.empty(); }
    const GSDx11BatchKey &Key() const noexcept { return key_; }
    const GSDx11ClippedBox &BatchBox() const noexcept { return batchBox_; }
    const std::vector<GSDx11BatchVertex> &Vertices() const noexcept { return vertices_; }
    const std::vector<GSDx11UavInstanceBox> &UavBoxes() const noexcept { return uavBoxes_; }
    uint32_t PrimitiveCount() const noexcept { return primCount_; }
    bool IsIndexedSpriteBatch() const noexcept { return indexedSpriteMode_ && primCount_ > 0u; }
    uint32_t DrawVertexCount() const noexcept { return static_cast<uint32_t>(vertices_.size()); }
    uint32_t DrawIndexCount() const noexcept
    {
        return indexedSpriteMode_ ? (primCount_ * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount) : 0u;
    }
    const GSDx11BatchStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSDx11BatchStats{}; }

    // 计算当前图元在指定模式下展开的顶点数（非索引 LIST：三角 3 / Sprite 6；静态 IB Sprite：4）
    static uint32_t ExpandedVertexCount(const GSPrimitiveBatch &batch, bool allowIndexedSprite) noexcept;

    // 裁剪 bbox 并剔除屏外/退化图元
    static GSDx11ClippedBox ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept;
    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        uint8_t alphaKind,
                                        uint64_t clutEpoch,
                                        uint64_t texCacheEpoch) noexcept;

    // 判定新图元是否可直接并入当前批次（false 表示需要先 Flush 再开新批）
    bool CanMerge(const GSDx11BatchKey &newKey,
                  const GSDx11ClippedBox &newBox,
                  bool isSprite,
                  bool allowIndexedSprite,
                  GSDx11RasterPath path) const noexcept;

    // 展开并追加图元（全 TRIANGLELIST 口径；纯 Sprite 且开启静态 IB 时按 4 顶点紧凑写入）
    bool AppendPrimitive(const GSPrimitiveBatch &batch,
                         const GSDx11BatchKey &newKey,
                         const GSDx11ClippedBox &newBox,
                         GSDx11RasterPath path,
                         bool allowIndexedSprite,
                         bool recordDiagnostics);

    void RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept;
    void RecordCulledPrimitive(bool recordDiagnostics) noexcept;
    void RecordSplitReason(bool stateChanged, bool uavOverlap, bool recordDiagnostics) noexcept;

private:
    bool HasUavBoxConflict(const GSDx11ClippedBox &newBox) const noexcept;

    bool active_ = false;
    bool indexedSpriteMode_ = false;
    uint32_t maxVertices_ = GSDx11ListGeometryLimits::kDefaultMaxVertices;
    uint32_t maxPrims_ = GSDx11ListGeometryLimits::kDefaultMaxPrims;
    uint32_t primCount_ = 0u;
    GSDx11BatchKey key_{};
    GSDx11ClippedBox batchBox_{};
    std::vector<GSDx11ClippedBox> primBoxes_; // UAV 全对相交精确检测表（避免 Union AABB 假阳性拆批）
    std::vector<GSDx11BatchVertex> vertices_;
    std::vector<GSDx11UavInstanceBox> uavBoxes_;
    GSDx11BatchStats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.cpp ===
```cpp
#include "gs_dx11_batcher.h"

#include "runtime/gs/dx11/gs_dx11_regs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
bool IsPow2(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t AlignUpPow2(uint32_t v, uint32_t alignPow2) noexcept
{
    return (v + alignPow2 - 1u) & ~(alignPow2 - 1u);
}

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertex PackVertex(const GSVertex &src, const GSDrawState &st, const GSVertex &prov) noexcept
{
    GSDx11BatchVertex out{};
    out.x = src.x;
    out.y = src.y;
    out.z = static_cast<float>(src.z);
    out.q = st.prim.fst ? 1.0f : src.q;
    if (st.prim.fst)
    {
        out.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        out.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        out.s = src.s;
        out.t = src.t;
    }
    const GSVertex &col = st.prim.iip ? src : prov;
    out.rgba = PackRgba8(col.r, col.g, col.b, col.a);
    out.fogAndFlags = static_cast<uint32_t>(src.fog);
    out.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, st.textureWidth));
    out.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, st.textureHeight));
    return out;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && ctxt == o.ctxt &&
           linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           cld == o.cld && cbw == o.cbw && cou == o.cou && cov == o.cov &&
           clamp == o.clamp && tex1Mmin == o.tex1Mmin && tex1Pack == o.tex1Pack &&
           ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

#ifdef _WIN32
bool GSDx11BatchVertexRing::Initialize(ID3D11Device *device, uint32_t capacityBytes)
{
    Shutdown();
    if (device == nullptr || capacityBytes < 65536u)
    {
        return false;
    }

    // 向上取 64KB 对齐（保证 16B 对齐与合理 DMA 粒度）
    capacityBytes_ = AlignUpPow2(capacityBytes, 65536u);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = capacityBytes_;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&vbDesc, nullptr, &ringVb_)))
    {
        Shutdown();
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<UINT>(sizeof(GSDx11BatchConstants));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbDesc, nullptr, &batchCb_)))
    {
        Shutdown();
        return false;
    }

    // 预烘焙静态 Sprite 索引缓冲（TRIANGLELIST：每 Sprite 4 顶点映射 6 索引 {0,1,2, 0,2,3}）
    // 2048 * 6 * 2B = 24 KiB IMMUTABLE，每帧零 Map/拷贝，适合 HD4400 / DDR3-1333 UMA
    std::vector<uint16_t> spriteIndices;
    spriteIndices.resize(static_cast<size_t>(GSDx11ListGeometryLimits::kMaxIndexedSprites) *
                         GSDx11ListGeometryLimits::kSpriteIndexedIndexCount);
    for (uint32_t s = 0u; s < GSDx11ListGeometryLimits::kMaxIndexedSprites; ++s)
    {
        const uint16_t base = static_cast<uint16_t>(s * GSDx11ListGeometryLimits::kSpriteIndexedVertexCount);
        const size_t dst = static_cast<size_t>(s) * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount;
        spriteIndices[dst + 0u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 1u] = static_cast<uint16_t>(base + 1u); // tr
        spriteIndices[dst + 2u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 3u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 4u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 5u] = static_cast<uint16_t>(base + 3u); // bl
    }

    D3D11_BUFFER_DESC ibDesc{};
    ibDesc.ByteWidth = static_cast<UINT>(spriteIndices.size() * sizeof(uint16_t));
    ibDesc.Usage = D3D11_USAGE_IMMUTABLE;
    ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA ibInit{};
    ibInit.pSysMem = spriteIndices.data();
    if (FAILED(device->CreateBuffer(&ibDesc, &ibInit, &staticSpriteIb_)))
    {
        Shutdown();
        return false;
    }

    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
    return true;
}

void GSDx11BatchVertexRing::Shutdown() noexcept
{
    staticSpriteIb_.Reset();
    batchCb_.Reset();
    drawSpillVb_.Reset();
    ringVb_.Reset();
    capacityBytes_ = 0u;
    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
}

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
WebChannel 会话已建立并关闭 (SID=kXz1bj...KLfQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_d8560f8d22d1c323 requestId=r_500cc37efaeafd1f responseId=rc_2c250e1ff2e89a8e
生成遥测: 出 10.2K tok · 解码 16.0 t/s (峰值 583) · 端到端 13.5 t/s · 首字 69.0s · 总 752.1s

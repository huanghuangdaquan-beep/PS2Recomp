生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 分析 GL 硬件回写链路差异并重构自检流程
[Agent 状态] 分析 glhw 与老骨架后端准入逻辑冲突
[Agent 状态] 编写基于 glhw 的完整闭环验证自检
[Agent 状态] 补齐 VRAM 脏页回写与数据同步链路
[思考] 分析您提供的C++源码文件来诊断问题
模型输出:
### 核心结论

`gl_selfcheck2.cpp` 闭环失败的直接原因有三层叠加：
1. **测错了后端**：自检 `#include` 并实例化的是老骨架 `GSGlBackend`（`ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp`），而非 `PS2X_GS_BACKEND=gl` 实际选中的 `GSGlHwBackend`（`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`）。
2. **老骨架准入位提取 bug 导致 GL 路径完全未执行**：`GSGlBackend::AcceptableForGl()` 用 `(test >> 4) & 3u` 提取 `ztst`，实际读的是 `AREF` 低 2 位（值 `0`），而 **PS2 硬件 `TEST` 寄存器 `ZTST` 位于 bits 17..18（即 glhw 的 `(test >> 17u) & 0x3ull` 才是正确口径；老骨架那处是明确 bug，且 `zmask` 极性也写反）**。结果自检的 `test=0x20000` 被老骨架直接拒绝，整条 GL 渲染/读回链路一行未跑，直接回退进了 `cpu_->Submit(batch)`（打印出 `[gs:prim]`）。
3. **自检参数非法导致后续无输出（需在真机确认退出码）**：自检里 `fbw=1`（PS2 单位为 64px，即帧缓冲宽仅 64 像素，小于三角 `x=100..140` 与 scissor `0..255`），且 `Present(req)` 传入全零 `GSPresentationRequest{}`；在回退 `cpu_` 后，进程在 `[gs:prim]` 之后异常终止（且未 `fflush(stdout)` 导致后续日志未刷出）。此外，即使修掉老骨架的 `ztst` bug，老骨架还存在 **VS 未翻转 Y 却在 `ReadPixels` 按 `kFboSize-1-maxY` 翻转读取** 的致命坐标错位，必然读回全黑。

---

## 1. 闭环失败点逐项判定

| 编号 | 候选失败点 | 结论 | 代码行定位与依据 |
| :--- | :--- | :--- | :--- |
| **a)** | **准入拒绝**（ztst 位提取、zmask/zte 极性、psm/scissor/图元类型门） | **是（直接主因）** | `gs/gl/gs_gl_backend.cpp` `AcceptableForGl()`：`if (gs.zbuf.zmask) { const uint8_t ztst = static_cast<uint8_t>((test >> 4) & 3u); if (ztst != 1u) return false; }`。PS2 硬件 `TEST` 寄存器定义：bit 0=`ATE`、bits 1..3=`ATST`、**bits 4..11=`AREF`**、bits 12..13=`AFAIL`、bit 14=`DATE`、bit 15=`DATM`、bit 16=`ZTE`、**bits 17..18=`ZTST`**。**glhw `gs_gl_state.cpp` `DecodeGsTestReg()` 的 `(test >> 17u) & 0x3ull` 正确；老骨架 `>> 4` 是明确 bug**。自检设 `gs.test = (1ull << 17)`（`0x20000`），老骨架算出 `ztst = 0 != 1`，直接拒批并回退 `cpu_->Submit(batch)`。同时按仓库极性（`zmask == true` 为禁写 Z），老骨架 `if (gs.zbuf.zmask)` 的极性也写反了。其余门控（`vertexCount==3`、`GS_PRIM_TRIANGLE`、`CT32`、`scissor 0..255`）均通过。 |
| **b)** | **FBO 未建 / 未绑 / 未 complete** | **否** | 运行日志首行已打印 `[selfcheck2] STATUS: GL backend ready renderer=Intel(R) HD Graphics 4400 version=4.3.0 - Build 20.19.15.4531`。`GSGlBackend::Initialize()` 仅在 `InitGlRaster()` → `EnsureFbo()` 通过 `CheckFramebufferStatus == GL_FRAMEBUFFER_COMPLETE` 后才会置 `glReady_ = true`。FBO 本身已建好，只是因 (a) 根本没走到 `FlushPendingGl()`。 |
| **c)** | **ReadPixels 到 PBO 后未 Map、未回收** | **否** | 老骨架 `gs_gl_backend.cpp` 未使用 PBO（注释明确写“PBO/Fence 异步收割未做”），其 `FlushPendingGl()` 直接同步 `f.ReadPixels(..., readback.data())` 到 CPU vector，且因 (a) 未执行到。 |
| **d)** | **swizzle 写回地址错误**（fbw 单位、行步长、y 翻转、CT16/CT24/CT32 编码） | **是（潜在致命 bug，修掉 (a) 后必现）** | 1) **Y 翻转错位**：`gs_gl_backend.cpp` `AppendTriangle()` 用 `ndc(sv.y) = (sv.y/2048)*2-1` 将三角画在 FBO 下方 `y_gl=100..140`（未翻转），`Scissor` 也在下方 `0..255`；但 `FlushPendingGl()` 的 `ReadPixels` 却从 `kFboSize - 1 - pendingRect_.maxY`（`y_gl=1907..1947`）读取，且 `WriteBackRegion()` 又用 `py = rect.maxY - iy` 倒序写回，读到的全是清屏黑像素。<br>2) **自检 `fbw=1` 越界混叠**：PS2 `fbw` 单位是 **64 像素**，`fbw=1` 仅 64px 宽，三角 `x=100..140` 越界跨页混叠。<br>3) `EncodeCT16`（5R5G5B1A）、`CT24`、`CT32` 打包口径本身与 PS2 一致。 |
| **e)** | **Present 取错源** | **存疑（老骨架下可能是无后续输出诱因；glhw 下必错源）** | `gl_selfcheck2.cpp` 传入全零 `GSPresentationRequest req{};`。老骨架 `Present()` 直接转发 `cpu_->Present(req)`（由于 `gs_cpu_backend.cpp` 未贴入，全零 `req` 或 `fbw=1` 是否触发 `cpu_` 内部异常/崩溃致进程无后续输出，需在真机加 `fflush` 并看退出码确认）。若换成 `glhw`，`ResolvePresentationRect()` 对全零 `req` 会落入 `fbw=10`（640px）保底步长，与提交时的 `fbw=1` 不一致，会 `AcquireRenderTarget` 取错 RT。 |
| **f)** | **ReadVram 委托 cpu_ 后，GPU 回写对 host VRAM 不可见** | **老骨架：否（本次因未走 GL）；glhw：`fbp != 0` 时为是** | 1) 老骨架 `GSGlBackend::ReadVram()` 直接委托 `cpu_->ReadVram()` 且未先 `FlushPendingGl()`，存在不调 `Flush` 就读回的可见性漏洞（本次自检调了 `Flush/Present`，非本次主因）。<br>2) **glhw 隐藏实 bug**：`gs_gl_hw_backend.cpp` 的 `ReadVram()` 和 `WriteVram()` 调用 `ComputeGsPagesForRect(base, ...)` 时**漏乘 `* 32u`**（详见第 3 节），在 `fbp == 0` 时碰巧掩盖，`fbp != 0` 时必漏拉 GPU 脏页。 |
| **g)** | **自检 include 老骨架而非 glhw** | **是（测错目标）** | `gl_selfcheck2.cpp` 第 5 行 `#include "runtime/gs/gl/gs_gl_backend.h"`，实例化的是老骨架 `GSGlBackend`（工厂函数 `IsGlBackendRequestedFromEnv()` / `CreateGSGlBackend()`）。运行时真正由 `PS2X_GS_BACKEND=gl`（及 `opengl` / `PS2X_GS_GL=1` / `PS2X_GL=1`）选中的是 `gs_gl_hw_backend.cpp` 的 `ShouldSelectGSGlHwBackendFromEnv()` → `CreateGSGlHwBackendFromEnv()` → `GSGlHwBackend`。老骨架已不在 `glhw` 选择链上。 |

---

## 2. 可直接测真后端 `GSGlHwBackend` 的完整独立自检

**关键口径说明**：
- **`fbw` 取值**：PS2 `FRAME.FBW` 单位为 **64 像素**（CT32 每页 64×32 像素 = 8 KiB）。三角顶点 `x ∈ [100, 140]`、scissor `0..255`（宽 256 像素），因此 `fbw` 至少取 `256 / 64 = 4u`（若按常规 640×448 显示则取 `10u`）；本自检取 `fbw = 4u`（256px），并在 `GSPresentationRequest` 中通过 `hasPreferredSource=true` 与 `display1` 精确指定 `256×256`、`fbw=4`，保证绘制 RT 与显示源完全一致。
- **`TEST` 寄存器**：`gs.test = (1ull << 16) | (1ull << 17)`（`0x30000`，即 `ZTE=1, ZTST=1 (Always)`），`gs.zbuf.zmask = true`（符合仓库极性：禁写 Z），确保通过 `EvaluateGlBatch` 准入。
- **颜色容差口径**：提交纯色 RGBA `(255, 60, 60, 255)`，无混合/无纹理/CT32，允许 float↔UNORM8 往返 ±2 误差（`r >= 253, g ∈ [58, 62], b ∈ [58, 62], a == 255`）。
- **双路径覆盖**：
  - **用例 1（纯 GPU / PBO 路径）**：仅提交 GPU 三角 → `Flush()` → `Present(req)`（走路径 C 双 PBO 收割），先校验 `PresentationFrame::pixels` 中 `(120, 120)` 颜色与 `pboReadbackCount > 0`，再调 `ReadVram()` 触发按页拉回，并与直接读取 host VRAM 的 `GSMem::ReadCT32()` 逐位比对。
  - **用例 2（混合回退 / `PullGpuPagesToHost` 路径）**：在同帧缓冲先 `WriteVram` 写入一个宿主脏像素 `(10, 10) = 0xFF336699`（置 `hostDirtyInDisplay=true`），再提交同一 GPU 三角 → `Flush()` → `Present(req)`（强制走路径 B `PullGpuPagesToHost(dispPages)` + `cpu_->Present(req)`），同时验证 GPU 三角重心 `(120, 120)` 与宿主写入像素 `(10, 10)` 在 `PresentationFrame`、`ReadVram`、`GSMem::ReadCT32` 三处完全一致。

=== FILE: ../dx11_work/03_impl/smoke/gl_selfcheck_hw.cpp ===
```cpp
// Standalone GL hardware backend (GSGlHwBackend) closed-loop self-check
// (not part of the runtime build).
// 验证链路：GSGlHwBackend -> FBO 离屏光栅 ->
//   Case 1: 纯 GPU 显示区 PBO 读回 + ReadVram 拉回 + GSMem::ReadCT32 交叉核对
//   Case 2: 混合宿主脏页（PullGpuPagesToHost 路径）+ 三处一致性核对
// GL 上下文不可用或设备丢失时打印 FALLBACK 并以 0 退出。

#include "runtime/gs/glhw/gs_gl_config.h"
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFrameFbp = 0u;
// PS2 FRAME.FBW 单位为 64 像素：scissor (0,0)-(255,255) 宽 256px，至少需 fbw=4（4*64=256px）
constexpr uint32_t kFrameFbw = 4u;
constexpr uint32_t kFrameWidth = kFrameFbw * 64u;
constexpr uint32_t kFrameHeight = 256u;

// 三角重心测试点 (120, 120) 与宿主混合测试点 (10, 10)
constexpr uint32_t kTriPx = 120u;
constexpr uint32_t kTriPy = 120u;
constexpr uint32_t kHostPx = 10u;
constexpr uint32_t kHostPy = 10u;
constexpr uint32_t kHostExpectedRgba = 0xFF336699u; // R=0x99, G=0x66, B=0x33, A=0xFF

const char *RejectReasonName(GSGlRejectReason r) noexcept
{
    switch (r)
    {
    case GSGlRejectReason::None: return "None";
    case GSGlRejectReason::BackendFallbackOnly: return "BackendFallbackOnly";
    case GSGlRejectReason::InvalidVertexCount: return "InvalidVertexCount";
    case GSGlRejectReason::UnsupportedPrimType: return "UnsupportedPrimType";
    case GSGlRejectReason::UnsupportedFramePsm: return "UnsupportedFramePsm";
    case GSGlRejectReason::UnsupportedFrameMask: return "UnsupportedFrameMask";
    case GSGlRejectReason::UnsupportedDepthConfig: return "UnsupportedDepthConfig";
    case GSGlRejectReason::UnsupportedAlphaTest: return "UnsupportedAlphaTest";
    case GSGlRejectReason::UnsupportedDestAlphaTest: return "UnsupportedDestAlphaTest";
    case GSGlRejectReason::UnsupportedAlphaBlend: return "UnsupportedAlphaBlend";
    case GSGlRejectReason::UnsupportedTexturePsm: return "UnsupportedTexturePsm";
    case GSGlRejectReason::UnsupportedTextureClampOrFilter: return "UnsupportedTextureClampOrFilter";
    case GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk: return "UnsupportedFogOrDitherOrScanmsk";
    case GSGlRejectReason::CulledByScissor: return "CulledByScissor";
    default: return "Unknown";
    }
}

bool CheckTriangleColor(uint32_t rgba) noexcept
{
    const uint32_t r = rgba & 0xFFu;
    const uint32_t g = (rgba >> 8u) & 0xFFu;
    const uint32_t b = (rgba >> 16u) & 0xFFu;
    const uint32_t a = (rgba >> 24u) & 0xFFu;
    // 纯色未混合 CT32 (255, 60, 60, 255)，允许 float<->UNORM8 往返 ±2 容差
    return r >= 253u && g >= 58u && g <= 62u && b >= 58u && b <= 62u && a == 255u;
}

uint32_t ReadFramePixelRgba(const PresentationFrame &frame, uint32_t x, uint32_t y) noexcept
{
    if (x >= frame.width || y >= frame.height)
    {
        return 0u;
    }
    const size_t offset = (static_cast<size_t>(y) * static_cast<size_t>(frame.width) + static_cast<size_t>(x)) * 4u;
    if (offset + 4u > frame.pixels.size())
    {
        return 0u;
    }
    uint32_t rgba = 0u;
    std::memcpy(&rgba, frame.pixels.data() + offset, 4u);
    return rgba;
}

GSPrimitiveBatch MakeSolidTriangleBatch() noexcept
{
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.iip = false;
    batch.state.prim.tme = false;
    batch.state.prim.fge = false;
    batch.state.prim.abe = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;
    batch.state.colclamp = 1u;
    batch.state.dthe = 0u;
    batch.state.pabe = false;
    batch.state.scanmsk = 0u;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFrameFbp;
    gs.frame.fbw = kFrameFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kFrameWidth - 1u;
    gs.scissor.y1 = kFrameHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;

    // 仓库 ZMSK 极性口径：zmask=true 表示禁止写 Z；test 置 ZTE(bit16)=1、ZTST(bits17..18)=1(Always)
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakePresentationRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull; // 启用电路 1 (en1)
    // DecodeDisplayRegDims 口径：magh=(bits23..26)+1=1, magv=(bits27..28)+1=1,
    // dw=(bits32..43)+1=256, dh=(bits44..54)+1=256
    req.display1 = (static_cast<uint64_t>(kFrameWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kFrameHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFrameFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFrameFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);

    GSFrameReg src{};
    src.fbp = kFrameFbp;
    src.fbw = kFrameFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;

    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFrameFbp;
    req.contextFrames[0] = src;
    return req;
}

void PrintDiagnostics(const char *tag, const GSGlDiagnosticsSnapshot &d)
{
    std::printf("[selfcheck_hw:%s] diag: gpuAccepted=%llu cpuFallback=%llu batches=%llu verts=%llu "
                "pboReadbacks=%llu pboWaits=%llu uploadBytes=%llu readbackBytes=%llu\n",
                tag,
                static_cast<unsigned long long>(d.gpuAcceptedPrims),
                static_cast<unsigned long long>(d.cpuFallbackPrims),
                static_cast<unsigned long long>(d.batchesSubmitted),
                static_cast<unsigned long long>(d.totalVerticesSubmitted),
                static_cast<unsigned long long>(d.pboReadbackCount),
                static_cast<unsigned long long>(d.pboSyncWaitCount),
                static_cast<unsigned long long>(d.vramUploadBytes),
                static_cast<unsigned long long>(d.vramReadbackBytes));
    for (size_t i = 0; i < d.rejectCounts.size(); ++i)
    {
        if (d.rejectCounts[i] != 0u)
        {
            std::printf("[selfcheck_hw:%s] reject[%s]=%llu\n",
                        tag,
                        RejectReasonName(static_cast<GSGlRejectReason>(i)),
                        static_cast<unsigned long long>(d.rejectCounts[i]));
        }
    }
    std::fflush(stdout);
}

void PrintPixel(const char *label, uint32_t x, uint32_t y, uint32_t rgba)
{
    std::printf("[selfcheck_hw] %s@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X\n",
                label,
                x,
                y,
                rgba & 0xFFu,
                (rgba >> 8u) & 0xFFu,
                (rgba >> 16u) & 0xFFu,
                (rgba >> 24u) & 0xFFu,
                rgba);
    std::fflush(stdout);
}

// 用例 1：纯 GPU 显示区（走 Present 路径 C 双 PBO 收割 + ReadVram 按页拉回）
bool RunPureGpuPboCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch();
    const GSPresentationRequest req = MakePresentationRequest();

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    // 1) 校验 PBO 产出的显示帧像素
    const uint32_t presentPx = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    PrintPixel("case1_present_pbo", kTriPx, kTriPy, presentPx);

    // 2) 校验 ReadVram（触发 GPU 脏页按需拉回 hostVram_）
    const uint32_t readVramPx = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_readvram", kTriPx, kTriPy, readVramPx);

    // 3) 直接用 GSMem::ReadCT32 交叉核对 host VRAM
    const uint32_t gsMemPx = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case1_gsmem_ct32", kTriPx, kTriPy, gsMemPx);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case1_pbo", diag);

    const bool okAccepted = (diag.gpuAcceptedPrims == 1u && diag.cpuFallbackPrims == 0u && diag.batchesSubmitted >= 1u);
    const bool okPbo = (frame.width == kFrameWidth && frame.height == kFrameHeight &&
                        diag.pboReadbackCount >= 1u && CheckTriangleColor(presentPx));
    const bool okReadback = CheckTriangleColor(readVramPx) && (readVramPx == gsMemPx);

    std::printf("[selfcheck_hw] CASE1(PureGPU-PBO): accepted=%d pbo=%d readback_match=%d -> %s\n",
                okAccepted ? 1 : 0,
                okPbo ? 1 : 0,
                okReadback ? 1 : 0,
                (okAccepted && okPbo && okReadback) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okPbo && okReadback;
}

// 用例 2：混合回退路径（宿主 WriteVram 标脏 + GPU 三角 -> 触发 Present 路径 B PullGpuPagesToHost）
bool RunMixedPullCase(GSGlHwBackend &backend, std::vector<uint8_t> &vram)
{
    std::fill(vram.begin(), vram.end(), 0u);
    backend.Reset();
    backend.ResetDiagnostics();

    // 写入一个不在三角内的宿主像素，使显示矩形同时包含 hostDirty 与 gpuDirty，强制进入 PullGpuPagesToHost 分支
    backend.WriteVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kHostPx, kHostPy, kHostExpectedRgba);

    const GSPrimitiveBatch batch = MakeSolidTriangleBatch();
    const GSPresentationRequest req = MakePresentationRequest();

    backend.Submit(batch);
    backend.Flush();
    const PresentationFrame frame = backend.Present(req);

    // 1) 三角重心点三处核对
    const uint32_t presentTri = ReadFramePixelRgba(frame, kTriPx, kTriPy);
    const uint32_t readVramTri = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    const uint32_t gsMemTri = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kTriPx, kTriPy);
    PrintPixel("case2_present_tri", kTriPx, kTriPy, presentTri);
    PrintPixel("case2_readvram_tri", kTriPx, kTriPy, readVramTri);
    PrintPixel("case2_gsmem_tri", kTriPx, kTriPy, gsMemTri);

    // 2) 宿主写入点三处核对（确保 GPU 回写未覆盖无关像素）
    const uint32_t presentHost = ReadFramePixelRgba(frame, kHostPx, kHostPy);
    const uint32_t readVramHost = backend.ReadVram(GS_PSM_CT32, kFrameFbp, kFrameFbw, kHostPx, kHostPy);
    const uint32_t gsMemHost = GSMem::ReadCT32(vram.data(), kFrameFbp, kFrameFbw, kHostPx, kHostPy);
    PrintPixel("case2_present_host", kHostPx, kHostPy, presentHost);
    PrintPixel("case2_readvram_host", kHostPx, kHostPy, readVramHost);
    PrintPixel("case2_gsmem_host", kHostPx, kHostPy, gsMemHost);

    const GSGlDiagnosticsSnapshot diag = backend.GetDiagnosticsSnapshot();
    PrintDiagnostics("case2_mixed_pull", diag);

    const bool okAccepted = (diag.gpuAcceptedPrims == 1u && diag.cpuFallbackPrims == 0u && diag.batchesSubmitted >= 1u);
    const bool okTri = CheckTriangleColor(presentTri) && CheckTriangleColor(readVramTri) && (readVramTri == gsMemTri);
    const bool okHost = (presentHost == kHostExpectedRgba) &&
                        (readVramHost == kHostExpectedRgba) &&
                        (gsMemHost == kHostExpectedRgba);

    std::printf("[selfcheck_hw] CASE2(Mixed-Pull): accepted=%d tri=%d host_preserved=%d -> %s\n",
                okAccepted ? 1 : 0,
                okTri ? 1 : 0,
                okHost ? 1 : 0,
                (okAccepted && okTri && okHost) ? "PASS" : "FAIL");
    std::fflush(stdout);
    return okAccepted && okTri && okHost;
}
} // namespace

int main()
{
    std::vector<uint8_t> vram(kVramBytes, 0u);

    // 显式构造保守配置并开启诊断，不依赖外部环境变量
    GSGlConfig cfg{};
    cfg.requestedPath = GSGlPathMode::Fbo33;
    cfg.enablePboReadback = true;
    cfg.pboNonBlocking = false;
    cfg.enablePersistentRing = false;
    cfg.enableDepthTest = false;
    cfg.enableDiagnostics = true;
    cfg.diagnosticsIntervalFrames = 0u; // 由自检主动打印快照
    cfg.failTest = GSGlFailTest::None;

    GSGlHwBackend backend(cfg);
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsHardwareActive() || backend.IsDeviceLost())
    {
        std::printf("[selfcheck_hw] STATUS: FALLBACK (GL hardware inactive or device lost) - delegate CPU\n");
        std::fflush(stdout);
        return 0;
    }

    std::printf("[selfcheck_hw] STATUS: GSGlHwBackend ready glVer=%u pathMode=%u\n",
                backend.GetActiveGlVersionPacked(),
                static_cast<unsigned>(backend.GetActivePathMode()));
    std::fflush(stdout);

    const bool pass1 = RunPureGpuPboCase(backend, vram);
    const bool pass2 = RunMixedPullCase(backend, vram);
    const bool allPass = pass1 && pass2 && !backend.IsDeviceLost();

    std::printf("[selfcheck_hw] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    std::fflush(stdout);
    return allPass ? 0 : 3;
}
```

---

## 3. `glhw` 闭环回写链路审查与最小修正

逐条审查 `GSGlHwBackend` 在“GPU 渲染 → 回写 host VRAM → `ReadVram`/`SnapshotVram` 可读”上的 5 个环节：

### 3.1 `ReadVram` / `WriteVram` 脏页计算与拉回（**存在实 bug，必须修正**）
- **问题定位**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 的 `GSGlHwBackend::ReadVram` 与 `GSGlHwBackend::WriteVram`。
  - `EvaluateGlBatch`、`ComputeFallbackTargetPages`、`Present`、`ClearFramebuffer` 传入 `ComputeGsPagesForRect` 的第一参数全部是 **`fbp * 32u`**（64-word block 单位，1 page = 32 blocks）。
  - 但 `ReadVram` 与 `WriteVram` 直接传了原始 `base`（`GSRasterBackend::ReadVram/WriteVram` 与 `GSMem::ReadCT32/WriteCT32` 的 `base` 均为页号 `fbp`），**漏乘 `32u`**。`fbp == 0` 时碰巧掩盖；一旦双缓冲或离屏 RT 使用 `fbp != 0`，`pixelPage` 会错算 32 倍，导致 `pending_->touchedPages.Intersects(pixelPage)` 与 `vram_->HasGpuDirtyOverlap(pixelPage)` 全部漏检，`ReadVram` 读不到 GPU 渲染结果，`WriteVram` 也会标错脏页。
  - 同时，若 `ReadVram` 中 `guard.IsBound()` 失败，未调用 `OnDeviceLostLocked` 保持粘性失活语义一致。
- **配置/开关**：无需新增 env 开关，属纯口径修正（保持现有默认行为）。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlHwBackend::ReadVram` 与 `GSGlHwBackend::WriteVram` 完整函数体）：

=== FILE: src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
// 落点：替换 GSGlHwBackend::ReadVram 完整函数体
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // 修正：ComputeGsPagesForRect 第一参数为 64-word block 单位，
        // 与 EvaluateGlBatch/Present/ClearFramebuffer 的 fbp * 32u 保持同一口径，避免 fbp!=0 时漏拉脏页
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// 落点：替换 GSGlHwBackend::WriteVram 完整函数体
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // 修正：base 为页号单位，统一换算为 block 单位（base * 32u）
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
```

### 3.2 `SnapshotVram` 拉回
- **结论**：**现状核心逻辑正确**（先 `FlushPendingLocked()` 再 `vram_->PullAllGpuDirtyToHost()`，最后 `cpu_->SnapshotVram(out)`），仅在 `guard.IsBound()` 失败时补齐 `OnDeviceLostLocked` 保持粘性回退一致（可选低优）。

### 3.3 PBO 收割时机（`Present` 路径 C）
- **结论**：**双 PBO 流水收割主链路现状正确**（默认 `pboNonBlocking=false` 下首帧同步收割、后续帧异步流水），但存在**一处异常回退缺口**：
  - 在 `GSGlHwBackend::Present()` 尾部，若 `pboNonBlocking == false` 但 PBO 提交或收割失败（`harvested == false`），代码直接 `return cpu_->Present(request);`，**未将 `dispPages` 从 GPU 拉回 `hostVram_`**，导致回退产出黑屏/旧帧。
- **配置/开关**：复用现有 `cfg_.enablePboReadback`（默认 `true`）与 `cfg_.pboNonBlocking`（默认 `false`），不新增开关。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlHwBackend::Present` 尾部回退段）：

=== FILE: src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
    // 落点：GSGlHwBackend::Present 尾部，替换原 "if (harvested && static_cast<bool>(frame)) ..." 至函数末尾
    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 修正：非阻塞模式下首帧允许回退旧帧；但在阻塞模式（pboNonBlocking==false）下若 PBO 未能收割，
    // 必须先把显示区 GPU 脏页拉回 hostVram_ 再委托 cpu_->Present，避免输出未同步的黑帧/旧帧
    if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);
}
```

### 3.4 深度附件同步（`enableDepthTest` 准入与状态）
- **问题定位**：
  - 默认 `cfg_.enableDepthTest = false` 时，**现状正确**（符合仓库极性 `if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u)) reject`）。
  - 但当通过 env 打开 `enableDepthTest` 时，`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` `EvaluateGlBatch()` 的 `else if (test.zte && test.ztst > 3u)` 放行了 `ztst == 2 (GEQUAL)` 和 `ztst == 3 (GREATER)`，违反“反深度归一化未完成前 GEQUAL/GREATER 不套用”硬约束，且 `FlushPendingLocked()` 未配置 `glDepthFunc`/`glDepthMask`。
- **配置/开关**：复用现有 `cfg_.enableDepthTest`（默认 `false`），补齐防呆门控，禁止在反深度归一化完成前放行 `GEQUAL`/`GREATER`。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` `EvaluateGlBatch()` 第 4 节 TEST 深度检查段）：

=== FILE: src/lib/gs/glhw/gs_gl_state.cpp ===
```cpp
    // 落点：EvaluateGlBatch() 第 4 节深度检查块（替换原 if (!config.enableDepthTest) ... else if ...）
    // 遵守仓库 ZMSK 极性与反深度硬约束：
    // 1) enableDepthTest 默认 OFF，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))；
    // 2) 反深度归一化与深度状态绑定未完成前，即使开启 enableDepthTest 也绝不放行 GEQUAL(2)/GREATER(3)。
    if (!config.enableDepthTest)
    {
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
    else
    {
        // 反深度未完成前仅允许 ZTST=ALWAYS(1) 或关闭 ZTE；GEQUAL(2)/GREATER(3)/NEVER(0) 保序回退 CPU
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
```

### 3.5 脏页标记（其余路径核查）
- **结论**：
  - `FlushPendingLocked()` → `vram_->MarkRtDirtyRect(*rt, batchBbox.x0, batchBbox.y0, batchBbox.x1, batchBbox.y1)` 与 `ClearFramebuffer()` → `MarkRtDirtyRect` 口径一致，**现状正确，无需改**。
  - **额外核查提示**：`BeginTransfer()` 中使用了 `command.bitbltbuf.sbp * 32u` / `dbp * 32u`。在 PS2 硬件 `BITBLTBUF` 中 `sbp/dbp` 本身是 64-word block 单位（不是页号），请核对 `gs_types.h` 中 `GSBitbltbufReg::sbp/dbp` 的存值单位——若存的是原始 block 单位，则此处不应再 `* 32u`（因 `gs_types.h` 未贴入，暂不盲改）。

### 3.6 CT32 / CT24 / CT16 swizzle 写回与 CLUT 读回
- **帧缓冲写回现状**：
  - `EvaluateGlBatch` 当前仅放行 `CT32` / `CT24`，`CT16` / `CT16S` 保守回退 CPU，**准入策略现状正确，无需改**。
  - 实际从 FBO 回写 `hostVram_` 的 swizzle 代码在未贴出的 `gs_gl_vram.cpp`（`PullGpuPagesToHost` / `PullAllGpuDirtyToHost`），运行第 2 节自检的 `ReadVram == GSMem::ReadCT32` 即可直接验证 `gs_gl_vram.cpp` 是否已正确调用 `GSMem::WriteCT32` / `WriteCT24` 且 Y 轴方向与 VS/`glScissor` 一致。
- **附带发现的同源 swizzle bug（`GSGlClutCache::DecodeFromHostVram`）**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlClutCache::DecodeFromHostVram()` 当前按线性地址 `(baseBytes + (y * stridePx + x) * 4u)` 读 `hostVram_`，未走 `GSMem::ReadCT32` / `ReadCT16` swizzle，会导致 CSM1 256 色调色板（16×16 布局）跨块读错颜色。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlClutCache::DecodeFromHostVram`，并确保文件顶部包含 `#include "runtime/gs/ps2_gs_memory.h"`）：

=== FILE: src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
// 落点：文件顶部 include 区增加
#include "runtime/gs/ps2_gs_memory.h"

// 落点：替换 GSGlClutCache::DecodeFromHostVram 完整函数体
    // 修正：经 GSMem swizzle 函数解码 CLUT，避免 CSM1 16x16 布局线性读跨块错位
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        const uint32_t entryCount = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH)
                                        ? 16u
                                        : 256u;
        // cbp 为 64-word block 单位，GSMem::ReadCT32/ReadCT16 接受页号（cbp / 32）或按块对齐偏移；
        // 当 cbp 按页对齐时直接走 GSMem 页寻址，确保 CSM1 块内 swizzle 正确
        const uint32_t clutBasePage = tex0.cbp >> 5u;
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        // CSM1 固定按 1 个页宽（64px，bw=1）布局；CSM2 使用 texclut.cbw
        const uint32_t bw = (tex0.csm == 0u) ? 1u : std::max<uint32_t>(1u, texclut.cbw);
        uint8_t *vramPtr = const_cast<uint8_t *>(hostVram);

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: T4 为 8x2；T8 为 16x16（注意 PS2 CSM1 8..15 与 16..23 块交换由标准 CSM1 映射处理）
                if (entryCount == 16u)
                {
                    x = i & 7u;
                    y = i >> 3u;
                }
                else
                {
                    const uint32_t swizzledIdx = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
                    x = swizzledIdx & 15u;
                    y = swizzledIdx >> 4u;
                }
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                rgba256[dstIdx] = GSMem::ReadCT32(vramPtr, clutBasePage, bw, x, y);
            }
            else
            {
                const uint32_t raw = (tex0.cpsm == GS_PSM_CT16S)
                                         ? GSMem::ReadCT16S(vramPtr, clutBasePage, bw, x, y)
                                         : GSMem::ReadCT16(vramPtr, clutBasePage, bw, x, y);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
```

建议先用第 2 节的 `gl_selfcheck_hw.cpp` 在 HD 4400 上跑一遍闭环；若 Case 1 或 Case 2 出现坐标倒置或颜色不匹配，再把 `gs_gl_vram.cpp` 和 `gs_gl_shaders.cpp` 贴出即可直接精确定位 Y 轴与 swizzle 写回行。
WebChannel 会话已建立并关闭 (SID=rkd7Lq..._1Qw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_c85ef1f3c44f5147 requestId=r_3d4e9d246e435e2b responseId=rc_42c85003f4a28ce0
生成遥测: 出 9.8K tok · 解码 33.8 t/s (峰值 94) · 端到端 23.4 t/s · 首字 122.3s · 总 415.6s

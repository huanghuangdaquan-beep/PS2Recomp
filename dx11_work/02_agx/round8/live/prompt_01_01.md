# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q1 · OpenGL 渲染全面查 bug 与修复补丁（glhw 后端）

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA。所有新路径默认关，保留 CPU/手写回退；禁止游戏名/特定 VRAM 地址/特定图元/纹理尺寸特化。

GL 后端为独立手写 WGL 上下文 + 函数指针表（不链接 glad/GLEW），分层：`GSGlDevice`（上下文/能力分级/线程绑定）、`GSGlVram`（4MiB TBO、FBO 池、脏页簿记、双 PBO 异步读回、CLUT/RT 纹理槽）、`GSGlRingBuffer`（16B 对齐顶点环形 VBO + GLsync 围栏）、`GSGlShaders`（GLSL 330/430 与 uniform 去重）、`GSGlStateTracker`（参数级状态去重）、`GSGlHwBackend`（16 个 GSRasterBackend 虚方法 + CPU 回退包裹）。

现有 GL 自检日志（已跑过，多为 PASS；C_ABE 走 CPU 回退 accepted=0/fallback=1）：
- `dx11_work/03_impl/round7_selfcheck_gl3.txt`（case1–5 PBO/tri/nonzero-base/strip/sprite 全 PASS）
- `dx11_work/03_impl/round7_selfcheck_gl1.txt`（单图元解码日志）
- `dx11_work/03_impl/round7_selfcheck_hw.txt`（PBO/mixed-pull PASS）
- `dx11_work/03_impl/round7_selfcheck_compare.txt`（A_Solid/B_Textured/C_ABE/D_xyOffset；C_ABE fallback=1）

## 要回答的问题（先结论后完整代码；逐条给可严格验证的 bug 修复）

### A. 必须覆盖的排查面（每条 bug 给：file:line、触发条件、错误机理、修复补丁、验证方法/新增自检用例）
1. **PBO/fence 同步与双槽生命周期**：`PresentPboSlot` 双槽 `presentWriteSlot_` 轮转、`fence`/`inFlight`/容量/宽高口径；`SubmitAsyncPresentReadback` 与 `TryHarvestPresentReadback` 跨帧 fence 等待、过期槽复用、未就绪时阻塞/丢帧策略；围栏未删除导致泄漏；CPU 回退路径与 PBO 路径计数一致性。
2. **纹理/CLUT 上传与格式/swizzle**：DirectColor（CT32/CT24/CT16/CT16S）解码到 RGBA8、Paletted（T8/T4/...）R8 索引 + 256×1 CLUT；`directTexCache_/paletteTexCache_` 键、覆盖页集、`uploadedEpoch` 失效；尺寸变化/地址别名/CLUT epoch 变化时是否正确重建；TBO 路径与 FBO 路径上传一致性；swizzle/位重组在跨 PSM 别名（Reinterpret）下的正确性。
3. **FBO/深度**：`GSGlRenderTarget` FBO/colorTex/selfSampleCopyTex、4 份深度槽按 ZBP 归属、`activeDepthSlot`/复用计数；`AttachDepthForZbp`/`BindRenderTargetForDraw` 深度附着与 `zte/ztst/zmask/date/datm` 口径；深度测试开关（`enableDepthTest` 默认关，注释待核实 zmask 极性）；FBO 完整性检查（`CheckFramebufferStatus`）失败回退。
4. **裁剪 / xyoffset / 缩放**：scissor 与 `XYOFFSET` 12.4 定点扣减（`xyOffX/xyOffY` 存原始位域，变换层按 /16 扣减）；viewport 与显示矩形缩放；非零基址（CASE3 NonZero-Base）下坐标与页计算正确性；包围盒 `GSGlBbox` 展开/空判定。
5. **混合 / ABE 双源回退**：`MapGsAlphaBlend` 的 6 种 `GSGlAlphaKind` 到 GL blend equation/factor 映射；目的 Alpha（date/datm/pabe）与目的 Alpha 测试；不可映射组合显式拒绝回退 CPU（对照 C_ABE 当前 fallback=1）；双源混合在 GL 3.3 基线下的可行边界与回退判据。
6. **dirty-page / 在途页**：`hostNewer_/gpuNewer_`、`MarkHostDirtyPages/MarkRtDirtyRect/OnTextureFlush`、`PullGpuPagesToHost/PullAllGpuDirtyToHost`；RT 脏页与 host 脏页交集判定（`HasGpuDirtyOverlap/HasHostDirtyOverlap`）；GPU 写围栏 `lastWriteFence` 是否参与在途判断；在途页被 host 覆盖前是否等待；脏页集在 Reset/跨 RT 时的泄漏。
7. **GL 状态缓存失效**：`GSGlStateTracker` 各参数去重（program/vao/arrayBuf/viewport/scissor/cull/colorMask/blend/depth）在设备丢失、Reset、切 RT、切着色器、跨线程后的 `InvalidateAll` 口径；去重是否误跳过必需 setter（如 blend factor 变化但 eq 未变）。
8. **线程 / 上下文约束**：`ownerThreadId_`、`GSGlScopedMakeCurrent` 绑定/恢复、后端 `mtx_` 锁序；哪些调用必须在 GL 拥有线程；后台线程/CPU 回退与 GL 线程并发访问 hostVram 的边界；设备丢失 `MarkDeviceLost/CheckAndHandleContextLoss` 后状态是否彻底隔离。

### B. 修复分级
- **可严格验证的正确性 bug**：优先给严格修复（默认可开或默认关+独立回退开关），每条配自检用例（离屏、无窗口，可挂现有 compare/cpu_present harness）。
- **更强修复/性能优化项**：默认关开关（env 名 + 字段定义 + 默认值 + 读取落点），如非阻塞 PBO、持久映射、FBO 池复用、纹理缓存淘汰、状态去重精简；说明收益与风险，不预设加速比。

### C. 交付格式
- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧 CPU 回退路径零改动。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化；保留 CPU/手写回退与能力探测。

## 现状源码 FILE 块


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h -----
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    // 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;

    // 环形 VBO 总容量（MiB），解析时 clamp 到 [2, 16] 且向上取 2 的幂
    uint32_t ringBufferMiB = 4u;

    // 单批最大顶点数，解析时 clamp 到 [300, 65532] 且向下取 3 的倍数
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；置 0 退回同步读回用于排障对照）
    bool enablePboReadback = true;

    // [待实测 / 未验证路径，默认 OFF] 上一帧 PBO 围栏未就绪时直接复用旧帧避免等待
    bool pboNonBlocking = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage；实测未证明正收益前不翻默认
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 需核实仓库内 GSCpuBackend 的 GSZbufReg::zmask 位极性后方可开启
    bool enableDepthTest = false;

    // 诊断开关默认 OFF；关闭时热路径仅做单次 bool 读 + 预测分支，不做字符串扫描
    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;

    // 故障注入探测钩子（PS2X_GL_FAIL_TEST=none|context|shaders|runtime_loss），默认关闭
    GSGlFailTest failTest = GSGlFailTest::None;

    // 可选外部 GLSL 覆盖目录（PS2X_GL_SHADER_DIR）；为空时使用内嵌着色器源码
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h -----
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class GSCpuBackend;
class GSGlDevice;
struct GSGlVram;
struct GSRegisters;
class GSGlRingBuffer;
class GSGlShaders;
struct GSGlBatchQueue;
struct GSGlClutCache;

enum class GSGlRejectReason : uint8_t
{
    None = 0,
    BackendFallbackOnly,
    InvalidVertexCount,
    UnsupportedPrimType,
    UnsupportedFramePsm,
    UnsupportedFrameMask,
    UnsupportedDepthConfig,
    UnsupportedAlphaTest,
    UnsupportedDestAlphaTest,
    UnsupportedAlphaBlend,
    UnsupportedTexturePsm,
    UnsupportedTextureClampOrFilter,
    UnsupportedFogOrDitherOrScanmsk,
    CulledByScissor,
    Count
};

struct GSGlDiagnosticsSnapshot
{
    uint64_t gpuAcceptedPrims = 0u;
    uint64_t cpuFallbackPrims = 0u;
    uint64_t batchesSubmitted = 0u;
    uint64_t totalVerticesSubmitted = 0u;
    uint64_t pboReadbackCount = 0u;
    uint64_t pboSyncWaitCount = 0u;
    uint64_t vramUploadBytes = 0u;
    uint64_t vramReadbackBytes = 0u;
    std::array<uint64_t, static_cast<size_t>(GSGlRejectReason::Count)> rejectCounts{};
};

// 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
// 本头文件不暴露 <Windows.h>、<GL/gl.h>、wglCreateContextAttribsARB 或任何 glad/GLEW 外部符号。
class GSGlHwBackend final : public GSRasterBackend
{
public:
    GSGlHwBackend();
    explicit GSGlHwBackend(const GSGlConfig &config);
    ~GSGlHwBackend() override;

    GSGlHwBackend(const GSGlHwBackend &) = delete;
    GSGlHwBackend &operator=(const GSGlHwBackend &) = delete;
    GSGlHwBackend(GSGlHwBackend &&) = delete;
    GSGlHwBackend &operator=(GSGlHwBackend &&) = delete;

    // -------------------------------------------------------------------------
    // GSRasterBackend 16 个纯虚方法完整覆盖（签名与 gs_backend.h 逐字一致）
    // -------------------------------------------------------------------------
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;

    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;

    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;

    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // -------------------------------------------------------------------------
    // 非虚公有辅助方法（状态探测 / 诊断查询 / CPU 兜底线程配置）
    // -------------------------------------------------------------------------
    bool IsHardwareActive() const noexcept;
    bool IsDeviceLost() const noexcept;
    uint32_t GetActiveGlVersionPacked() const noexcept;
    GSGlPathMode GetActivePathMode() const noexcept;
    const GSGlConfig &GetConfig() const noexcept;
    GSGlDiagnosticsSnapshot GetDiagnosticsSnapshot() const;
    void ResetDiagnostics();
    void SetCpuRasterThreads(uint32_t threads);
    // 前端非虚绑定入口：本后端经 GSPresentationRequest 取显示源帧，不持有 GSRegisters 指针，
    // 此处保留与 CPU/DX11 后端一致的调用入口以满足前端 dynamic_cast 绑定，当前无额外副作用。
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;

private:
    bool IsFallbackOnlyLocked() const noexcept;
    void FlushPendingLocked() const;
    void OnDeviceLostLocked(const char *reason) noexcept;
    void MaybeEmitDiagnosticsLocked() const;

    // 互斥锁（锁序约定：GS 外部锁 → GSGlHwBackend::mtx_ → cpu_）
    mutable std::recursive_mutex mtx_;

    // -------------------------------------------------------------------------
    // 被包裹的 CPU 软件回退后端（初始化失败 / 设备丢失 / 不支持状态时全部委托它）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSCpuBackend> cpu_;

    // -------------------------------------------------------------------------
    // GL 子系统组件（不透明前向声明，隔离 WGL/GL 函数指针与平台头）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSGlDevice> ctx_;              // 离屏 WGL 上下文、版本降级探测与线程绑定
    mutable std::unique_ptr<GSGlVram> vram_;        // 4 MiB TBO、FBO 池、8KB 脏页簿记、双 PBO 异步读回
    std::unique_ptr<GSGlRingBuffer> ring_;          // 16B 对齐顶点环形 VBO（GLsync 围栏保护；持久映射路径待实测默认 OFF）
    std::unique_ptr<GSGlShaders> shaders_;          // GLSL 330/430 着色器与参数级 uniform/状态去重缓存
    std::unique_ptr<GSGlClutCache> clut_;           // 256×1 RGBA8 CLUT 纹理槽与脏标
    mutable std::unique_ptr<GSGlBatchQueue> pending_; // 当前同态合批队列（完整 GSGlBatchKey + 展开顶点）

    // -------------------------------------------------------------------------
    // 粘性运行状态、VRAM 宿主指针与一次性解析配置
    // -------------------------------------------------------------------------
    GSGlConfig cfg_{};
    bool glReady_ = false;                          // 上下文 + 必需扩展 + 基线着色器全部就绪后置 true
    bool deviceLost_ = false;                       // 粘性设备丢失/失败标记，Reset() 不复活，强制留在 cpu_
    uint32_t activeGlVersionPacked_ = 0u;           // 例如 460 / 430 / 330；回退 CPU 时为 0
    GSGlPathMode activePathMode_ = GSGlPathMode::CpuFallback; // Image43 分支属未验证路径，默认 OFF

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint64_t texCacheEpoch_ = 0u;                   // TextureFlush() 递增，驱动 render-to-texture 写后读同步
    uint64_t vramWriteEpoch_ = 0u;
    uint64_t presentFrameCounter_ = 0u;

    // -------------------------------------------------------------------------
    // 诊断计数器（仅在 cfg_.enableDiagnostics == true 时周期输出）
    // -------------------------------------------------------------------------
    mutable GSGlDiagnosticsSnapshot diag_{};
};

// 工厂入口：env PS2X_GS_BACKEND=gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）选中本后端；
// 初始化失败时后端内部粘性回退 GSCpuBackend。
std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv();
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h -----
#pragma once

#include "runtime/gs/glhw/gs_gl_config.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

#ifdef _WIN32
#define GS_GL_APIENTRY __stdcall
#else
#define GS_GL_APIENTRY
#endif

// -----------------------------------------------------------------------------
// 独立于 glad/GLEW 与 <GL/gl.h> 的最小 GL 类型与常量定义（避免污染平台宏）
// -----------------------------------------------------------------------------
using GSGlEnum = uint32_t;
using GSGlBoolean = uint8_t;
using GSGlBitfield = uint32_t;
using GSGlInt = int32_t;
using GSGlUint = uint32_t;
using GSGlSizei = int32_t;
using GSGlUbyte = uint8_t;
using GSGlFloat = float;
using GSGlChar = char;
using GSGlIntptr = std::intptr_t;
using GSGlSizeiptr = std::ptrdiff_t;
using GSGlUint64 = uint64_t;
struct GSGlSyncOpaque;
using GSGlSync = GSGlSyncOpaque *;

namespace gs_gl_const
{
inline constexpr GSGlEnum kNoError = 0x0000u;
inline constexpr GSGlEnum kOutOfMemory = 0x0505u;
inline constexpr GSGlEnum kContextLost = 0x0507u;

inline constexpr GSGlEnum kVendor = 0x1F00u;
inline constexpr GSGlEnum kRenderer = 0x1F01u;
inline constexpr GSGlEnum kVersion = 0x1F02u;
inline constexpr GSGlEnum kShadingLanguageVersion = 0x8B8Cu;
inline constexpr GSGlEnum kMajorVersion = 0x821Bu;
inline constexpr GSGlEnum kMinorVersion = 0x821Cu;
inline constexpr GSGlEnum kNumExtensions = 0x821Du;
inline constexpr GSGlEnum kExtensions = 0x1F03u;
inline constexpr GSGlEnum kMaxTextureSize = 0x0D33u;
inline constexpr GSGlEnum kMaxTextureBufferSize = 0x8C2Bu;

inline constexpr GSGlEnum kColorBufferBit = 0x00004000u;
inline constexpr GSGlEnum kDepthBufferBit = 0x00000100u;
inline constexpr GSGlEnum kTriangles = 0x0004u;
inline constexpr GSGlEnum kScissorTest = 0x0C11u;
inline constexpr GSGlEnum kBlend = 0x0BE2u;
inline constexpr GSGlEnum kDepthTest = 0x0B71u;
inline constexpr GSGlEnum kFramebufferSrgb = 0x8DB9u;

inline constexpr GSGlEnum kUnsignedByte = 0x1401u;
inline constexpr GSGlEnum kFloat = 0x1406u;
inline constexpr GSGlEnum kRgba = 0x1908u;
inline constexpr GSGlEnum kBgra = 0x80E1u;
inline constexpr GSGlEnum kRgba8 = 0x8058u;
inline constexpr GSGlEnum kR32Ui = 0x8236u;

inline constexpr GSGlEnum kTexture2D = 0x0DE1u;
inline constexpr GSGlEnum kTextureBuffer = 0x8C2Au;
inline constexpr GSGlEnum kTexture0 = 0x84C0u;
inline constexpr GSGlEnum kArrayBuffer = 0x8892u;
inline constexpr GSGlEnum kPixelPackBuffer = 0x88EBu;

inline constexpr GSGlEnum kStreamDraw = 0x88E0u;
inline constexpr GSGlEnum kDynamicDraw = 0x88E8u;
inline constexpr GSGlEnum kStreamRead = 0x88E1u;

inline constexpr GSGlBitfield kMapReadBit = 0x0001u;
inline constexpr GSGlBitfield kMapWriteBit = 0x0002u;
inline constexpr GSGlBitfield kMapInvalidateRangeBit = 0x0004u;
inline constexpr GSGlBitfield kMapUnsynchronizedBit = 0x0020u;
inline constexpr GSGlBitfield kMapPersistentBit = 0x0040u;
inline constexpr GSGlBitfield kMapCoherentBit = 0x0080u;

inline constexpr GSGlEnum kSyncGpuCommandsComplete = 0x9117u;
inline constexpr GSGlBitfield kSyncFlushCommandsBit = 0x00000001u;
inline constexpr GSGlEnum kAlreadySignaled = 0x911Au;
inline constexpr GSGlEnum kConditionSatisfied = 0x911Cu;
inline constexpr GSGlEnum kTimeoutExpired = 0x911Bu;
inline constexpr GSGlEnum kWaitFailed = 0x911Du;

inline constexpr GSGlEnum kFramebuffer = 0x8D40u;
inline constexpr GSGlEnum kReadFramebuffer = 0x8CA8u;
inline constexpr GSGlEnum kDrawFramebuffer = 0x8CA9u;
inline constexpr GSGlEnum kColorAttachment0 = 0x8CE0u;
inline constexpr GSGlEnum kFramebufferComplete = 0x8CD5u;

inline constexpr GSGlEnum kVertexShader = 0x8B31u;
inline constexpr GSGlEnum kFragmentShader = 0x8B30u;
inline constexpr GSGlEnum kCompileStatus = 0x8B81u;
inline constexpr GSGlEnum kLinkStatus = 0x8B82u;
inline constexpr GSGlEnum kInfoLogLength = 0x8B84u;

inline constexpr GSGlBitfield kShaderImageAccessBarrierBit = 0x00000020u;
inline constexpr GSGlBitfield kTextureFetchBarrierBit = 0x00000008u;
} // namespace gs_gl_const

// -----------------------------------------------------------------------------
// GL 能力分级结构（供着色器路径与环形缓冲路径选择；探测失败一律保守降级）
// -----------------------------------------------------------------------------
struct GSGlCaps
{
    uint32_t majorVersion = 0u;
    uint32_t minorVersion = 0u;
    uint32_t maxTextureSize = 0u;
    uint32_t maxTextureBufferSize = 0u;

    bool isHardwareRenderer = false;
    bool adoptedExistingContext = false;

    bool hasWglCreateContext = false;
    bool hasWglCreateContextProfile = false;
    bool hasFramebufferSrgb = false;
    bool hasSync = false;

    // 可选高版本能力（同时要求扩展/版本满足且函数指针非空）
    bool hasImageLoadStore = false;         // GL 4.2+ 或 GL_ARB_shader_image_load_store
    bool hasPersistentCoherentMap = false;  // GL 4.4+ 或 GL_ARB_buffer_storage
    bool hasTextureBarrier = false;         // GL 4.5+ / GL_ARB_texture_barrier / GL_NV_texture_barrier
    bool hasGraphicsResetStatus = false;    // GL 4.5+ / GL_ARB_robustness / GL_KHR_robustness

    std::string vendor;
    std::string renderer;
    std::string versionString;
    std::string glslVersionString;

    uint32_t PackedVersion() const noexcept
    {
        return majorVersion * 100u + minorVersion * 10u;
    }

    bool SupportsGlsl430() const noexcept
    {
        return (majorVersion > 4u) || (majorVersion == 4u && minorVersion >= 3u);
    }

    bool SupportsGl33Baseline() const noexcept
    {
        return isHardwareRenderer && hasSync &&
               ((majorVersion > 3u) || (majorVersion == 3u && minorVersion >= 3u));
    }
};

// -----------------------------------------------------------------------------
// 手写 GL 函数指针表（仅链接 opengl32，经 GetProcAddress / wglGetProcAddress 解析）
// -----------------------------------------------------------------------------
struct GSGlProcs
{
    // GL 1.1 Core
    GSGlEnum(GS_GL_APIENTRY *GetError)() = nullptr;
    const GSGlUbyte *(GS_GL_APIENTRY *GetString)(GSGlEnum name) = nullptr;
    void(GS_GL_APIENTRY *GetIntegerv)(GSGlEnum pname, GSGlInt *data) = nullptr;
    void(GS_GL_APIENTRY *Enable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Disable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Viewport)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *Scissor)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *ClearColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;
    void(GS_GL_APIENTRY *Clear)(GSGlBitfield mask) = nullptr;
    void(GS_GL_APIENTRY *ColorMask)(GSGlBoolean r, GSGlBoolean g, GSGlBoolean b, GSGlBoolean a) = nullptr;
    void(GS_GL_APIENTRY *DepthMask)(GSGlBoolean flag) = nullptr;
    void(GS_GL_APIENTRY *DepthFunc)(GSGlEnum func) = nullptr;
    void(GS_GL_APIENTRY *BlendFunc)(GSGlEnum sfactor, GSGlEnum dfactor) = nullptr;
    void(GS_GL_APIENTRY *DrawArrays)(GSGlEnum mode, GSGlInt first, GSGlSizei count) = nullptr;
    void(GS_GL_APIENTRY *ReadPixels)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height,
                                     GSGlEnum format, GSGlEnum type, void *pixels) = nullptr;
    void(GS_GL_APIENTRY *Finish)() = nullptr;
    void(GS_GL_APIENTRY *Flush)() = nullptr;
    void(GS_GL_APIENTRY *GenTextures)(GSGlSizei n, GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *DeleteTextures)(GSGlSizei n, const GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *BindTexture)(GSGlEnum target, GSGlUint texture) = nullptr;
    void(GS_GL_APIENTRY *TexParameteri)(GSGlEnum target, GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *TexImage2D)(GSGlEnum target, GSGlInt level, GSGlInt internalformat,
                                     GSGlSizei width, GSGlSizei height, GSGlInt border,
                                     GSGlEnum format, GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *TexSubImage2D)(GSGlEnum target, GSGlInt level, GSGlInt xoffset, GSGlInt yoffset,
                                        GSGlSizei width, GSGlSizei height, GSGlEnum format,
                                        GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *PixelStorei)(GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *ReadBuffer)(GSGlEnum src) = nullptr;
    void(GS_GL_APIENTRY *DrawBuffer)(GSGlEnum buf) = nullptr;

    // GL 1.3 - 3.3 Core
    const GSGlUbyte *(GS_GL_APIENTRY *GetStringi)(GSGlEnum name, GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *ActiveTexture)(GSGlEnum texture) = nullptr;
    void(GS_GL_APIENTRY *BlendFuncSeparate)(GSGlEnum srcRGB, GSGlEnum dstRGB,
                                            GSGlEnum srcAlpha, GSGlEnum dstAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendEquationSeparate)(GSGlEnum modeRGB, GSGlEnum modeAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;

    void(GS_GL_APIENTRY *GenBuffers)(GSGlSizei n, GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteBuffers)(GSGlSizei n, const GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *BindBuffer)(GSGlEnum target, GSGlUint buffer) = nullptr;
    void(GS_GL_APIENTRY *BufferData)(GSGlEnum target, GSGlSizeiptr size, const void *data, GSGlEnum usage) = nullptr;
    void(GS_GL_APIENTRY *BufferSubData)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr size, const void *data) = nullptr;
    void *(GS_GL_APIENTRY *MapBufferRange)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr length,
                                           GSGlBitfield access) = nullptr;
    GSGlBoolean(GS_GL_APIENTRY *UnmapBuffer)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *TexBuffer)(GSGlEnum target, GSGlEnum internalformat, GSGlUint buffer) = nullptr;

    void(GS_GL_APIENTRY *GenVertexArrays)(GSGlSizei n, GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *DeleteVertexArrays)(GSGlSizei n, const GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *BindVertexArray)(GSGlUint array) = nullptr;
    void(GS_GL_APIENTRY *EnableVertexAttribArray)(GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                              GSGlBoolean normalized, GSGlSizei stride,
                                              const void *pointer) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribIPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                               GSGlSizei stride, const void *pointer) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateShader)(GSGlEnum type) = nullptr;
    void(GS_GL_APIENTRY *DeleteShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *ShaderSource)(GSGlUint shader, GSGlSizei count, const GSGlChar *const *string,
                                       const GSGlInt *length) = nullptr;
    void(GS_GL_APIENTRY *CompileShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *GetShaderiv)(GSGlUint shader, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetShaderInfoLog)(GSGlUint shader, GSGlSizei bufSize, GSGlSizei *length,
                                           GSGlChar *infoLog) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateProgram)() = nullptr;
    void(GS_GL_APIENTRY *DeleteProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *AttachShader)(GSGlUint program, GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *LinkProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *GetProgramiv)(GSGlUint program, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetProgramInfoLog)(GSGlUint program, GSGlSizei bufSize, GSGlSizei *length,
                                            GSGlChar *infoLog) = nullptr;
    void(GS_GL_APIENTRY *UseProgram)(GSGlUint program) = nullptr;
    GSGlInt(GS_GL_APIENTRY *GetUniformLocation)(GSGlUint program, const GSGlChar *name) = nullptr;
    void(GS_GL_APIENTRY *Uniform1i)(GSGlInt location, GSGlInt v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1ui)(GSGlInt location, GSGlUint v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1f)(GSGlInt location, GSGlFloat v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform2f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1) = nullptr;
    void(GS_GL_APIENTRY *Uniform4f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1, GSGlFloat v2, GSGlFloat v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4ui)(GSGlInt location, GSGlUint v0, GSGlUint v1, GSGlUint v2, GSGlUint v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4iv)(GSGlInt location, GSGlSizei count, const GSGlInt *value) = nullptr;

    void(GS_GL_APIENTRY *GenFramebuffers)(GSGlSizei n, GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteFramebuffers)(GSGlSizei n, const GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *BindFramebuffer)(GSGlEnum target, GSGlUint framebuffer) = nullptr;
    void(GS_GL_APIENTRY *FramebufferTexture2D)(GSGlEnum target, GSGlEnum attachment,
                                               GSGlEnum textarget, GSGlUint texture, GSGlInt level) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *CheckFramebufferStatus)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *BlitFramebuffer)(GSGlInt srcX0, GSGlInt srcY0, GSGlInt srcX1, GSGlInt srcY1,
                                          GSGlInt dstX0, GSGlInt dstY0, GSGlInt dstX1, GSGlInt dstY1,
                                          GSGlBitfield mask, GSGlEnum filter) = nullptr;

    GSGlSync(GS_GL_APIENTRY *FenceSync)(GSGlEnum condition, GSGlBitfield flags) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *ClientWaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
    void(GS_GL_APIENTRY *DeleteSync)(GSGlSync sync) = nullptr;

    // 可选 GL 4.2 - 4.5 / 扩展入口（加载失败时保持 nullptr，对应能力位降级为 false）
    void(GS_GL_APIENTRY *BindImageTexture)(GSGlUint unit, GSGlUint texture, GSGlInt level,
                                           GSGlBoolean layered, GSGlInt layer,
                                           GSGlEnum access, GSGlEnum format) = nullptr;
    void(GS_GL_APIENTRY *MemoryBarrier)(GSGlBitfield barriers) = nullptr;
    void(GS_GL_APIENTRY *BufferStorage)(GSGlEnum target, GSGlSizeiptr size, const void *data,
                                        GSGlBitfield flags) = nullptr;
    void(GS_GL_APIENTRY *TextureBarrier)() = nullptr;
    GSGlEnum(GS_GL_APIENTRY *GetGraphicsResetStatus)() = nullptr;
};

class GSGlDevice;

// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：在持锁前提下临时绑定本设备 HGLRC，离开作用域恢复先前的 DC/RC
// -----------------------------------------------------------------------------
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }

private:
    GSGlDevice *device_ = nullptr;
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};

// -----------------------------------------------------------------------------
// GL 设备与 WGL 上下文封装（对应架构中的 GSGlContext / GSGlDevice）
// 能力分级：GL 4.6 → 4.5 → 4.4 → 4.3 → 4.2 → 3.3 Core 逐级尝试；
// 拿不到硬件渲染器（如 Microsoft GDI Generic 1.1）立即判失败，由调用方粘性回退 GSCpuBackend。
// -----------------------------------------------------------------------------
class GSGlDevice
{
public:
    GSGlDevice() = default;
    ~GSGlDevice();

    GSGlDevice(const GSGlDevice &) = delete;
    GSGlDevice &operator=(const GSGlDevice &) = delete;
    GSGlDevice(GSGlDevice &&) = delete;
    GSGlDevice &operator=(GSGlDevice &&) = delete;

    // 初始化顺序：读取一次性诊断 env -> 故障注入检查 -> 复用(opt-in)或创建离屏 WGL Core 上下文
    // -> 解析 GL 函数指针 -> 硬件渲染器校验与能力位分级。任一步失败自动清理所有半初始化句柄。
    bool Initialize(const GSGlConfig &config);

    // 销毁前提：调用方必须先切换至 CPU 后端并排空队列，且不得在持锁状态下 join 外部线程。
    void Shutdown() noexcept;

    bool IsReady() const noexcept { return glReady_ && !deviceLost_.load(std::memory_order_acquire); }
    bool IsDeviceLost() const noexcept { return deviceLost_.load(std::memory_order_acquire); }
    bool IsDebugEnabled() const noexcept { return debugEnabled_; }
    bool ShouldFailShadersTest() const noexcept { return failShadersTest_; }

    // 粘性标记设备丢失，后续所有提交由上层退回 GSCpuBackend
    void MarkDeviceLost(const char *reason) noexcept;
    bool CheckAndHandleContextLoss() noexcept;

    const GSGlCaps &Caps() const noexcept { return caps_; }
    const GSGlProcs &Procs() const noexcept { return procs_; }
    std::thread::id OwnerThreadId() const noexcept { return ownerThreadId_; }

    // 解析单个 GL 函数指针（wglGetProcAddress 优先，失败时回退 opengl32.dll GetProcAddress）
    void *ResolveGlProc(const char *name) const noexcept;

private:
    friend class GSGlScopedMakeCurrent;

    bool MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept;
    void RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept;

    bool TryAdoptCurrentContext() noexcept;
    bool CreateOffscreenCoreContext() noexcept;
    bool LoadGlProcs() noexcept;
    bool ProbeCapabilities() noexcept;
    void LogCapabilities() const noexcept;
    void CleanupPlatformHandles() noexcept;

    // 平台不透明句柄（Windows 下对应 HMODULE / HWND / HDC / HGLRC）
    void *opengl32Module_ = nullptr;
    void *hwnd_ = nullptr;
    void *hdc_ = nullptr;
    void *hglrc_ = nullptr;
    bool ownsContext_ = false;

    std::thread::id ownerThreadId_{};
    bool glReady_ = false;
    std::atomic<bool> deviceLost_{false};

    // 诊断与故障注入状态（Initialize 阶段一次性解析，热路径只读 bool）
    bool debugEnabled_ = false;
    bool failContextTest_ = false;
    bool failShadersTest_ = false;
    bool optInReuseCurrentContext_ = false;

    GSGlCaps caps_{};
    GSGlProcs procs_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels);

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstdint>
#include <vector>

// -----------------------------------------------------------------------------
// PS2 GS 寄存器位域解码（严格对应 gs_types.h GSContext 字段）
// -----------------------------------------------------------------------------
struct GSGlDecodedTest
{
    bool ate = false;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    bool date = false;
    bool datm = false;
    bool zte = false;
    uint8_t ztst = 0u;
};

struct GSGlDecodedAlpha
{
    uint8_t a = 0u;   // csel / A: 0=Cs, 1=Cd, 2=0
    uint8_t b = 0u;   // B: 0=Cs, 1=Cd, 2=0
    uint8_t c = 0u;   // asel / C: 0=As, 1=Ad, 2=FIX
    uint8_t d = 0u;   // D: 0=Cs, 1=Cd, 2=0
    uint8_t fix = 0u; // 8-bit 固定 Alpha（0x80 == 1.0）
};

struct GSGlDecodedClamp
{
    uint8_t wms = 0u;
    uint8_t wmt = 0u;
    uint16_t minu = 0u;
    uint16_t maxu = 0u;
    uint16_t minv = 0u;
    uint16_t maxv = 0u;
};

enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // (Cs - 0)  * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // (Cs - 0)  * FIX + Cd
    ReverseSubSrcAlpha = 5,  // (0  - Cs) * As + Cd
    Unsupported = 255,
};

struct GSGlBlendMapping
{
    GSGlAlphaKind kind = GSGlAlphaKind::Disabled;
    GSGlEnum eqRgb = 0x8006u;   // GL_FUNC_ADD
    GSGlEnum eqAlpha = 0x8006u; // GL_FUNC_ADD
    GSGlEnum srcRgb = 1u;       // GL_ONE
    GSGlEnum dstRgb = 0u;       // GL_ZERO
    GSGlEnum srcAlpha = 1u;     // GL_ONE
    GSGlEnum dstAlpha = 0u;     // GL_ZERO
    float constAlpha = 1.0f;
};

struct GSGlBbox
{
    uint32_t x0 = 0u;
    uint32_t y0 = 0u;
    uint32_t x1 = 0u;
    uint32_t y1 = 0u;

    bool Empty() const noexcept { return x1 <= x0 || y1 <= y0; }

    void Expand(const GSGlBbox &other) noexcept
    {
        if (other.Empty())
        {
            return;
        }
        if (Empty())
        {
            *this = other;
            return;
        }
        x0 = (other.x0 < x0) ? other.x0 : x0;
        y0 = (other.y0 < y0) ? other.y0 : y0;
        x1 = (other.x1 > x1) ? other.x1 : x1;
        y1 = (other.y1 > y1) ? other.y1 : y1;
    }
};

// -----------------------------------------------------------------------------
// 完整合批状态键（严格遵守第 E.2：同一次 Draw 只能有一套 OM/深度/混合/纹理状态）
// -----------------------------------------------------------------------------
struct GSGlBatchKey
{
    // 帧缓冲与裁剪
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint16_t xyOffX = 0u; // XYOFFSET (12.4 定点，存原始位域；变换层按 /16 扣减)
    uint16_t xyOffY = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // 深度配置
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha 测试与目的 Alpha 测试
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // 混合与颜色处理
    uint8_t abe = 0u;
    GSGlAlphaKind alphaKind = GSGlAlphaKind::Disabled;
    uint8_t csel = 0u; // ALPHA.A
    uint8_t bsel = 0u; // ALPHA.B
    uint8_t asel = 0u; // ALPHA.C
    uint8_t dsel = 0u; // ALPHA.D
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // 图元与纹理配置（含 CLUT 槽与失效序号，避免 CLUT 刷新后错误合批）
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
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
    uint64_t clamp = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint8_t clutSlot = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSGlBatchKey &o) const noexcept;
    bool operator!=(const GSGlBatchKey &o) const noexcept { return !(*this == o); }
};

struct GSGlEvalResult
{
    bool accepted = false;
    GSGlRejectReason rejectReason = GSGlRejectReason::None;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    GSGlBbox clippedBbox{};
    GSGlPageSet targetPages{};
    std::array<GSGlVertex, 6u> expandedVerts{};
    uint32_t expandedVertCount = 0u;
    uint8_t colorMaskBits = 0x0Fu; // bit0=R, bit1=G, bit2=B, bit3=A
};

// 批次边界触发原因（明确排空与上传顺序）
enum class GSGlFlushBoundary : uint8_t
{
    StateChange = 0,
    VramHazard = 1,       // FBP/ZBP/CLUT/纹理/Transfer 冲突
    BatchFull = 2,
    SoftOverlapSplit = 3, // 仅 ImageStore 软路径冲突拆批；FboBlit 路径不因 bbox 重叠拆批
    ExplicitFlush = 4,
    PresentBoundary = 5,
    FallbackPreSync = 6,
};

struct GSGlBatchStats
{
    uint64_t batchesFlushed = 0u;
    uint64_t primsMerged = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t fallbackBatches = 0u;
    uint64_t culledPrims = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t softConflictSplits = 0u;
};

// 合批队列结构（gs_gl_hw_backend.h 中前向声明的 struct GSGlBatchQueue 的完整定义）
struct GSGlBatchQueue
{
    bool active = false;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    uint8_t colorMaskBits = 0x0Fu;
    GSGlBbox batchBbox{};
    GSGlPageSet touchedPages{};
    uint32_t primCount = 0u;
    uint32_t maxVertices = 12288u;
    std::vector<GSGlVertex> vertices;
    GSGlBatchStats stats{};

    void ResetQueue() noexcept
    {
        active = false;
        batchBbox = GSGlBbox{};
        touchedPages.Clear();
        primCount = 0u;
        vertices.clear();
    }

    bool CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept;
    void Append(const GSGlEvalResult &eval);
};

// -----------------------------------------------------------------------------
// 参数级状态去重器（严格遵守第 E.8：只对具体 GL 调用参数去重，不做整条管线跳过 setter）
// -----------------------------------------------------------------------------
class GSGlStateTracker
{
public:
    void InvalidateAll() noexcept;

    void UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept;
    void BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept;
    void BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept;
    void SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetScissor(const GSGlProcs &gl, bool enable, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetCullDisabled(const GSGlProcs &gl) noexcept;
    void SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept;
    void SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    bool programValid_ = false;
    GSGlUint program_ = 0u;

    bool vaoValid_ = false;
    GSGlUint vao_ = 0u;

    bool arrayBufValid_ = false;
    GSGlUint arrayBuf_ = 0u;

    bool viewportValid_ = false;
    GSGlInt vpX_ = 0;
    GSGlInt vpY_ = 0;
    GSGlSizei vpW_ = 0;
    GSGlSizei vpH_ = 0;

    bool scissorValid_ = false;
    bool scissorEnabled_ = false;
    GSGlInt scX_ = 0;
    GSGlInt scY_ = 0;
    GSGlSizei scW_ = 0;
    GSGlSizei scH_ = 0;

    bool cullDisabledKnown_ = false;

    bool colorMaskValid_ = false;
    uint8_t colorMaskBits_ = 0x0Fu;

    bool blendValid_ = false;
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = 1.0f;

    bool depthDisabledKnown_ = false;
};

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept;
GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept;
GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept;
GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha) noexcept;

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept;
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.h -----
#pragma once

#include "gs_gl_device.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>

// 16B 对齐顶点结构（禁止拿 sizeof(Vertex) 当 alignment；对齐量必须为 2 的幂且 >= 16B）
struct alignas(16) GSGlVertex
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

static_assert(alignof(GSGlVertex) == 16u, "GSGlVertex must be 16-byte aligned");
static_assert(sizeof(GSGlVertex) == 48u, "GSGlVertex size must be 48 bytes (multiple of 16B)");

enum class GSGlRingMode : uint8_t
{
    SubDataOrphan = 0,      // GL 3.3 最保守路径：BufferSubData + 回绕时整段 orphan
    MapUnsyncFenced = 1,    // GL 3.3 默认路径：4 段 GLsync 围栏 + MapBufferRange(WRITE|UNSYNCHRONIZED)
    // [待实测 / 未验证路径，默认 OFF] GL 4.4 / ARB_buffer_storage 持久一致映射
    PersistentCoherent = 2,
};

enum class GSGlRingAllocStatus : uint8_t
{
    Ok = 0,
    Overflow = 1,       // 显式溢出：绝不擅自回绕越界覆盖映射尾部，由调用方转入 spill VBO
    DeviceLost = 2,
    InvalidRequest = 3,
};

enum class GSGlRingPurpose : uint8_t
{
    Draw = 0,           // 绘制顶点溢出时走独立 drawSpillVbo_
    Shuffle = 1,        // 重排/后处理溢出时走独立 shuffleSpillVbo_
};

struct GSGlRingSlice
{
    GSGlUint vbo = 0u;
    uint32_t byteOffset = 0u;
    uint32_t byteSize = 0u;
    void *cpuPtr = nullptr; // 仅 PersistentCoherent 或已映射区有效；SubData 路径由 UploadVertices 写入
    bool isSpill = false;
};

struct GSGlRingStats
{
    uint64_t totalAllocations = 0u;
    uint64_t totalBytesUploaded = 0u;
    uint64_t segmentWraps = 0u;
    uint64_t fenceWaits = 0u;
    uint64_t overflowCount = 0u;
    uint64_t spillUploads = 0u;
};

class GSGlRingBuffer
{
public:
    static constexpr uint32_t kNumSegments = 4u;
    static constexpr uint32_t kMinAlignment = 16u;

    GSGlRingBuffer() = default;
    ~GSGlRingBuffer();

    GSGlRingBuffer(const GSGlRingBuffer &) = delete;
    GSGlRingBuffer &operator=(const GSGlRingBuffer &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config);
    void Shutdown() noexcept;
    void Reset();

    GSGlRingMode ActiveMode() const noexcept { return mode_; }
    uint32_t TotalCapacityBytes() const noexcept { return totalBytes_; }
    uint32_t SegmentCapacityBytes() const noexcept { return segmentBytes_; }
    GSGlUint Vao() const noexcept { return vao_; }
    const GSGlRingStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlRingStats{}; }

    // 写入顶点流：优先写入主环（16B 对齐、围栏防 GPU 未读覆盖）；
    // 若单次请求超过段容量或无法安全推进，返回 Overflow 并由 UploadSpill 接管，绝不越界回绕。
    GSGlRingAllocStatus UploadVertices(const GSGlVertex *vertices,
                                       uint32_t vertexCount,
                                       uint32_t alignmentBytes,
                                       GSGlRingSlice &outSlice);

    // 溢出安全通道：绘制路径写入 drawSpillVbo_，shuffle 路径写入 shuffleSpillVbo_
    GSGlRingAllocStatus UploadSpill(GSGlRingPurpose purpose,
                                    const void *data,
                                    uint32_t byteSize,
                                    GSGlRingSlice &outSlice);

    // 在完成一批 Draw 后记录当前段 GPU 读取围栏，保护后续回绕不覆盖在途顶点
    void FenceCurrentSegment() noexcept;

    // 绑定 VAO 并将目标 VBO 的顶点属性指针指向 baseByteOffset（不跳过必要绑定）
    void BindForVertexDraw(GSGlUint vbo, uint32_t baseByteOffset) noexcept;

private:
    struct Segment
    {
        uint32_t baseOffset = 0u;
        GSGlSync fence = nullptr;
    };

    bool AdvanceSegmentLocked() noexcept;
    bool WaitSegmentFence(Segment &seg) noexcept;
    void SetupVaoAttribLayout(GSGlUint vbo, uint32_t baseByteOffset) noexcept;

    GSGlDevice *device_ = nullptr;
    GSGlRingMode mode_ = GSGlRingMode::MapUnsyncFenced;

    GSGlUint ringVbo_ = 0u;
    GSGlUint drawSpillVbo_ = 0u;
    GSGlUint shuffleSpillVbo_ = 0u;
    GSGlUint vao_ = 0u;

    uint32_t drawSpillCapacity_ = 0u;
    uint32_t shuffleSpillCapacity_ = 0u;

    uint32_t totalBytes_ = 0u;
    uint32_t segmentBytes_ = 0u;
    uint32_t activeSegment_ = 0u;
    uint32_t segmentCursor_ = 0u;

    uint8_t *persistentBasePtr_ = nullptr;
    std::array<Segment, kNumSegments> segments_{};

    // 参数级绑定去重（仅记录当前 VAO 所绑定的 VBO 与偏移）
    GSGlUint lastBoundVbo_ = 0u;
    uint32_t lastBoundBaseOffset_ = 0xFFFFFFFFu;
    GSGlRingStats stats_{};
};
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_pages.h -----
#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>

inline constexpr uint32_t kGsVramSizeBytes = 4u * 1024u * 1024u;
inline constexpr uint32_t kGsPageSizeBytes = 8192u;
inline constexpr uint32_t kGsTotalPages = kGsVramSizeBytes / kGsPageSizeBytes; // 512 页

// 8KB 页位集（512 bit = 8 x uint64_t），用于精确 bbox/页交集追踪（禁止整行/整帧宽标脏）
struct GSGlPageSet
{
    std::array<uint64_t, kGsTotalPages / 64u> words{};

    void Clear() noexcept
    {
        words.fill(0ull);
    }

    void SetAll() noexcept
    {
        words.fill(~0ull);
    }

    void Set(uint32_t pageIndex) noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        words[idx >> 6u] |= (1ull << (idx & 63u));
    }

    void Reset(uint32_t pageIndex) noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        words[idx >> 6u] &= ~(1ull << (idx & 63u));
    }

    bool Test(uint32_t pageIndex) const noexcept
    {
        const uint32_t idx = pageIndex & (kGsTotalPages - 1u);
        return (words[idx >> 6u] & (1ull << (idx & 63u))) != 0ull;
    }

    bool Any() const noexcept
    {
        for (uint64_t w : words)
        {
            if (w != 0ull)
            {
                return true;
            }
        }
        return false;
    }

    bool Intersects(const GSGlPageSet &other) const noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            if ((words[i] & other.words[i]) != 0ull)
            {
                return true;
            }
        }
        return false;
    }

    GSGlPageSet Intersection(const GSGlPageSet &other) const noexcept
    {
        GSGlPageSet out;
        for (size_t i = 0; i < words.size(); ++i)
        {
            out.words[i] = words[i] & other.words[i];
        }
        return out;
    }

    void UnionWith(const GSGlPageSet &other) noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            words[i] |= other.words[i];
        }
    }

    void Subtract(const GSGlPageSet &other) noexcept
    {
        for (size_t i = 0; i < words.size(); ++i)
        {
            words[i] &= ~other.words[i];
        }
    }

    uint32_t Count() const noexcept
    {
        uint32_t total = 0u;
        for (uint64_t w : words)
        {
            while (w != 0ull)
            {
                w &= (w - 1ull);
                ++total;
            }
        }
        return total;
    }
};

struct GSGlPageGeom
{
    uint32_t pageWidthPx = 64u;
    uint32_t pageHeightPx = 32u;
};

inline GSGlPageGeom GetGsPageGeom(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return {64u, 64u};
    case GS_PSM_T8:
        return {128u, 64u};
    case GS_PSM_T4:
        return {128u, 128u};
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    default:
        return {64u, 32u};
    }
}

// 按真实屏幕/纹理矩形 [x0, x1) x [y0, y1) 计算与 8KB 页的精确交集
// baseBlocks 为 GS 块基址（fbp*32 / zbp*32 / tbp0），bwUnits 为 64 像素宽单位（fbw / tbw）
inline GSGlPageSet ComputeGsPagesForRect(uint32_t baseBlocks,
                                         uint32_t bwUnits,
                                         uint8_t psm,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t x1,
                                         uint32_t y1) noexcept
{
    GSGlPageSet set;
    if (x1 <= x0 || y1 <= y0)
    {
        return set;
    }

    const GSGlPageGeom geom = GetGsPageGeom(psm);
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);

    // 1 页 = 32 块（8192B / 256B）
    const uint32_t basePage = (baseBlocks >> 5u) & (kGsTotalPages - 1u);

    const uint32_t px0 = x0 / geom.pageWidthPx;
    const uint32_t px1 = (x1 - 1u) / geom.pageWidthPx;
    const uint32_t py0 = y0 / geom.pageHeightPx;
    const uint32_t py1 = (y1 - 1u) / geom.pageHeightPx;

    for (uint32_t py = py0; py <= py1; ++py)
    {
        const uint32_t rowBase = basePage + py * pagesPerRow;
        for (uint32_t px = px0; px <= px1; ++px)
        {
            set.Set(rowBase + px);
        }
    }
    return set;
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp -----
#include "runtime/gs/glhw/gs_gl_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace
{
std::string ToLowerAscii(const std::string &in)
{
    std::string out = in;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool GetEnvStr(const char *name, std::string &out)
{
    out.clear();
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return false;
    }
    out.assign(buf);
    std::free(buf);
    return !out.empty();
#else
    const char *v = std::getenv(name);
    if (v == nullptr || v[0] == '\0')
    {
        return false;
    }
    out.assign(v);
    return true;
#endif
}

bool GetEnvBool(const char *name, bool defaultVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    const std::string lower = ToLowerAscii(s);
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off")
    {
        return false;
    }
    return defaultVal;
}

uint32_t GetEnvU32(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
    {
        return defaultVal;
    }
    const uint32_t v = static_cast<uint32_t>(parsed);
    return std::clamp(v, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
{
    if (v <= 1u)
    {
        return 1u;
    }
    --v;
    v |= v >> 1u;
    v |= v >> 2u;
    v |= v >> 4u;
    v |= v >> 8u;
    v |= v >> 16u;
    return v + 1u;
}
} // namespace

GSGlConfig LoadGSGlConfigFromEnv()
{
    GSGlConfig cfg{};

    std::string pathStr;
    if (GetEnvStr("PS2X_GL_PATH", pathStr))
    {
        const std::string lower = ToLowerAscii(pathStr);
        if (lower == "auto")
        {
            cfg.requestedPath = GSGlPathMode::Auto;
        }
        else if (lower == "image43")
        {
            cfg.requestedPath = GSGlPathMode::Image43;
        }
        else
        {
            cfg.requestedPath = GSGlPathMode::Fbo33;
        }
    }

    const uint32_t ringMiB = GetEnvU32("PS2X_GL_RING_MB", 4u, 2u, 16u);
    cfg.ringBufferMiB = std::min(16u, RoundUpPow2(ringMiB));

    const uint32_t maxVerts = GetEnvU32("PS2X_GL_MAX_BATCH_VERTS", 12288u, 300u, 65532u);
    cfg.maxBatchVertices = (maxVerts / 3u) * 3u;

    cfg.enablePboReadback = GetEnvBool("PS2X_GL_PBO_READBACK", true);
    cfg.pboNonBlocking = GetEnvBool("PS2X_GL_PBO_NONBLOCK", false);
    cfg.enablePersistentRing = GetEnvBool("PS2X_GL_PERSISTENT_RING", false);
    cfg.enableDepthTest = GetEnvBool("PS2X_GL_ENABLE_DEPTH", false);

    cfg.enableDiagnostics = GetEnvBool("PS2X_GL_DIAG", false) || GetEnvBool("PS2X_GL_DEBUG", false);
    cfg.diagnosticsIntervalFrames = GetEnvU32("PS2X_GL_DIAG_INTERVAL", 120u, 10u, 3600u);

    std::string failStr;
    if (GetEnvStr("PS2X_GL_FAIL_TEST", failStr))
    {
        const std::string lower = ToLowerAscii(failStr);
        if (lower == "context")
        {
            cfg.failTest = GSGlFailTest::Context;
        }
        else if (lower == "shaders")
        {
            cfg.failTest = GSGlFailTest::Shaders;
        }
        else if (lower == "runtime_loss")
        {
            cfg.failTest = GSGlFailTest::RuntimeLoss;
        }
    }

    GetEnvStr("PS2X_GL_SHADER_DIR", cfg.shaderOverrideDir);
    return cfg;
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp -----
#include "gs_gl_state.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlCullFace = 0x0B44u;
constexpr GSGlEnum kGlFuncAdd = 0x8006u;
constexpr GSGlEnum kGlFuncReverseSubtract = 0x800Bu;
constexpr GSGlEnum kGlZero = 0u;
constexpr GSGlEnum kGlOne = 1u;
constexpr GSGlEnum kGlSrcAlpha = 0x0302u;
constexpr GSGlEnum kGlOneMinusSrcAlpha = 0x0303u;
constexpr GSGlEnum kGlConstantAlpha = 0x8003u;
constexpr GSGlEnum kGlOneMinusConstantAlpha = 0x8004u;

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

bool MapFrameMaskToColorMask(uint32_t fbmsk, uint8_t psm, uint8_t &outMaskBits) noexcept
{
    if (fbmsk == 0u)
    {
        outMaskBits = (psm == GS_PSM_CT24) ? 0x07u : 0x0Fu;
        return true;
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24)
    {
        const uint32_t rMask = fbmsk & 0x000000FFu;
        const uint32_t gMask = (fbmsk >> 8u) & 0x000000FFu;
        const uint32_t bMask = (fbmsk >> 16u) & 0x000000FFu;
        const uint32_t aMask = (fbmsk >> 24u) & 0x000000FFu;

        // 仅允许按整通道全开(0x00)或全禁(0xFF)映射到 glColorMask；部分位掩码回退 CPU
        const bool rClean = (rMask == 0x00u || rMask == 0xFFu);
        const bool gClean = (gMask == 0x00u || gMask == 0xFFu);
        const bool bClean = (bMask == 0x00u || bMask == 0xFFu);
        const bool aClean = (psm == GS_PSM_CT24) || (aMask == 0x00u || aMask == 0xFFu);
        if (!rClean || !gClean || !bClean || !aClean)
        {
            return false;
        }
        outMaskBits = 0u;
        if (rMask == 0x00u)
        {
            outMaskBits |= 0x01u;
        }
        if (gMask == 0x00u)
        {
            outMaskBits |= 0x02u;
        }
        if (bMask == 0x00u)
        {
            outMaskBits |= 0x04u;
        }
        if (psm == GS_PSM_CT32 && aMask == 0x00u)
        {
            outMaskBits |= 0x08u;
        }
        return true;
    }
    return false;
}

GSGlVertex BuildVertex(const GSVertex &src, const GSDrawState &state, const GSVertex &flatColorSrc) noexcept
{
    GSGlVertex v{};
    v.x = src.x;
    v.y = src.y;
    v.z = static_cast<float>(src.z);
    v.q = state.prim.fst ? 1.0f : src.q;

    if (state.prim.fst)
    {
        // FST=1: 12.4 定点 UV 像素坐标
        v.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        v.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        v.s = src.s;
        v.t = src.t;
    }

    const GSVertex &c = state.prim.iip ? src : flatColorSrc;
    v.rgba = PackRgba8(c.r, c.g, c.b, c.a);
    v.fogAndFlags = static_cast<uint32_t>(src.fog);
    v.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, state.textureWidth));
    v.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, state.textureHeight));
    return v;
}
} // namespace

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept
{
    GSGlDecodedTest d{};
    d.ate = (test & 0x1ull) != 0ull;
    d.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    d.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    d.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    d.date = ((test >> 14u) & 0x1ull) != 0ull;
    d.datm = ((test >> 15u) & 0x1ull) != 0ull;
    d.zte = ((test >> 16u) & 0x1ull) != 0ull;
    d.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    return d;
}

GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept
{
    GSGlDecodedAlpha d{};
    d.a = static_cast<uint8_t>(alpha & 0x3ull);
    d.b = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    d.c = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    d.d = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    d.fix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    return d;
}

GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept
{
    GSGlDecodedClamp d{};
    d.wms = static_cast<uint8_t>(clamp & 0x3ull);
    d.wmt = static_cast<uint8_t>((clamp >> 2u) & 0x3ull);
    d.minu = static_cast<uint16_t>((clamp >> 4u) & 0x3FFull);
    d.maxu = static_cast<uint16_t>((clamp >> 14u) & 0x3FFull);
    d.minv = static_cast<uint16_t>((clamp >> 24u) & 0x3FFull);
    d.maxv = static_cast<uint16_t>((clamp >> 34u) & 0x3FFull);
    return d;
}

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // PS2 混合公式：Cout = ((A - B) * C) >> 7 + D，其中 0=Cs, 1=Cd, 2=0；C 中 0=As, 1=Ad, 2=FIX
    // 仅放行可与 GL 硬件混合精确等价的组合，其余全部标记 Unsupported 保序回退 CPU
    const float fixNorm = std::clamp(static_cast<float>(alpha.fix) / 128.0f, 0.0f, 1.0f);

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        // (Cs - Cd) * As + Cd
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOneMinusSrcAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cs * As + Cd
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        // (Cs - Cd) * FIX + Cd
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        // Cs * FIX + Cd
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cd - Cs * As
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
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
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

bool GSGlBatchQueue::CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept
{
    if (!active)
    {
        return true;
    }
    if (key != eval.key)
    {
        return false;
    }
    if (vertices.size() + eval.expandedVertCount > maxVertices)
    {
        return false;
    }
    // 第 E.3：FboBlit 硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批；
    // 仅 ImageStore 软路径保留页冲突拆批。
    if (writeMode == GSGlWriteMode::ImageStore && touchedPages.Intersects(eval.targetPages))
    {
        return false;
    }
    return true;
}

void GSGlBatchQueue::Append(const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    for (uint32_t i = 0u; i < eval.expandedVertCount; ++i)
    {
        vertices.push_back(eval.expandedVerts[i]);
    }
    ++primCount;
}

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    // round4 拓扑展开（PS2X_GL_TOPO_EXPAND=0 可回退到只放行 TRIANGLE）：
    // strip/fan/SPRITE 在准入侧展开为 GL_TRIANGLES 顶点流；展开后顶点数受 expandedVerts[6] 上限约束，
    // 超出即保序回退 CPU。GL 侧 cull 已禁用（SetCullDisabled），绕序不影响可见性。
    static const bool topoExpand = []() noexcept
    {
        const char *raw = std::getenv("PS2X_GL_TOPO_EXPAND");
        if (raw != nullptr && (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0))
            return false;
        return true;
    }();

    // 1) 图元类型与顶点数校验
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    const bool isStrip = (st.prim.type == GS_PRIM_TRISTRIP);
    const bool isFan = (st.prim.type == GS_PRIM_TRIFAN);
    if (!isTri && !(topoExpand && (isStrip || isFan || isSprite)))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (isSprite)
    {
        if (batch.vertexCount != 2u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (isStrip || isFan)
    {
        if (batch.vertexCount < 3u || batch.vertexCount > 4u)
        {
            res.rejectReason = GSGlRejectReason::InvalidVertexCount;
            return res;
        }
    }
    else if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }
    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
    // round6 R6-3：与 VS uniform 同口径用精确 float(ofx)*(1/16.0f)，不用 >>4 截断丢低 4 位小数；
    // bbox 转整数像素时下方统一用 floor/ceil 夹紧 scissor。
    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx) * (1.0f / 16.0f);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy) * (1.0f / 16.0f);

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查（未证明安全一律保序回退 CPU）
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    // ATE 仅放行 afail==0（KEEP，等价片元 discard）；FB_ONLY/ZB_ONLY/RGB_ONLY 保序回退
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
    // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
    // round3 Q1：反深度归一化与深度状态绑定完成前，即使开启 enableDepthTest 也绝不放行
    // GEQUAL(2)/GREATER(3)/NEVER(0)，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))。
    if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        // 一期放行 REPEAT(0) / CLAMP(1)，REGION_CLAMP(2) / REGION_REPEAT(3) 保序回退
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = batch.vertexCount;
    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;

    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 展开为三角形顶点（SPRITE 2 顶点 -> 2 三角形 6 顶点；STRIP/FAN 3-4 顶点 -> 1-2 三角形；三角形 -> 3 顶点）
    uint32_t expIdx = 0u;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = tr;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = tl;
        res.expandedVerts[expIdx++] = br;
        res.expandedVerts[expIdx++] = bl;
    }
    else if (isStrip)
    {
        // 交替绕序：(0,1,2)；第二片 (2,1,3)。cull 已禁用，绕序仅作几何衔接。
        const GSVertex &prov = batch.vertices[batch.vertexCount - 1u];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
        if (batch.vertexCount == 4u)
        {
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov);
        }
    }
    else if (isFan)
    {
        // 以 v0 为心：(0,1,2)；第二片 (0,2,3)。
        const GSVertex &prov = batch.vertices[batch.vertexCount - 1u];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
        if (batch.vertexCount == 4u)
        {
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
            res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[3], st, prov);
        }
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[expIdx++] = BuildVertex(batch.vertices[2], st, prov);
    }
    res.expandedVertCount = expIdx;

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

// -----------------------------------------------------------------------------
// GSGlStateTracker（仅参数级去重）
// -----------------------------------------------------------------------------
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendValid_ = false;
    depthDisabledKnown_ = false;
}

void GSGlStateTracker::UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept
{
    if (!programValid_ || program_ != program)
    {
        gl.UseProgram(program);
        program_ = program;
        programValid_ = true;
    }
}

void GSGlStateTracker::BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept
{
    if (!vaoValid_ || vao_ != vao)
    {
        gl.BindVertexArray(vao);
        vao_ = vao;
        vaoValid_ = true;
    }
}

void GSGlStateTracker::BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept
{
    if (!arrayBufValid_ || arrayBuf_ != vbo)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);
        arrayBuf_ = vbo;
        arrayBufValid_ = true;
    }
}

void GSGlStateTracker::SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept
{
    if (!viewportValid_ || vpX_ != x || vpY_ != y || vpW_ != w || vpH_ != h)
    {
        gl.Viewport(x, y, w, h);
        vpX_ = x;
        vpY_ = y;
        vpW_ = w;
        vpH_ = h;
        viewportValid_ = true;
    }
}

void GSGlStateTracker::SetScissor(const GSGlProcs &gl,
                                  bool enable,
                                  GSGlInt x,
                                  GSGlInt y,
                                  GSGlSizei w,
                                  GSGlSizei h) noexcept
{
    if (!scissorValid_ || scissorEnabled_ != enable)
    {
        if (enable)
        {
            gl.Enable(gs_gl_const::kScissorTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kScissorTest);
        }
        scissorEnabled_ = enable;
    }
    if (enable && (!scissorValid_ || scX_ != x || scY_ != y || scW_ != w || scH_ != h))
    {
        gl.Scissor(x, y, w, h);
        scX_ = x;
        scY_ = y;
        scW_ = w;
        scH_ = h;
    }
    scissorValid_ = true;
}

void GSGlStateTracker::SetCullDisabled(const GSGlProcs &gl) noexcept
{
    if (!cullDisabledKnown_)
    {
        gl.Disable(kGlCullFace);
        cullDisabledKnown_ = true;
    }
}

void GSGlStateTracker::SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept
{
    if (!colorMaskValid_ || colorMaskBits_ != maskBits)
    {
        gl.ColorMask((maskBits & 0x01u) ? 1u : 0u,
                     (maskBits & 0x02u) ? 1u : 0u,
                     (maskBits & 0x04u) ? 1u : 0u,
                     (maskBits & 0x08u) ? 1u : 0u);
        colorMaskBits_ = maskBits;
        colorMaskValid_ = true;
    }
}

void GSGlStateTracker::SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept
{
    const bool wantEnable = (blend.kind != GSGlAlphaKind::Disabled && blend.kind != GSGlAlphaKind::Unsupported);
    if (!blendValid_ || blendEnabled_ != wantEnable)
    {
        if (wantEnable)
        {
            gl.Enable(gs_gl_const::kBlend);
        }
        else
        {
            gl.Disable(gs_gl_const::kBlend);
        }
        blendEnabled_ = wantEnable;
    }

    if (wantEnable)
    {
        if (!blendValid_ || eqRgb_ != blend.eqRgb || eqAlpha_ != blend.eqAlpha)
        {
            gl.BlendEquationSeparate(blend.eqRgb, blend.eqAlpha);
            eqRgb_ = blend.eqRgb;
            eqAlpha_ = blend.eqAlpha;
        }
        if (!blendValid_ || srcRgb_ != blend.srcRgb || dstRgb_ != blend.dstRgb ||
            srcAlpha_ != blend.srcAlpha || dstAlpha_ != blend.dstAlpha)
        {
            gl.BlendFuncSeparate(blend.srcRgb, blend.dstRgb, blend.srcAlpha, blend.dstAlpha);
            srcRgb_ = blend.srcRgb;
            dstRgb_ = blend.dstRgb;
            srcAlpha_ = blend.srcAlpha;
            dstAlpha_ = blend.dstAlpha;
        }
        if (!blendValid_ || constAlpha_ != blend.constAlpha)
        {
            gl.BlendColor(0.0f, 0.0f, 0.0f, blend.constAlpha);
            constAlpha_ = blend.constAlpha;
        }
    }
    blendValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    if (!depthDisabledKnown_)
    {
        gl.Disable(gs_gl_const::kDepthTest);
        gl.DepthMask(0u);
        depthDisabledKnown_ = true;
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.cpp -----
#include "gs_gl_ring.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlUnsignedInt = 0x1405u;
constexpr GSGlUint64 kRingFenceTimeoutNs = 500000000ull; // 500ms 围栏等待上限

bool IsPowerOfTwo(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t RoundUpPowerOfTwo(uint32_t v) noexcept
{
    if (v <= 1u)
    {
        return 1u;
    }
    --v;
    v |= v >> 1u;
    v |= v >> 2u;
    v |= v >> 4u;
    v |= v >> 8u;
    v |= v >> 16u;
    return v + 1u;
}

uint32_t AlignUpPow2(uint32_t offset, uint32_t alignPow2) noexcept
{
    return (offset + alignPow2 - 1u) & ~(alignPow2 - 1u);
}
} // namespace

GSGlRingBuffer::~GSGlRingBuffer()
{
    Shutdown();
}

bool GSGlRingBuffer::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }

    device_ = &device;

    // 环容量 clamp 到 [2, 16] MiB 并向上取 2 的幂，保证 4 个逻辑段均为 2 的幂且 16B 对齐
    const uint32_t clampedMiB = std::clamp(config.ringBufferMiB, 2u, 16u);
    const uint32_t pow2MiB = std::min(16u, RoundUpPowerOfTwo(clampedMiB));
    totalBytes_ = pow2MiB * 1024u * 1024u;
    segmentBytes_ = totalBytes_ / kNumSegments;

    for (uint32_t i = 0u; i < kNumSegments; ++i)
    {
        segments_[i].baseOffset = i * segmentBytes_;
        segments_[i].fence = nullptr;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.GenVertexArrays(1, &vao_);
    gl.GenBuffers(1, &ringVbo_);
    gl.GenBuffers(1, &drawSpillVbo_);
    gl.GenBuffers(1, &shuffleSpillVbo_);
    if (vao_ == 0u || ringVbo_ == 0u || drawSpillVbo_ == 0u || shuffleSpillVbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);

    // 模式选择：PersistentCoherent 仅在显式 opt-in 且设备支持 GL_ARB_buffer_storage 时启用；
    // 否则在 GL 3.3+（含 HD4400 GL 4.3）默认走 MapUnsyncFenced（4 段围栏保护），
    // 持久映射失败自动降级至 MapUnsyncFenced。
    bool persistentReady = false;
    if (config.enablePersistentRing &&
        device_->Caps().hasPersistentCoherentMap &&
        gl.BufferStorage != nullptr)
    {
        const GSGlBitfield storageFlags =
            gs_gl_const::kMapWriteBit | gs_gl_const::kMapPersistentBit | gs_gl_const::kMapCoherentBit;
        gl.BufferStorage(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_), nullptr, storageFlags);
        if (!device_->CheckAndHandleContextLoss())
        {
            void *mapped = gl.MapBufferRange(gs_gl_const::kArrayBuffer, 0,
                                             static_cast<GSGlSizeiptr>(totalBytes_), storageFlags);
            if (mapped != nullptr)
            {
                persistentBasePtr_ = static_cast<uint8_t *>(mapped);
                mode_ = GSGlRingMode::PersistentCoherent;
                persistentReady = true;
            }
        }
    }

    if (!persistentReady)
    {
        gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_),
                      nullptr, gs_gl_const::kStreamDraw);
        mode_ = device_->Caps().hasSync ? GSGlRingMode::MapUnsyncFenced : GSGlRingMode::SubDataOrphan;
    }

    gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);

    // 预启用 VAO 顶点属性槽位（共 4 个属性，总 stride = 48B）
    gl.BindVertexArray(vao_);
    gl.EnableVertexAttribArray(0u); // pos (x, y, z, q)
    gl.EnableVertexAttribArray(1u); // uv (s, t)
    gl.EnableVertexAttribArray(2u); // rgba, fogAndFlags (uvec2)
    gl.EnableVertexAttribArray(3u); // uvScale (uvScaleX, uvScaleY)
    gl.BindVertexArray(0u);

    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
    drawSpillCapacity_ = 0u;
    shuffleSpillCapacity_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlRingBuffer::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            for (Segment &seg : segments_)
            {
                if (seg.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(seg.fence);
                    seg.fence = nullptr;
                }
            }
            if (persistentBasePtr_ != nullptr && ringVbo_ != 0u)
            {
                gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
                gl.UnmapBuffer(gs_gl_const::kArrayBuffer);
                gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
                persistentBasePtr_ = nullptr;
            }
            if (shuffleSpillVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &shuffleSpillVbo_);
                shuffleSpillVbo_ = 0u;
            }
            if (drawSpillVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &drawSpillVbo_);
                drawSpillVbo_ = 0u;
            }
            if (ringVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &ringVbo_);
                ringVbo_ = 0u;
            }
            if (vao_ != 0u)
            {
                gl.DeleteVertexArrays(1, &vao_);
                vao_ = 0u;
            }
        }
    }

    persistentBasePtr_ = nullptr;
    totalBytes_ = 0u;
    segmentBytes_ = 0u;
    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    drawSpillCapacity_ = 0u;
    shuffleSpillCapacity_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
    device_ = nullptr;
}

void GSGlRingBuffer::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    for (Segment &seg : segments_)
    {
        if (seg.fence != nullptr)
        {
            WaitSegmentFence(seg);
            gl.DeleteSync(seg.fence);
            seg.fence = nullptr;
        }
    }
    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
}

GSGlRingAllocStatus GSGlRingBuffer::UploadVertices(const GSGlVertex *vertices,
                                                   uint32_t vertexCount,
                                                   uint32_t alignmentBytes,
                                                   GSGlRingSlice &outSlice)
{
    outSlice = GSGlRingSlice{};

    if (device_ == nullptr || !device_->IsReady())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }
    if (vertices == nullptr || vertexCount == 0u)
    {
        return GSGlRingAllocStatus::InvalidRequest;
    }

    // 对齐量必须是 2 的幂且 >= 16B（禁止拿 sizeof(Vertex) 当 alignment）
    const uint32_t safeAlign = (alignmentBytes >= kMinAlignment && IsPowerOfTwo(alignmentBytes))
                                   ? alignmentBytes
                                   : kMinAlignment;

    const uint64_t rawBytes64 = static_cast<uint64_t>(vertexCount) * sizeof(GSGlVertex);
    if (rawBytes64 > segmentBytes_)
    {
        ++stats_.overflowCount;
        return GSGlRingAllocStatus::Overflow;
    }
    const uint32_t byteSize = static_cast<uint32_t>(rawBytes64);

    uint32_t alignedCursor = AlignUpPow2(segmentCursor_, safeAlign);
    if (alignedCursor > segmentBytes_ || (segmentBytes_ - alignedCursor) < byteSize)
    {
        // 当前段剩余空间不足：先为当前段打围栏，再切换到下一段并等待下一段历史围栏完成
        FenceCurrentSegment();
        if (!AdvanceSegmentLocked())
        {
            return GSGlRingAllocStatus::DeviceLost;
        }
        alignedCursor = 0u;
        if (byteSize > segmentBytes_)
        {
            ++stats_.overflowCount;
            return GSGlRingAllocStatus::Overflow;
        }
    }

    const uint32_t ringOffset = segments_[activeSegment_].baseOffset + alignedCursor;
    // 终极越界防御：绝不允许 ringOffset + byteSize 越过 totalBytes_
    if (ringOffset > totalBytes_ || (totalBytes_ - ringOffset) < byteSize)
    {
        ++stats_.overflowCount;
        return GSGlRingAllocStatus::Overflow;
    }

    const GSGlProcs &gl = device_->Procs();
    if (mode_ == GSGlRingMode::PersistentCoherent && persistentBasePtr_ != nullptr)
    {
        std::memcpy(persistentBasePtr_ + ringOffset, vertices, byteSize);
    }
    else if (mode_ == GSGlRingMode::MapUnsyncFenced)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        void *mapped = gl.MapBufferRange(
            gs_gl_const::kArrayBuffer,
            static_cast<GSGlIntptr>(ringOffset),
            static_cast<GSGlSizeiptr>(byteSize),
            gs_gl_const::kMapWriteBit | gs_gl_const::kMapUnsynchronizedBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
            if (device_->CheckAndHandleContextLoss())
            {
                return GSGlRingAllocStatus::DeviceLost;
            }
            // 映射失败退回 SubData 路径而非越界拷贝
            mode_ = GSGlRingMode::SubDataOrphan;
            gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
            gl.BufferSubData(gs_gl_const::kArrayBuffer,
                             static_cast<GSGlIntptr>(ringOffset),
                             static_cast<GSGlSizeiptr>(byteSize),
                             vertices);
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
        }
        else
        {
            std::memcpy(mapped, vertices, byteSize);
            const GSGlBoolean unmapOk = gl.UnmapBuffer(gs_gl_const::kArrayBuffer);
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
            if (unmapOk == 0u)
            {
                device_->MarkDeviceLost("glUnmapBuffer returned GL_FALSE on ring VBO");
                return GSGlRingAllocStatus::DeviceLost;
            }
        }
    }
    else
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        gl.BufferSubData(gs_gl_const::kArrayBuffer,
                         static_cast<GSGlIntptr>(ringOffset),
                         static_cast<GSGlSizeiptr>(byteSize),
                         vertices);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
    }

    segmentCursor_ = alignedCursor + byteSize;
    ++stats_.totalAllocations;
    stats_.totalBytesUploaded += byteSize;

    outSlice.vbo = ringVbo_;
    outSlice.byteOffset = ringOffset;
    outSlice.byteSize = byteSize;
    outSlice.cpuPtr = (persistentBasePtr_ != nullptr) ? (persistentBasePtr_ + ringOffset) : nullptr;
    outSlice.isSpill = false;
    return GSGlRingAllocStatus::Ok;
}

GSGlRingAllocStatus GSGlRingBuffer::UploadSpill(GSGlRingPurpose purpose,
                                                const void *data,
                                                uint32_t byteSize,
                                                GSGlRingSlice &outSlice)
{
    outSlice = GSGlRingSlice{};

    if (device_ == nullptr || !device_->IsReady())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSGlRingAllocStatus::InvalidRequest;
    }

    GSGlUint &targetVbo = (purpose == GSGlRingPurpose::Shuffle) ? shuffleSpillVbo_ : drawSpillVbo_;
    uint32_t &targetCap = (purpose == GSGlRingPurpose::Shuffle) ? shuffleSpillCapacity_ : drawSpillCapacity_;

    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kArrayBuffer, targetVbo);
    // 溢出通道按需扩容或整块 orphan，绝不回绕覆盖主环在途数据
    const uint32_t allocBytes = AlignUpPow2(std::max(byteSize, 65536u), 4096u);
    if (allocBytes > targetCap)
    {
        targetCap = allocBytes;
    }
    gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(targetCap), nullptr, gs_gl_const::kStreamDraw);
    gl.BufferSubData(gs_gl_const::kArrayBuffer, 0, static_cast<GSGlSizeiptr>(byteSize), data);
    gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);

    if (device_->CheckAndHandleContextLoss())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }

    ++stats_.spillUploads;
    stats_.totalBytesUploaded += byteSize;

    outSlice.vbo = targetVbo;
    outSlice.byteOffset = 0u;
    outSlice.byteSize = byteSize;
    outSlice.cpuPtr = nullptr;
    outSlice.isSpill = true;
    return GSGlRingAllocStatus::Ok;
}

void GSGlRingBuffer::FenceCurrentSegment() noexcept
{
    if (device_ == nullptr || !device_->IsReady() || !device_->Caps().hasSync)
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    Segment &seg = segments_[activeSegment_];
    if (seg.fence != nullptr)
    {
        gl.DeleteSync(seg.fence);
        seg.fence = nullptr;
    }
    seg.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
}

void GSGlRingBuffer::BindForVertexDraw(GSGlUint vbo, uint32_t baseByteOffset) noexcept
{
    if (device_ == nullptr || !device_->IsReady() || vbo == 0u)
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    gl.BindVertexArray(vao_);
    // 参数级去重：仅当 VBO 与基址偏移均未变时跳过重复属性指针设置
    if (lastBoundVbo_ != vbo || lastBoundBaseOffset_ != baseByteOffset)
    {
        SetupVaoAttribLayout(vbo, baseByteOffset);
        lastBoundVbo_ = vbo;
        lastBoundBaseOffset_ = baseByteOffset;
    }
}

bool GSGlRingBuffer::AdvanceSegmentLocked() noexcept
{
    activeSegment_ = (activeSegment_ + 1u) % kNumSegments;
    segmentCursor_ = 0u;
    ++stats_.segmentWraps;

    Segment &nextSeg = segments_[activeSegment_];
    if (nextSeg.fence != nullptr)
    {
        if (!WaitSegmentFence(nextSeg))
        {
            return false;
        }
        const GSGlProcs &gl = device_->Procs();
        gl.DeleteSync(nextSeg.fence);
        nextSeg.fence = nullptr;
    }
    else if (mode_ == GSGlRingMode::SubDataOrphan && activeSegment_ == 0u)
    {
        // 无 sync 的最保守降级路径：回绕到段 0 时执行一次整块 orphan
        const GSGlProcs &gl = device_->Procs();
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_),
                      nullptr, gs_gl_const::kStreamDraw);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
    }

    return !device_->CheckAndHandleContextLoss();
}

bool GSGlRingBuffer::WaitSegmentFence(Segment &seg) noexcept
{
    if (seg.fence == nullptr || device_ == nullptr || !device_->IsReady())
    {
        return true;
    }
    const GSGlProcs &gl = device_->Procs();
    GSGlEnum res = gl.ClientWaitSync(seg.fence, 0u, 0ull);
    if (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied)
    {
        return true;
    }
    ++stats_.fenceWaits;
    res = gl.ClientWaitSync(seg.fence, gs_gl_const::kSyncFlushCommandsBit, kRingFenceTimeoutNs);
    if (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied)
    {
        return true;
    }
    device_->MarkDeviceLost("ring segment fence wait failed or timed out");
    return false;
}

void GSGlRingBuffer::SetupVaoAttribLayout(GSGlUint vbo, uint32_t baseByteOffset) noexcept
{
    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);

    constexpr GSGlSizei kStride = static_cast<GSGlSizei>(sizeof(GSGlVertex));
    gl.VertexAttribPointer(0u, 4, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, x))));
    gl.VertexAttribPointer(1u, 2, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, s))));
    gl.VertexAttribIPointer(2u, 2, kGlUnsignedInt, kStride,
                            reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, rgba))));
    gl.VertexAttribPointer(3u, 2, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, uvScaleX))));
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp -----
#include "gs_gl_shaders.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace
{
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

// -----------------------------------------------------------------------------
// 内嵌顶点着色器（GLSL 430 / 330 共用主体，由前缀决定 #version）
// 约定：
// 1) FBO 坐标系不翻转 Y，行 0 直接对应 PS2 顶行，避免 ReadPixels 逐行翻转开销。
// 2) 透视校正（FST=0）：令 wClip = 1 / q，gl_Position = vec4(ndc * wClip, wClip)，
//    平滑插值 v_uv = s/q, t/q 时由硬件自动还原 (sum(lambda*s) / sum(lambda*q))，
//    彻底避免丢弃 invW(Q) 导致的透视畸变。
// 3) 深度插值采用 double-single 拆分为 (zHi, zLo) 适配无 fp64 的 Gen7.5 管线（对照 R2-75），
//    禁止在 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
// -----------------------------------------------------------------------------
const char *kVertexShaderBody = R"GLSL(
layout(location = 0) in vec4 a_pos;      // x, y, z, q
layout(location = 1) in vec2 a_st;       // s, t (FST=0) 或 pixel u, v (FST=1)
layout(location = 2) in uvec2 a_colFog;  // x=packed RGBA8, y=fog(0..255)
layout(location = 3) in vec2 a_uvScale;  // textureWidth, textureHeight

uniform vec2 u_rtSize;
uniform vec2 u_xyOffset;
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind, w=filterLinear
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

out vec2 v_uv;
out vec4 v_color;
out float v_fog;
out vec2 v_zDS; // double-single: x=high, y=low

void main()
{
    vec2 pxPos = a_pos.xy - u_xyOffset;
    vec2 safeRt = max(u_rtSize, vec2(1.0, 1.0));
    vec2 ndcXY = (pxPos / safeRt) * 2.0 - 1.0;

    // Double-single 拆分深度，保留高位与低位残差
    float zHi = floor(a_pos.z * (1.0 / 256.0)) * 256.0;
    float zLo = a_pos.z - zHi;
    v_zDS = vec2(zHi, zLo);

    float zNorm = clamp((zHi + zLo) * u_fogAndZ.w, 0.0, 1.0);
    float ndcZ = zNorm * 2.0 - 1.0;

    float wClip = 1.0;
    if (u_texFlags.x == 0u)
    {
        // FST=0: STQ 透视校正
        float qVal = a_pos.w;
        if (abs(qVal) > 1.0e-6)
        {
            wClip = 1.0 / qVal;
            v_uv = a_st / qVal;
        }
        else
        {
            wClip = 1.0;
            v_uv = a_st;
        }
    }
    else
    {
        // FST=1: 像素 UV 坐标归一化到 [0, 1]
        vec2 safeTex = max(a_uvScale, vec2(1.0, 1.0));
        v_uv = a_st / safeTex;
    }

    gl_Position = vec4(ndcXY * wClip, ndcZ * wClip, wClip);

    uint cPacked = a_colFog.x;
    v_color = vec4(
        float(cPacked & 0xFFu),
        float((cPacked >> 8u) & 0xFFu),
        float((cPacked >> 16u) & 0xFFu),
        float((cPacked >> 24u) & 0xFFu)
    ) * (1.0 / 255.0);

    v_fog = float(a_colFog.y & 0xFFu) * (1.0 / 255.0);
}
)GLSL";

// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数（避免使用 linear/pass/sample/filter 等保留字）
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScale2x
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

uniform sampler2D u_tex0;
uniform sampler2D u_clutTex;

in vec2 v_uv;
in vec4 v_color;
in float v_fog;
in vec2 v_zDS;

vec2 ApplyWrapMode(vec2 uvCoord, uint wmsMode, uint wmtMode)
{
    float uWrapped = (wmsMode == 0u) ? fract(uvCoord.x) : clamp(uvCoord.x, 0.0, 1.0);
    float vWrapped = (wmtMode == 0u) ? fract(uvCoord.y) : clamp(uvCoord.y, 0.0, 1.0);
    return vec2(uWrapped, vWrapped);
}

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int clutIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));

    if (u_texFlags.z == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0));
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1));
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1));
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2) / Reinterpret(3)
    if (u_texFlags.w == 0u)
    {
        ivec2 nearestCoord = clamp(ivec2(floor(wrappedUv * vec2(texDim))), ivec2(0, 0), texDim - ivec2(1, 1));
        return texelFetch(u_tex0, nearestCoord, 0);
    }
    return texture(u_tex0, wrappedUv);
}

vec4 ApplyTextureFunction(vec4 vertCol, vec4 texCol)
{
    uint tfxMode = u_texFunc.x;
    uint tccMode = u_texFunc.y;
    vec3 outRgb = vertCol.rgb;
    float outA = vertCol.a;

    if (tfxMode == 0u)
    {
        // MODULATE (PS2 2x 调制: 0x80 == 1.0)
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        // DECAL
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        // HIGHLIGHT
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        // HIGHLIGHT2
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    return vec4(outRgb, clamp(outA, 0.0, 1.0));
}

bool EvaluateAlphaTest(float alphaNorm)
{
    if (u_alphaTest.x == 0u)
    {
        return true;
    }
    uint aByte = uint(clamp(floor(alphaNorm * 255.0 + 0.5), 0.0, 255.0));
    uint atstMode = u_alphaTest.y;
    uint arefVal = u_alphaTest.z;

    if (atstMode == 0u) return false;
    if (atstMode == 1u) return true;
    if (atstMode == 2u) return aByte < arefVal;
    if (atstMode == 3u) return aByte <= arefVal;
    if (atstMode == 4u) return aByte == arefVal;
    if (atstMode == 5u) return aByte >= arefVal;
    if (atstMode == 6u) return aByte > arefVal;
    return aByte != arefVal;
}

vec4 ShadeGsFragment(out bool shouldDiscard)
{
    shouldDiscard = false;
    vec4 shaded = v_color;

    if (u_texFlags.y != 0u)
    {
        vec4 texCol = SampleGsTexture(v_uv);
        shaded = ApplyTextureFunction(v_color, texCol);
    }

    if (u_miscFlags.x != 0u)
    {
        // FOG: mix(fogColor, rgb, fogFactor)
        shaded.rgb = mix(u_fogAndZ.xyz, shaded.rgb, v_fog);
    }

    if (u_miscFlags.y != 0u)
    {
        shaded.rgb = clamp(shaded.rgb, 0.0, 1.0);
    }
    else
    {
        shaded.rgb = fract(shaded.rgb);
    }

    bool alphaOk = EvaluateAlphaTest(shaded.a);
    if (!alphaOk)
    {
        // AFAIL=0 (KEEP): 丢弃片元；ATE=1, ATST=0, AFAIL=1 (FB_ONLY) 由宿主设深度写掩码 ZERO 并放行颜色
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }

    if (u_miscFlags.w != 0u)
    {
        // 对齐 PS2 0x80==1.0 混合倍率到 GL GL_SRC_ALPHA (0xFF==1.0)
        shaded.a = clamp(shaded.a * (255.0 / 128.0), 0.0, 1.0);
    }
    return shaded;
}
)GLSL";

// -----------------------------------------------------------------------------
// FBO+blit 路径片元着色器主体（GLSL 430 / 330 均有效）
// -----------------------------------------------------------------------------
const char *kFragmentFboMain = R"GLSL(
layout(location = 0) out vec4 o_color;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    o_color = outCol;
}
)GLSL";

// -----------------------------------------------------------------------------
// ImageStore 路径片元着色器主体（仅 GLSL 430 + imageLoadStore 启用，默认 OFF）
// -----------------------------------------------------------------------------
const char *kFragmentImage43Main = R"GLSL(
layout(binding = 0, r32ui) uniform writeonly uimageBuffer u_vramImg;
uniform uvec4 u_frameInfo; // x=fbpBlocks, y=fbwUnits, z=fpsm, w=0

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }

    uint px = uint(max(floor(gl_FragCoord.x), 0.0));
    uint py = uint(max(floor(gl_FragCoord.y), 0.0));
    uint stridePx = max(u_frameInfo.y, 1u) * 64u;
    uint baseWords = (u_frameInfo.x * 64u) & 0xFFFFFu;
    uint wordIdx = (baseWords + py * stridePx + px) & 0xFFFFFu;

    uint r8 = uint(clamp(floor(outCol.r * 255.0 + 0.5), 0.0, 255.0));
    uint g8 = uint(clamp(floor(outCol.g * 255.0 + 0.5), 0.0, 255.0));
    uint b8 = uint(clamp(floor(outCol.b * 255.0 + 0.5), 0.0, 255.0));
    uint a8 = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    uint packed = r8 | (g8 << 8u) | (b8 << 16u) | (a8 << 24u);

    imageStore(u_vramImg, int(wordIdx), uvec4(packed, 0u, 0u, 0u));
}
)GLSL";
} // namespace

GSGlShaders::~GSGlShaders()
{
    Shutdown();
}

bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=shaders
    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用时由上层回退安全路径）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);

    // round3 Q2(c)：GLSL 分级 —— 支持 430 时默认走 430，否则降级 330；env PS2X_GL_FORCE_GLSL330=1
    // 可强制压回 330 core（kill-switch，便于在 430 编译/驱动异常时回退）。
    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    {
        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
        if (force330 != nullptr &&
            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
        {
            usesGlsl430_ = false;
        }
    }
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
        fsFboSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u)
        {
            gl.DeleteShader(vs);
        }
        if (fsFbo != 0u)
        {
            gl.DeleteShader(fsFbo);
        }
        Shutdown();
        return false;
    }

    fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram");
    gl.DeleteShader(fsFbo);
    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    // 绑定固定采样器单元：u_tex0 -> t0, u_clutTex -> t1
    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    // 可选 ImageStore 路径（仅 GLSL 430 + imageLoadStore 且显式请求 Image43 时编译）
    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
    {
        std::string fsImgSrc;
        if (config.shaderOverrideDir.empty() ||
            !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
        {
            fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
        }

        const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
        if (fsImg != 0u)
        {
            imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
            gl.DeleteShader(fsImg);
            if (imageProgram_ != 0u)
            {
                QueryUniformLocs(imageProgram_, imageLocs_);
                gl.UseProgram(imageProgram_);
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}

GSGlUint GSGlShaders::ProgramForMode(GSGlWriteMode mode) const noexcept
{
    if (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u)
    {
        return imageProgram_;
    }
    return fboProgram_;
}

bool GSGlShaders::BindAndApplyUniforms(GSGlStateTracker &tracker,
                                       GSGlWriteMode mode,
                                       const GSGlBatchUniformParams &p) noexcept
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const bool useImage = (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u);
    const GSGlUint prog = useImage ? imageProgram_ : fboProgram_;
    const GSGlUniformLocs &loc = useImage ? imageLocs_ : fboLocs_;
    if (prog == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    tracker.UseProgram(gl, prog);

    const bool forceAll = (!uniformShadowValid_ || lastUniformProgram_ != prog);
    const GSGlBatchUniformParams &s = uniformShadow_;

    if (loc.uRtSize >= 0 && (forceAll || s.rtWidth != p.rtWidth || s.rtHeight != p.rtHeight))
    {
        gl.Uniform2f(loc.uRtSize, p.rtWidth, p.rtHeight);
    }
    if (loc.uXyOffset >= 0 && (forceAll || s.xyOffsetX != p.xyOffsetX || s.xyOffsetY != p.xyOffsetY))
    {
        gl.Uniform2f(loc.uXyOffset, p.xyOffsetX, p.xyOffsetY);
    }
    if (loc.uTexFlags >= 0 &&
        (forceAll || s.fst != p.fst || s.tme != p.tme || s.texPathKind != p.texPathKind || s.filterLinear != p.filterLinear))
    {
        gl.Uniform4ui(loc.uTexFlags, p.fst, p.tme, p.texPathKind, p.filterLinear);
    }
    if (loc.uTexFunc >= 0 &&
        (forceAll || s.tfx != p.tfx || s.tcc != p.tcc || s.wms != p.wms || s.wmt != p.wmt))
    {
        gl.Uniform4ui(loc.uTexFunc, p.tfx, p.tcc, p.wms, p.wmt);
    }
    if (loc.uAlphaTest >= 0 &&
        (forceAll || s.ate != p.ate || s.atst != p.atst || s.aref != p.aref || s.afail != p.afail))
    {
        gl.Uniform4ui(loc.uAlphaTest, p.ate, p.atst, p.aref, p.afail);
    }
    if (loc.uMiscFlags >= 0 &&
        (forceAll || s.fge != p.fge || s.colclamp != p.colclamp ||
         s.enableDepth != p.enableDepth || s.alphaScale2x != p.alphaScale2x))
    {
        gl.Uniform4ui(loc.uMiscFlags, p.fge, p.colclamp, p.enableDepth, p.alphaScale2x);
    }
    if (loc.uFogAndZ >= 0 &&
        (forceAll || s.fogR != p.fogR || s.fogG != p.fogG || s.fogB != p.fogB || s.zScale != p.zScale))
    {
        gl.Uniform4f(loc.uFogAndZ, p.fogR, p.fogG, p.fogB, p.zScale);
    }
    if (useImage && loc.uFrameInfo >= 0 &&
        (forceAll || s.fbpBlocks != p.fbpBlocks || s.fbwUnits != p.fbwUnits || s.fpsm != p.fpsm))
    {
        gl.Uniform4ui(loc.uFrameInfo, p.fbpBlocks, p.fbwUnits, p.fpsm, 0u);
    }

    lastUniformProgram_ = prog;
    uniformShadow_ = p;
    uniformShadowValid_ = true;
    return true;
}

void GSGlShaders::InvalidateUniformCache() noexcept
{
    lastUniformProgram_ = 0u;
    uniformShadowValid_ = false;
    uniformShadow_ = GSGlBatchUniformParams{};
}

GSGlUint GSGlShaders::CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint shader = gl.CreateShader(stage);
    if (shader == 0u)
    {
        return 0u;
    }

    const GSGlChar *srcPtr = source.c_str();
    const GSGlInt srcLen = static_cast<GSGlInt>(source.size());
    gl.ShaderSource(shader, 1, &srcPtr, &srcLen);
    gl.CompileShader(shader);

    GSGlInt compiled = 0;
    gl.GetShaderiv(shader, gs_gl_const::kCompileStatus, &compiled);
    if (compiled == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetShaderiv(shader, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetShaderInfoLog(shader, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Shader compile failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteShader(shader);
        return 0u;
    }
    return shader;
}

GSGlUint GSGlShaders::LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint prog = gl.CreateProgram();
    if (prog == 0u)
    {
        return 0u;
    }

    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);

    GSGlInt linked = 0;
    gl.GetProgramiv(prog, gs_gl_const::kLinkStatus, &linked);
    if (linked == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetProgramiv(prog, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetProgramInfoLog(prog, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Program link failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void GSGlShaders::QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    outLocs.uRtSize = gl.GetUniformLocation(program, "u_rtSize");
    outLocs.uXyOffset = gl.GetUniformLocation(program, "u_xyOffset");
    outLocs.uTexFlags = gl.GetUniformLocation(program, "u_texFlags");
    outLocs.uTexFunc = gl.GetUniformLocation(program, "u_texFunc");
    outLocs.uAlphaTest = gl.GetUniformLocation(program, "u_alphaTest");
    outLocs.uMiscFlags = gl.GetUniformLocation(program, "u_miscFlags");
    outLocs.uFogAndZ = gl.GetUniformLocation(program, "u_fogAndZ");
    outLocs.uFrameInfo = gl.GetUniformLocation(program, "u_frameInfo");
    outLocs.uTex0 = gl.GetUniformLocation(program, "u_tex0");
    outLocs.uClutTex = gl.GetUniformLocation(program, "u_clutTex");
}

bool GSGlShaders::LoadOptionalOverrideFile(const std::string &dir,
                                           const char *filename,
                                           std::string &outText) const
{
    const std::string fullPath = dir + "/" + filename;
    std::ifstream ifs(fullPath, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return !outText.empty();
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp -----
#include "gs_gl_vram.h"

#include <algorithm>
#include <cstring>
#include "runtime/gs/ps2_gs_memory.h"

namespace
{
constexpr GSGlEnum kGlRed = 0x1903u;
constexpr GSGlEnum kGlR8 = 0x8229u;
constexpr GSGlEnum kGlDepthComponent = 0x1902u;
constexpr GSGlEnum kGlDepthComponent32F = 0x8CACu;
constexpr GSGlEnum kGlDepthAttachment = 0x8D00u;
constexpr GSGlEnum kGlTextureMinFilter = 0x2801u;
constexpr GSGlEnum kGlTextureMagFilter = 0x2800u;
constexpr GSGlEnum kGlTextureWrapS = 0x2802u;
constexpr GSGlEnum kGlTextureWrapT = 0x2803u;
constexpr GSGlInt kGlNearest = 0x2600;
constexpr GSGlInt kGlLinear = 0x2601;
constexpr GSGlInt kGlClampToEdge = 0x812F;
constexpr GSGlEnum kGlUnpackAlignment = 0x0CF5u;
constexpr GSGlEnum kGlPackAlignment = 0x0D05u;
constexpr GSGlEnum kGlWriteOnly = 0x88B9u;
constexpr GSGlEnum kGlTexture1 = 0x84C1u;
constexpr GSGlEnum kGlTexture2 = 0x84C2u;
constexpr GSGlUint64 kSyncWaitTimeoutNs = 500000000ull; // 500ms 防永久挂死上限

bool IsPalettedPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

uint32_t ClampedTexDim(uint8_t shift) noexcept
{
    const uint32_t s = std::min<uint32_t>(shift, 10u);
    return 1u << s;
}

uint32_t AlignUp(uint32_t v, uint32_t align) noexcept
{
    return (v + align - 1u) & ~(align - 1u);
}

// 16-bit PS2 RGBA5551 -> RGBA8888（依据 GSTexaReg ta0/ta1/aem 计算 Alpha）
void ExpandCt16ToRgba8(uint16_t raw, const GSTexaReg &texa, uint8_t out[4]) noexcept
{
    const uint8_t r = static_cast<uint8_t>((raw & 0x1Fu) << 3u);
    const uint8_t g = static_cast<uint8_t>(((raw >> 5u) & 0x1Fu) << 3u);
    const uint8_t b = static_cast<uint8_t>(((raw >> 10u) & 0x1Fu) << 3u);
    const bool aBit = ((raw >> 15u) & 0x1u) != 0u;

    uint8_t a = aBit ? texa.ta1 : texa.ta0;
    if (texa.aem && r == 0u && g == 0u && b == 0u)
    {
        a = 0u;
    }

    out[0] = r;
    out[1] = g;
    out[2] = b;
    out[3] = a;
}

uint16_t PackRgba8ToCt16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    const uint16_t r5 = static_cast<uint16_t>((r >> 3u) & 0x1Fu);
    const uint16_t g5 = static_cast<uint16_t>((g >> 3u) & 0x1Fu);
    const uint16_t b5 = static_cast<uint16_t>((b >> 3u) & 0x1Fu);
    const uint16_t a1 = (a >= 0x80u) ? 1u : 0u;
    return static_cast<uint16_t>(r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u));
}

// 基础块线性字节偏移（注意：完整 PS2 块内列/像素 swizzle LUT 需与仓库 GSCpuBackend 逐位核对，见风险节）
uint32_t LinearWordAddr32(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearWordAddr16(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    const uint32_t byteOff = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
    return byteOff;
}

uint32_t LinearByteAddr8(uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
{
    const uint32_t stridePx = std::max(1u, bwUnits) * 64u;
    const uint32_t baseBytes = (baseBlocks * 256u) & (kGsVramSizeBytes - 1u);
    return (baseBytes + y * stridePx + x) & (kGsVramSizeBytes - 1u);
}
} // namespace

GSGlVram::~GSGlVram()
{
    Shutdown();
}

bool GSGlVram::Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize)
{
    Shutdown();

    if (!device.IsReady() || hostVram == nullptr || vramSize < kGsVramSizeBytes)
    {
        return false;
    }

    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = kGsVramSizeBytes;
    enablePboReadback_ = config.enablePboReadback;

    // 写回路径分级：ImageStore 仅在显式请求 Image43 且设备支持 GL 4.2+ imageLoadStore 时启用
    if (config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
    {
        writeMode_ = GSGlWriteMode::ImageStore;
    }
    else
    {
        writeMode_ = GSGlWriteMode::FboBlit;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 1) 创建 4 MiB VRAM GL_TEXTURE_BUFFER（GL_R32UI）
    gl.GenBuffers(1, &vramBuf_);
    gl.GenTextures(1, &vramTbo_);
    if (vramBuf_ == 0u || vramTbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);
    gl.BufferData(gs_gl_const::kTextureBuffer, static_cast<GSGlSizeiptr>(vramSize_), hostVram_, gs_gl_const::kDynamicDraw);
    gl.BindTexture(gs_gl_const::kTextureBuffer, vramTbo_);
    gl.TexBuffer(gs_gl_const::kTextureBuffer, gs_gl_const::kR32Ui, vramBuf_);
    gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);

    // 2) 创建 256x1 RGBA8 CLUT 纹理槽
    gl.GenTextures(1, &clutTex_);
    if (clutTex_ == 0u)
    {
        Shutdown();
        return false;
    }
    clutShadow_.fill(0u);
    gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  256, 1, 0, gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    // 3) 创建同步 staging PBO 与双 PBO 异步 Present 槽
    gl.GenBuffers(1, &stagingReadbackPbo_);
    for (PresentPboSlot &slot : presentPbos_)
    {
        gl.GenBuffers(1, &slot.pbo);
        slot.capacityBytes = 0u;
        slot.width = 0u;
        slot.height = 0u;
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    clutDirty_ = true;
    clutEpoch_ = 1u;
    hostWriteEpoch_ = 1u;
    presentWriteSlot_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlVram::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            UnbindTextureAndImageSlots();

            for (auto &kv : rtCache_)
            {
                DestroyRenderTarget(kv.second);
            }
            for (auto &kv : directTexCache_)
            {
                if (kv.second.tex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.tex);
                }
            }
            for (auto &kv : paletteTexCache_)
            {
                if (kv.second.indexTex != 0u)
                {
                    gl.DeleteTextures(1, &kv.second.indexTex);
                }
            }
            for (PresentPboSlot &slot : presentPbos_)
            {
                if (slot.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(slot.fence);
                    slot.fence = nullptr;
                }
                if (slot.pbo != 0u)
                {
                    gl.DeleteBuffers(1, &slot.pbo);
                    slot.pbo = 0u;
                }
                slot.inFlight = false;
                slot.capacityBytes = 0u;
            }
            if (stagingReadbackPbo_ != 0u)
            {
                gl.DeleteBuffers(1, &stagingReadbackPbo_);
                stagingReadbackPbo_ = 0u;
            }
            if (clutTex_ != 0u)
            {
                gl.DeleteTextures(1, &clutTex_);
                clutTex_ = 0u;
            }
            if (vramTbo_ != 0u)
            {
                gl.DeleteTextures(1, &vramTbo_);
                vramTbo_ = 0u;
            }
            if (vramBuf_ != 0u)
            {
                gl.DeleteBuffers(1, &vramBuf_);
                vramBuf_ = 0u;
            }
        }
    }

    rtCache_.clear();
    directTexCache_.clear();
    paletteTexCache_.clear();
    hostNewer_.Clear();
    gpuNewer_.Clear();
    device_ = nullptr;
    hostVram_ = nullptr;
    vramSize_ = 0u;
    stagingReadbackCapacity_ = 0u;
}

void GSGlVram::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();

    for (auto &kv : rtCache_)
    {
        DestroyRenderTarget(kv.second);
    }
    rtCache_.clear();

    for (PresentPboSlot &slot : presentPbos_)
    {
        if (slot.fence != nullptr)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        slot.inFlight = false;
        slot.width = 0u;
        slot.height = 0u;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    ++clutEpoch_;
    clutDirty_ = true;
    presentWriteSlot_ = 0u;
}

void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
}

void GSGlVram::MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (x1 <= x0 || y1 <= y0)
    {
        return;
    }
    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    const GSGlPageSet rectPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm, cx0, cy0, cx1, cy1);
    if (!rt.rtDirtyPages.Any())
    {
        rt.dirtyMinX = cx0;
        rt.dirtyMinY = cy0;
        rt.dirtyMaxX = cx1;
        rt.dirtyMaxY = cy1;
    }
    else
    {
        rt.dirtyMinX = std::min(rt.dirtyMinX, cx0);
        rt.dirtyMinY = std::min(rt.dirtyMinY, cy0);
        rt.dirtyMaxX = std::max(rt.dirtyMaxX, cx1);
        rt.dirtyMaxY = std::max(rt.dirtyMaxY, cy1);
    }

    rt.rtDirtyPages.UnionWith(rectPages);
    gpuNewer_.UnionWith(rectPages);
    hostNewer_.Subtract(rectPages);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 epoch，强迫下次纹理采样重新检查 RT 写后读与直接/调色板缓存有效性
    ++hostWriteEpoch_;
}

void GSGlVram::UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256)
{
    (void)texclut;
    activeClutSlot_ = tex0.csa;
    if (rgba256 != nullptr)
    {
        std::memcpy(clutShadow_.data(), rgba256, clutShadow_.size() * sizeof(uint32_t));
    }
    clutDirty_ = true;
    ++clutEpoch_;
}

GSGlRenderTarget *GSGlVram::AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return nullptr;
    }

    const uint32_t rtWidth = std::max(64u, std::max(1u, frame.fbw) * 64u);
    const uint32_t rtHeight = std::clamp(AlignUp(std::max(256u, minHeight), 32u), 256u, 1024u);
    const GSGlRtKey key{frame.fbp, std::max(1u, frame.fbw), frame.psm};

    auto it = rtCache_.find(key);
    if (it != rtCache_.end())
    {
        GSGlRenderTarget &existing = it->second;
        existing.lastUsedTick = ++useTick_;
        if (existing.height >= rtHeight)
        {
            return &existing;
        }
        // 高度扩容前先将已有脏页同步回 host，避免丢失内容
        ResolveRenderTargetToHost(existing);
        DestroyRenderTarget(existing);
        rtCache_.erase(it);
    }

    EvictOldestRenderTargetIfNeeded();

    const GSGlProcs &gl = device_->Procs();
    GSGlRenderTarget rt{};
    rt.key = key;
    rt.width = rtWidth;
    rt.height = rtHeight;
    rt.lastUsedTick = ++useTick_;

    gl.GenFramebuffers(1, &rt.fbo);
    gl.GenTextures(1, &rt.colorTex);
    if (rt.fbo == 0u || rt.colorTex == 0u)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, gs_gl_const::kColorAttachment0,
                            gs_gl_const::kTexture2D, rt.colorTex, 0);
    const GSGlEnum status = gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer);
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);

    if (status != gs_gl_const::kFramebufferComplete)
    {
        DestroyRenderTarget(rt);
        return nullptr;
    }

    auto [insertedIt, ok] = rtCache_.emplace(key, rt);
    return ok ? &insertedIt->second : nullptr;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 ZBP：直接重新 FramebufferTexture2D，零新分配
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 空闲槽分配新深度纹理
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度纹理：复用最久未用槽并累加复用计数（对照 R2-17）
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

bool GSGlVram::BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    // 禁止同一资源同时绑 SRV 与 UAV/RTV：先解绑纹理与 image 槽
    UnbindTextureAndImageSlots();

    SyncHostDirtyToRenderTarget(rt);

    gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
    if (optionalZbuf != nullptr)
    {
        if (!AttachDepthForZbp(rt, optionalZbuf->zbp, optionalZbuf->psm))
        {
            return false;
        }
    }
    else if (rt.activeDepthSlot != 0xFFFFFFFFu)
    {
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
        rt.activeDepthSlot = 0xFFFFFFFFu;
    }

    return gl.CheckFramebufferStatus(gs_gl_const::kFramebuffer) == gs_gl_const::kFramebufferComplete;
}

bool GSGlVram::ResolveAndBindTexture(const GSTex0Reg &tex0,
                                     const GSTexaReg &texa,
                                     bool linearFilter,
                                     const GSGlRenderTarget *currentlyBoundDrawRt,
                                     GSGlResolvedTexture &outResolved)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t texW = ClampedTexDim(tex0.tw);
    const uint32_t texH = ClampedTexDim(tex0.th);
    const GSGlPageSet texPages = ComputeGsPagesForRect(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw),
                                                       tex0.psm, 0u, 0u, texW, texH);

    outResolved = GSGlResolvedTexture{};
    outResolved.clutEpoch = clutEpoch_;
    outResolved.clutSlot = activeClutSlot_;
    outResolved.width = texW;
    outResolved.height = texH;

    // 路径 3 & 4：检查是否命中活跃 RT 的脏页（同格式为渲染目标采样，跨格式为重解释）
    GSGlRenderTarget *overlappingRt = nullptr;
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(texPages))
        {
            overlappingRt = &kv.second;
            break;
        }
    }

    if (overlappingRt != nullptr)
    {
        const bool exactRtMatch = (tex0.tbp0 == overlappingRt->key.fbp * 32u) &&
                                  (tex0.psm == overlappingRt->key.psm) &&
                                  (std::max<uint32_t>(1u, tex0.tbw) == overlappingRt->key.fbw);
        if (exactRtMatch)
        {
            // 路径 3：直接采样 RT 纹理；若正在写入同一 RT，有 TextureBarrier 则插屏障，否则 blit 到隔离副本
            GSGlUint sampleTex = overlappingRt->colorTex;
            if (overlappingRt == currentlyBoundDrawRt)
            {
                if (device_->Caps().hasTextureBarrier && gl.TextureBarrier != nullptr)
                {
                    gl.TextureBarrier();
                    outResolved.needsTextureBarrier = true;
                }
                else
                {
                    if (overlappingRt->selfSampleCopyTex == 0u)
                    {
                        gl.GenTextures(1, &overlappingRt->selfSampleCopyTex);
                        gl.BindTexture(gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
                        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
                        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                                      static_cast<GSGlSizei>(overlappingRt->width),
                                      static_cast<GSGlSizei>(overlappingRt->height), 0,
                                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
                    }
                    GSGlUint copyFbo = 0u;
                    gl.GenFramebuffers(1, &copyFbo);
                    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, overlappingRt->fbo);
                    gl.BindFramebuffer(gs_gl_const::kDrawFramebuffer, copyFbo);
                    gl.FramebufferTexture2D(gs_gl_const::kDrawFramebuffer, gs_gl_const::kColorAttachment0,
                                            gs_gl_const::kTexture2D, overlappingRt->selfSampleCopyTex, 0);
                    gl.BlitFramebuffer(0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       0, 0, static_cast<GSGlInt>(overlappingRt->width),
                                       static_cast<GSGlInt>(overlappingRt->height),
                                       gs_gl_const::kColorBufferBit, kGlNearest);
                    gl.BindFramebuffer(gs_gl_const::kFramebuffer, currentlyBoundDrawRt->fbo);
                    gl.DeleteFramebuffers(1, &copyFbo);
                    sampleTex = overlappingRt->selfSampleCopyTex;
                }
            }

            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, sampleTex);
            const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);

            outResolved.pathKind = GSGlTexPathKind::RenderTargetSample;
            outResolved.unit0Tex = sampleTex;
            ++stats_.rtSampleBinds;
            return true;
        }

        // 路径 4：重解释（地址映射 + 位重组）——先经 fence 将重叠 RT 脏页 resolve 回 hostVram_
        ResolveRenderTargetToHost(*overlappingRt);
        ++stats_.reinterpretResolves;
        outResolved.pathKind = GSGlTexPathKind::Reinterpret;
    }

    // 路径 2：调色板纹理（索引存 R8，CLUT 存 256x1 RGBA8 挂 t1；CLUT 变化不重解码 R8）
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const bool needUpload = (entry.indexTex == 0u) ||
                                (entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages));
        if (entry.indexTex == 0u)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
        }

        if (needUpload)
        {
            DecodePalettedRectToR8(tex0, texW, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = hostWriteEpoch_;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else
        {
            gl.ActiveTexture(gs_gl_const::kTexture0);
            gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);
        }

        // 同步 CLUT 纹理槽到 t1
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1：直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const bool needUpload = (entry.tex == 0u) ||
                            (entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages));
    if (entry.tex == 0u)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (needUpload)
    {
        DecodeDirectRectToRgba8(tex0, texa, texW, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlPageSet toUpload = hostNewer_.Intersection(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    UnbindTextureAndImageSlots();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    // 按连续脏页区间合并上传，避免空转 512 页
    uint32_t page = 0u;
    while (page < kGsTotalPages)
    {
        if (!toUpload.Test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kGsTotalPages && toUpload.Test(page))
        {
            ++page;
        }
        const uint32_t byteOffset = runStart * kGsPageSizeBytes;
        const uint32_t byteCount = (page - runStart) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteCount),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteCount;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
    hostNewer_.Subtract(toUpload);
}

bool GSGlVram::BindVramForImageStore(GSGlUint imageUnit)
{
    if (device_ == nullptr || !device_->IsReady() || writeMode_ != GSGlWriteMode::ImageStore)
    {
        return false;
    }
    const GSGlProcs &gl = device_->Procs();
    if (gl.BindImageTexture == nullptr || gl.MemoryBarrier == nullptr)
    {
        return false;
    }
    // 严禁同时作为只读 TBO 采样器与可写 image 绑定
    UnbindTextureAndImageSlots();
    gl.BindImageTexture(imageUnit, vramTbo_, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
    vramImageBoundWrite_ = true;
    return true;
}

void GSGlVram::UnbindTextureAndImageSlots() noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (vramImageBoundWrite_ && gl.BindImageTexture != nullptr)
    {
        gl.BindImageTexture(0u, 0u, 0, 0u, 0, kGlWriteOnly, gs_gl_const::kR32Ui);
        if (gl.MemoryBarrier != nullptr)
        {
            gl.MemoryBarrier(gs_gl_const::kShaderImageAccessBarrierBit | gs_gl_const::kTextureFetchBarrierBit);
        }
        vramImageBoundWrite_ = false;
    }
    if (vramTboBoundRead_)
    {
        gl.ActiveTexture(kGlTexture2);
        gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
        vramTboBoundRead_ = false;
    }
    gl.ActiveTexture(kGlTexture1);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
}

void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
    }
}

bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    if (slot.capacityBytes < neededBytes)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // round6 R6-2：按阻塞/非阻塞分流收割双 PBO 槽。
    // 提交侧：写入 presentWriteSlot_ 后翻转 -> presentWriteSlot_ 是上一帧旧槽（流水 1 帧后最可能就绪），
    //         presentWriteSlot_^1u 是本帧刚提交槽（GPU 尚未完成）。
    // 收割单个槽：非阻塞探 fence；就绪则映射拷贝并清 fence/inFlight。
    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞：收割本帧刚提交槽 ^1u；旧槽若仍在途，释放 fence 清零防泄漏。
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞：先收割上一帧旧槽（已完成读回优先回收）；旧槽为空再非阻塞探本帧新槽。
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages);
}

bool GSGlVram::HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return hostNewer_.Intersects(pages);
}

void GSGlVram::SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt)
{
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    const GSGlPageSet dirty = hostNewer_.Intersection(rtPages);
    if (!dirty.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);
    gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                     static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                     gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
    stats_.hostToGpuBytes += scratchRgba_.size();
}

void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuNewer_.Subtract(rt.rtDirtyPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
}

void GSGlVram::DestroyRenderTarget(GSGlRenderTarget &rt) noexcept
{
    if (device_ == nullptr || device_->IsDeviceLost())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    if (rt.lastWriteFence != nullptr && gl.DeleteSync != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.depthTex != 0u)
        {
            gl.DeleteTextures(1, &slot.depthTex);
            slot.depthTex = 0u;
        }
        slot.valid = false;
    }
    if (rt.selfSampleCopyTex != 0u)
    {
        gl.DeleteTextures(1, &rt.selfSampleCopyTex);
        rt.selfSampleCopyTex = 0u;
    }
    if (rt.colorTex != 0u)
    {
        gl.DeleteTextures(1, &rt.colorTex);
        rt.colorTex = 0u;
    }
    if (rt.fbo != 0u)
    {
        gl.DeleteFramebuffers(1, &rt.fbo);
        rt.fbo = 0u;
    }
}

void GSGlVram::EvictOldestRenderTargetIfNeeded()
{
    if (rtCache_.size() < kMaxCachedRts)
    {
        return;
    }
    auto oldestIt = rtCache_.begin();
    for (auto it = rtCache_.begin(); it != rtCache_.end(); ++it)
    {
        if (it->second.lastUsedTick < oldestIt->second.lastUsedTick)
        {
            oldestIt = it;
        }
    }
    ResolveRenderTargetToHost(oldestIt->second);
    DestroyRenderTarget(oldestIt->second);
    rtCache_.erase(oldestIt);
}

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            if (tex0.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (tex0.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(tex0.tbp0, bw, x, y);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, texa, dst);
            }
        }
    }
}

void GSGlVram::DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t height,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * height);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            if (tex0.psm == GS_PSM_T8)
            {
                idx = hostVram_[LinearByteAddr8(tex0.tbp0, bw, x, y)];
            }
            else if (tex0.psm == GS_PSM_T4)
            {
                const uint32_t byteOff = LinearByteAddr8(tex0.tbp0, bw, x >> 1u, y);
                const uint8_t b = hostVram_[byteOff];
                idx = (x & 1u) ? static_cast<uint8_t>((b >> 4u) & 0x0Fu) : static_cast<uint8_t>(b & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T8H)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = hostVram_[off + 3u];
            }
            else if (tex0.psm == GS_PSM_T4HL)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>(hostVram_[off + 3u] & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T4HH)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>((hostVram_[off + 3u] >> 4u) & 0x0Fu);
            }
            outIndices[static_cast<size_t>(y) * width + x] = idx;
        }
    }
}

void GSGlVram::EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         const uint8_t *rgbaPixels)
{
    // agx round5 复核（P0-1）：写回 host VRAM 必须走 GSMem 的 8×8 块 swizzle LUT，
    // 不得用线性偏移；bp=fbp、bw=fbw 与仓库 GSCpuBackend 口径一致。
    using namespace GSMem;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            const uint32_t r = src[0];
            const uint32_t g = src[1];
            const uint32_t b = src[2];
            const uint32_t a = src[3];
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
                WriteCT32(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u) | (a << 24u));
                break;
            case GS_PSM_CT24:
                WriteCT24(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u));
                break;
            case GS_PSM_CT16:
                WriteCT16(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy,
                          PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                          static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            case GS_PSM_CT16S:
                WriteCT16S(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy,
                           PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                            static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            default:
                break;
            }
        }
    }
}

void GSGlVram::DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(w) * h * 4u);
    using namespace GSMem;
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = 0x80u;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, rt.key.fbp, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp -----
#include "gs_gl_device.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <GL/gl.h>
// winnt.h 把 MemoryBarrier 定义为 __faststorefence 宏；这里取消，避免把 procs_.MemoryBarrier 成员名展开。
#undef MemoryBarrier
#endif

namespace
{
#ifdef _WIN32
// WGL_ARB_create_context / WGL_ARB_create_context_profile 常量
constexpr int kWglContextMajorVersionArb = 0x2091;
constexpr int kWglContextMinorVersionArb = 0x2092;
constexpr int kWglContextFlagsArb = 0x2094;
constexpr int kWglContextProfileMaskArb = 0x9126;
constexpr int kWglContextCoreProfileBitArb = 0x00000001;
constexpr int kWglContextForwardCompatibleBitArb = 0x0002;
constexpr int kWglContextDebugBitArb = 0x0001;

// WGL_ARB_pixel_format / WGL_EXT_framebuffer_sRGB 常量
constexpr int kWglDrawToWindowArb = 0x2001;
constexpr int kWglSupportOpenGlArb = 0x2010;
constexpr int kWglDoubleBufferArb = 0x2011;
constexpr int kWglAccelerationArb = 0x2003;
constexpr int kWglFullAccelerationArb = 0x2027;
constexpr int kWglPixelTypeArb = 0x2013;
constexpr int kWglTypeRgbaArb = 0x202B;
constexpr int kWglColorBitsArb = 0x2014;
constexpr int kWglAlphaBitsArb = 0x201B;
constexpr int kWglDepthBitsArb = 0x2022;
constexpr int kWglFramebufferSrgbCapableArb = 0x20A9;

using PfnWglGetExtensionsStringArb = const char *(WINAPI *)(HDC);
using PfnWglGetExtensionsStringExt = const char *(WINAPI *)();
using PfnWglCreateContextAttribsArb = HGLRC(WINAPI *)(HDC, HGLRC, const int *);
using PfnWglChoosePixelFormatArb = BOOL(WINAPI *)(HDC, const int *, const FLOAT *, UINT, int *, UINT *);

constexpr wchar_t kOffscreenWindowClassName[] = L"PS2X_GS_GL_OFFSCREEN_WND_V1";

bool IsInvalidWglProc(void *p) noexcept
{
    const auto addr = reinterpret_cast<std::uintptr_t>(p);
    return addr == 0u || addr == 1u || addr == 2u || addr == 3u || addr == static_cast<std::uintptr_t>(-1);
}

bool EnsureOffscreenWindowClassRegistered() noexcept
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW existing{};
    if (GetClassInfoExW(hInst, kOffscreenWindowClassName, &existing) != 0)
    {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.lpszClassName = kOffscreenWindowClassName;
    if (RegisterClassExW(&wc) != 0)
    {
        return true;
    }
    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

HWND CreateHiddenWindow() noexcept
{
    if (!EnsureOffscreenWindowClassRegistered())
    {
        return nullptr;
    }
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    return CreateWindowExW(
        0,
        kOffscreenWindowClassName,
        L"ps2x_gs_gl_hidden",
        WS_POPUP,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        hInst,
        nullptr);
}
#endif

std::string ToLowerAscii(const char *s)
{
    if (s == nullptr)
    {
        return {};
    }
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool ReadEnvString(const char *name, std::string &out)
{
    out.clear();
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return false;
    }
    out.assign(buf);
    std::free(buf);
    return !out.empty();
#else
    const char *val = std::getenv(name);
    if (val == nullptr || val[0] == '\0')
    {
        return false;
    }
    out.assign(val);
    return true;
#endif
}

bool ReadEnvBool(const char *name, bool defaultValue)
{
    std::string val;
    if (!ReadEnvString(name, val))
    {
        return defaultValue;
    }
    const std::string lower = ToLowerAscii(val.c_str());
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off")
    {
        return false;
    }
    return defaultValue;
}

bool HasExtensionToken(const std::string &extList, const char *target) noexcept
{
    if (extList.empty() || target == nullptr || target[0] == '\0')
    {
        return false;
    }
    const size_t targetLen = std::strlen(target);
    size_t pos = 0;
    while (pos < extList.size())
    {
        while (pos < extList.size() && extList[pos] == ' ')
        {
            ++pos;
        }
        const size_t start = pos;
        while (pos < extList.size() && extList[pos] != ' ')
        {
            ++pos;
        }
        if (pos - start == targetLen && extList.compare(start, targetLen, target) == 0)
        {
            return true;
        }
    }
    return false;
}

bool IsKnownSoftwareRenderer(const std::string &vendorLower, const std::string &rendererLower) noexcept
{
    if (vendorLower.empty() || rendererLower.empty())
    {
        return true;
    }
    if (rendererLower.find("gdi generic") != std::string::npos)
    {
        return true;
    }
    if (vendorLower.find("microsoft") != std::string::npos)
    {
        return true;
    }
    if (rendererLower.find("llvmpipe") != std::string::npos ||
        rendererLower.find("softpipe") != std::string::npos ||
        rendererLower.find("swrast") != std::string::npos ||
        rendererLower.find("swiftshader") != std::string::npos ||
        rendererLower.find("basic render driver") != std::string::npos)
    {
        return true;
    }
    return false;
}

template <typename FnPtr>
bool AssignProc(const GSGlDevice &device, const char *name, FnPtr &outFn) noexcept
{
    void *raw = device.ResolveGlProc(name);
    outFn = reinterpret_cast<FnPtr>(raw);
    return outFn != nullptr;
}
} // namespace

// -----------------------------------------------------------------------------
// GSGlScopedMakeCurrent
// -----------------------------------------------------------------------------
GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && changed_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, changed_);
    }
}

// -----------------------------------------------------------------------------
// GSGlDevice
// -----------------------------------------------------------------------------
GSGlDevice::~GSGlDevice()
{
    Shutdown();
}

bool GSGlDevice::Initialize(const GSGlConfig &config)
{
    Shutdown();

    // 一次性解析诊断与测试开关（默认全部 OFF；热路径不再扫描环境变量）
    debugEnabled_ = config.enableDiagnostics || ReadEnvBool("PS2X_GL_DEBUG", false);
    optInReuseCurrentContext_ = ReadEnvBool("PS2X_GL_REUSE_CURRENT_CTX", false);

    failContextTest_ = (config.failTest == GSGlFailTest::Context);
    failShadersTest_ = (config.failTest == GSGlFailTest::Shaders);

    std::string failTestEnv;
    if (ReadEnvString("PS2X_GL_FAIL_TEST", failTestEnv))
    {
        const std::string lower = ToLowerAscii(failTestEnv.c_str());
        if (lower == "context")
        {
            failContextTest_ = true;
        }
        else if (lower == "shaders")
        {
            failShadersTest_ = true;
        }
    }

    if (failContextTest_)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=context triggered; falling back to CPU backend.\n");
        }
        MarkDeviceLost("PS2X_GL_FAIL_TEST=context");
        return false;
    }

#ifndef _WIN32
    if (debugEnabled_)
    {
        std::fprintf(stderr, "[GS-GL] OpenGL WGL backend is only supported on Windows; falling back to CPU.\n");
    }
    MarkDeviceLost("non-Windows platform");
    return false;
#else
    opengl32Module_ = static_cast<void *>(LoadLibraryW(L"opengl32.dll"));
    if (opengl32Module_ == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to load opengl32.dll; falling back to CPU.\n");
        }
        MarkDeviceLost("LoadLibraryW(opengl32.dll) failed");
        return false;
    }

    ownerThreadId_ = std::this_thread::get_id();

    // 默认走独立离屏隐藏窗口 + wglCreateContextAttribsARB，避免跨线程/状态污染 raylib 主上下文；
    // 仅当用户显式开启 PS2X_GL_REUSE_CURRENT_CTX=1 时才尝试复用当前线程已绑定的上下文（未实测路径）。
    bool contextCreated = false;
    if (optInReuseCurrentContext_)
    {
        contextCreated = TryAdoptCurrentContext();
    }
    if (!contextCreated)
    {
        contextCreated = CreateOffscreenCoreContext();
    }

    if (!contextCreated)
    {
        CleanupPlatformHandles();
        MarkDeviceLost("WGL Core context creation failed");
        return false;
    }

    bool ok = false;
    {
        GSGlScopedMakeCurrent guard(*this);
        if (guard.IsBound() && LoadGlProcs() && ProbeCapabilities())
        {
            ok = caps_.SupportsGl33Baseline();
        }
    }

    if (!ok)
    {
        if (debugEnabled_)
        {
            LogCapabilities();
            std::fprintf(stderr, "[GS-GL] Hardware GL 3.3+ baseline check failed; cleaning up and falling back to CPU.\n");
        }
        CleanupPlatformHandles();
        caps_ = GSGlCaps{};
        procs_ = GSGlProcs{};
        MarkDeviceLost("GL 3.3+ hardware baseline or proc loading failed");
        return false;
    }

    glReady_ = true;
    deviceLost_.store(false, std::memory_order_release);
    if (debugEnabled_)
    {
        LogCapabilities();
    }
    return true;
#endif
}

void GSGlDevice::Shutdown() noexcept
{
    glReady_ = false;
    CleanupPlatformHandles();
    caps_ = GSGlCaps{};
    procs_ = GSGlProcs{};
    ownerThreadId_ = std::thread::id{};
}

void GSGlDevice::MarkDeviceLost(const char *reason) noexcept
{
    const bool alreadyLost = deviceLost_.exchange(true, std::memory_order_acq_rel);
    glReady_ = false;
    if (!alreadyLost && debugEnabled_ && reason != nullptr)
    {
        std::fprintf(stderr, "[GS-GL] Sticky device lost set (%s); delegating all future calls to GSCpuBackend.\n",
                     reason);
    }
}

bool GSGlDevice::CheckAndHandleContextLoss() noexcept
{
    if (!IsReady())
    {
        return true;
    }
    if (caps_.hasGraphicsResetStatus && procs_.GetGraphicsResetStatus != nullptr)
    {
        const GSGlEnum status = procs_.GetGraphicsResetStatus();
        if (status != gs_gl_const::kNoError)
        {
            MarkDeviceLost("glGetGraphicsResetStatus reported reset");
            return true;
        }
    }
    if (procs_.GetError != nullptr)
    {
        const GSGlEnum err = procs_.GetError();
        if (err == gs_gl_const::kContextLost || err == gs_gl_const::kOutOfMemory)
        {
            MarkDeviceLost(err == gs_gl_const::kContextLost ? "GL_CONTEXT_LOST" : "GL_OUT_OF_MEMORY");
            return true;
        }
    }
    return false;
}

void *GSGlDevice::ResolveGlProc(const char *name) const noexcept
{
#ifndef _WIN32
    (void)name;
    return nullptr;
#else
    if (name == nullptr || name[0] == '\0')
    {
        return nullptr;
    }
    void *p = reinterpret_cast<void *>(wglGetProcAddress(name));
    if (!IsInvalidWglProc(p))
    {
        return p;
    }
    if (opengl32Module_ != nullptr)
    {
        p = reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(opengl32Module_), name));
        if (p != nullptr)
        {
            return p;
        }
    }
    return nullptr;
#endif
}

bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

#ifndef _WIN32
    return false;
#else
    if (hdc_ == nullptr || hglrc_ == nullptr || deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        return true;
    }

    // 复用外部上下文（如 raylib 主上下文）时严禁跨线程窃取所有权
    if (!ownsContext_ && std::this_thread::get_id() != ownerThreadId_)
    {
        MarkDeviceLost("adopted external GL context accessed from non-owner thread");
        return false;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    outChanged = true;
    return true;
#endif
}

void GSGlDevice::RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept
{
#ifndef _WIN32
    (void)prevDc;
    (void)prevRc;
    (void)changed;
#else
    if (!changed)
    {
        return;
    }
    if (prevDc != nullptr && prevRc != nullptr)
    {
        wglMakeCurrent(static_cast<HDC>(prevDc), static_cast<HGLRC>(prevRc));
    }
    else
    {
        wglMakeCurrent(nullptr, nullptr);
    }
#endif
}

bool GSGlDevice::TryAdoptCurrentContext() noexcept
{
#ifndef _WIN32
    return false;
#else
    // [待实测 / 未验证路径] 复用 raylib 已创建的 GL 上下文：仅在显式 opt-in 且当前线程已有上下文时生效
    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == nullptr || curRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_REUSE_CURRENT_CTX=1 requested, but no current WGL context; "
                                 "falling back to offscreen hidden window.\n");
        }
        return false;
    }

    hdc_ = static_cast<void *>(curDc);
    hglrc_ = static_cast<void *>(curRc);
    hwnd_ = nullptr;
    ownsContext_ = false;
    caps_.adoptedExistingContext = true;

    if (debugEnabled_)
    {
        std::fprintf(stderr, "[GS-GL] Adopted existing current WGL context on owner thread (non-owning).\n");
    }
    return true;
#endif
}

bool GSGlDevice::CreateOffscreenCoreContext() noexcept
{
#ifndef _WIN32
    return false;
#else
    // 保存调用线程原有 WGL 上下文（例如 raylib/GLFW），退出函数前恢复
    HDC savedDc = wglGetCurrentDC();
    HGLRC savedRc = wglGetCurrentContext();
    auto restoreSaved = [&]() noexcept {
        if (savedDc != nullptr && savedRc != nullptr)
        {
            wglMakeCurrent(savedDc, savedRc);
        }
        else
        {
            wglMakeCurrent(nullptr, nullptr);
        }
    };

    // 第 1 步：创建临时离屏窗口与 GL 1.1 Dummy 上下文以解析 WGL 扩展入口
    HWND dummyWnd = CreateHiddenWindow();
    if (dummyWnd == nullptr)
    {
        return false;
    }
    HDC dummyDc = GetDC(dummyWnd);
    if (dummyDc == nullptr)
    {
        DestroyWindow(dummyWnd);
        return false;
    }

    PIXELFORMATDESCRIPTOR dummyPfd{};
    dummyPfd.nSize = sizeof(PIXELFORMATDESCRIPTOR);
    dummyPfd.nVersion = 1;
    dummyPfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    dummyPfd.iPixelType = PFD_TYPE_RGBA;
    dummyPfd.cColorBits = 32;
    dummyPfd.cAlphaBits = 8;
    dummyPfd.cDepthBits = 24;
    dummyPfd.iLayerType = PFD_MAIN_PLANE;

    const int dummyPf = ChoosePixelFormat(dummyDc, &dummyPfd);
    if (dummyPf == 0 || SetPixelFormat(dummyDc, dummyPf, &dummyPfd) == FALSE)
    {
        ReleaseDC(dummyWnd, dummyDc);
        DestroyWindow(dummyWnd);
        return false;
    }

    HGLRC dummyRc = wglCreateContext(dummyDc);
    if (dummyRc == nullptr || wglMakeCurrent(dummyDc, dummyRc) == FALSE)
    {
        if (dummyRc != nullptr)
        {
            wglDeleteContext(dummyRc);
        }
        ReleaseDC(dummyWnd, dummyDc);
        DestroyWindow(dummyWnd);
        restoreSaved();
        return false;
    }

    auto pWglGetExtArb = reinterpret_cast<PfnWglGetExtensionsStringArb>(wglGetProcAddress("wglGetExtensionsStringARB"));
    auto pWglGetExtExt = reinterpret_cast<PfnWglGetExtensionsStringExt>(wglGetProcAddress("wglGetExtensionsStringEXT"));
    auto pWglCreateCtxAttribs =
        reinterpret_cast<PfnWglCreateContextAttribsArb>(wglGetProcAddress("wglCreateContextAttribsARB"));
    auto pWglChoosePfArb =
        reinterpret_cast<PfnWglChoosePixelFormatArb>(wglGetProcAddress("wglChoosePixelFormatARB"));

    std::string wglExtStr;
    if (!IsInvalidWglProc(reinterpret_cast<void *>(pWglGetExtArb)))
    {
        const char *s = pWglGetExtArb(dummyDc);
        if (s != nullptr)
        {
            wglExtStr.assign(s);
        }
    }
    else if (!IsInvalidWglProc(reinterpret_cast<void *>(pWglGetExtExt)))
    {
        const char *s = pWglGetExtExt();
        if (s != nullptr)
        {
            wglExtStr.assign(s);
        }
    }

    caps_.hasWglCreateContext = HasExtensionToken(wglExtStr, "WGL_ARB_create_context") &&
                                !IsInvalidWglProc(reinterpret_cast<void *>(pWglCreateCtxAttribs));
    caps_.hasWglCreateContextProfile = HasExtensionToken(wglExtStr, "WGL_ARB_create_context_profile");
    const bool hasWglPixelFormat = HasExtensionToken(wglExtStr, "WGL_ARB_pixel_format") &&
                                   !IsInvalidWglProc(reinterpret_cast<void *>(pWglChoosePfArb));
    const bool hasWglSrgb = HasExtensionToken(wglExtStr, "WGL_EXT_framebuffer_sRGB") ||
                            HasExtensionToken(wglExtStr, "WGL_ARB_framebuffer_sRGB");
    caps_.hasFramebufferSrgb = hasWglSrgb;

    // 销毁 Dummy 上下文与窗口
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummyRc);
    ReleaseDC(dummyWnd, dummyDc);
    DestroyWindow(dummyWnd);

    if (!caps_.hasWglCreateContext || !caps_.hasWglCreateContextProfile)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] WGL_ARB_create_context(_profile) unavailable.\n");
        }
        restoreSaved();
        return false;
    }

    // 第 2 步：创建正式离屏隐藏窗口并选择支持硬件加速（可选 sRGB）的像素格式
    HWND realWnd = CreateHiddenWindow();
    if (realWnd == nullptr)
    {
        restoreSaved();
        return false;
    }
    HDC realDc = GetDC(realWnd);
    if (realDc == nullptr)
    {
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    int chosenPf = 0;
    if (hasWglPixelFormat)
    {
        int attribs[24]{};
        int idx = 0;
        attribs[idx++] = kWglDrawToWindowArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglSupportOpenGlArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglDoubleBufferArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglAccelerationArb;
        attribs[idx++] = kWglFullAccelerationArb;
        attribs[idx++] = kWglPixelTypeArb;
        attribs[idx++] = kWglTypeRgbaArb;
        attribs[idx++] = kWglColorBitsArb;
        attribs[idx++] = 32;
        attribs[idx++] = kWglAlphaBitsArb;
        attribs[idx++] = 8;
        attribs[idx++] = kWglDepthBitsArb;
        attribs[idx++] = 24;
        if (hasWglSrgb)
        {
            attribs[idx++] = kWglFramebufferSrgbCapableArb;
            attribs[idx++] = 1;
        }
        attribs[idx++] = 0;

        UINT numFormats = 0;
        if (pWglChoosePfArb(realDc, attribs, nullptr, 1, &chosenPf, &numFormats) == FALSE || numFormats == 0)
        {
            chosenPf = 0;
        }
    }

    PIXELFORMATDESCRIPTOR realPfd{};
    if (chosenPf != 0)
    {
        DescribePixelFormat(realDc, chosenPf, sizeof(PIXELFORMATDESCRIPTOR), &realPfd);
    }
    else
    {
        realPfd = dummyPfd;
        chosenPf = ChoosePixelFormat(realDc, &realPfd);
    }

    if (chosenPf == 0 || SetPixelFormat(realDc, chosenPf, &realPfd) == FALSE)
    {
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    // 第 3 步：能力分级逐级尝试 GL 4.6 -> 4.5 -> 4.4 -> 4.3 -> 4.2 -> 3.3 Core
    // 禁止假设 4.3+ 一定可用（参考机 HD4400 实际可能只报 GL 3.3）
    struct VersionAttempt
    {
        int major;
        int minor;
    };
    constexpr std::array<VersionAttempt, 6> kAttempts{{
        {4, 6},
        {4, 5},
        {4, 4},
        {4, 3},
        {4, 2},
        {3, 3},
    }};

    HGLRC realRc = nullptr;
    for (const VersionAttempt &attempt : kAttempts)
    {
        const int contextFlags =
            kWglContextForwardCompatibleBitArb | (debugEnabled_ ? kWglContextDebugBitArb : 0);
        const int ctxAttribs[] = {
            kWglContextMajorVersionArb,
            attempt.major,
            kWglContextMinorVersionArb,
            attempt.minor,
            kWglContextProfileMaskArb,
            kWglContextCoreProfileBitArb,
            kWglContextFlagsArb,
            contextFlags,
            0,
        };

        realRc = pWglCreateCtxAttribs(realDc, nullptr, ctxAttribs);
        if (realRc != nullptr)
        {
            if (debugEnabled_)
            {
                std::fprintf(stderr, "[GS-GL] Created offscreen WGL Core context %d.%d.\n",
                             attempt.major, attempt.minor);
            }
            break;
        }
    }

    if (realRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to create any WGL Core context (4.6 down to 3.3).\n");
        }
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    hwnd_ = static_cast<void *>(realWnd);
    hdc_ = static_cast<void *>(realDc);
    hglrc_ = static_cast<void *>(realRc);
    ownsContext_ = true;

    restoreSaved();
    return true;
#endif
}

bool GSGlDevice::LoadGlProcs() noexcept
{
    bool requiredOk = true;

    // GL 1.1 必需入口
    requiredOk &= AssignProc(*this, "glGetError", procs_.GetError);
    requiredOk &= AssignProc(*this, "glGetString", procs_.GetString);
    requiredOk &= AssignProc(*this, "glGetIntegerv", procs_.GetIntegerv);
    requiredOk &= AssignProc(*this, "glEnable", procs_.Enable);
    requiredOk &= AssignProc(*this, "glDisable", procs_.Disable);
    requiredOk &= AssignProc(*this, "glViewport", procs_.Viewport);
    requiredOk &= AssignProc(*this, "glScissor", procs_.Scissor);
    requiredOk &= AssignProc(*this, "glClearColor", procs_.ClearColor);
    requiredOk &= AssignProc(*this, "glClear", procs_.Clear);
    requiredOk &= AssignProc(*this, "glColorMask", procs_.ColorMask);
    requiredOk &= AssignProc(*this, "glDepthMask", procs_.DepthMask);
    requiredOk &= AssignProc(*this, "glDepthFunc", procs_.DepthFunc);
    requiredOk &= AssignProc(*this, "glBlendFunc", procs_.BlendFunc);
    requiredOk &= AssignProc(*this, "glDrawArrays", procs_.DrawArrays);
    requiredOk &= AssignProc(*this, "glReadPixels", procs_.ReadPixels);
    requiredOk &= AssignProc(*this, "glFinish", procs_.Finish);
    requiredOk &= AssignProc(*this, "glFlush", procs_.Flush);
    requiredOk &= AssignProc(*this, "glGenTextures", procs_.GenTextures);
    requiredOk &= AssignProc(*this, "glDeleteTextures", procs_.DeleteTextures);
    requiredOk &= AssignProc(*this, "glBindTexture", procs_.BindTexture);
    requiredOk &= AssignProc(*this, "glTexParameteri", procs_.TexParameteri);
    requiredOk &= AssignProc(*this, "glTexImage2D", procs_.TexImage2D);
    requiredOk &= AssignProc(*this, "glTexSubImage2D", procs_.TexSubImage2D);
    requiredOk &= AssignProc(*this, "glPixelStorei", procs_.PixelStorei);
    requiredOk &= AssignProc(*this, "glReadBuffer", procs_.ReadBuffer);
    requiredOk &= AssignProc(*this, "glDrawBuffer", procs_.DrawBuffer);

    // GL 1.3 - 3.3 Core 必需入口
    requiredOk &= AssignProc(*this, "glGetStringi", procs_.GetStringi);
    requiredOk &= AssignProc(*this, "glActiveTexture", procs_.ActiveTexture);
    requiredOk &= AssignProc(*this, "glBlendFuncSeparate", procs_.BlendFuncSeparate);
    requiredOk &= AssignProc(*this, "glBlendEquationSeparate", procs_.BlendEquationSeparate);
    requiredOk &= AssignProc(*this, "glBlendColor", procs_.BlendColor);

    requiredOk &= AssignProc(*this, "glGenBuffers", procs_.GenBuffers);
    requiredOk &= AssignProc(*this, "glDeleteBuffers", procs_.DeleteBuffers);
    requiredOk &= AssignProc(*this, "glBindBuffer", procs_.BindBuffer);
    requiredOk &= AssignProc(*this, "glBufferData", procs_.BufferData);
    requiredOk &= AssignProc(*this, "glBufferSubData", procs_.BufferSubData);
    requiredOk &= AssignProc(*this, "glMapBufferRange", procs_.MapBufferRange);
    requiredOk &= AssignProc(*this, "glUnmapBuffer", procs_.UnmapBuffer);
    requiredOk &= AssignProc(*this, "glTexBuffer", procs_.TexBuffer);

    requiredOk &= AssignProc(*this, "glGenVertexArrays", procs_.GenVertexArrays);
    requiredOk &= AssignProc(*this, "glDeleteVertexArrays", procs_.DeleteVertexArrays);
    requiredOk &= AssignProc(*this, "glBindVertexArray", procs_.BindVertexArray);
    requiredOk &= AssignProc(*this, "glEnableVertexAttribArray", procs_.EnableVertexAttribArray);
    requiredOk &= AssignProc(*this, "glVertexAttribPointer", procs_.VertexAttribPointer);
    requiredOk &= AssignProc(*this, "glVertexAttribIPointer", procs_.VertexAttribIPointer);

    requiredOk &= AssignProc(*this, "glCreateShader", procs_.CreateShader);
    requiredOk &= AssignProc(*this, "glDeleteShader", procs_.DeleteShader);
    requiredOk &= AssignProc(*this, "glShaderSource", procs_.ShaderSource);
    requiredOk &= AssignProc(*this, "glCompileShader", procs_.CompileShader);
    requiredOk &= AssignProc(*this, "glGetShaderiv", procs_.GetShaderiv);
    requiredOk &= AssignProc(*this, "glGetShaderInfoLog", procs_.GetShaderInfoLog);

    requiredOk &= AssignProc(*this, "glCreateProgram", procs_.CreateProgram);
    requiredOk &= AssignProc(*this, "glDeleteProgram", procs_.DeleteProgram);
    requiredOk &= AssignProc(*this, "glAttachShader", procs_.AttachShader);
    requiredOk &= AssignProc(*this, "glLinkProgram", procs_.LinkProgram);
    requiredOk &= AssignProc(*this, "glGetProgramiv", procs_.GetProgramiv);
    requiredOk &= AssignProc(*this, "glGetProgramInfoLog", procs_.GetProgramInfoLog);
    requiredOk &= AssignProc(*this, "glUseProgram", procs_.UseProgram);
    requiredOk &= AssignProc(*this, "glGetUniformLocation", procs_.GetUniformLocation);
    requiredOk &= AssignProc(*this, "glUniform1i", procs_.Uniform1i);
    requiredOk &= AssignProc(*this, "glUniform1ui", procs_.Uniform1ui);
    requiredOk &= AssignProc(*this, "glUniform1f", procs_.Uniform1f);
    requiredOk &= AssignProc(*this, "glUniform2f", procs_.Uniform2f);
    requiredOk &= AssignProc(*this, "glUniform4f", procs_.Uniform4f);
    requiredOk &= AssignProc(*this, "glUniform4ui", procs_.Uniform4ui);
    requiredOk &= AssignProc(*this, "glUniform4iv", procs_.Uniform4iv);

    requiredOk &= AssignProc(*this, "glGenFramebuffers", procs_.GenFramebuffers);
    requiredOk &= AssignProc(*this, "glDeleteFramebuffers", procs_.DeleteFramebuffers);
    requiredOk &= AssignProc(*this, "glBindFramebuffer", procs_.BindFramebuffer);
    requiredOk &= AssignProc(*this, "glFramebufferTexture2D", procs_.FramebufferTexture2D);
    requiredOk &= AssignProc(*this, "glCheckFramebufferStatus", procs_.CheckFramebufferStatus);
    requiredOk &= AssignProc(*this, "glBlitFramebuffer", procs_.BlitFramebuffer);

    requiredOk &= AssignProc(*this, "glFenceSync", procs_.FenceSync);
    requiredOk &= AssignProc(*this, "glClientWaitSync", procs_.ClientWaitSync);
    requiredOk &= AssignProc(*this, "glDeleteSync", procs_.DeleteSync);

    // 可选 GL 4.2+ / 扩展入口（允许为空，由 ProbeCapabilities 保守降级能力位）
    AssignProc(*this, "glBindImageTexture", procs_.BindImageTexture);
    AssignProc(*this, "glMemoryBarrier", procs_.MemoryBarrier);
    AssignProc(*this, "glBufferStorage", procs_.BufferStorage);
    if (!AssignProc(*this, "glTextureBarrier", procs_.TextureBarrier))
    {
        AssignProc(*this, "glTextureBarrierNV", procs_.TextureBarrier);
    }
    if (!AssignProc(*this, "glGetGraphicsResetStatus", procs_.GetGraphicsResetStatus))
    {
        AssignProc(*this, "glGetGraphicsResetStatusARB", procs_.GetGraphicsResetStatus);
    }

    return requiredOk;
}

bool GSGlDevice::ProbeCapabilities() noexcept
{
    if (procs_.GetString == nullptr || procs_.GetIntegerv == nullptr || procs_.GetStringi == nullptr)
    {
        return false;
    }

    const char *vendorRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kVendor));
    const char *rendererRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kRenderer));
    const char *versionRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kVersion));
    const char *glslRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kShadingLanguageVersion));

    caps_.vendor = vendorRaw != nullptr ? vendorRaw : "";
    caps_.renderer = rendererRaw != nullptr ? rendererRaw : "";
    caps_.versionString = versionRaw != nullptr ? versionRaw : "";
    caps_.glslVersionString = glslRaw != nullptr ? glslRaw : "";

    const std::string vendorLower = ToLowerAscii(vendorRaw);
    const std::string rendererLower = ToLowerAscii(rendererRaw);
    caps_.isHardwareRenderer = !IsKnownSoftwareRenderer(vendorLower, rendererLower);

    GSGlInt maj = 0;
    GSGlInt min = 0;
    procs_.GetIntegerv(gs_gl_const::kMajorVersion, &maj);
    procs_.GetIntegerv(gs_gl_const::kMinorVersion, &min);
    if (maj > 0)
    {
        caps_.majorVersion = static_cast<uint32_t>(maj);
        caps_.minorVersion = (min >= 0) ? static_cast<uint32_t>(min) : 0u;
    }

    GSGlInt maxTex = 0;
    GSGlInt maxTbo = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxTextureSize, &maxTex);
    procs_.GetIntegerv(gs_gl_const::kMaxTextureBufferSize, &maxTbo);
    caps_.maxTextureSize = (maxTex > 0) ? static_cast<uint32_t>(maxTex) : 0u;
    caps_.maxTextureBufferSize = (maxTbo > 0) ? static_cast<uint32_t>(maxTbo) : 0u;

    // 枚举 Core Profile 扩展列表
    bool extImageLoadStore = false;
    bool extBufferStorage = false;
    bool extTextureBarrier = false;
    bool extFramebufferSrgb = false;
    bool extRobustness = false;

    GSGlInt numExt = 0;
    procs_.GetIntegerv(gs_gl_const::kNumExtensions, &numExt);
    for (GSGlInt i = 0; i < numExt; ++i)
    {
        const char *ext = reinterpret_cast<const char *>(
            procs_.GetStringi(gs_gl_const::kExtensions, static_cast<GSGlUint>(i)));
        if (ext == nullptr)
        {
            continue;
        }
        if (std::strcmp(ext, "GL_ARB_shader_image_load_store") == 0)
        {
            extImageLoadStore = true;
        }
        else if (std::strcmp(ext, "GL_ARB_buffer_storage") == 0)
        {
            extBufferStorage = true;
        }
        else if (std::strcmp(ext, "GL_ARB_texture_barrier") == 0 ||
                 std::strcmp(ext, "GL_NV_texture_barrier") == 0)
        {
            extTextureBarrier = true;
        }
        else if (std::strcmp(ext, "GL_ARB_framebuffer_sRGB") == 0 ||
                 std::strcmp(ext, "GL_EXT_framebuffer_sRGB") == 0)
        {
            extFramebufferSrgb = true;
        }
        else if (std::strcmp(ext, "GL_ARB_robustness") == 0 ||
                 std::strcmp(ext, "GL_KHR_robustness") == 0)
        {
            extRobustness = true;
        }
    }

    const bool ver42Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 2u);
    const bool ver44Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 4u);
    const bool ver45Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 5u);

    caps_.hasSync = (procs_.FenceSync != nullptr && procs_.ClientWaitSync != nullptr && procs_.DeleteSync != nullptr);
    caps_.hasFramebufferSrgb = caps_.hasFramebufferSrgb || extFramebufferSrgb || (caps_.majorVersion >= 3u);

    // 仅当版本/扩展满足且函数指针非空时置位，否则保守降级为 false
    caps_.hasImageLoadStore = (ver42Plus || extImageLoadStore) &&
                              (procs_.BindImageTexture != nullptr) &&
                              (procs_.MemoryBarrier != nullptr);
    caps_.hasPersistentCoherentMap = (ver44Plus || extBufferStorage) &&
                                     (procs_.BufferStorage != nullptr);
    caps_.hasTextureBarrier = (ver45Plus || extTextureBarrier) &&
                              (procs_.TextureBarrier != nullptr);
    caps_.hasGraphicsResetStatus = (ver45Plus || extRobustness) &&
                                   (procs_.GetGraphicsResetStatus != nullptr);

    // 4 MiB VRAM TBO 需要至少 1M 个 R32UI texel（若驱动不支持则降级失败）
    constexpr uint32_t kMinVramTexels = 1024u * 1024u;
    if (caps_.maxTextureBufferSize < kMinVramTexels)
    {
        return false;
    }

    return caps_.SupportsGl33Baseline();
}

void GSGlDevice::LogCapabilities() const noexcept
{
    std::fprintf(
        stderr,
        "[GS-GL] Caps: GL %u.%u (%s) | Vendor='%s' | Renderer='%s' | GLSL='%s' | HW=%d | Adopted=%d | "
        "imageStore=%d | persistentMap=%d | texBarrier=%d | sRGB=%d | resetStatus=%d | maxTex=%u | maxTBO=%u\n",
        caps_.majorVersion,
        caps_.minorVersion,
        caps_.versionString.c_str(),
        caps_.vendor.c_str(),
        caps_.renderer.c_str(),
        caps_.glslVersionString.c_str(),
        caps_.isHardwareRenderer ? 1 : 0,
        caps_.adoptedExistingContext ? 1 : 0,
        caps_.hasImageLoadStore ? 1 : 0,
        caps_.hasPersistentCoherentMap ? 1 : 0,
        caps_.hasTextureBarrier ? 1 : 0,
        caps_.hasFramebufferSrgb ? 1 : 0,
        caps_.hasGraphicsResetStatus ? 1 : 0,
        caps_.maxTextureSize,
        caps_.maxTextureBufferSize);
}

void GSGlDevice::CleanupPlatformHandles() noexcept
{
#ifdef _WIN32
    if (ownsContext_)
    {
        if (hglrc_ != nullptr)
        {
            if (wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(static_cast<HGLRC>(hglrc_));
        }
        if (hdc_ != nullptr && hwnd_ != nullptr)
        {
            ReleaseDC(static_cast<HWND>(hwnd_), static_cast<HDC>(hdc_));
        }
        if (hwnd_ != nullptr)
        {
            DestroyWindow(static_cast<HWND>(hwnd_));
        }
    }

    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_shaders.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_cpu_backend.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

// -----------------------------------------------------------------------------
// 内部 CLUT 缓存与运行期辅助状态（gs_gl_hw_backend.h 中前向声明的 GSGlClutCache 完整定义）
// -----------------------------------------------------------------------------
struct GSGlClutCache
{
    std::array<uint32_t, 256u> rgba256{};
    GSTransferCommand activeTransfer{};
    GSGlPageSet activeTransferDstPages{};
    bool transferActive = false;
    GSGlStateTracker stateTracker{};
    bool runtimeLossTriggered = false;

    void Reset() noexcept
    {
        rgba256.fill(0u);
        activeTransfer = GSTransferCommand{};
        activeTransferDstPages.Clear();
        transferActive = false;
        stateTracker.InvalidateAll();
        runtimeLossTriggered = false;
    }

    // 直接从 hostVram_ 解码 256 项 RGBA8 CLUT（不假设 GSCpuBackend 暴露私有 m_clut）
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
        const uint32_t baseBytes = (tex0.cbp * 256u) & (kGsVramSizeBytes - 1u);
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        const uint32_t stridePx = std::max<uint32_t>(1u, texclut.cbw) * 64u;

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: 16x16（T8）或 8x2（T4）布局
                x = (entryCount == 16u) ? (i & 7u) : (i & 15u);
                y = (entryCount == 16u) ? (i >> 3u) : (i >> 4u);
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                const uint32_t off = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
                uint32_t val = 0u;
                std::memcpy(&val, hostVram + off, 4u);
                rgba256[dstIdx] = val;
            }
            else
            {
                // CT16 / CT16S
                const uint32_t off = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram + off, 2u);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
};

namespace
{
GSGlPageSet ComputeFallbackTargetPages(const GSPrimitiveBatch &batch) noexcept
{
    const GSContext &ctx = batch.state.context;
    const uint32_t x0 = ctx.scissor.x0;
    const uint32_t y0 = ctx.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(ctx.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(ctx.scissor.y1) + 1u;
    return ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                 std::max(1u, ctx.frame.fbw),
                                 ctx.frame.psm,
                                 x0,
                                 y0,
                                 x1,
                                 y1);
}

GSGlPageSet ComputeClutSourcePages(const GSTex0Reg &tex0) noexcept
{
    GSGlPageSet pages;
    const uint32_t basePage = (tex0.cbp >> 5u) & (kGsTotalPages - 1u);
    pages.Set(basePage);
    if (tex0.csm != 0u)
    {
        pages.Set((basePage + 1u) & (kGsTotalPages - 1u));
    }
    return pages;
}

float ComputeZScaleForPsm(uint8_t zpsm) noexcept
{
    switch (zpsm)
    {
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 1.0f / 65535.0f;
    case GS_PSM_Z24:
        return 1.0f / 16777215.0f;
    case GS_PSM_Z32:
    default:
        return 1.0f / 4294967295.0f;
    }
}
} // namespace

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
GSGlHwBackend::GSGlHwBackend()
    : GSGlHwBackend(LoadGSGlConfigFromEnv())
{
}

GSGlHwBackend::GSGlHwBackend(const GSGlConfig &config)
    : cpu_(std::make_unique<GSCpuBackend>()),
      cfg_(config)
{
}

GSGlHwBackend::~GSGlHwBackend()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 销毁顺序：先标记停止硬件并排空队列，再按反向依赖依次释放 GL 子系统，绝不在持锁时 join 外部线程
    glReady_ = false;
    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
    pending_.reset();
}

// -----------------------------------------------------------------------------
// 1. Initialize
// -----------------------------------------------------------------------------
void GSGlHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    hostVram_ = vram;
    vramSize_ = vramSize;
    glReady_ = false;
    deviceLost_ = false;
    activeGlVersionPacked_ = 0u;
    activePathMode_ = GSGlPathMode::CpuFallback;
    texCacheEpoch_ = 1u;
    vramWriteEpoch_ = 1u;
    presentFrameCounter_ = 0u;
    diag_ = GSGlDiagnosticsSnapshot{};

    if (!cpu_)
    {
        cpu_ = std::make_unique<GSCpuBackend>();
    }
    cpu_->Initialize(vram, vramSize);

    // 清理可能存在的旧 GL 子系统实例，不留半初始化对象
    if (shaders_) { shaders_->Shutdown(); shaders_.reset(); }
    if (ring_) { ring_->Shutdown(); ring_.reset(); }
    if (vram_) { vram_->Shutdown(); vram_.reset(); }
    if (ctx_) { ctx_->Shutdown(); ctx_.reset(); }
    clut_.reset();
    pending_.reset();

    if (hostVram_ == nullptr || vramSize_ < kGsVramSizeBytes)
    {
        OnDeviceLostLocked("invalid host VRAM buffer");
        return;
    }

    ctx_ = std::make_unique<GSGlDevice>();
    if (!ctx_->Initialize(cfg_))
    {
        OnDeviceLostLocked("GSGlDevice::Initialize failed");
        return;
    }

    vram_ = std::make_unique<GSGlVram>();
    if (!vram_->Initialize(*ctx_, cfg_, hostVram_, vramSize_))
    {
        OnDeviceLostLocked("GSGlVram::Initialize failed");
        return;
    }

    ring_ = std::make_unique<GSGlRingBuffer>();
    if (!ring_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlRingBuffer::Initialize failed");
        return;
    }

    shaders_ = std::make_unique<GSGlShaders>();
    if (!shaders_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlShaders::Initialize failed");
        return;
    }

    clut_ = std::make_unique<GSGlClutCache>();
    clut_->Reset();

    pending_ = std::make_unique<GSGlBatchQueue>();
    pending_->maxVertices = cfg_.maxBatchVertices;
    pending_->vertices.reserve(std::min<uint32_t>(cfg_.maxBatchVertices, 4096u));

    glReady_ = true;
    deviceLost_ = false;
    activeGlVersionPacked_ = ctx_->Caps().PackedVersion();
    activePathMode_ = (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore && shaders_->HasImageStoreProgram())
                          ? GSGlPathMode::Image43
                          : GSGlPathMode::Fbo33;
}

// -----------------------------------------------------------------------------
// 2. Reset
// -----------------------------------------------------------------------------
void GSGlHwBackend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        pending_->ResetQueue();
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->Reset();
            ring_->Reset();
            shaders_->InvalidateUniformCache();
            clut_->Reset();
        }
        else
        {
            OnDeviceLostLocked("Reset MakeCurrent failed");
        }
    }

    // 粘性 deviceLost_ 不因 Reset() 复活；始终同步重置 CPU 回退后端
    ++texCacheEpoch_;
    ++vramWriteEpoch_;
    presentFrameCounter_ = 0u;
    cpu_->Reset();
}

// -----------------------------------------------------------------------------
// 3. Submit
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 回退委托规则：未就绪或设备已粘性丢失 -> 直接透传 cpu_
    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        // 不支持的图元/状态：先冲刷已累积的 GL 批次，仅拉回受影响目标页，再保序回退 cpu_
        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    // 准入放行：检查是否可并入当前同态批次（硬件 FBO 路径不因 bbox 重叠拆批）
    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 4. LoadClut
// -----------------------------------------------------------------------------
void GSGlHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->LoadClut(tex0, texclut);
        return;
    }

    const GSGlPageSet clutSrcPages = ComputeClutSourcePages(tex0);
    // 若当前待提交批启用了纹理采样，或 CLUT 源页存在 GPU 未回写脏页，先排空批次
    if (pending_->active && (pending_->key.tme != 0u || pending_->touchedPages.Intersects(clutSrcPages)))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(clutSrcPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(clutSrcPages);
        }
        else
        {
            OnDeviceLostLocked("LoadClut PullGpuPagesToHost MakeCurrent failed");
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    // 更新 CPU 权威 CLUT 并解码至 GL 256x1 RGBA8 槽（递增 clutEpoch_，不重解码 R8 索引纹理）
    cpu_->LoadClut(tex0, texclut);
    clut_->DecodeFromHostVram(hostVram_, vramSize_, tex0, texclut);
    vram_->UpdateClut(tex0, texclut, clut_->rgba256.data());
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    // 方向 1=Local->Host, 2=Local->Local 需要先确保源页已从 GPU 同步回 hostVram_
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        const GSGlPageSet srcPages = ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h);

        if (vram_->HasGpuDirtyOverlap(srcPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(srcPages);
            }
            else
            {
                OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
                cpu_->BeginTransfer(command);
                return;
            }
        }
    }

    // 方向 0=Host->Local, 2=Local->Local 登记目标页区间
    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    // 委托 CPU 后端执行精确传输簿记与 Local->Local/Local->Host 队列维护
    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 6. UploadImage
// -----------------------------------------------------------------------------
void GSGlHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->UploadImage(data, sizeBytes);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->UploadImage(data, sizeBytes);
            return;
        }
    }

    // 由 cpu_->UploadImage 按 PS2 格式精确写入 hostVram_，避免整块 4 MiB 冗余拷贝
    cpu_->UploadImage(data, sizeBytes);

    if (clut_->transferActive && clut_->activeTransferDstPages.Any())
    {
        vram_->MarkHostDirtyPages(clut_->activeTransferDstPages);
    }
    else
    {
        vram_->MarkHostDirtyAll();
    }
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 7. Flush
// -----------------------------------------------------------------------------
void GSGlHwBackend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
            {
                // 仅推进命令队列，严禁在 Flush() 热路径调用 glFinish()
                ctx_->Procs().Flush();
            }
            else if (!guard.IsBound())
            {
                OnDeviceLostLocked("Flush MakeCurrent failed");
            }
        }
    }

    cpu_->Flush();
}

// -----------------------------------------------------------------------------
// 8. TextureFlush
// -----------------------------------------------------------------------------
void GSGlHwBackend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // TEXFLUSH 绝不当 no-op：先排空待批，再推进纹理 epoch 强制后续采样同步写后读
        if (pending_->active)
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked())
        {
            ++texCacheEpoch_;
            vram_->OnTextureFlush();
        }
    }

    cpu_->TextureFlush();
}

// -----------------------------------------------------------------------------
// 9. Sync
// -----------------------------------------------------------------------------
void GSGlHwBackend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    // 按 GSSyncReason 分级等待/排空：Presentation 不触发整块 4 MiB 回拷；
    // LocalToHost / DebugReadback / Finish / Reset 通过 per-RT fence resolve 脏页，不引入忙等自旋。
    if (reason == GSSyncReason::Presentation)
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
        {
            ctx_->Procs().Flush();
        }
    }
    else
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullAllGpuDirtyToHost();
        }
        else
        {
            OnDeviceLostLocked("Sync PullAllGpuDirtyToHost MakeCurrent failed");
        }
    }

    cpu_->Sync(reason);
}

// -----------------------------------------------------------------------------
// 私有辅助：粘性状态判断、批提交冲刷、设备丢失清理、诊断输出
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsFallbackOnlyLocked() const noexcept
{
    return !glReady_ || deviceLost_ || !ctx_ || !ctx_->IsReady() || !vram_ || !ring_ || !shaders_ || !pending_;
}

void GSGlHwBackend::OnDeviceLostLocked(const char *reason) noexcept
{
    deviceLost_ = true;
    glReady_ = false;
    activePathMode_ = GSGlPathMode::CpuFallback;
    activeGlVersionPacked_ = 0u;

    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (ctx_)
    {
        ctx_->MarkDeviceLost(reason);
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
}

void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=runtime_loss
    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    const uint32_t minHeight = std::max<uint32_t>(static_cast<uint32_t>(k.scissorY1) + 1u, pending_->batchBbox.y1);

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    const GSZbufReg zbufReg{k.zbp, k.zpsm, k.zmask != 0u};
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && k.zte != 0u) ? &zbufReg : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    // 1) 上传批顶点至环形 VBO（溢出时显式转入独立 drawSpillVbo_，绝不越界回绕）
    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    // 2) 设置批级 uniform（参数级去重）
    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = (cfg_.enableDepthTest && k.zte != 0u) ? 1u : 0u;
    u.alphaScale2x = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha)
                         ? 1u
                         : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    // 3) 参数级去重应用固定管线状态并提交单次 DrawArrays
    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    if (!cfg_.enableDepthTest || k.zte == 0u)
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    pending_->ResetQueue();
}

void GSGlHwBackend::MaybeEmitDiagnosticsLocked() const
{
    if (!cfg_.enableDiagnostics || cfg_.diagnosticsIntervalFrames == 0u)
    {
        return;
    }
    if ((presentFrameCounter_ % cfg_.diagnosticsIntervalFrames) != 0u)
    {
        return;
    }
    const double avgBatch = (diag_.batchesSubmitted > 0u)
                                ? (static_cast<double>(pending_->stats.primsMerged) /
                                   static_cast<double>(diag_.batchesSubmitted))
                                : 0.0;
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
}

#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 零 GPU 读回，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割上一帧 PBO，再提交本帧显示矩形的异步 PBO ReadPixels + FenceSync
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 首帧或上一帧未完成且未开启非阻塞复帧时，等待当前槽围栏以保证画面有效
        if (!harvested && submitted && !cfg_.pboNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // round3 Q1：阻塞模式（pboNonBlocking==false）下若 PBO 未收割到，必须先把显示区 GPU 脏页拉回
    // hostVram_ 再委托 cpu_->Present，避免回退产出黑帧/旧帧；非阻塞首帧允许回退旧帧。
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

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // round6 R6-1：ReadVram/WriteVram 的 base 契约与 CPU 一致 = GSMem 块单位（256B/块），
        // 直传 ComputeGsPagesForRect（其第一参数即 block 基址，basePage=base>>5）；不再 ×32u。
        // fbp/zbp 属页单位，进入本函数前已由调用侧按帧缓冲寄存器换算。
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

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

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // round6 R6-1：base 为 GSMem 块单位（与 CPU WriteVramUnlocked 直传一致），直传页集计算；
    // 不再 ×32u（fbp/zbp 页单位换算只在帧缓冲/深度寄存器进页集路径做）。
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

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

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlHwBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlHwBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlHwBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlHwBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlHwBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlHwBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlHwBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

void GSGlHwBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    // 本后端经 GSPresentationRequest 取得显示源帧，不持有 GSRegisters 指针；
    // 保留与 CPU/DX11 后端一致的前端绑定入口，当前无额外副作用。
    (void)regs;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlHwBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlHwBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv()
{
    if (!ShouldSelectGSGlHwBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlHwBackend>(LoadGSGlConfigFromEnv());
}
----- END FILE -----


----- FILE: dx11_work/03_impl/round7_selfcheck_gl3.txt -----
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[selfcheck3] STATUS: GSGlHwBackend ready glVer=430 pathMode=2
[selfcheck3] case1_present_pbo@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case1_readvram@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case1_gsmem_ct32@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3:case1_pbo] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=3 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck3] CASE1(PureGPU-PBO): accepted=1 pbo=1 readback_match=1 -> PASS
[selfcheck3] case2_present_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case2_readvram_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case2_gsmem_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case2_present_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck3] case2_readvram_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck3] case2_gsmem_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck3:case2_mixed_pull] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=3 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck3] CASE2(Mixed-Pull): accepted=1 tri=1 host_preserved=1 -> PASS
[selfcheck3] case3_readvram_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck3] case3_gsmem_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck3] case3_readvram_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] case3_gsmem_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3:case3_nonzero_base] diag: gpuAccepted=0 cpuFallback=0 batches=0 verts=0 pboReadbacks=0 pboWaits=0 uploadBytes=0 readbackBytes=0
[selfcheck3] CASE3(NonZero-Base): host_preserved=1 tri_match=1 -> PASS
[selfcheck3] CASE4(Strip-4v)@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] readvram@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] gsmem@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3:CASE4(Strip-4v)] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=6 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck3] CASE4(Strip-4v): accepted=1 pixel_match=1 -> PASS
[selfcheck3] CASE5(Sprite-2v)@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] readvram@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3] gsmem@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck3:CASE5(Sprite-2v)] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=6 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck3] CASE5(Sprite-2v): accepted=1 pixel_match=1 -> PASS
[selfcheck3] STATUS: PASS
EXIT=0

----- END FILE -----


----- FILE: dx11_work/03_impl/round7_selfcheck_hw.txt -----
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[selfcheck_hw] STATUS: GSGlHwBackend ready glVer=430 pathMode=2
[selfcheck_hw] case1_present_pbo@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw] case1_readvram@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw] case1_gsmem_ct32@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw:case1_pbo] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=3 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck_hw] CASE1(PureGPU-PBO): accepted=1 pbo=1 readback_match=1 -> PASS
[selfcheck_hw] case2_present_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw] case2_readvram_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw] case2_gsmem_tri@(120,120) RGBA=(255,60,60,255) raw=0xFF3C3CFF
[selfcheck_hw] case2_present_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck_hw] case2_readvram_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck_hw] case2_gsmem_host@(10,10) RGBA=(153,102,51,255) raw=0xFF336699
[selfcheck_hw:case2_mixed_pull] diag: gpuAccepted=1 cpuFallback=0 batches=1 verts=3 pboReadbacks=1 pboWaits=1 uploadBytes=262144 readbackBytes=268544
[selfcheck_hw] CASE2(Mixed-Pull): accepted=1 tri=1 host_preserved=1 -> PASS
[selfcheck_hw] STATUS: PASS
EXIT=0

----- END FILE -----


----- FILE: dx11_work/03_impl/round7_selfcheck_compare.txt -----
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] A_Solid: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] B_Textured: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[gs:prim] idx=2 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[gs:prim] idx=3 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[compare] C_ABE: glActive=1 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=4 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[GS-GL] Created offscreen WGL Core context 4.4.
[GS-GL] Caps: GL 4.3 (4.3.0 - Build 20.19.15.4531) | Vendor='Intel' | Renderer='Intel(R) HD Graphics 4400' | GLSL='4.30 - Build 20.19.15.4531' | HW=1 | Adopted=0 | imageStore=1 | persistentMap=1 | texBarrier=1 | sRGB=1 | resetStatus=1 | maxTex=16384 | maxTBO=134217728
[compare] D_xyOffset: glActive=1 accepted=1 fallback=0 diff=0/65536 -> PASS
[compare] STATUS: PASS
EXIT=0

----- END FILE -----


----- FILE: dx11_work/03_impl/round7_selfcheck_gl1.txt -----
[selfcheck2] STATUS: GL backend ready renderer=Intel(R) HD Graphics 4400 version=4.3.0 - Build 20.19.15.4531
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=1 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x20000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
EXIT=0

----- END FILE -----


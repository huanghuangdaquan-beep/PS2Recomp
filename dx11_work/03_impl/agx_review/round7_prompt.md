# round7 agx 审查请求（round5 实现落库：commit d582a97，父 df47836，分支 feat/dx11-gs-backend）

## 0. 背景与硬约束

- 仓库：PS2 重编译运行时；本轮送审提交 `d582a97`（父 `df47836`，分支 `feat/dx11-gs-backend`）；送审 diff = `git diff df47836..d582a97 -- ps2xRuntime`（13 文件，+1241/-79，无删除）。另含新建自检 harness `dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` 与自检日志（已入库，见 §C）。
- 语言/平台：C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，Direct3D 11。
- GS 后端接口（16 个纯虚方法，以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：`Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`。
- GSMem swizzle / PSM 寻址在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.*`、`ps2_gs_psm*.h` 的 `TargetPixelOffset / BlockOffset / PixelStorageTraits / ReadCT32/ReadCT24/ReadCT16/ReadCT16S/ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH`）。
- 目标硬件：Intel i3-4170（Haswell 2C4T 3.70GHz，AVX2 仅 opt-in 探针，基线 x86-64-v2）+ HD4400 核显（GL 4.3，驱动 20.19.15.4531，无独显）+ 12GB DDR3-1333 UMA（带宽口径 ≈20.8GB/s）。禁止脱离此口径给优化。
- 通用性红线：禁止游戏名/固定 guest 地址/固定图元序列/固定纹理尺寸特化；硬编码只允许能力探测开关或 CPU 回退路径；保留探测、回退与旧路径 kill-switch；新路径默认行为与现有保守口径一致。
- 已被证伪、不得重做方向：std140 UBO 替 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以仓库源码为准：ZMSK 极性见 DX11 eval（`!zmask || ztst!=1` reject）；反深度归一化未完成前 GEQUAL/GREATER 不套用。
- 本轮未删除/清空/覆盖任何既有文件；未翻任何默认开关：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0`；既有 `PS2X_DX11_TEXTURE_SAMPLE=1` 保持不变。诊断性开开关跑测仅一次性，未写入默认。

## 1. 本轮落地的三个收窄项（对照 round5 取码裁决实现）

### A① DX11 staging + EVENT 异步回读（`PS2X_DX11_ASYNC_PULL` 默认 0）
- 单 `readStaging_` 改为双槽 `std::array<StagingSlot,2> slots_`，每槽含 `staging` / `eventQuery`(D3D11_QUERY_EVENT) / `pages` / `inFlight` / `seq`。
- 公开方法：`PullGpuAsync()` / `PullGpuMaskedAsync(mask)` / `HasInFlightPull()`；私有 `submitCopyToSlot / harvestSlot / harvestInOrder / releaseStagingSlots / handleDeviceLost`。
- 同步路径 `pullGpuInternal`：先 `harvestInOrder(wait=true)` 排干全部在途异步槽，再同步回拷剩余脏页；`PullGpuMasked(mask)` 同口径可与 mask 求交。
- 异步路径 `pullGpuAsyncInternal`：非阻塞收旧槽（DONOTWAIT，`DXGI_ERROR_WAS_STILL_DRAWING` 仅算未就绪不判丢失）；空闲槽提交 CopyResource/CopySubresourceRegion + `End(eventQuery)` + Flush；双槽全忙则 skip 不回拷整帧 4MiB。
- 按 `seq` 升序收割；主机新写入页从在途槽剔除（`PushGpu` / `WriteVram`），收割时再剔 `hostNewer_`；设备丢失走 `handleDeviceLost → MarkLost` 粘性失活并释放 COM。
- backend 落点：Submit 回退分支、LoadClut、BeginTransfer、Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram 回拷后粘性检查；Present 内 `useAsyncPull = config_.asyncPull && !config_.enableCompare`。
- 统计：`asyncSubmitCalls / asyncHarvestCalls / asyncPendingSkips / asyncBusySkips`。

### B② DX11 CLUT 采样（`gs_dx11_clut_state.*`；`PS2X_DX11_CLUT_SAMPLE / CLUT_CSM2` 默认 0）
- 新增 512×clutSlots `R32_UINT` 环形 CLUT 纹理（t0）+ 512 项持久化 shadow CLUT；`R8_UINT` 索引纹理缓存（t2，LRU 16 槽，同尺寸复用纹理）。
- 能力探测：`CheckFormatSupport` 核实 R32_UINT / R8_UINT 的 TEXTURE2D + SHADER_LOAD；失败仅粘性关闭 CLUT，不触发整卡 OnDeviceLost。
- `LoadClut`：CLD(0..5) / CSM(1/2) / CPSM / CSA / CBW/COU/COV 解码；CSM1 写 shadow，CSM2 按 `cbw/cou/cov` 线性读出临时槽；T8/T4 索引与 TEXA(ta0/ta1/aem) 展开在 HLSL。
- `EnsureIndexedTexSrv`：经仓库 GSMem `ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH` 解 swizzle 写线性 R8 缓冲上传，不在 HLSL 重复 swizzle。
- 后端接线：`PendingBatch` 补 `clutSlot/clutEpoch`；`DrawStateSig` 补 `texClutCbw/texClutCov/clutSlot/clutEpoch`；Submit 索引纹理预检（CSM2 槽按需更新 + R8 索引纹理就绪校验）；失败仅粘性回退本图元到 CPU。
- CB `flags[2]`：bit0=CSM2、bit1=USE_IDXTEX；`flags[3]=0`；`sizeof(GsDrawCbCpu)==416` 不变；`nullSrv` 单指针越界改 `nullSrvs[4]={}`。
- eval 准入：CPSM 合法、CSM2 需 `enableCsm2Clut` 且 `cbw≠0`、宽高 ≤1024。

### D⑤ 新建 `smoke/dx11_compare_selfcheck.cpp`（CPU 参考后端 vs GSDx11Backend，6 用例）
- 同一份 4MiB VRAM 口径、同一组 GSBatch，CPU 参考 vs DX11；Submit→Flush→Present 后逐像素比较帧矩形 CT32（256×256=65536 像素）。
- 用例：A 纯色三角 / B CT32 纹理 / C T8+CLUT / D ABE 混合 / E xyoffset 非零 / F Z 写测（zmask=0）；每 Case 输出差异像素数/总数、首差异坐标、DX11 active/accepted/fallback 计数。
- 源码全文见 §D；真实跑测输出见 §C。

## §A. `git diff df47836..d582a97 -- ps2xRuntime --stat`

```
 ps2xRuntime/CMakeLists.txt                         |   1 +
 ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h      |   5 +
 ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h        |   4 +
 ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h            |   1 +
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp     | 235 ++++++++--
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp  | 474 +++++++++++++++++++++
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h    | 131 ++++++
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp      |   2 +
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp         |  20 +
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp        | 299 ++++++++++++-
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h          |  59 ++-
 ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl |  15 +-
 ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl     |  74 +++-
 13 files changed, 1241 insertions(+), 79 deletions(-)
```

## §B. 完整源码 diff 原文（`git diff df47836..d582a97 -- ps2xRuntime`）


`diff
diff --git a/ps2xRuntime/CMakeLists.txt b/ps2xRuntime/CMakeLists.txt
index 5cf5409..61a8f38 100644
--- a/ps2xRuntime/CMakeLists.txt
+++ b/ps2xRuntime/CMakeLists.txt
@@ -411,6 +411,7 @@ endif()
 if(WIN32 AND PS2X_ENABLE_DX11)
     target_sources(ps2_runtime PRIVATE
         src/lib/gs/dx11/gs_dx11_backend.cpp
+        src/lib/gs/dx11/gs_dx11_clut_state.cpp
         src/lib/gs/dx11/gs_dx11_config.cpp
         src/lib/gs/dx11/gs_dx11_device.cpp
         src/lib/gs/dx11/gs_dx11_eval.cpp
diff --git a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
index 579fcd1..afe87c0 100644
--- a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
+++ b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
@@ -21,6 +21,7 @@ class GSDx11Device;
 class GSDx11Vram;
 class GSDx11Shaders;
 class GSDx11RingBuffer;
+class GSDx11ClutState;
 
 class GSDx11Backend final : public GSRasterBackend
 {
@@ -73,6 +74,8 @@ private:
         GSPrimitiveBatch batch{};
         GSDx11BlendMapping blend{};
         GSDx11Bbox bbox{};
+        uint32_t clutSlot = 0u;  // 锁定提交时刻的 CLUT 槽号，禁止跨 CLUT 合批
+        uint32_t clutEpoch = 0u; // 锁定提交时刻的 CLUT 失效序号
     };
 
     bool TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept;
@@ -93,6 +96,7 @@ private:
     std::unique_ptr<GSDx11Shaders> shaders_;
     std::unique_ptr<GSDx11RingBuffer> vertexRing_;
     std::unique_ptr<GSDx11RingBuffer> constRing_;
+    std::unique_ptr<GSDx11ClutState> clutState_;
 
     std::vector<PendingBatch> pending_;
     GSDx11PageSet batchColorPages_{};
@@ -107,6 +111,7 @@ private:
     uint64_t vramWriteEpoch_ = 0ull;
     uint64_t clutMemoEpoch_ = 0ull;
     uint32_t clutSlotCursor_ = 0u;
+    uint32_t clutEpoch_ = 1u;
 
     uint64_t acceptedCount_ = 0ull;
     uint64_t fallbackCount_ = 0ull;
diff --git a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
index 5629ce0..f4bf836 100644
--- a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
+++ b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
@@ -77,10 +77,14 @@ struct GSDx11Config
     bool enableTextureSampling = true;  // PS2X_DX11_TEXTURE_SAMPLE: 0..1
     // R2-4：CLUT 256×1 查找表采样（T8/T4 索引）；round2-fix 仍默认 OFF（调色板路径未验）。
     bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1
+    bool enableCsm2Clut = false;        // PS2X_DX11_CLUT_CSM2: 0..1（默认 0，CSM2 保守回退 CPU）
     // R2-4：放开混合门（走已有 mapBlend/blend state）；round2-fix 默认 ON，不支持组合仍回退。
     bool hwBlendOpen = false;           // PS2X_DX11_HW_BLEND: 0..1（混合未实测前保守默认关）
     // R2-5：Present 仅回拷显示区域/无 GPU 脏页时跳过 PullGpu；PS2X_DX11_REGION_PULL=0 恢复整块回拷。
     bool regionPresentPull = true;
+    // Q1：Present 显示路径用双 staging + EVENT 非阻塞异步回读；其他路径/回放比对强制同步。
+    //       PS2X_DX11_ASYNC_PULL=1 放开；默认 0 保守同步路径不变。enableCompare 开启时强制同步。
+    bool asyncPull = false;
     // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
     bool statsLogging = false;
 };
diff --git a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
index 5c9a607..7c5382c 100644
--- a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
+++ b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
@@ -98,6 +98,7 @@ struct GSDx11EvalContext
     bool enableHwBlend = false; // 一期默认 false，待实测风险闭环后再放开
     bool enableTextureSample = false; // R2-4：只读采样副本路径开关，默认 false
     bool enableClutSample = false;    // P1-1：CLUT 索引采样开关，默认关（调色板路径未验）
+    bool enableCsm2Clut = false;      // Q2：CSM2 硬件混合 CLUT 开关，默认关（保守回退 CPU）
     bool hasZ = false;
 
     uint32_t fbp = 0;
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
index 0ee25bd..3feaf19 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
@@ -8,6 +8,7 @@
 #include "gs_dx11_ring.h"
 #include "gs_dx11_shaders.h"
 #include "gs_dx11_vram.h"
+#include "gs_dx11_clut_state.h"
 #include "runtime/gs/dx11/gs_dx11_regs.h"
 #include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
 #include "runtime/gs/gs_cpu_backend.h"
@@ -53,6 +54,12 @@ struct alignas(16) GsDrawCbCpu
 static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
 static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");
 
+bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
+{
+    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
+           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
+}
+
 // 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。
 
 // P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
@@ -100,6 +107,8 @@ struct DrawStateSig
     // 纹理基址/尺寸/CLUT 族
     uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
     uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
+    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
+    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
     // 纹理寻址 clamp
     uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
     // texa / tex1
@@ -125,6 +134,8 @@ struct DrawStateSig
                tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
                tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
                tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
+               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
+               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
                clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
                alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
                scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
@@ -137,7 +148,7 @@ struct DrawStateSig
     }
 };
 
-DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch) noexcept
+DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
 {
     const auto &gs = batch.state.context;
     const GSDecodedTestReg test = DecodeTestReg(gs.test);
@@ -152,6 +163,10 @@ DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch) noexcept
     s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
     s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
     s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
+    s.texClutCbw = batch.state.texclut.cbw;
+    s.texClutCov = batch.state.texclut.cov;
+    s.clutSlot = clutSlot;
+    s.clutEpoch = clutEpoch;
     s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                   (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                   (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
@@ -198,7 +213,7 @@ DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch) noexcept
 
 // 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
 void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
-                     uint32_t clutSlotCursor) noexcept
+                     uint32_t clutSlot, bool useIdxTex) noexcept
 {
     const auto &st = b.state;
     const auto &gs = st.context;
@@ -224,7 +239,10 @@ void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbo
     cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                   (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                   (st.prim.fst ? 64u : 0u);
-    cb.flags[1] = clutSlotCursor;
+    cb.flags[1] = clutSlot;
+    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
+    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
+    cb.flags[3] = 0u;
     cb.bbox[0] = static_cast<uint32_t>(box.minX);
     cb.bbox[1] = static_cast<uint32_t>(box.minY);
     cb.bbox[2] = static_cast<uint32_t>(box.maxX);
@@ -263,6 +281,7 @@ GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
 GSDx11Backend::~GSDx11Backend()
 {
     FlushPending();
+    if (clutState_) clutState_->Shutdown();
     if (constRing_) constRing_->Shutdown();
     if (vertexRing_) vertexRing_->Shutdown();
     if (shaders_) shaders_->Shutdown();
@@ -311,6 +330,13 @@ bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexce
         std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
         return false;
     }
+
+    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
+    clutState_ = std::make_unique<GSDx11ClutState>();
+    if (config_.enableClutSample)
+    {
+        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
+    }
     return true;
 }
 
@@ -356,6 +382,7 @@ void GSDx11Backend::Reset()
     // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
     if (dxReady_ && !deviceLost_)
     {
+        if (clutState_) clutState_->Reset();
         if (vertexRing_) vertexRing_->EndFrame();
         if (constRing_) constRing_->EndFrame();
         if (vram_) vram_->Reset();
@@ -373,7 +400,9 @@ void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitive
     // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
     ctx.enableHwBlend = config_.hwBlendOpen;
     ctx.enableTextureSample = config_.enableTextureSampling;
-    ctx.enableClutSample = config_.enableClutSample;
+    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
+    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
+    ctx.enableCsm2Clut = config_.enableCsm2Clut;
     // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
     const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
     ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
@@ -416,19 +445,64 @@ void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
     {
         FlushPending();
         if (vram_) vram_->PullGpu();
+        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
+        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
         ++fallbackCount_;
         const size_t rIdx = static_cast<size_t>(res.reason);
         if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
         if (cpu_) cpu_->Submit(batch);
         if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
         ++vramWriteEpoch_;
+        clutMemoValid_ = false;
+        if (clutState_) clutState_->InvalidateVramCache();
         return;
     }
 
+    uint32_t drawClutSlot = clutSlotCursor_;
+    uint32_t drawClutEpoch = clutEpoch_;
+
+    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
+    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
+    const auto &st = batch.state;
+    const auto &gs = st.context;
+    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
+    {
+        bool clutOk = (clutState_ && clutState_->Ready());
+        if (clutOk && gs.tex0.csm != 0u)
+        {
+            FlushPending();
+            if (vram_) vram_->PullGpu();
+            clutOk = clutState_->EnsureCsm2ForDraw(
+                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
+            if (clutOk)
+            {
+                clutSlotCursor_ = drawClutSlot;
+                clutEpoch_ = drawClutEpoch;
+            }
+        }
+        if (clutOk)
+        {
+            clutOk = (clutState_->EnsureIndexedTexSrv(
+                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
+        }
+        if (!clutOk)
+        {
+            FlushPending();
+            if (vram_) vram_->PullGpu();
+            ++fallbackCount_;
+            if (cpu_) cpu_->Submit(batch);
+            if (vram_) vram_->HostNewer().setAll();
+            ++vramWriteEpoch_;
+            clutMemoValid_ = false;
+            if (clutState_) clutState_->InvalidateVramCache();
+            return;
+        }
+    }
+
     const GSDx11Bbox box = computePrimBbox(batch);
     const GSDx11BlendMapping bm = mapBlend(
         batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
-    pending_.push_back(PendingBatch{batch, bm, box});
+    pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
 
     auto estimateColorPages = [&](const GSDx11Bbox &b) {
         // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
@@ -475,11 +549,28 @@ void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
     }
 
     FlushPending();
-    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
+    }
     if (cpu_) cpu_->LoadClut(tex0, texclut);
 
-    // CLUT 槽环登记（config_.clutSlots 槽；GPU CLUT 纹理上传待后续纹理路径解锁【实现待定】）
-    clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
+    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
+    {
+        uint32_t newSlot = clutSlotCursor_;
+        uint32_t newEpoch = clutEpoch_;
+        if (clutState_->LoadClut(tex0, texclut, static_cast<uint32_t>(vramWriteEpoch_), newSlot, newEpoch))
+        {
+            clutSlotCursor_ = newSlot;
+            clutEpoch_ = newEpoch;
+        }
+    }
+    else
+    {
+        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
+        ++clutEpoch_;
+    }
     lastClutTex0_ = tex0;
     lastClutReg_ = texclut;
     clutMemoEpoch_ = vramWriteEpoch_;
@@ -493,13 +584,16 @@ void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
     if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
     {
         vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
     }
-    if (cpu_) cpu_->BeginTransfer(command);
     if (command.direction == 0u || command.direction == 2u)
     {
         if (vram_) vram_->HostNewer().setAll();
         ++vramWriteEpoch_;
+        clutMemoValid_ = false;
+        if (clutState_) clutState_->InvalidateVramCache();
     }
+    if (cpu_) cpu_->BeginTransfer(command);
 }
 
 void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
@@ -509,6 +603,8 @@ void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
     if (cpu_) cpu_->UploadImage(data, sizeBytes);
     if (vram_) vram_->HostNewer().setAll();
     ++vramWriteEpoch_;
+    clutMemoValid_ = false;
+    if (clutState_) clutState_->InvalidateVramCache();
 }
 
 void GSDx11Backend::Flush()
@@ -528,6 +624,7 @@ void GSDx11Backend::TextureFlush()
     std::lock_guard<std::recursive_mutex> lock(mtx_);
     FlushPending();
     clutMemoValid_ = false;
+    if (clutState_) clutState_->InvalidateVramCache();
     if (cpu_) cpu_->TextureFlush();
     // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
     if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
@@ -548,6 +645,7 @@ void GSDx11Backend::Sync(GSSyncReason reason)
          reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
     {
         vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
         gpuWroteSinceSync_ = false;
     }
     if (cpu_) cpu_->Sync(reason);
@@ -565,15 +663,20 @@ PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
         // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
         if (vram_)
         {
+            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
+            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
             if (config_.regionPresentPull)
             {
                 const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
-                vram_->PullGpuMasked(dispPages);
+                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
+                else vram_->PullGpuMasked(dispPages);
             }
             else
             {
-                vram_->PullGpu();
+                if (useAsyncPull) vram_->PullGpuAsync();
+                else vram_->PullGpu();
             }
+            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
             gpuWroteSinceSync_ = false;
         }
         if (vertexRing_) vertexRing_->EndFrame();
@@ -587,12 +690,18 @@ bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
     std::lock_guard<std::recursive_mutex> lock(mtx_);
     // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
     FlushPending();
-    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
+    }
     const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
     if (ok && vram_)
     {
         vram_->HostNewer().setAll();
         ++vramWriteEpoch_;
+        clutMemoValid_ = false;
+        if (clutState_) clutState_->InvalidateVramCache();
     }
     return ok;
 }
@@ -600,7 +709,11 @@ bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
 uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
 {
     std::lock_guard<std::recursive_mutex> lock(mtx_);
-    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
+    }
     if (cpu_) cpu_->Flush();
     return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
 }
@@ -609,7 +722,12 @@ uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint3
 {
     std::lock_guard<std::recursive_mutex> lock(mtx_);
     // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
-    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("ReadVram device lost");
+        gpuWroteSinceSync_ = false;
+    }
     if (cpu_) cpu_->Flush();
     return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
 }
@@ -618,13 +736,20 @@ void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t
 {
     std::lock_guard<std::recursive_mutex> lock(mtx_);
     FlushPending();
-    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
+        gpuWroteSinceSync_ = false;
+    }
     // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
     if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
     if (vram_)
     {
         vram_->HostNewer().setAll();
         ++vramWriteEpoch_;
+        clutMemoValid_ = false;
+        if (clutState_) clutState_->InvalidateVramCache();
     }
 }
 
@@ -632,7 +757,12 @@ void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
 {
     std::lock_guard<std::recursive_mutex> lock(mtx_);
     // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
-    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
+    if (vram_ && dxReady_ && !deviceLost_)
+    {
+        vram_->PullGpu();
+        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("SnapshotVram device lost");
+        gpuWroteSinceSync_ = false;
+    }
     if (cpu_) cpu_->SnapshotVram(out);
 }
 
@@ -676,6 +806,17 @@ bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
     const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
     const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
 
+    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
+    ID3D11ShaderResourceView *clutSrv = nullptr;
+    ID3D11ShaderResourceView *idxSrv = nullptr;
+    if (isIndexed)
+    {
+        if (!clutState_ || !clutState_->Ready()) return false;
+        clutSrv = clutState_->ClutSrv();
+        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
+        if (clutSrv == nullptr || idxSrv == nullptr) return false;
+    }
+
     GsDrawCbCpu cb{};
     cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
     cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
@@ -694,7 +835,9 @@ bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
     cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                   (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                   (st.prim.fst ? 64u : 0u);
-    cb.flags[1] = clutSlotCursor_;
+    cb.flags[1] = item.clutSlot;
+    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (isIndexed ? 2u : 0u);
+    cb.flags[3] = 0u;
     cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
     cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
     cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
@@ -738,15 +881,14 @@ bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
     ctx->PSSetSamplers(0u, 1u, &pointSamp);
     ctx->PSSetSamplers(1u, 1u, &linSamp);
 
-    // P1-1：t1 绑只读纹理镜像（CopyResource 自 vram gpuBuf）；CLUT t0 仍空，
-    // enableClutSample 默认关，T8/T4 索引纹理继续回退 CPU。
-    ID3D11ShaderResourceView *nullSrv = nullptr;
-    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
-    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
-    {
-        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
-        ctx->PSSetShaderResources(1u, 1u, &texSrv);
-    }
+    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
+    ID3D11ShaderResourceView *srvs[4] = {
+        clutSrv,
+        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
+        idxSrv,
+        nullptr,
+    };
+    ctx->PSSetShaderResources(0u, 4u, srvs);
 
     if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
     {
@@ -767,7 +909,8 @@ bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
 
     // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
     vram_->UnbindUav();
-    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
+    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
+    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
     return true;
 }
 
@@ -782,6 +925,19 @@ bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, siz
     const PendingBatch &first = items[start];
     const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
 
+    const auto &gSt = first.batch.state;
+    const auto &gGs = gSt.context;
+    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
+    ID3D11ShaderResourceView *gClutSrv = nullptr;
+    ID3D11ShaderResourceView *gIdxSrv = nullptr;
+    if (gIsIndexed)
+    {
+        if (!clutState_ || !clutState_->Ready()) return false;
+        gClutSrv = clutState_->ClutSrv();
+        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
+        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
+    }
+
     GSDx11RingSlice vSlice{}, cSlice{};
     if (!vertexRing_->Alloc(vertCount, vSlice)) return false;
     if (!constRing_->Alloc(1u, cSlice))
@@ -791,7 +947,7 @@ bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, siz
     }
 
     GsDrawCbCpu cb{};
-    FillCbFromBatch(cb, first.batch, first.bbox, clutSlotCursor_);
+    FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed);
     std::memcpy(cSlice.mapped, &cb, sizeof(cb));
 
     auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
@@ -820,14 +976,13 @@ bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, siz
     ctx->PSSetSamplers(0u, 1u, &pointSamp);
     ctx->PSSetSamplers(1u, 1u, &linSamp);
 
-    // P1-1：t1 绑只读纹理镜像；CLUT t0 仍空。
-    ID3D11ShaderResourceView *nullSrv = nullptr;
-    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
-    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
-    {
-        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
-        ctx->PSSetShaderResources(1u, 1u, &texSrv);
-    }
+    ID3D11ShaderResourceView *srvs[4] = {
+        gClutSrv,
+        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
+        gIdxSrv,
+        nullptr,
+    };
+    ctx->PSSetShaderResources(0u, 4u, srvs);
 
     if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
     {
@@ -849,7 +1004,8 @@ bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, siz
 
     // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
     vram_->UnbindUav();
-    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
+    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
+    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
     return true;
 }
 
@@ -887,11 +1043,11 @@ void GSDx11Backend::FlushPending() noexcept
         size_t i = 0u;
         while (i < pending_.size())
         {
-            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch);
+            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
             size_t e = i + 1u;
             while (e < pending_.size())
             {
-                if (MakeDrawStateSig(pending_[e].batch) != key) break;
+                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                 // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                 // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                 // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
@@ -974,6 +1130,7 @@ void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
     deviceLost_ = true;
     dxReady_ = false;
     std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
+    if (clutState_) clutState_->Shutdown();
     if (constRing_) constRing_->Shutdown();
     if (vertexRing_) vertexRing_->Shutdown();
     if (shaders_) shaders_->Shutdown();
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp
new file mode 100644
index 0000000..8b0cf47
--- /dev/null
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp
@@ -0,0 +1,474 @@
+// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp
+// Q2：CLUT 512 项环形 R32_UINT 纹理 + R8_UINT 索引纹理缓存。
+// 索引/调色板像素一律走仓库 GSMem ReadP8/ReadP4/ReadCT32/ReadCT16 等访问器，
+// 保证与 CPU 后端 swizzle 口径零偏差；不在 HLSL 重复实现 swizzle。
+#include "gs_dx11_clut_state.h"
+
+#include "gs_dx11_device.h"
+#include "runtime/gs/ps2_gs_memory.h"
+
+#include <algorithm>
+#include <cstdio>
+#include <cstring>
+
+namespace
+{
+bool IsT4Family(uint8_t psm) noexcept
+{
+    return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
+}
+
+bool IsClut16Psm(uint32_t cpsm) noexcept
+{
+    return cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
+}
+
+// 将 16-bit RGBA5551 打包为 R32_UINT：低 24 位存展开 RGB8，bit24 保留原始 1-bit Alpha。
+// Alpha 的 ta0/ta1/aem 展开延迟到 HLSL，避免只改 TEXA 不重发 LoadClut 时颜色过时。
+inline uint32_t PackClut16ToR32(uint32_t raw16) noexcept
+{
+    const uint32_t r = (raw16 & 0x1Fu) << 3u;
+    const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
+    const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
+    const uint32_t aBit = (raw16 >> 15u) & 1u;
+    return r | (g << 8u) | (b << 16u) | (aBit << 24u);
+}
+} // namespace
+
+void GSDx11ClutState::MarkStickyFallback(const char *reason) noexcept
+{
+    stickyFallback_ = true;
+    ready_ = false;
+    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "clut_fallback");
+}
+
+bool GSDx11ClutState::Initialize(GSDx11Device &device, const uint8_t *hostVram,
+                                 uint32_t vramSize, uint32_t clutSlots) noexcept
+{
+    Shutdown();
+    device_ = &device;
+    hostVram_ = hostVram;
+    vramSize_ = vramSize;
+    clutSlots_ = std::clamp<uint32_t>(clutSlots, 8u, 256u);
+    stickyFallback_ = false;
+    lastError_[0] = '\0';
+
+    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
+        hostVram_ == nullptr || vramSize_ == 0u)
+    {
+        MarkStickyFallback("Device or hostVram not ready");
+        return false;
+    }
+
+    ID3D11Device *dev = device.Device();
+
+    // 能力探测：核实 HD 4400 / 目标驱动支持 R32_UINT 与 R8_UINT 的 2D Texture Load
+    UINT sup32 = 0u;
+    UINT sup8 = 0u;
+    const UINT reqFlags = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_LOAD;
+    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R32_UINT, &sup32)) || (sup32 & reqFlags) != reqFlags)
+    {
+        MarkStickyFallback("DXGI_FORMAT_R32_UINT Texture2D Load unsupported");
+        return false;
+    }
+    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R8_UINT, &sup8)) || (sup8 & reqFlags) != reqFlags)
+    {
+        MarkStickyFallback("DXGI_FORMAT_R8_UINT Texture2D Load unsupported");
+        return false;
+    }
+
+    // 创建 512 x clutSlots R32_UINT 环形 CLUT 纹理（默认 512x64x4B = 128 KiB）
+    D3D11_TEXTURE2D_DESC td{};
+    td.Width = kEntriesPerSlot;
+    td.Height = clutSlots_;
+    td.MipLevels = 1u;
+    td.ArraySize = 1u;
+    td.Format = DXGI_FORMAT_R32_UINT;
+    td.SampleDesc.Count = 1u;
+    td.Usage = D3D11_USAGE_DEFAULT;
+    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
+
+    std::vector<uint32_t> initZeros(static_cast<size_t>(kEntriesPerSlot) * clutSlots_, 0u);
+    D3D11_SUBRESOURCE_DATA initData{};
+    initData.pSysMem = initZeros.data();
+    initData.SysMemPitch = kEntriesPerSlot * sizeof(uint32_t);
+
+    if (FAILED(dev->CreateTexture2D(&td, &initData, clutTex_.GetAddressOf())))
+    {
+        MarkStickyFallback("CreateTexture2D(clutTex) failed");
+        return false;
+    }
+
+    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
+    srvd.Format = DXGI_FORMAT_R32_UINT;
+    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
+    srvd.Texture2D.MipLevels = 1u;
+    if (FAILED(dev->CreateShaderResourceView(clutTex_.Get(), &srvd, clutSrv_.GetAddressOf())))
+    {
+        MarkStickyFallback("CreateShaderResourceView(clutSrv) failed");
+        clutTex_.Reset();
+        return false;
+    }
+
+    shadowClut_.fill(0u);
+    currentSlot_ = 0u;
+    clutEpoch_ = 1u;
+    hasUploadedAny_ = false;
+    cbp0Valid_ = false;
+    cbp1Valid_ = false;
+    csm2MemoValid_ = false;
+    ready_ = true;
+    return true;
+}
+
+void GSDx11ClutState::Shutdown() noexcept
+{
+    for (auto &e : idxCache_)
+    {
+        e.srv.Reset();
+        e.tex.Reset();
+        e.valid = false;
+        e.allocW = 0u;
+        e.allocH = 0u;
+    }
+    clutSrv_.Reset();
+    clutTex_.Reset();
+    scratchIdx_.clear();
+    device_ = nullptr;
+    ready_ = false;
+}
+
+void GSDx11ClutState::Reset() noexcept
+{
+    shadowClut_.fill(0u);
+    currentSlot_ = 0u;
+    ++clutEpoch_;
+    hasUploadedAny_ = false;
+    cbp0_ = 0u;
+    cbp1_ = 0u;
+    cbp0Valid_ = false;
+    cbp1Valid_ = false;
+    csm2MemoValid_ = false;
+    InvalidateVramCache();
+}
+
+void GSDx11ClutState::InvalidateVramCache() noexcept
+{
+    // VRAM 内容变更使索引纹理缓存与 CSM2 备忘录失效；shadowClut_ 保留直到下次 CLD 加载
+    for (auto &e : idxCache_)
+    {
+        e.valid = false;
+    }
+    csm2MemoValid_ = false;
+}
+
+uint32_t GSDx11ClutState::ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw,
+                                              uint32_t x, uint32_t y) const noexcept
+{
+    if (hostVram_ == nullptr) return 0u;
+    const uint32_t safeBw = (bw == 0u) ? 1u : bw;
+    // GSMem Read* 形参为非 const u8*（只读不写），此处去 const 适配既有签名，不改 GSMem。
+    uint8_t *vram = const_cast<uint8_t*>(hostVram_);
+    switch (cpsm)
+    {
+    case GS_PSM_CT32:
+        return GSMem::ReadCT32(vram, cbp, safeBw, x, y);
+    case GS_PSM_CT24:
+        return GSMem::ReadCT24(vram, cbp, safeBw, x, y);
+    case GS_PSM_CT16:
+        return PackClut16ToR32(GSMem::ReadCT16(vram, cbp, safeBw, x, y));
+    case GS_PSM_CT16S:
+        return PackClut16ToR32(GSMem::ReadCT16S(vram, cbp, safeBw, x, y));
+    default:
+        return 0u;
+    }
+}
+
+uint8_t GSDx11ClutState::ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw,
+                                          uint32_t x, uint32_t y) const noexcept
+{
+    if (hostVram_ == nullptr) return 0u;
+    const uint32_t safeBw = (tbw == 0u) ? 1u : tbw;
+    uint8_t *vram = const_cast<uint8_t*>(hostVram_);
+    switch (psm)
+    {
+    case GS_PSM_T8:  return static_cast<uint8_t>(GSMem::ReadP8(vram, tbp0, safeBw, x, y) & 0xFFu);
+    case GS_PSM_T4:  return static_cast<uint8_t>(GSMem::ReadP4(vram, tbp0, safeBw, x, y) & 0x0Fu);
+    case GS_PSM_T8H: return static_cast<uint8_t>(GSMem::ReadP8H(vram, tbp0, safeBw, x, y) & 0xFFu);
+    case GS_PSM_T4HL:return static_cast<uint8_t>(GSMem::ReadP4HL(vram, tbp0, safeBw, x, y) & 0x0Fu);
+    case GS_PSM_T4HH:return static_cast<uint8_t>(GSMem::ReadP4HH(vram, tbp0, safeBw, x, y) & 0x0Fu);
+    default:         return 0u;
+    }
+}
+
+bool GSDx11ClutState::UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept
+{
+    if (!Ready() || device_ == nullptr || device_->Context() == nullptr || clutTex_ == nullptr)
+        return false;
+
+    D3D11_BOX box{};
+    box.left = 0u;
+    box.right = kEntriesPerSlot;
+    box.top = slot;
+    box.bottom = slot + 1u;
+    box.front = 0u;
+    box.back = 1u;
+
+    device_->Context()->UpdateSubresource(
+        clutTex_.Get(), 0u, &box, entries512, kEntriesPerSlot * sizeof(uint32_t), 0u);
+    hasUploadedAny_ = true;
+    return true;
+}
+
+bool GSDx11ClutState::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
+                               uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
+{
+    if (!Ready()) return false;
+
+    // 1. 解析 CLD 加载门控（0=不加载, 1=总加载, 2=总加载+写CBP0, 3=总加载+写CBP1,
+    //    4=CBP!=CBP0才加载, 5=CBP!=CBP1才加载）
+    bool shouldLoad = false;
+    switch (tex0.cld)
+    {
+    case 0u: shouldLoad = false; break;
+    case 1u: shouldLoad = true; break;
+    case 2u: shouldLoad = true; cbp0_ = tex0.cbp; cbp0Valid_ = true; break;
+    case 3u: shouldLoad = true; cbp1_ = tex0.cbp; cbp1Valid_ = true; break;
+    case 4u:
+        if (!cbp0Valid_ || cbp0_ != tex0.cbp) { shouldLoad = true; cbp0_ = tex0.cbp; cbp0Valid_ = true; }
+        break;
+    case 5u:
+        if (!cbp1Valid_ || cbp1_ != tex0.cbp) { shouldLoad = true; cbp1_ = tex0.cbp; cbp1Valid_ = true; }
+        break;
+    default:
+        shouldLoad = true;
+        break;
+    }
+
+    if (!shouldLoad)
+    {
+        // 若尚未上传过任何槽位，首次强制上传一次当前 shadowClut_，保证 GPU 槽位有效
+        if (!hasUploadedAny_)
+        {
+            if (!UploadClutRow(currentSlot_, shadowClut_.data()))
+            {
+                MarkStickyFallback("Initial CLUT upload failed");
+                return false;
+            }
+        }
+        outSlot = currentSlot_;
+        outEpoch = clutEpoch_;
+        return true;
+    }
+
+    const bool isT4 = IsT4Family(tex0.psm);
+    const uint32_t count = isT4 ? 16u : 256u;
+    const bool clut16 = IsClut16Psm(tex0.cpsm);
+
+    // 2. CSM2（csm != 0）：直接按 texclut(cbw/cou/cov) 线性读出至临时行，不覆盖 CSM1 shadowClut_
+    if (tex0.csm != 0u)
+    {
+        return EnsureCsm2ForDraw(tex0, texclut, vramWriteEpoch, outSlot, outEpoch);
+    }
+
+    // 3. CSM1（csm == 0）：按硬件块内布局写入持久化 512 项 shadowClut_
+    const uint32_t entryMask = clut16 ? 0x1FFu : 0xFFu;
+    const uint32_t csaOffset = clut16
+                                   ? (static_cast<uint32_t>(tex0.csa & 0x1Fu) * 16u)
+                                   : (isT4 ? (static_cast<uint32_t>(tex0.csa & 0xFu) * 16u) : 0u);
+
+    for (uint32_t i = 0u; i < count; ++i)
+    {
+        uint32_t cx = 0u;
+        uint32_t cy = 0u;
+        if (isT4)
+        {
+            // CSM1 T4：8x2 块排列
+            cx = i & 7u;
+            cy = i >> 3u;
+        }
+        else
+        {
+            // CSM1 T8：16x16 排列，硬件 bit3 与 bit4 交换（每 32 项内两段 8 项对调）
+            const uint32_t swiz = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
+            cx = swiz & 0xFu;
+            cy = swiz >> 4u;
+        }
+        const uint32_t packed = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, 1u, cx, cy);
+        shadowClut_[(csaOffset + i) & entryMask] = packed;
+    }
+
+    // 推进槽环并上传 512 项整行（2 KiB），不与前序未完成 Draw 竞争同一槽位
+    currentSlot_ = (currentSlot_ + 1u) % clutSlots_;
+    ++clutEpoch_;
+    if (!UploadClutRow(currentSlot_, shadowClut_.data()))
+    {
+        MarkStickyFallback("UploadClutRow(CSM1) failed");
+        return false;
+    }
+    outSlot = currentSlot_;
+    outEpoch = clutEpoch_;
+    return true;
+}
+
+bool GSDx11ClutState::EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
+                                        uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
+{
+    if (!Ready()) return false;
+
+    const bool hit = csm2MemoValid_ &&
+                     csm2MemoEpoch_ == vramWriteEpoch &&
+                     csm2MemoCbp_ == tex0.cbp &&
+                     csm2MemoCpsm_ == tex0.cpsm &&
+                     csm2MemoPsm_ == tex0.psm &&
+                     csm2MemoCbw_ == texclut.cbw &&
+                     csm2MemoCou_ == texclut.cou &&
+                     csm2MemoCov_ == texclut.cov;
+    if (hit)
+    {
+        outSlot = csm2MemoSlot_;
+        outEpoch = clutEpoch_;
+        return true;
+    }
+
+    const bool isT4 = IsT4Family(tex0.psm);
+    const uint32_t count = isT4 ? 16u : 256u;
+    const uint32_t bw = (texclut.cbw == 0u) ? 1u : static_cast<uint32_t>(texclut.cbw);
+    const uint32_t baseX = static_cast<uint32_t>(texclut.cou) * 16u;
+    const uint32_t baseY = static_cast<uint32_t>(texclut.cov);
+
+    std::array<uint32_t, kEntriesPerSlot> csm2Row{};
+    for (uint32_t i = 0u; i < count; ++i)
+    {
+        csm2Row[i] = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, bw, baseX + i, baseY);
+    }
+
+    currentSlot_ = (currentSlot_ + 1u) % clutSlots_;
+    ++clutEpoch_;
+    if (!UploadClutRow(currentSlot_, csm2Row.data()))
+    {
+        MarkStickyFallback("UploadClutRow(CSM2) failed");
+        return false;
+    }
+
+    csm2MemoValid_ = true;
+    csm2MemoEpoch_ = vramWriteEpoch;
+    csm2MemoCbp_ = tex0.cbp;
+    csm2MemoCpsm_ = tex0.cpsm;
+    csm2MemoPsm_ = tex0.psm;
+    csm2MemoCbw_ = texclut.cbw;
+    csm2MemoCou_ = texclut.cou;
+    csm2MemoCov_ = texclut.cov;
+    csm2MemoSlot_ = currentSlot_;
+
+    outSlot = currentSlot_;
+    outEpoch = clutEpoch_;
+    return true;
+}
+
+ID3D11ShaderResourceView *GSDx11ClutState::EnsureIndexedTexSrv(const GSTex0Reg &tex0,
+                                                               uint16_t width, uint16_t height,
+                                                               uint32_t vramWriteEpoch) noexcept
+{
+    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr)
+        return nullptr;
+    if (width == 0u || height == 0u || width > 1024u || height > 1024u)
+        return nullptr;
+
+    const IdxTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
+    ++useSeq_;
+
+    // 1. 缓存命中检查：同 (tbp0, tbw, psm, w, h, vramWriteEpoch) 直接复用 SRV
+    for (auto &e : idxCache_)
+    {
+        if (e.valid && e.key == key && e.srv != nullptr)
+        {
+            e.lastUseSeq = useSeq_;
+            return e.srv.Get();
+        }
+    }
+
+    // 2. 优先复用同尺寸的失效槽（省去 CreateTexture2D），否则按 LRU 淘汰最旧槽
+    IdxTexEntry *victim = nullptr;
+    for (auto &e : idxCache_)
+    {
+        if (!e.valid && e.tex != nullptr && e.allocW == width && e.allocH == height)
+        {
+            victim = &e;
+            break;
+        }
+    }
+    if (victim == nullptr)
+    {
+        victim = &idxCache_[0];
+        for (auto &e : idxCache_)
+        {
+            if (!e.valid && e.tex == nullptr)
+            {
+                victim = &e;
+                break;
+            }
+            if (e.lastUseSeq < victim->lastUseSeq)
+            {
+                victim = &e;
+            }
+        }
+    }
+
+    // 3. 首次分配或尺寸变化时创建 R8_UINT 2D 纹理与 SRV（失败仅粘性关闭 CLUT）
+    if (victim->tex == nullptr || victim->allocW != width || victim->allocH != height)
+    {
+        victim->srv.Reset();
+        victim->tex.Reset();
+
+        D3D11_TEXTURE2D_DESC td{};
+        td.Width = width;
+        td.Height = height;
+        td.MipLevels = 1u;
+        td.ArraySize = 1u;
+        td.Format = DXGI_FORMAT_R8_UINT;
+        td.SampleDesc.Count = 1u;
+        td.Usage = D3D11_USAGE_DEFAULT;
+        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
+
+        if (FAILED(device_->Device()->CreateTexture2D(&td, nullptr, victim->tex.GetAddressOf())))
+        {
+            MarkStickyFallback("CreateTexture2D(idxTex R8_UINT) failed");
+            return nullptr;
+        }
+
+        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
+        srvd.Format = DXGI_FORMAT_R8_UINT;
+        srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
+        srvd.Texture2D.MipLevels = 1u;
+        if (FAILED(device_->Device()->CreateShaderResourceView(victim->tex.Get(), &srvd, victim->srv.GetAddressOf())))
+        {
+            victim->tex.Reset();
+            MarkStickyFallback("CreateShaderResourceView(idxSrv) failed");
+            return nullptr;
+        }
+        victim->allocW = width;
+        victim->allocH = height;
+    }
+
+    // 4. 经 GSMem 逐像素解 swizzle 写入线性 R8 缓冲并上传至 t2
+    const size_t totalBytes = static_cast<size_t>(width) * height;
+    if (scratchIdx_.size() < totalBytes) scratchIdx_.resize(totalBytes);
+
+    for (uint32_t y = 0u; y < height; ++y)
+    {
+        uint8_t *dstRow = scratchIdx_.data() + static_cast<size_t>(y) * width;
+        for (uint32_t x = 0u; x < width; ++x)
+        {
+            dstRow[x] = ReadIndexedTexel(tex0.psm, tex0.tbp0, tex0.tbw, x, y);
+        }
+    }
+
+    device_->Context()->UpdateSubresource(
+        victim->tex.Get(), 0u, nullptr, scratchIdx_.data(), width, 0u);
+
+    victim->valid = true;
+    victim->key = key;
+    victim->lastUseSeq = useSeq_;
+    return victim->srv.Get();
+}
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h
new file mode 100644
index 0000000..f4c4825
--- /dev/null
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h
@@ -0,0 +1,131 @@
+// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h
+// Q2：DX11 M1 UAV 路径 CLUT 与索引纹理资源管理。
+// 1) 512 x clutSlots R32_UINT 环形 CLUT 纹理（t0）+ 512 项持久化 shadow CLUT；
+// 2) R8_UINT 索引纹理缓存（t2），由 hostVram 经 GSMem 解码上传，避免在 HLSL 重复 swizzle。
+// 资源创建失败仅粘性关闭 CLUT 路径，不触发整卡 OnDeviceLost。
+#pragma once
+
+#include "runtime/gs/gs_types.h"
+
+#include <array>
+#include <cstdint>
+#include <d3d11.h>
+#include <vector>
+#include <wrl/client.h>
+
+class GSDx11Device;
+
+class GSDx11ClutState
+{
+public:
+    static constexpr uint32_t kEntriesPerSlot = 512u;
+    static constexpr uint32_t kIdxCacheCapacity = 16u;
+
+    GSDx11ClutState() noexcept = default;
+    ~GSDx11ClutState() { Shutdown(); }
+
+    GSDx11ClutState(const GSDx11ClutState &) = delete;
+    GSDx11ClutState &operator=(const GSDx11ClutState &) = delete;
+
+    // 探测 R32_UINT / R8_UINT 格式能力并创建 512 x clutSlots 环形 CLUT 纹理。
+    // 失败时置 ready_=false（粘性回退 CPU，不触发整卡设备丢失）。
+    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize, uint32_t clutSlots) noexcept;
+    void Shutdown() noexcept;
+    void Reset() noexcept;
+
+    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
+    const char *LastError() const noexcept { return lastError_; }
+
+    // VRAM 内容被 Host->Local / WriteVram / ClearFramebuffer / TextureFlush 改动时调用。
+    // 仅使索引纹理缓存与 CSM2 备忘录失效；保留 CSM1 shadow CLUT（硬件 CLUT 缓存独立于 VRAM）。
+    void InvalidateVramCache() noexcept;
+
+    // 响应 LoadClut：按 CLD(0..5)/CSM(0=CSM1,1=CSM2)/CPSM/CSA/CBW/COU/COV
+    // 从 hostVram 解码并上传至下一环形槽，返回当前有效槽号与代次。
+    bool LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
+                  uint32_t &outSlot, uint32_t &outEpoch) noexcept;
+
+    // CSM2 下游戏可能仅改 TEXCLUT 而不重发 TEX0；在 Submit 前校验并在必要时按需上传 CSM2 槽。
+    bool EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
+                           uint32_t &outSlot, uint32_t &outEpoch) noexcept;
+
+    // 获取或构建 (tbp0, tbw, psm, w, h, vramWriteEpoch) 对应的 R8_UINT 索引纹理 SRV（绑定到 t2）。
+    ID3D11ShaderResourceView *EnsureIndexedTexSrv(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
+                                                  uint32_t vramWriteEpoch) noexcept;
+
+    ID3D11ShaderResourceView *ClutSrv() const noexcept { return clutSrv_.Get(); }
+    uint32_t CurrentSlot() const noexcept { return currentSlot_; }
+    uint32_t CurrentEpoch() const noexcept { return clutEpoch_; }
+
+private:
+    struct IdxTexKey
+    {
+        uint32_t tbp0 = 0;
+        uint8_t tbw = 0;
+        uint8_t psm = 0;
+        uint16_t width = 0;
+        uint16_t height = 0;
+        uint32_t vramEpoch = 0;
+
+        bool operator==(const IdxTexKey &o) const noexcept
+        {
+            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
+                   width == o.width && height == o.height && vramEpoch == o.vramEpoch;
+        }
+    };
+
+    struct IdxTexEntry
+    {
+        bool valid = false;
+        IdxTexKey key{};
+        uint64_t lastUseSeq = 0;
+        uint16_t allocW = 0;
+        uint16_t allocH = 0;
+        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
+        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
+    };
+
+    void MarkStickyFallback(const char *reason) noexcept;
+    uint32_t ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
+    uint8_t ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw, uint32_t x, uint32_t y) const noexcept;
+    bool UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept;
+
+    GSDx11Device *device_ = nullptr;
+    const uint8_t *hostVram_ = nullptr;
+    uint32_t vramSize_ = 0;
+    uint32_t clutSlots_ = 64u;
+
+    bool ready_ = false;
+    bool stickyFallback_ = false;
+    bool hasUploadedAny_ = false;
+    char lastError_[160]{};
+
+    Microsoft::WRL::ComPtr<ID3D11Texture2D> clutTex_;
+    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> clutSrv_;
+
+    // 模拟 GS 硬件 1 KiB CLUT 缓存（统一展开为 512 x R32_UINT：RGB8 + 原始 A8/A1）
+    std::array<uint32_t, kEntriesPerSlot> shadowClut_{};
+    uint32_t currentSlot_ = 0;
+    uint32_t clutEpoch_ = 1u;
+
+    // CLD=2/3/4/5 依赖的硬件 CBP0 / CBP1 寄存器镜像
+    uint32_t cbp0_ = 0;
+    uint32_t cbp1_ = 0;
+    bool cbp0Valid_ = false;
+    bool cbp1Valid_ = false;
+
+    // CSM2 最近一次上传备忘录，避免同帧同参数重复上传
+    bool csm2MemoValid_ = false;
+    uint32_t csm2MemoEpoch_ = 0;
+    uint32_t csm2MemoCbp_ = 0;
+    uint8_t csm2MemoCpsm_ = 0;
+    uint8_t csm2MemoPsm_ = 0;
+    uint8_t csm2MemoCbw_ = 0;
+    uint8_t csm2MemoCou_ = 0;
+    uint16_t csm2MemoCov_ = 0;
+    uint32_t csm2MemoSlot_ = 0;
+
+    std::array<IdxTexEntry, kIdxCacheCapacity> idxCache_{};
+    std::vector<uint8_t> scratchIdx_;
+    uint64_t useSeq_ = 0;
+};
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
index ccce7c7..3b3e9de 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
@@ -142,10 +142,12 @@ GSDx11Config ParseAllConfigFromEnv()
     cfg.sameStateBatching = ParseBoolEnv("PS2X_DX11_SAME_STATE_BATCH", false);
     cfg.enableTextureSampling = ParseBoolEnv("PS2X_DX11_TEXTURE_SAMPLE", true);
     cfg.enableClutSample = ParseBoolEnv("PS2X_DX11_CLUT_SAMPLE", false);
+    cfg.enableCsm2Clut = ParseBoolEnv("PS2X_DX11_CLUT_CSM2", false);
     // agx round5 复核（P1-2）：混合双源/alpha>128 翻倍尚未真机逐像素实测，
     // 未实测前默认关，保守回退 CPU 混合；env PS2X_DX11_HW_BLEND=1 可显式开启。
     cfg.hwBlendOpen = ParseBoolEnv("PS2X_DX11_HW_BLEND", false);
     cfg.regionPresentPull = ParseBoolEnv("PS2X_DX11_REGION_PULL", true);
+    cfg.asyncPull = ParseBoolEnv("PS2X_DX11_ASYNC_PULL", false);
     cfg.statsLogging = ParseBoolEnv("PS2X_DX11_STATS", false);
     return cfg;
 }
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
index 0ee9448..6140455 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
@@ -57,6 +57,12 @@ bool IsIndexedTexPsm(uint8_t psm) noexcept
     }
 }
 
+bool IsSupportedClutPsm(uint8_t cpsm) noexcept
+{
+    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
+           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
+}
+
 uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
 {
     if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
@@ -266,6 +272,20 @@ GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalConte
             (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
             return Reject(GSDx11RejectReason::TexCfgBad);
 
+        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
+        if (IsIndexedTexPsm(gs.tex0.psm))
+        {
+            if (!IsSupportedClutPsm(gs.tex0.cpsm))
+                return Reject(GSDx11RejectReason::TexPsm);
+            if (gs.tex0.csm != 0u)
+            {
+                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
+                    return Reject(GSDx11RejectReason::TexCfgBad);
+            }
+            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
+                return Reject(GSDx11RejectReason::TexCfgBad);
+        }
+
         const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
         if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
             return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
index 7e3a758..1500784 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
@@ -1,5 +1,5 @@
 // File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
-// 版本：v2（第二轮补读同步；A1 步长 4u 保留；A4/A6 地址口径见下）
+// 版本：v3（Q1 双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割）
 // v2/A4：host 侧 Read/WriteVram 已由后端委托 cpu_ swizzle 路径，本类内线性偏移仅为 UAV 侧占位；
 // v2/A6：M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 收窄到二期 HW_RT（SV_Depth=float(zv)/16777216.0）。
 // v1 来源：reply_12（r_2c6c945f7d7b2349/rc_09b9ba59a2af5f67）+ reply_26（A1，r_30a72e870a7b4206/rc_f9db10f56011582b）
@@ -7,6 +7,7 @@
 
 #include <algorithm>
 #include <cstring>
+#include <intrin.h>
 
 GSDx11Vram::~GSDx11Vram()
 {
@@ -75,13 +76,31 @@ bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &
     hr = dev->CreateShaderResourceView(texBuf_.Get(), &tsrvd, texSrv_.ReleaseAndGetAddressOf());
     if (FAILED(hr) || !texSrv_) { Shutdown(); return false; }
 
+    // Q1：创建双 staging 缓冲 + 双 D3D11_QUERY_EVENT 围栏，供跨帧非阻塞轮换回读。
     D3D11_BUFFER_DESC sd{};
     sd.ByteWidth = alignedSize;
     sd.Usage = D3D11_USAGE_STAGING;
     sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
-    hr = dev->CreateBuffer(&sd, nullptr, readStaging_.ReleaseAndGetAddressOf());
-    if (FAILED(hr) || !readStaging_) { Shutdown(); return false; }
 
+    D3D11_QUERY_DESC qd{};
+    qd.Query = D3D11_QUERY_EVENT;
+    qd.MiscFlags = 0u;
+
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        hr = dev->CreateBuffer(&sd, nullptr, slots_[i].staging.ReleaseAndGetAddressOf());
+        if (FAILED(hr) || !slots_[i].staging) { Shutdown(); return false; }
+
+        hr = dev->CreateQuery(&qd, slots_[i].eventQuery.ReleaseAndGetAddressOf());
+        if (FAILED(hr) || !slots_[i].eventQuery) { Shutdown(); return false; }
+
+        slots_[i].pages.clearAll();
+        slots_[i].inFlight = false;
+        slots_[i].seq = 0ull;
+    }
+
+    writeSlot_ = 0u;
+    nextSeq_ = 1ull;
     hostNewer_.clearAll();
     gpuColor_.clearAll();
     gpuZ_.clearAll();
@@ -92,30 +111,72 @@ bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &
 
 void GSDx11Vram::Reset() noexcept
 {
+    // Reset 后 hostVram_ 即将整块推送覆盖 gpuBuf_，所有在途异步槽均已过时，必须作废以免回写污染。
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        slots_[i].pages.clearAll();
+        slots_[i].inFlight = false;
+        slots_[i].seq = 0ull;
+    }
+    writeSlot_ = 0u;
     gpuColor_.clearAll();
     gpuZ_.clearAll();
     hostNewer_.setAll();
     PushGpu();
 }
 
+void GSDx11Vram::releaseStagingSlots() const noexcept
+{
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        slots_[i].eventQuery.Reset();
+        slots_[i].staging.Reset();
+        slots_[i].pages.clearAll();
+        slots_[i].inFlight = false;
+        slots_[i].seq = 0ull;
+    }
+    writeSlot_ = 0u;
+}
+
+void GSDx11Vram::handleDeviceLost(const char *stage, HRESULT hr) const noexcept
+{
+    // 失败槽立即释放 COM 资源不留泄漏，并走既有 MarkLost 粘性失活路径阻止继续排队。
+    releaseStagingSlots();
+    uavBound_ = false;
+    if (device_ != nullptr)
+    {
+        device_->MarkLost(false, stage, static_cast<long>(hr));
+    }
+}
+
 void GSDx11Vram::Shutdown() noexcept
 {
     if (device_ != nullptr && device_->Ready()) UnbindUav();
+    releaseStagingSlots();
     uav_.Reset();
     srv_.Reset();
     texSrv_.Reset();
     texBuf_.Reset();
-    readStaging_.Reset();
     gpuBuf_.Reset();
     hostVram_ = nullptr;
     vramSize_ = 0u;
     device_ = nullptr;
+    nextSeq_ = 1ull;
     hostNewer_.clearAll();
     gpuColor_.clearAll();
     gpuZ_.clearAll();
     uavBound_ = false;
 }
 
+bool GSDx11Vram::HasInFlightPull() const noexcept
+{
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        if (slots_[i].inFlight) return true;
+    }
+    return false;
+}
+
 void GSDx11Vram::UnbindUav() const noexcept
 {
     if (!uavBound_ || device_ == nullptr || !device_->Ready()) return;
@@ -161,6 +222,16 @@ void GSDx11Vram::PushGpu() noexcept
         uploaded += (p - startPage);
     }
 
+    // Q1：主机新写入并推往 GPU 的页，必须从所有在途旧异步槽的页集中剔除，
+    // 防止旧帧 staging 稍后收割时把过期 GPU 数据覆写回 hostVram_。
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        if (slots_[i].inFlight)
+        {
+            slots_[i].pages.clearBits(hostNewer_);
+        }
+    }
+
     gpuColor_.clearBits(hostNewer_);
     gpuZ_.clearBits(hostNewer_);
     hostNewer_.clearAll();
@@ -177,23 +248,23 @@ void GSDx11Vram::CopyTextureMirror() noexcept
     ctx->CopyResource(texBuf_.Get(), gpuBuf_.Get());
 }
 
-void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
+bool GSDx11Vram::submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept
 {
-    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
-    if (mask != nullptr) dirty = dirty.intersect(*mask);
-    if (!Ready() || dirty.isEmpty()) return;
+    if (!Ready() || dirty.isEmpty() || slotIdx >= kStagingSlotCount) return false;
     ID3D11DeviceContext *ctx = device_->Context();
-    if (ctx == nullptr) return;
+    if (ctx == nullptr) return false;
 
     UnbindUav();
 
+    StagingSlot &slot = slots_[slotIdx];
     const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
     if (dirty.count() >= maxPages)
     {
-        ctx->CopyResource(readStaging_.Get(), gpuBuf_.Get());
+        ctx->CopyResource(slot.staging.Get(), gpuBuf_.Get());
     }
     else
     {
+        // 只回拷连续脏页段，避免非全脏时搬运整块 4 MiB（节省 HD 4400 UMA 带宽）
         uint32_t p = 0u;
         while (p < maxPages)
         {
@@ -204,26 +275,108 @@ void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
             const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
             if (startByte >= endByte) continue;
             D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
-            ctx->CopySubresourceRegion(readStaging_.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
+            ctx->CopySubresourceRegion(slot.staging.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
+        }
+    }
+
+    // 在当前槽末尾插入 EVENT 围栏并翻转槽位；flushCtx 确保异步命令立即递交核显执行
+    ctx->End(slot.eventQuery.Get());
+    if (flushCtx) ctx->Flush();
+
+    slot.pages = dirty;
+    slot.inFlight = true;
+    slot.seq = nextSeq_++;
+    writeSlot_ = (slotIdx + 1u) % kStagingSlotCount;
+
+    // agx round5 复核（P1-5）：入队时只清掉本次实际提交拷贝的脏页，
+    // 离屏/未命中 mask 的脏页继续保留在 gpuColor_/gpuZ_ 中。
+    gpuColor_.clearBits(dirty);
+    gpuZ_.clearBits(dirty);
+    return true;
+}
+
+GSDx11Vram::HarvestResult GSDx11Vram::harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept
+{
+    outCopied = false;
+    if (slotIdx >= kStagingSlotCount) return HarvestResult::Error;
+    StagingSlot &slot = slots_[slotIdx];
+    if (!slot.inFlight) return HarvestResult::Ready;
+    if (!Ready()) return HarvestResult::Error;
+
+    ID3D11DeviceContext *ctx = device_->Context();
+    if (ctx == nullptr) return HarvestResult::Error;
+
+    BOOL done = FALSE;
+    if (wait)
+    {
+        // 强制同步路径：不带 DONOTWAIT 等待 GPU 完成；不用 Sleep 避免违反低延迟红线
+        while (true)
+        {
+            HRESULT qhr = S_OK;
+            qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 0u);
+            if (qhr == S_OK && done != FALSE) break;
+            if (FAILED(qhr))
+            {
+                handleDeviceLost("VramPullQuerySync", qhr);
+                return HarvestResult::Error;
+            }
+            YieldProcessor();
+        }
+    }
+    else
+    {
+        // 非阻塞路径：DONOTWAIT 探测，未就绪立即返回并保留槽位。
+        // 本机 SDK 10.0.22621 的 d3d11.h 未导出 D3D11_ASYNC_GETDATA_DONOTWAIT 常量，
+        // 该异步 GetData 标志位值为 1（D3D11_MAP_FLAG_DO_NOT_WAIT 同值口径）。
+        HRESULT qhr = S_OK;
+        qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 1u);
+        if (qhr == S_FALSE || (qhr == S_OK && done == FALSE))
+        {
+            ++stats_.asyncPendingSkips;
+            return HarvestResult::Pending;
+        }
+        if (FAILED(qhr))
+        {
+            handleDeviceLost("VramPullQueryAsync", qhr);
+            return HarvestResult::Error;
         }
     }
 
+    // 排除已被 CPU 新写入但尚未 PushGpu 的页，避免旧 GPU 帧覆盖新主机数据
+    GSDx11PageSet effective = slot.pages;
+    effective.clearBits(hostNewer_);
+    if (effective.isEmpty())
+    {
+        slot.pages.clearAll();
+        slot.inFlight = false;
+        slot.seq = 0ull;
+        return HarvestResult::Ready;
+    }
+
     D3D11_MAPPED_SUBRESOURCE mapped{};
-    const HRESULT hr = ctx->Map(readStaging_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
+    const UINT mapFlags = wait ? 0u : D3D11_MAP_FLAG_DO_NOT_WAIT;
+    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
+    if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
+    {
+        // 驱动事件已 signaled 但 staging 尚未解绑：非阻塞态保留槽位下帧再探，不判丢失
+        ++stats_.asyncPendingSkips;
+        return HarvestResult::Pending;
+    }
     if (FAILED(hr) || mapped.pData == nullptr)
     {
-        device_->MarkLost(false, "VramPullMapRead", static_cast<long>(hr));
-        return;
+        handleDeviceLost(wait ? "VramPullMapReadSync" : "VramPullMapReadAsync", hr);
+        return HarvestResult::Error;
     }
 
     const auto *src = static_cast<const uint8_t *>(mapped.pData);
+    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
     uint32_t pulled = 0u;
     uint32_t p = 0u;
     while (p < maxPages)
     {
-        if (!dirty.test(p)) { ++p; continue; }
+        if (!effective.test(p)) { ++p; continue; }
         const uint32_t startPage = p;
-        while (p < maxPages && dirty.test(p)) ++p;
+        while (p < maxPages && effective.test(p)) ++p;
         const uint32_t startByte = startPage * kGSDx11PageBytes;
         const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
         if (startByte < endByte)
@@ -232,15 +385,112 @@ void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
             pulled += (p - startPage);
         }
     }
-    ctx->Unmap(readStaging_.Get(), 0u);
+    ctx->Unmap(slot.staging.Get(), 0u);
+
+    hostNewer_.clearBits(effective);
+    slot.pages.clearAll();
+    slot.inFlight = false;
+    slot.seq = 0ull;
 
-    hostNewer_.clearBits(dirty);
-    // agx round5 复核（P1-5）：mask 区域回拷时只能清掉本次实际回拷的脏页，
-    // 离屏/未回拷脏页必须保留标记，避免后续切缓冲或 CPU 回退读取时丢画面/读到旧数据。
-    gpuColor_.clearBits(dirty);
-    gpuZ_.clearBits(dirty);
     ++stats_.pullCalls;
     stats_.pullPages += pulled;
+    outCopied = (pulled > 0u);
+    return HarvestResult::Ready;
+}
+
+bool GSDx11Vram::harvestInOrder(bool wait, bool &outCopiedAny) const noexcept
+{
+    outCopiedAny = false;
+    // 收集所有在途槽并按提交序号 seq 升序排列，保证 hostVram_ 严格按时间顺序更新
+    uint32_t order[kStagingSlotCount]{};
+    uint32_t count = 0u;
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        if (slots_[i].inFlight) order[count++] = i;
+    }
+    if (count == 0u) return true;
+
+    if (count == 2u && slots_[order[0]].seq > slots_[order[1]].seq)
+    {
+        std::swap(order[0], order[1]);
+    }
+
+    if (wait && device_ != nullptr && device_->Context() != nullptr)
+    {
+        // 同步收割前刷出命令缓冲，确保在途 EVENT 能被 GPU 执行
+        device_->Context()->Flush();
+    }
+
+    for (uint32_t k = 0u; k < count; ++k)
+    {
+        bool copied = false;
+        const HarvestResult r = harvestSlot(order[k], wait, copied);
+        if (r == HarvestResult::Error) return false;
+        if (r == HarvestResult::Pending)
+        {
+            // 旧槽未就绪时停止探测更新的槽，防止逆序落盘
+            break;
+        }
+        if (copied) outCopiedAny = true;
+    }
+    return true;
+}
+
+void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
+{
+    if (!Ready()) return;
+
+    // 第一步：强制同步排干所有在途异步槽，确保此前已清脏页位的 GPU 写入全部落回 hostVram_
+    bool drainedAny = false;
+    if (!harvestInOrder(/*wait=*/true, drainedAny)) return;
+
+    // 第二步：计算剩余脏页（可选与 mask 求交），若为空则直接返回
+    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
+    if (mask != nullptr) dirty = dirty.intersect(*mask);
+    if (dirty.isEmpty()) return;
+
+    const uint32_t slotIdx = writeSlot_;
+    if (!submitCopyToSlot(slotIdx, dirty, /*flushCtx=*/true)) return;
+
+    bool copied = false;
+    (void)harvestSlot(slotIdx, /*wait=*/true, copied);
+}
+
+bool GSDx11Vram::pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept
+{
+    if (!Ready()) return false;
+
+    // 第一步：非阻塞探测并收割已 signaled 的旧槽（可能把上一帧结果显示到 hostVram_）
+    bool harvestedAny = false;
+    if (!harvestInOrder(/*wait=*/false, harvestedAny)) return false;
+    if (harvestedAny) ++stats_.asyncHarvestCalls;
+
+    // 第二步：仅把当前 脏页 ∩ mask 提交到空闲槽；双槽全忙则跳过提交，保留脏页下帧再探（绝不回拷整帧 4MiB）
+    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
+    if (mask != nullptr) dirty = dirty.intersect(*mask);
+    if (dirty.isEmpty()) return harvestedAny;
+
+    uint32_t freeSlot = kStagingSlotCount;
+    for (uint32_t offset = 0u; offset < kStagingSlotCount; ++offset)
+    {
+        const uint32_t idx = (writeSlot_ + offset) % kStagingSlotCount;
+        if (!slots_[idx].inFlight)
+        {
+            freeSlot = idx;
+            break;
+        }
+    }
+    if (freeSlot == kStagingSlotCount)
+    {
+        ++stats_.asyncBusySkips;
+        return harvestedAny;
+    }
+
+    if (submitCopyToSlot(freeSlot, dirty, /*flushCtx=*/true))
+    {
+        ++stats_.asyncSubmitCalls;
+    }
+    return harvestedAny;
 }
 
 bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
@@ -312,6 +562,11 @@ void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x,
     }
 
     const uint32_t page = GSDx11PageSet::pageOfOffset(off);
+    // 剔除在途异步槽中同一页，防止旧 GPU 数据回写覆盖本次主机写入
+    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+    {
+        if (slots_[i].inFlight) slots_[i].pages.clear(page);
+    }
     hostNewer_.set(page);
     gpuColor_.clear(page);
     gpuZ_.clear(page);
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
index 6cd472d..31fc2b5 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
@@ -1,11 +1,13 @@
 // File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
 // 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）
+// Q1 补丁：双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割
 #pragma once
 
 #include "gs_dx11_device.h"
 #include "runtime/gs/dx11/gs_dx11_pages.h"
 #include "runtime/gs/gs_types.h"
 
+#include <array>
 #include <cstdint>
 #include <d3d11_1.h>
 #include <vector>
@@ -17,11 +19,18 @@ struct GSDx11VramStats
     uint64_t pullCalls = 0ull;
     uint64_t pushPages = 0ull;
     uint64_t pullPages = 0ull;
+    // Q1：异步回读诊断计数（供 smoke 自检与性能观测）
+    uint64_t asyncSubmitCalls = 0ull;
+    uint64_t asyncHarvestCalls = 0ull;
+    uint64_t asyncPendingSkips = 0ull;
+    uint64_t asyncBusySkips = 0ull;
 };
 
 class GSDx11Vram
 {
 public:
+    static constexpr uint32_t kStagingSlotCount = 2u;
+
     GSDx11Vram() = default;
     ~GSDx11Vram();
 
@@ -40,9 +49,16 @@ public:
     const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }
 
     void PushGpu() noexcept;
+    // 强制同步回拷：先同步收割全部 in-flight 异步槽，再同步回拷剩余脏页。
     void PullGpu() noexcept { pullGpuInternal(nullptr); }
-    // P1-5：只回拷 dirty ∩ mask 的页集；mask 为空指针表示整块脏页。
+    // P1-5：只回拷 dirty ∩ mask 的页集（同步）；mask 为空指针表示整块脏页。
     void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
+    // Q1：非阻塞异步回拷（仅 Present 显示路径使用）；返回本次是否有已就绪槽落盘到 hostVram_。
+    bool PullGpuAsync() noexcept { return pullGpuAsyncInternal(nullptr); }
+    bool PullGpuMaskedAsync(const GSDx11PageSet &mask) noexcept { return pullGpuAsyncInternal(&mask); }
+    // Q1：显式查询是否仍有未收割的异步回拷槽（锁内调用）。
+    bool HasInFlightPull() const noexcept;
+
     // P1-1：flush 前把 gpuBuf 复制一份只读镜像供 PS 采样（t1）。
     void CopyTextureMirror() noexcept;
     ID3D11ShaderResourceView *TexSrv() const noexcept { return texSrv_.Get(); }
@@ -59,13 +75,44 @@ public:
 
     bool Ready() const noexcept
     {
-        return hostVram_ != nullptr && vramSize_ > 0u && device_ != nullptr &&
-               device_->Ready() && gpuBuf_ && readStaging_ && srv_ && uav_;
+        if (hostVram_ == nullptr || vramSize_ == 0u || device_ == nullptr ||
+            !device_->Ready() || !gpuBuf_ || !srv_ || !uav_)
+        {
+            return false;
+        }
+        for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
+        {
+            if (!slots_[i].staging || !slots_[i].eventQuery) return false;
+        }
+        return true;
     }
     const GSDx11VramStats &Stats() const noexcept { return stats_; }
 
 private:
+    struct StagingSlot
+    {
+        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
+        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
+        GSDx11PageSet pages{};
+        bool inFlight = false;
+        uint64_t seq = 0ull;
+    };
+
+    enum class HarvestResult : uint8_t
+    {
+        Ready = 0u,
+        Pending = 1u,
+        Error = 2u,
+    };
+
     void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
+    bool pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
+    bool submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept;
+    HarvestResult harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept;
+    bool harvestInOrder(bool wait, bool &outCopiedAny) const noexcept;
+    void releaseStagingSlots() const noexcept;
+    void handleDeviceLost(const char *stage, HRESULT hr) const noexcept;
+
     static bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                    uint32_t x, uint32_t y, uint32_t vramSize,
                                    uint32_t &outOffset, uint32_t &outBpp) noexcept;
@@ -75,13 +122,17 @@ private:
     GSDx11Device *device_ = nullptr;
 
     Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
-    Microsoft::WRL::ComPtr<ID3D11Buffer> readStaging_;
     Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
     Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
     // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource 自 gpuBuf_。
     Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
     Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;
 
+    // Q1：双 staging + 双 D3D11_QUERY_EVENT 轮换槽（const 读路径需收割故标 mutable）。
+    mutable std::array<StagingSlot, kStagingSlotCount> slots_{};
+    mutable uint32_t writeSlot_ = 0u;
+    mutable uint64_t nextSeq_ = 1ull;
+
     mutable GSDx11PageSet hostNewer_{};
     mutable GSDx11PageSet gpuColor_{};
     mutable GSDx11PageSet gpuZ_{};
diff --git a/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl b/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
index b230c64..e7d5f27 100644
--- a/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
+++ b/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
@@ -24,6 +24,10 @@ static const uint FLAG_AEM       = 1u << 4u;
 static const uint FLAG_LINEAR    = 1u << 5u;
 static const uint FLAG_FST       = 1u << 6u;
 
+// g_flags.z 子标志
+static const uint CLUT_FLAG_CSM2       = 1u << 0u;
+static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;
+
 cbuffer GsDrawCB : register(b0)
 {
     uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
@@ -34,7 +38,7 @@ cbuffer GsDrawCB : register(b0)
     uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
     uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
     uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
-    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=0, w=0
+    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
     uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
     uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
     float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
@@ -44,10 +48,11 @@ cbuffer GsDrawCB : register(b0)
 };
 
 RWStructuredBuffer<uint> g_vram : register(u0);
-Texture2D    g_clutTex    : register(t0);
-Texture2D    g_texTex     : register(t1);
-SamplerState g_sampPoint  : register(s0); // C++ 侧绑定最近邻采样器
-SamplerState g_sampLinear : register(s1); // C++ 侧绑定双线性采样器
+Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
+Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
+Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
+SamplerState             g_sampPoint  : register(s0);
+SamplerState             g_sampLinear : register(s1);
 
 struct VsInput
 {
diff --git a/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl b/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
index 10c7913..41331b9 100644
--- a/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
+++ b/ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
@@ -15,18 +15,69 @@ bool IsIndexedTexPsm(uint psm)
     return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
 }
 
+bool IsT4FamilyPsm(uint psm)
+{
+    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
+}
+
 uint4 FetchIndexedTexel(uint2 tc)
 {
     uint psm = g_texInfo.z;
-    float rawIdx = g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r;
-    uint idx = uint(clamp(rawIdx * 255.0f + 0.5f, 0.0f, 255.0f));
-    if (psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH)
+    uint cpsm = g_texClut.y;
+    uint csa = g_texClut.w;
+    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
+    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;
+
+    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
+    uint rawIdx = useIdxTex
+                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
+                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));
+
+    bool isT4 = IsT4FamilyPsm(psm);
+    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
+    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);
+
+    if (!isCsm2)
     {
-        idx = (idx & 0xFu) + (g_texClut.w * 16u);
+        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
+        if (isClut16)
+        {
+            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
+        }
+        else if (isT4)
+        {
+            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
+        }
+        else
+        {
+            idx = idx & 0xFFu;
+        }
     }
-    idx &= 0xFFu;
-    float4 c = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
-    return uint4(clamp(c * 255.0f + 0.5f, 0.0f, 255.0f));
+    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表
+
+    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
+    uint4 col = uint4(packed & 0xFFu,
+                      (packed >> 8u) & 0xFFu,
+                      (packed >> 16u) & 0xFFu,
+                      (packed >> 24u) & 0xFFu);
+
+    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
+    if (isClut16)
+    {
+        uint ta0 = g_alphaState.z & 0xFFu;
+        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
+        bool aem = (g_flags.x & FLAG_AEM) != 0u;
+        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
+        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
+    }
+    else if (cpsm == PSM_CT24)
+    {
+        uint ta0 = g_alphaState.z & 0xFFu;
+        bool aem = (g_flags.x & FLAG_AEM) != 0u;
+        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
+        col.a = (aem && rgbZero) ? 0u : ta0;
+    }
+    return col;
 }
 
 uint4 SampleTex(float uCoord, float vCoord)
@@ -65,13 +116,18 @@ uint4 SampleTex(float uCoord, float vCoord)
     uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
     if (psm == PSM_CT24)
     {
-        outCol.a = g_alphaState.z & 0xFFu;
+        uint ta0 = g_alphaState.z & 0xFFu;
+        bool aem = (g_flags.x & FLAG_AEM) != 0u;
+        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
+        outCol.a = (aem && rgbZero) ? 0u : ta0;
     }
     else if (psm == PSM_CT16 || psm == PSM_CT16S)
     {
         uint ta0 = g_alphaState.z & 0xFFu;
         uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
-        outCol.a = (outCol.a >= 0x80u) ? ta1 : ta0;
+        bool aem = (g_flags.x & FLAG_AEM) != 0u;
+        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
+        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
     }
     return outCol;
 }
`

## §C. 真实自检输出（实机 HD4400，未改写数值）

### C.1 `round5_impl_selfcheck_dx11_compare.txt`（默认 asyncPull=0 / clutSample=0）
```[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=2 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=3 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] C_T8_CLUT: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=4 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[gs:prim] idx=5 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[dx11-compare] D_ABE: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=6 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=7 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] E_xyOffset: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=8 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=9 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] F_ZWrite: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[dx11-compare] STATUS: DIFF
`

### C.2 `round5_impl_selfcheck_dx11_compare_async.txt`（诊断：PS2X_DX11_ASYNC_PULL=1，不写默认）
```[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=2 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=3 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] C_T8_CLUT: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=4 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[gs:prim] idx=5 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[dx11-compare] D_ABE: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=6 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=7 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] E_xyOffset: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=8 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=9 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] F_ZWrite: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[dx11-compare] STATUS: DIFF
`

### C.3 `round5_impl_selfcheck_dx11_compare_clut.txt`（诊断：PS2X_DX11_CLUT_SAMPLE=1 PS2X_DX11_CLUT_CSM2=1，不写默认）
```[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=2 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x13 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=4 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] C_T8_CLUT: dxActive=1 lost=0 accepted=1 fallback=0 diff=982/65536 firstDiff=(76,100) -> DIFF
[gs:prim] idx=3 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[gs:prim] idx=4 type=3 tme=0 abe=1 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x88 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,200) rgba1=(255,60,60,200) rgba2=(255,60,60,200)
[dx11-compare] D_ABE: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=5 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=6 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=1 ofy=1 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] E_xyOffset: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[gs:prim] idx=7 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[gs:prim] idx=8 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] F_ZWrite: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 -> PASS
[dx11-compare] STATUS: DIFF
`

### C.4 GL 对照 `round5_impl_selfcheck_compare.txt`（同一组图元，GL 后端逐像素 PASS）
```[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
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
`

### C.5 设备自检 `round5_impl_selfcheck_dx11.txt`
```[selfcheck] exe dir: C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\smoke
[selfcheck] STATUS: device OK (HARDWARE, feature level 0xb100)
[selfcheck] STATUS: VS shader COMPILED
[selfcheck] STATUS: PS shader COMPILED
`

### C.6 汇总 `round5_impl_selfcheck_summary.txt`
```=== gl_selfcheck3.exe EXIT=0 ===
=== gl_selfcheck_hw.exe EXIT=0 ===
=== gl_selfcheck2.exe EXIT=0 ===
=== gs_pages_selfcheck.exe EXIT=0 ===
=== vu1_guards_selfcheck.exe EXIT=0 ===
=== gs_compare_selfcheck.exe EXIT=0 ===
=== cpu_present_selfcheck.exe EXIT=0 ===
=== dx11_selfcheck.exe EXIT=0 ===
=== dx11_compare_selfcheck.exe EXIT=4 ===
`

## §D. 自检 harness 源码 `dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`

```cpp// round5 DX11 渲染级逐像素对比自检（独立于 runtime 构建，直构后端）。
// 同一份 4MiB VRAM、同一组 GSBatch，分别喂 GSCpuBackend（参考）与 GSDx11Backend，
// Submit -> Flush -> Present 后逐像素比较帧矩形 CT32 内容，打印每 Case 差异像素数/总数与首差异坐标。
// 用例：A 纯色三角 / B CT32 纹理 / C T8+CLUT / D ABE 混合 / E xyoffset 非零 / F Z 写测。
// 一致写 PASS；不一致如实列出；DX11 未放行（回退 CPU）的用例按 accepted/fallback 计数记录，不伪造通过。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;

GSPrimitiveBatch MakeBaseTriangle() noexcept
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
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakeRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint32_t firstX = UINT32_MAX;
    uint32_t firstY = UINT32_MAX;
    uint64_t accepted = 0u;
    uint64_t fallback = 0u;
    bool dxActive = false;
    bool dxLost = false;
};

CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch)
{
    CompareResult res{};
    GSPresentationRequest req = MakeRequest();

    // ---- CPU 参考后端 ----
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    // ---- DX11 后端 ----
    std::vector<uint8_t> dxVram(kVramBytes, 0u);
    GSDx11Config dxCfg = LoadGSDx11ConfigFromEnv();
    dxCfg.enableTextureSampling = true;
    // enableClutSample / enableCsm2Clut 保持 env 默认（默认关，保守回退 CPU）
    GSDx11Backend dxBackend(dxCfg);
    dxBackend.Initialize(dxVram.data(), static_cast<uint32_t>(dxVram.size()));
    dxBackend.Submit(batch);
    dxBackend.Flush();
    dxBackend.Present(req);

    res.dxActive = dxBackend.IsDxReady();
    res.dxLost = dxBackend.IsDeviceLost();
    res.accepted = dxBackend.AcceptedCount();
    res.fallback = dxBackend.FallbackCount();

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.total;
            const uint32_t cpuPx = GSMem::ReadCT32(cpuVram.data(), kFbpBlocks, kFbw, x, y);
            const uint32_t dxPx = dxBackend.ReadVram(GS_PSM_CT32, kFbpBlocks, kFbw, x, y);
            if (cpuPx != dxPx)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x;
                    res.firstY = y;
                }
            }
        }
    }

    std::printf("[dx11-compare] %s: dxActive=%d lost=%d accepted=%llu fallback=%llu diff=%llu/%llu",
                tag, res.dxActive ? 1 : 0, res.dxLost ? 1 : 0,
                static_cast<unsigned long long>(res.accepted),
                static_cast<unsigned long long>(res.fallback),
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u) std::printf(" firstDiff=(%u,%u)", res.firstX, res.firstY);
    std::printf(" -> %s\n", res.diff == 0u ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

// Case B：CT32 纹理三角（tme=1，简单 UV）。
GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

// Case C：T8 索引纹理 + CLUT（tme=1，psm=T8；CLUT 采样默认关时 DX11 回退 CPU）。
GSPrimitiveBatch MakeClutBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.cbp = 0u;
    gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u;
    gs.tex0.cld = 1u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    b.state.texclut.cbw = 4u;
    b.state.texclut.cou = 0u;
    b.state.texclut.cov = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

// Case D：ABE 混合（CS*As + Cd，alpha a=0,b=2,c=0,d=2 -> AdditiveSrcAlpha）。
GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i) b.vertices[i].a = 200u;
    return b;
}

// Case E：非零 xyoffset（12.4 定点，16 = 1.0 像素）。
GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}

// Case F：Z 写测（zmask=0 禁写 Z；ATE/ZTE 仍开，深度只读测试）。
GSPrimitiveBatch MakeZWriteBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zmask = false;
    return b;
}
} // namespace

int main()
{
    const CompareResult a = CompareCase("A_Solid", MakeBaseTriangle());
    const CompareResult b = CompareCase("B_Textured_CT32", MakeTexturedBatch());
    const CompareResult c = CompareCase("C_T8_CLUT", MakeClutBatch());
    const CompareResult d = CompareCase("D_ABE", MakeAbeBatch());
    const CompareResult e = CompareCase("E_xyOffset", MakeOffsetBatch());
    const CompareResult f = CompareCase("F_ZWrite", MakeZWriteBatch());

    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) &&
                         (d.diff == 0u) && (e.diff == 0u) && (f.diff == 0u);
    std::printf("[dx11-compare] STATUS: %s\n", allPass ? "PASS" : "DIFF");
    std::fflush(stdout);
    return allPass ? 0 : 4;
}
`

## §E. round5 取码裁决摘录（本轮实现须逐条对照的基准；原文见 02_agx/round5/live/reply_01.md、reply_02.md、reply_02_02r.md）

### E.1 Q1 异步回读裁决要点（Neon High，会话 c_251b0d722198a7f9）

1. **唯一允许非阻塞的路径：`Present()`（且 `config_.asyncPull == true && !config_.enableCompare`）**
   - 仅用于把已完成的 GPU 显示页搬回 `hostVram_` 交给 `cpu_->Present` 显示，容忍 1 帧显示延迟；上一帧收割结果留在 `hostVram_` 中，首帧或槽未就绪时直接走 `cpu_->Present`（旧回退行为），不会阻塞也不会清零造成黑帧。
   - 提交 `CopySubresourceRegion/CopyResource` + `End(eventQuery)` 后必须显式 `ctx->Flush()`：D3D11 中 `GetData(..., DONOTWAIT)` 不会隐式刷出命令缓冲，不 Flush 会导致查询长期返回 S_FALSE。
   - 探测到 `GetData == S_OK` 后，非阻塞 Map 带 `D3D11_MAP_FLAG_DO_NOT_WAIT`；驱动返回 `DXGI_ERROR_WAS_STILL_DRAWING` 仅视为未就绪保留槽位下帧再探，**不得**误判为设备丢失。
2. **必须强制同步的路径（全部走 `PullGpu()`：先同步排干所有 in-flight 异步槽，再同步拉取剩余脏页）**
   - `Sync(Finish / LocalToHost / Presentation / DebugReadback)`、`ReadVram`、`WriteVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`BeginTransfer(dir=1|2)`、`LoadClut`、`ClearFramebuffer`、`Submit` 拒绝回退、`Present` 开启 `enableCompare`（回放比对）或关闭 `asyncPull` 时。
   - 原因：这些路径要求 `hostVram_` 立即与 GPU 最新写入严格一致，否则 CPU 回退光栅化、VRAM 读回、CLUT 装载或逐帧比对会读到落后 1 帧的旧数据。
3. **跨帧防旧槽覆写与脏页清位不变式**
   - 异步提交时即刻从 `gpuColor_/gpuZ_` 清除本次入队的 dirty（离屏未命中 mask 的脏页保持不清除），并给槽分配单调递增序号 `seq`。
   - 收割永远按 `seq` 升序执行（旧槽未就绪则停在原地，防止新槽先落盘后被旧槽覆盖）。
   - `PushGpu()` / `WriteVram()` 修改主机侧新页时，同步从所有 inFlight 槽的 `pages` 中清除对应页位；收割时再剔除当前 `hostNewer_`，杜绝旧异步槽覆盖新 CPU 写入的竞态。
4. **设备丢失粘性传播**
   - `GetData` 失败（含 `DXGI_ERROR_DEVICE_REMOVED/RESET`）或 Map 非 WAS_STILL_DRAWING 失败时，立即释放双槽 COM 资源并调用 `device_->MarkLost(...)`；后端每次回拷后检查 `!device_->Ready()` 并触发 `OnDeviceLost(...)`，保证失活粘性且零泄漏。
5. **验证口径**：双模式（asyncPull=0/1）快照逐字节一致；非阻塞显示不黑帧；未就绪槽不回拷整帧 4MiB；Host 写入防旧槽覆写（页 P 最终读回仍为 CPU 后写值 B）。

### E.2 Q2 CLUT 裁决要点（Neon High，会话 c_399d0cc15672fa19；续段 c_399d0cc15672fa19 续 r_39023101cf3d2d05）

1. **槽宽裁决：每槽 `512 × 1` 项 `R32_UINT`（而非 256×1）**
   - PS2 GS 硬件内部 CLUT 缓存固定 1KiB（CT32 下 256 项；CT16/CT16S 下 **512 项**）。CT16/CT16S 下 CSA 为 5-bit（0..31，步长 16），T4 寻址 `(idx&0xF)+csa*16` 上界 511；T8 在 csa=16 时可访问后半区 256..511。截断 256 项会让 csa≥16 的 16-bit 调色板错位回绕。
   - 格式必须 `DXGI_FORMAT_R32_UINT`（整数打包 RGBA8，低 24 位展开 RGB8，高 8 位 CT32 存完整 A8、CT16/CT16S 存原始 1-bit A 供 HLSL 实时按 TEXA 展开），禁止经 UNORM 浮点 `*255+0.5` 往返引入舍入偏差。
2. **资源类型：`Texture2D(512,clutSlots,R32_UINT)`（t0）+ 索引纹理 `Texture2D(texW,texH,R8_UINT)`（t2）**
   - 不用 Texture1D/Texture1DArray：Haswell HD4400 上 2D 切片路径最稳定；每次 LoadClut 仅 UpdateSubresource 写单行 2KiB。
   - 索引纹理走 t2（R8_UINT）：C++ 侧经 GSMem 解 swizzle 后上传，按 `(tbp0,tbw,psm,w,h,vramWriteEpoch)` 缓存，**不在 HLSL 重复发明 T4/T8/T8H/T4HL/T4HH swizzle**，不破坏 t1 既有非索引纹理路径。
3. **6 处失败点（必须同时改 C++ 与 HLSL）**
   - HLSL：区分 T4 半字节（偶低 4 位/奇高 4 位）与 T8H/T4HL/T4HH 高位通道；不得 `idx &= 0xFF` 截断 16-bit CLUT 的 256..511；区分 CSM1/CSM2；补 CT16/CT16S/CT24 的 TEXA(ta0/ta1/aem) 实时展开（游戏只改 TEXA 不重发 LoadClut 时 Alpha 不能错）。
   - C++：`DrawStateSig` 补 `texClutCbw/texClutCov/clutSlot/clutEpoch`，PendingBatch 锁定提交时刻槽号；维护 512 项持久化 shadow CLUT 与 CLD=0..5（CBP0/CBP1）语义；`nullSrv` 单指针 `PSSetShaderResources(0,4,&nullSrv)` 越界读栈上 3 个垃圾指针，改为 `nullSrvs[4]={}`。
4. **位口径**：ZMSK 极性保持 eval 现有口径；GSMem 寻址 tbp0/cbp 为 256B 块号、tbw/cbw 为 64px 宽单位；CSM1 256 色(T8) CLUT 块内交换 bit3 与 bit4 `(i&0xE7)|((i&8)<<1)|((i&16)>>1)`，CSM1 16 色(T4) 为 8×2 排列；CSM2 读 `(cou*16+i, cov)`，步长 cbw。
5. **开关与回退**：`PS2X_DX11_CLUT_SAMPLE` 默认 0，新增 `PS2X_DX11_CLUT_CSM2` 默认 0（CSM2 保守回退 CPU，显式开启才走 GPU）；CLUT 资源创建失败或格式不支持时**仅粘性关闭 CLUT 路径**，不触发整卡 OnDeviceLost。

### E.3 Q7 harness 裁决要点（Neon High，会话 c_161f7b1c197bfe80）

- harness 独立于 runtime/raylib 构建，直连 GSCpuBackend 与 GSDx11Backend；只测渲染级 VRAM 语义一致性与准入/回退可观测性，不测前端窗口/交换链，不做游戏名/地址/图元特化。
- 双后端严格隔离：每用例两份独立 4MiB VRAM，先经参考 `GSCpuBackend::WriteVram` 生成完全一致的初始字节镜像（含纹理/CLUT/底色），再分别 `Initialize → [LoadClut/TextureFlush] → Submit(序列) → Flush → Sync(Finish) → Present`；强制 `enableCompare=true`、`asyncPull=false`，避免异步回读干扰逐像素判定。
- 计数口径：按 AcceptedCount/FallbackCount/RejectCount 分级；`accepted==0 && fallback>0` 只标 FALLBACK（验证回退通路不破 CPU 语义），**绝不计入 GPU 像素一致率**；整轮 `totalGpuAccepted==0` 返回退出码 3，杜绝"全回退伪装 PASS"。
- 同时比对 `dxBackend.ReadVram(...)` 与 `dxBackend.SnapshotVram(...)` 经 GSMem 读回结果，捕获漏回拷/脏页遗漏。
- 默认开关翻 1 门槛：`SAME_STATE_BATCH` 与 `HW_BLEND` 分开验收、不捆绑，均须在 WARP 与 HD4400 双端达标后才允许改默认。

## §F. 本轮请逐条审查的问题

### F.1 异步回读（A①）：竞态 / 泄漏 / 回拷顺序 / 粘性

请对照 §B 源码逐点判断（给 文件:行 + 结论 + 最小修复）：
1. **双槽状态机**：`submitCopyToSlot` 入队即刻清 `gpuColor_/gpuZ_` 本次 dirty、mask 未命中页保留的口径是否与裁决一致；`seq` 单调递增、`writeSlot_` 翻转是否正确；`harvestInOrder` 非阻塞遇 Pending 即停（防逆序落盘）、同步 wait 循环 + YieldProcessor（不睡眠）是否符合要求。
2. **同步路径先排干**：`pullGpuInternal` 先 `harvestInOrder(wait=true)` 再提交新槽并同步收割；两步之间是否存在 dirty 页重复回拷、页位丢失、或在途槽被新槽覆盖未收割的问题；`PullGpuMasked(mask)` 与 mask 求交口径。
3. **防旧槽覆写**：`PushGpu` / `WriteVram` 从所有 inFlight 槽 `pages` 剔除主机新页；收割时再剔 `hostNewer_`；`hostNewer_.clearBits(effective)` 时机；`effective.isEmpty()` 时槽位清理是否正确。
4. **设备丢失粘性**：`GetData` FAILED / Map 非 WAS_STILL_DRAWING FAILED 是否都走 `handleDeviceLost → releaseStagingSlots → MarkLost`；WAS_STILL_DRAWING 与 S_FALSE/Pending 是否均未误判丢失；COM 是否零泄漏；`Ready()` 要求两槽 staging+eventQuery 齐备；Reset 作废在途槽；Shutdown 释放。
5. **backend 落点**：Submit 回退 / LoadClut / BeginTransfer / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram 回拷后是否都做了 `!device_->Ready() → OnDeviceLost` 粘性检查；Present `useAsyncPull = asyncPull && !enableCompare` 门控是否正确；`const_cast<GSDx11Backend*>(this)->OnDeviceLost(...)` 在 const 方法（ReadVram/SnapshotVram）的写法是否可接受，还是应改 `OnDeviceLost` 为 const/另走非 const 委托。
6. **疑点专项**：
   - 本机 SDK 10.0.22621 d3d11.h 未导出 `D3D11_ASYNC_GETDATA_DONOTWAIT`，代码用字面量 `1u`（注释标明）；该位值口径是否正确、有无更稳妥写法。
   - 非阻塞 Map `D3D11_MAP_FLAG_DO_NOT_WAIT` 与 EVENT signaled 之间的驱动时序；`harvestSlot` 非阻塞返回 Pending 后槽位保留是否会在双槽全忙时造成连续 skip 丢帧（仅诊断口径，默认关）。
   - `pullGpuAsyncInternal` 返回 `harvestedAny`，Present 未使用该返回值；是否需要在未收割到时保守兜底。
   - Submit 预检 CSM2 时先 `FlushPending + PullGpu()` 再 `EnsureCsm2ForDraw`，与在途异步槽是否有交叉竞态。
   - `BeginTransfer` 调整为 `cpu_->BeginTransfer` 在 hostNewer 标记之后；顺序是否影响 CPU/GPU 一致。

### F.2 CLUT（B②）：解码 / 索引 / TEXA / 缓存失效 / 签名 / 绑定 / HLSL 一致性

请对照 §B 源码逐点判断（给 文件:行 + 结论 + 最小修复）：
1. **CLD(0..5) 解码**：0 不加载、1 总加载、2 写 CBP0、3 写 CBP1、4 CBP≠CBP0 才加载、5 CBP≠CBP1 才加载；cbp0_/cbp1_ 镜像与 valid 位是否正确；CLD=0 且尚未上传过任何槽时首次强制上传 shadow 的兜底是否安全。
2. **CSM1 / CSM2 解码**：
   - CSM1 T8 16×16 排列 bit3/bit4 交换；T4 8×2 排列；CSA 偏移与 16-bit 512 项掩码 `0x1FF`、32-bit 256 项掩码 `0xFF` 是否与裁决及硬件一致；T4+32-bit CLUT 的 `idx & 0xFF + csa*16` 口径是否正确。
   - CSM2：`baseX=cou*16`、`baseY=cov`、步长 `cbw`；count=256(T8)/16(T4)；HLSL CSM2 不加 csa 偏移、idx 直接查表；T4 CSM2 `idx & 0xF` 是否正确。
3. **TEA 展开（HLSL）**：CT16/CT16S 按 ta0/ta1/aem/rgbZero 展开；CT24 aem/rgbZero；非索引 CT16/CT16S/CT24 路径同步补 aem；alpha bit24 保留原始 1-bit A 的口径；有无漏展开位或错位通道。
4. **索引纹理缓存**：`EnsureIndexedTexSrv` key=(tbp0,tbw,psm,w,h,vramWriteEpoch)；LRU 16 槽；同尺寸失效槽优先复用；victim 初始 `&idxCache_[0]` 与 `lastUseSeq` 比较是否安全；`InvalidateVramCache` 只清索引缓存与 CSM2 memo、保留 shadowClut_（硬件 CLUT 缓存独立于 VRAM）的语义是否成立；CSM2 memo 命中条件（epoch/cbp/cpsm/psm/cbw/cou/cov）是否缺字段（如 csa）。
5. **签名与合批**：`DrawStateSig` 补 `texClutCbw/texClutCov/clutSlot/clutEpoch`；PendingBatch 锁提交时刻槽/代次；`MakeDrawStateSig` 与 `operator==` 同步；是否仍有漏键（csa/cld/cpsm 等）。
6. **CB flags 与 SRV 绑定**：`flags[2]` bit0=CSM2、bit1=USE_IDXTEX、`flags[3]=0`；HLSL `CLUT_FLAG_CSM2/USE_IDXTEX` 位号一致；`flags[1]=clutSlot` 对应 HLSL `g_flags.y` 槽号查表；t0/t1/t2 绑定与解绑（`nullSrvs[4]`）是否无状态粘连；`sizeof(GsDrawCbCpu)==416` 未变。
7. **准入与回退**：`IsSupportedClutPsm` 校验；CSM2 需 `enableCsm2Clut && cbw≠0`；宽高 ≤1024；资源失败仅粘性回退本图元、不整卡丢失；eval 上下文 `enableClutSample = config.enableClutSample && clutState_->Ready()`。
8. **`const_cast<uint8_t*>` 写法**：`ReadClutEntryPacked` / `ReadIndexedTexel` 顶部 `uint8_t *vram = const_cast<uint8_t*>(hostVram_)` 调只读 GSMem 访问器；不改 GSMem 签名的前提下该写法是否可接受、有无 UB 风险，更稳妥替代是什么（改 GSMem 形参为 const？或内部 const_cast 下沉）。
9. **疑点专项**：`PackClut16ToR32` RGB5551→RGB8 移位与 alpha bit24；T8H/T4HL/T4HH 索引读取通道；`shadowClut_` 512 项在 CSM1 拼接多次 16 色表时是否保留其它槽位；CSM2 上传临时槽未回写 shadow 是否符合硬件语义；`clutSlots_` clamp 8..256 与 HLSL 槽号范围。

### F.3 重点新发现：982 像素 / 65536（首差异 (76,100)）

**实测事实（§C 原文，未改写）**：
- 默认变体：`A_Solid` accepted=1 diff=982/65536 firstDiff=(76,100)；`B_Textured_CT32` accepted=1 diff=982/65536 firstDiff=(76,100)；`C_T8_CLUT` accepted=0 fallback=1 diff=0；D/E/F 回退 diff=0。
- async 变体（ASYNC_PULL=1）：A/B 仍 982/65536 firstDiff=(76,100)，与同步数值完全一致；C/D/E/F 回退 PASS。
- clut 变体（CLUT_SAMPLE=1 CSM2=1）：A/B/C 均 982/65536 firstDiff=(76,100)；D/E/F 回退 PASS。
- GL 对照（§C.4）：同几何 A_Solid / B_Textured accepted=1 diff=0/65536 PASS。
- 几何：三角形顶点 `(100,100) (140,100) (120,140)`，解析面积 ≈ 800 像素；首差异 (76,100) 位于三角形外部（y=100 边上三角形 x 范围 100..140）。982 > 800，且首差异在三角形外，提示差异不只是三角形边覆盖。
- 比对口径：harness 每用例新建 `cpuVram`/`dxVram`（均 4MiB 初始 0）；CPU 侧 `GSMem::ReadCT32(cpuVram,...)`，DX11 侧 `dxBackend.ReadVram(GS_PSM_CT32,...)`（内部 PullGpu 后委托 `cpu_->ReadVram` swizzle 解码）；未比对 `SnapshotVram`。

请 agx 判断：
1. **(a) 几何原因**：982 像素最可能来自什么——UAV 软路径栅格化 vs CPU 扫描线边覆盖规则、8×8 块覆盖、整数除法/视口(VP)坐标舍入、顶点/像素中心（左上 vs 中心）规则、清屏/背景页回拷口径？请结合首差异在三角形外、数量 > 三角形面积、GL 同几何为 0 这三点给出最可能根因排序。
2. **(b) 性质判定**：这属于"PS2 GS 像素中心/左上规则"与 CPU 栅格器的实现差异（可接受的边覆盖口径偏差），还是明确 bug（背景误写/漏清、坐标映射错位、脏页回拷越界、UAV 写入范围错误）？请给出判定依据；若为规则差异，量化偏差应集中在哪些边/哪些像素。
3. **(c) 启用建议**：在 982 差异对齐之前，GPU 路径（含既有 TEXTURE_SAMPLE=1 的 CT32 纹理采样）是否可以继续默认保持关闭？当前默认全 0、仅诊断开开关跑测的保守姿态是否正确；asyncPull / clutSample / csm2 在差异未定位前是否应维持默认 0。
4. **(d) 最小诊断办法**：下一步最小侵入的探针/日志设计——例如打印差异像素坐标分布（按行/按 8×8 块直方图、外接矩形、与三角形 bbox 关系）、CPU vs DX11 在首差异点的 RGBA 原值、背景区(三角形外)差异占比、逐页脏页标记 vs 实际差异页对照；需要 harness 或后端各加什么最小开关/字段；如何用 GL 对照路径隔离"栅格化规则"与"回拷/swizzle 解码"两类问题。

### F.4 harness 覆盖度与比对口径复核（D⑤ / Q7 基准）

1. **GPU 路径是否真被覆盖**：默认环境下仅 A/B 走到 accepted（GPU）；C/D/E/F 全部 fallback。请判断 6 个用例对 DX11 GPU 路径的实际覆盖是否充分；B 纹理用例 98.5% 栅格一致度（64554/65536）是否掩盖了比对口径问题。
2. **初态口径**：Q7 基准要求先经参考后端 WriteVram 生成一致初始字节镜像（含纹理/CLUT/底色）；当前 harness 两个 vram 均初始全 0、未预填充纹理/CLUT 数据，B 用例纹理采样实际取到的是什么；C 用例 CLUT 表未预填充是否导致 GPU CLUT 查表无有效对照基准。
3. **比对口径**：DX11 侧走 `ReadVram → cpu_->ReadVram` 解码，CPU 侧直读 GSMem；两条解码路径是否等价；未比对 `SnapshotVram` 是否会漏掉漏回拷/脏页遗漏；`Present` 区域回拷 mask 与全帧比对矩形是否一致；每用例新建后端但 GPU 设备/上下文是否跨用例复用导致状态残留。
4. **回退计数可信度**：accepted/fallback 计数是否能区分"准入拒绝回退 CPU"与"资源失败粘性回退"；FALLBACK 用例 diff=0 是否真能证明回退通路不破 CPU 语义；退出码口径（allPass?0:4）与 Q7 要求的分级退出码是否对齐。
5. **缺口清单**：按 Q7 基准指出 harness 还缺哪些最小补充用例/比对（底色清屏、SnapshotVram 对照、fbp≠0、xyoffset GPU 路径、ABE GPU 路径等），并标注哪些属"下一轮必须补"、哪些可后置。

## §G. 输出格式要求

1. 逐条裁决编号 **R7-1、R7-2、…**；每条标注级别：**P0 正确性 bug**（黑帧/残影/错色/越界/状态串扰/回拷错误）、**P1 风险**（特定 PSM/拓扑/边界/时序/回退/生命周期问题）、**P2 性能或口径**（保守上界、打包字段、探测接线等不影响正确性项）。
2. 每条给：**判定**（结论一句话）+ **证据**（引用 §B 源码 文件:行 或 §C 日志原文）+ **建议改动**（具体到函数/字段/开关；若属可后置，写明前置条件）+ **优先级**（P0/P1/P2）。
3. 单列一节"**agx 确认通过**"：逐项确认本轮已落地且口径正确的改动（双槽/seq 收割/粘性丢失/512×R32_UINT/t2 R8_UINT/签名补全/nullSrvs[4]/HLSL 位号/准入回退等）。
4. 对 §F.3 的 982 像素问题，单独给一节"**982 像素专项判定**"，按 (a)(b)(c)(d) 四点作答；若证据不足以下结论，明确列出还需补哪条探针数据，不要臆断。
5. 位/寄存器口径以仓库源码为准；若认为仓库既有口径有误，单独标注"仓库既有口径疑问"，不要假设上游相反约定。
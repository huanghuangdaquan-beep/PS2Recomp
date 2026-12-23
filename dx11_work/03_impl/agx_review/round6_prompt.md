# round6 agx 审查请求（round3 两次提交：16c5419、976a2a2，diff 范围 83bb8bf..HEAD）

## 0. 背景与硬约束

- 仓库：PS2 重编译运行时，分支 `feat/dx11-gs-backend`；基线 commit `83bb8bf`；本轮两次提交 `16c5419`（round3 主体）、`976a2a2`（glhw 闭环 P0 修复 + VU1 入口守卫钩子）；送审 diff = `git diff 83bb8bf..HEAD`，工作区干净。
- 语言/平台：C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，Direct3D 11。
- GS 后端接口（16 个纯虚方法，以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：`Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`。
- GSMem swizzle / PSM 寻址在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.*`、`psmct32/ct24/ct16/ct16s/z32/z24` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/...`）。
- 目标硬件：Intel i3-4170（Haswell 2C4T 3.70GHz，AVX2 仅 opt-in 探针，基线 x86-64-v2）+ HD4400 核显（GL 4.3，驱动 20.19.15.4531，无独显）+ 12GB DDR3-1333 UMA（带宽口径 ≈20.8GB/s）。禁止脱离此口径给优化。
- 通用性红线：禁止游戏名/固定 guest 地址/固定图元序列/固定纹理尺寸特化；硬编码只允许能力探测开关或 CPU 回退路径；保留探测、回退与旧路径 kill-switch；新路径默认行为与现有保守口径一致。
- 已被证伪、不得重做方向：std140 UBO 替 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`）；反深度归一化未完成前，GEQUAL(2)/GREATER(3) 不套用。
- 本轮改动未删除/清空/覆盖任何既有文件；无默认值由关放开为开；新增开关均默认 OFF。

## 1. 本轮改动概览（git diff 83bb8bf..HEAD --stat 见 §A；源码 diff 原文见 §B；真实自检输出见 §C）

### 1.1 glhw（OpenGL 后端）
- `gs_gl_vram.cpp`：`TryHarvestPresentReadback` 收割槽位由 `presentWriteSlot_` 改为 `presentWriteSlot_ ^ 1u`（提交写当前 writeSlot 后翻转，最近已提交槽位为其对偶）。
- `gs_gl_hw_backend.cpp`：
  - xyoffset uniform 传值：`u.xyOffsetX/Y = k.xyOffX/Y * (1/16.0f)`；
  - Present 阻塞模式 PBO 未收割时，先 `PullGpuPagesToHost(dispPages)` 再委托 CPU；MakeCurrent 失败走 `OnDeviceLostLocked` 粘性失活；
  - ReadVram/WriteVram 的 `ComputeGsPagesForRect` 第一参数改传 `base * 32u`（页→块单位，与 `EvaluateGlBatch/Present/Clear` 的 `fbp*32u` 同口径）；ReadVram 拉回 MakeCurrent 失败粘性失活。
- `gs_gl_state.h/.cpp`：batch key 增 `xyOffX/xyOffY`（12.4 原始位域）；删除"非零 xyoffset 一律回退 CPU"拒绝分支；bbox 在 xyoffset 扣减后的屏幕坐标系计算；深度门统一只放行 `zmask==true && (!zte || ztst==1)`。
- `gs_gl_shaders.cpp`：GLSL 430/330 分级；新增 env `PS2X_GL_FORCE_GLSL330=1` kill-switch 强制 330 core。

### 1.2 DX11
- `gs_dx11_pages_estimate.h`（新增）：`EstimateTargetPagesPrecise`（逐像素 swizzle，复用 `GSMem::TargetPixelOffset`）+ `EstimateTargetPagesFast`（页瓦片网格保守上界 + 行线性兜底，Fast ⊇ Precise）。
- `gs_dx11_backend.cpp`：本地旧估计器移出；按 `config_.preciseDirtyPages` 选 Precise/Fast；`DrawStateSig` 补 `aref/datm/aem/colclamp/xyOffX/xyOffY/tex1Pack/fogPack/dimx/ctxt`，`operator==` 与 `MakeDrawStateSig` 同步。

### 1.3 纯 CPU 后端
- `gs_cpu_backend.h`：前向声明 `class GSCpuDirtyPresentCache`；`m_dirtyPresent` 持有唯一指针；`m_cpuAvx2`。
- `gs_cpu_backend.cpp`：InitializeNow 探测 AVX2（`PS2X_CPU_AVX2=0` 强制关，不用 `-march=native`）；ResetUnlocked 建/配/失效脏行缓存；SubmitNow 按顶点 y 范围标脏行；WriteVramUnlocked 标单像素；ClearFramebufferNow 标 scissor 行。**脏行簿记已接线，Present 解码路径尚未切行级复用。**

### 1.4 VU1
- `ps2_vu1_core.cpp`：include 守卫谓词头；`run()` 顶部加默认 OFF 的 native 门控钩子（`PS2X_VU1_NATIVE=1` 且 `Unit::VU1` 且 `!pipelinesPending()` 时采样 `Vu1EntryGuardState` 交 `ShouldDeclineNativeEntry` 判定）；当前无 native 翻译块，守卫通过也落回解释器循环；UndoLog/并发守卫/lane 推测预留不接线。

### 1.5 自检 harness（不进运行时构建，`dx11_work/03_impl/smoke/`）
- `gl_selfcheck3.cpp`（301 行）：直构 `GSGlHwBackend` 双 Case：Case1 PureGPU-PBO（GPU 三角 → Present 双 PBO 收割 → ReadVram → `GSMem::ReadCT32` 三处一致）；Case2 Mixed-Pull（宿主脏像素 + 同帧 GPU 三角，核对三角像素与宿主像素三处一致）。
- `gl_selfcheck_hw.cpp`（320 行）：agx 交付的同口径双 Case 自检，与 selfcheck3 互证。
- `gs_pages_selfcheck.cpp`（121 行）：4000 轮随机 PSM/bbox，断言 Fast ⊇ Precise，统计漏标/多标与两套耗时。
- `vu1_guards_selfcheck.cpp`（112 行）：入口守卫、结构拒绝枚举、同 VF 上下位写掩码、lane 推测满足、UndoLog 记录/逆序回滚，共 16 项。

## §A. `git diff 83bb8bf..HEAD --stat`


```
 dx11_work/03_impl/build_four_r3.ps1                |  31 ++
 dx11_work/03_impl/quick_rebuild_r3.ps1             |  68 ++++
 dx11_work/03_impl/round3_rebuild_timing.txt        |  33 ++
 dx11_work/03_impl/round3_report.md                 | 353 +++++++++++++++++++++
 dx11_work/03_impl/round3_selfcheck_dx11.txt        |   4 +
 dx11_work/03_impl/round3_selfcheck_gl1.txt         |   6 +
 dx11_work/03_impl/round3_selfcheck_gl3.txt         |  17 +
 dx11_work/03_impl/round3_selfcheck_hw.txt          |  17 +
 dx11_work/03_impl/round3_selfcheck_pages.txt       |   3 +
 dx11_work/03_impl/round3_selfcheck_vu1.txt         |  18 ++
 dx11_work/03_impl/smoke/compile_dx11.bat           |  23 ++
 dx11_work/03_impl/smoke/compile_pages.bat          |  19 ++
 dx11_work/03_impl/smoke/compile_selfcheck3.bat     |  19 ++
 dx11_work/03_impl/smoke/compile_selfcheck_hw.bat   |  19 ++
 dx11_work/03_impl/smoke/compile_vu1.bat            |  20 ++
 dx11_work/03_impl/smoke/gl_selfcheck3.cpp          | 301 ++++++++++++++++++
 dx11_work/03_impl/smoke/gl_selfcheck_hw.cpp        | 320 +++++++++++++++++++
 dx11_work/03_impl/smoke/gs_pages_selfcheck.cpp     | 121 +++++++
 dx11_work/03_impl/smoke/vu1_guards_selfcheck.cpp   | 112 +++++++
 .../runtime/gs/dx11/gs_dx11_pages_estimate.h       | 119 +++++++
 ps2xRuntime/include/runtime/gs/gs_cpu_backend.h    |   8 +
 ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp    |  78 ++---
 ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp   |  31 +-
 ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp      |  13 +
 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp        |  43 ++-
 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h          |   2 +
 ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp         |   5 +-
 ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp          |  36 +++
 ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp            |  63 ++++
 29 files changed, 1827 insertions(+), 75 deletions(-)
```

## §B. git diff 83bb8bf..HEAD -- ps2xRuntime/ 源码 diff 原文

```diff
diff --git a/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h
new file mode 100644
index 0000000..34d78ff
--- /dev/null
+++ b/ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h
@@ -0,0 +1,119 @@
+#pragma once
+
+#include "runtime/gs/dx11/gs_dx11_pages.h"
+#include "runtime/gs/dx11/gs_dx11_eval.h"
+#include "runtime/gs/ps2_gs_memory.h"
+
+#include <algorithm>
+#include <cstdint>
+
+// round3 B5：目标脏页估计的两套实现，供后端热路径与自检等价性校验共用。
+//
+// Precise：按 PS2 块 swizzle 地址逐像素求页交集（与 GSCpuBackend 同一套 GSMem 页表）。
+//          精确，但全屏大图元约 W*H 次 TargetPixelOffset 调用。
+// Fast：   保守上界估计。先按行线性 stride 取页范围（保证不漏标任何被触及的行），
+//          再按 64 像素列步长 / 页行步长采样补标；Fast 结果一定是 Precise 的超集
+//          （自检用例断言 Fast ⊇ Precise）。未支持 PSM 兜底线性占位。
+//
+// 注意：Fast 宁可多标页、不可漏标；漏标脏页会导致 GPU 写入未被回拷而出现残影。
+
+namespace
+{
+inline uint32_t PagesEstimateBpp(uint8_t psm) noexcept
+{
+    return (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
+}
+} // namespace
+
+// 逐像素 swizzle 精确估计。
+inline GSDx11PageSet EstimateTargetPagesPrecise(uint32_t baseBlocks, uint32_t fbw, uint8_t psm,
+                                                const GSDx11Bbox &box) noexcept
+{
+    GSDx11PageSet out{};
+    if (!box.valid || fbw == 0u) return out;
+    const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
+    const uint32_t bpp = PagesEstimateBpp(psm);
+    for (int32_t y = box.minY; y <= box.maxY; ++y)
+    {
+        if (y < 0) continue;
+        for (int32_t x = box.minX; x <= box.maxX; ++x)
+        {
+            if (x < 0) continue;
+            uint32_t byteOff;
+            if (offset != nullptr)
+                byteOff = offset(baseBlocks, fbw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
+            else
+                byteOff = baseBlocks * 256u + static_cast<uint32_t>(y) * fbw * 64u * bpp +
+                          static_cast<uint32_t>(x) * bpp;
+            out.set(GSDx11PageSet::pageOfOffset(byteOff));
+        }
+    }
+    return out;
+}
+
+namespace
+{
+inline uint32_t FastPageWidth(uint8_t psm) noexcept
+{
+    return (psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 ||
+            psm == GS_PSM_T4HL || psm == GS_PSM_T4HH)
+               ? 128u
+               : 64u;
+}
+
+inline uint32_t FastPageHeight(uint8_t psm) noexcept
+{
+    switch (psm)
+    {
+    case GS_PSM_CT16:
+    case GS_PSM_CT16S:
+    case GS_PSM_Z16:
+    case GS_PSM_Z16S:
+    case GS_PSM_T8:
+    case GS_PSM_T8H:
+        return 64u;
+    case GS_PSM_T4:
+    case GS_PSM_T4HL:
+    case GS_PSM_T4HH:
+        return 128u;
+    default:
+        return 32u;
+    }
+}
+} // namespace
+
+// 块线性瓦片保守快速估计（Fast ⊇ Precise）。
+// 以页瓦片（pageW×pageH）网格取 bbox 覆盖的全部瓦片：任一被触及像素必属其瓦片，
+// 故瓦片集合是逐像素 swizzle 结果的超集；不做页内逐像素寻址，开销近似 O(瓦片数)。
+inline GSDx11PageSet EstimateTargetPagesFast(uint32_t baseBlocks, uint32_t fbw, uint8_t psm,
+                                             const GSDx11Bbox &box) noexcept
+{
+    GSDx11PageSet out{};
+    if (!box.valid || fbw == 0u) return out;
+    const uint32_t pageW = FastPageWidth(psm);
+    const uint32_t pageH = FastPageHeight(psm);
+    const uint32_t stridePages = std::max<uint32_t>(1u, (fbw * 64u) / pageW);
+    const uint32_t basePage = (baseBlocks >> 5u) & (kGSDx11PageCount - 1u);
+
+    const int32_t col0 = std::max(0, box.minX) / static_cast<int32_t>(pageW);
+    const int32_t col1 = std::max(0, box.maxX) / static_cast<int32_t>(pageW);
+    const int32_t row0 = std::max(0, box.minY) / static_cast<int32_t>(pageH);
+    const int32_t row1 = std::max(0, box.maxY) / static_cast<int32_t>(pageH);
+    for (int32_t tr = row0; tr <= row1; ++tr)
+    {
+        for (int32_t tc = col0; tc <= col1; ++tc)
+        {
+            const uint32_t page = (basePage + static_cast<uint32_t>(tr) * stridePages +
+                                   static_cast<uint32_t>(tc)) &
+                                  (kGSDx11PageCount - 1u);
+            out.set(page);
+        }
+    }
+    // 附加行线性上界，兜底瓦片 stride 口径与个别 PSM 布局不一致的情形（宁可多标不漏标）。
+    const uint32_t bpp = PagesEstimateBpp(psm);
+    const uint32_t strideBytes = fbw * 64u * bpp;
+    const uint32_t startByte = baseBlocks * 256u + static_cast<uint32_t>(std::max(0, box.minY)) * strideBytes;
+    const uint32_t rows = static_cast<uint32_t>(std::max(0, box.maxY) - std::max(0, box.minY) + 1);
+    out.orWith(GSDx11PageSet::pagesForRect(startByte, rows * strideBytes));
+    return out;
+}
diff --git a/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h b/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h
index f7274a9..4fd5f49 100644
--- a/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h
+++ b/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h
@@ -4,6 +4,7 @@
 #include "runtime/gs/gs_texture_page_cache.h"
 
 #include <array>
+#include <memory>
 #include <atomic>
 #include <bitset>
 #include <condition_variable>
@@ -17,6 +18,8 @@
 
 struct GSRegisters;
 
+namespace ps2x { namespace gs { namespace cpu { class GSCpuDirtyPresentCache; } } }
+
 class GSCpuBackend final : public GSRasterBackend
 {
 public:
@@ -415,4 +418,9 @@ private:
         std::function<void(uint32_t)> job;
     };
     InFlight m_inflight;
+
+    // round3 C1：脏行簿记缓存（行级复用尚未在 Present 解码路径切换，当前仅记录脏行）。
+    std::unique_ptr<ps2x::gs::cpu::GSCpuDirtyPresentCache> m_dirtyPresent;
+    // round3 C2：CPUID 探测到 AVX2（PS2X_CPU_AVX2=0 可强制关；不使用 -march=native）。
+    bool m_cpuAvx2 = false;
 };
diff --git a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
index 97ed5da..1d22c76 100644
--- a/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
+++ b/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
@@ -9,6 +9,7 @@
 #include "gs_dx11_shaders.h"
 #include "gs_dx11_vram.h"
 #include "runtime/gs/dx11/gs_dx11_regs.h"
+#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
 #include "runtime/gs/gs_cpu_backend.h"
 #include "runtime/gs/ps2_gs_memory.h"
 #include "runtime/ps2_memory.h"
@@ -52,45 +53,7 @@ struct alignas(16) GsDrawCbCpu
 static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
 static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");
 
-GSDx11PageSet EstimateTargetPages(uint32_t baseBlocks, uint32_t fbw, uint8_t psm, const GSDx11Bbox &box) noexcept
-{
-    if (!box.valid || fbw == 0u) return {};
-    const uint32_t bpp = (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
-    const uint32_t strideBytes = fbw * 64u * bpp;
-    const uint32_t startByte = baseBlocks * 256u + static_cast<uint32_t>(box.minY) * strideBytes;
-    const uint32_t rows = static_cast<uint32_t>(box.maxY - box.minY + 1);
-    return GSDx11PageSet::pagesForRect(startByte, rows * strideBytes);
-}
-
-// R2-2 / round2-fix P1-6：按 PS2 块 swizzle 地址逐像素求页交集。复用 GSMem::TargetPixelOffset
-// 与 GSCpuBackend 同一套页表；未支持 PSM 兜底线性占位（保守上界，宁可多标不漏标）。
-GSDx11PageSet EstimateTargetPagesPrecise(uint32_t baseBlocks, uint32_t fbw, uint8_t psm, const GSDx11Bbox &box) noexcept
-{
-    GSDx11PageSet out{};
-    if (!box.valid || fbw == 0u) return out;
-    const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
-    const uint32_t bpp = (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
-    for (int32_t y = box.minY; y <= box.maxY; ++y)
-    {
-        if (y < 0) continue;
-        for (int32_t x = box.minX; x <= box.maxX; ++x)
-        {
-            if (x < 0) continue;
-            uint32_t byteOff;
-            if (offset != nullptr)
-            {
-                byteOff = offset(baseBlocks, fbw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
-            }
-            else
-            {
-                byteOff = baseBlocks * 256u + static_cast<uint32_t>(y) * fbw * 64u * bpp +
-                          static_cast<uint32_t>(x) * bpp;
-            }
-            out.set(GSDx11PageSet::pageOfOffset(byteOff));
-        }
-    }
-    return out;
-}
+// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。
 
 // P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
 GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
@@ -148,6 +111,12 @@ struct DrawStateSig
     uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
     // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
     uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
+    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
+    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
+    uint16_t xyOffX = 0, xyOffY = 0;
+    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
+    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
+    uint32_t dimx = 0, ctxt = 0;
     bool operator==(const DrawStateSig &o) const noexcept
     {
         return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
@@ -160,7 +129,10 @@ struct DrawStateSig
                scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
                ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
                date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
-               aa1 == o.aa1 && scanmsk == o.scanmsk;
+               aa1 == o.aa1 && scanmsk == o.scanmsk &&
+               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
+               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
+               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
     }
 };
 
@@ -201,6 +173,24 @@ DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch) noexcept
     s.fge = pr.fge ? 1u : 0u;
     s.aa1 = pr.aa1 ? 1u : 0u;
     s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
+    // round3 B4：补齐漏键字段
+    s.aref = test.aref;
+    s.datm = test.datm ? 1u : 0u;
+    s.aem = batch.state.texa.aem ? 1u : 0u;
+    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
+    s.xyOffX = gs.xyoffset.ofx;
+    s.xyOffY = gs.xyoffset.ofy;
+    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
+                  (static_cast<uint32_t>(t1.mxl) << 1u) |
+                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
+                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
+                  (static_cast<uint32_t>(t1.l) << 6u) |
+                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k)) << 8u);
+    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
+                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
+                (static_cast<uint32_t>(batch.state.fogB) << 16u);
+    s.dimx = static_cast<uint32_t>(batch.state.dimx);
+    s.ctxt = pr.ctxt ? 1u : 0u;
     return s;
 }
 
@@ -442,15 +432,15 @@ void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
         if (config_.preciseDirtyPages)
             return EstimateTargetPagesPrecise(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                               batch.state.context.frame.psm, b);
-        return EstimateTargetPages(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
-                                   batch.state.context.frame.psm, b);
+        return EstimateTargetPagesFast(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
+                                        batch.state.context.frame.psm, b);
     };
     auto estimateZPages = [&](const GSDx11Bbox &b) {
         if (config_.preciseDirtyPages)
             return EstimateTargetPagesPrecise(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                               batch.state.context.zbuf.psm, b);
-        return EstimateTargetPages(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
-                                   batch.state.context.zbuf.psm, b);
+        return EstimateTargetPagesFast(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
+                                        batch.state.context.zbuf.psm, b);
     };
     batchColorPages_.orWith(estimateColorPages(box));
     // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
diff --git a/ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp b/ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp
index 89abaf9..7c907d8 100644
--- a/ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp
+++ b/ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp
@@ -800,8 +800,9 @@ void GSGlHwBackend::FlushPendingLocked() const
     GSGlBatchUniformParams u{};
     u.rtWidth = static_cast<float>(rt->width);
     u.rtHeight = static_cast<float>(rt->height);
-    u.xyOffsetX = 0.0f;
-    u.xyOffsetY = 0.0f;
+    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
+    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
+    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
     u.fst = k.fst;
     u.tme = k.tme;
     u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
@@ -1142,7 +1143,20 @@ PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
         return frame;
     }
 
-    // 若非阻塞模式下首帧尚未收割到 PBO，安全回退到 cpu_->Present
+    // round3 Q1：阻塞模式（pboNonBlocking==false）下若 PBO 未收割到，必须先把显示区 GPU 脏页拉回
+    // hostVram_ 再委托 cpu_->Present，避免回退产出黑帧/旧帧；非阻塞首帧允许回退旧帧。
+    if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
+    {
+        GSGlScopedMakeCurrent guard(*ctx_);
+        if (guard.IsBound())
+        {
+            vram_->PullGpuPagesToHost(dispPages);
+        }
+        else
+        {
+            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
+        }
+    }
     return cpu_->Present(request);
 }
 
@@ -1286,8 +1300,10 @@ uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint3
 
     if (!IsFallbackOnlyLocked())
     {
+        // round3 Q1：ComputeGsPagesForRect 第一参数为块单位，与 EvaluateGlBatch/Present/Clear 的 fbp*32u 同口径；
+        // 漏乘 32u 会在 fbp!=0 时错算 32 倍、漏拉 GPU 脏页（fbp==0 时被掩盖）。
         const GSGlPageSet pixelPage = ComputeGsPagesForRect(
-            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);
+            base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);
 
         if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
         {
@@ -1301,6 +1317,10 @@ uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint3
                 // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                 vram_->PullGpuPagesToHost(pixelPage);
             }
+            else
+            {
+                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
+            }
         }
     }
 
@@ -1320,8 +1340,9 @@ void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t
         return;
     }
 
+    // round3 Q1：base 为页号/块寄存器单位，统一换算为块单位（base * 32u），与其余路径同口径
     const GSGlPageSet pixelPage = ComputeGsPagesForRect(
-        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);
+        base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);
 
     if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
     {
diff --git a/ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp b/ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
index aebdee5..ef37528 100644
--- a/ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
+++ b/ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
@@ -1,6 +1,8 @@
 #include "gs_gl_shaders.h"
 
 #include <cstdio>
+#include <cstdlib>
+#include <cstring>
 #include <fstream>
 #include <sstream>
 #include <vector>
@@ -348,7 +350,18 @@ bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
     gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
     supportsDualSourceBlend_ = (maxDualSrc >= 1);
 
+    // round3 Q2(c)：GLSL 分级 —— 支持 430 时默认走 430，否则降级 330；env PS2X_GL_FORCE_GLSL330=1
+    // 可强制压回 330 core（kill-switch，便于在 430 编译/驱动异常时回退）。
     usesGlsl430_ = device_->Caps().SupportsGlsl430();
+    {
+        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
+        if (force330 != nullptr &&
+            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
+             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
+        {
+            usesGlsl430_ = false;
+        }
+    }
     const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";
 
     std::string vsSrc;
diff --git a/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp b/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp
index 524327d..937d37d 100644
--- a/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp
+++ b/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp
@@ -219,6 +219,7 @@ bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
     return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
            scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
            scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
+           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
            fba == o.fba && scanmsk == o.scanmsk &&
            zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
            ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
@@ -309,12 +310,10 @@ GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
         res.rejectReason = GSGlRejectReason::InvalidVertexCount;
         return res;
     }
-    // agx round5 复核（P0-1）：xyoffset 变换层扣减未实现前，非零 xyoffset 回退 CPU。
-    if (ctx.xyoffset.ofx != 0u || ctx.xyoffset.ofy != 0u)
-    {
-        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
-        return res;
-    }
+    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
+    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
+    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx >> 4);
+    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy >> 4);
 
     // 2) 帧缓冲格式与 fbmsk 校验
     if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
@@ -350,16 +349,9 @@ GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
     }
     // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
     // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
-    if (!config.enableDepthTest)
-    {
-        // 仅允许 ZTEST=ALWAYS(1) 且不依赖真实深度写入的状态通过（具体 zmask 极性待核实，保守要求 zmask==true 对齐现仓库 dx11_eval）
-        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
-        {
-            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
-            return res;
-        }
-    }
-    else if (test.zte && test.ztst > 3u)
+    // round3 Q1：反深度归一化与深度状态绑定完成前，即使开启 enableDepthTest 也绝不放行
+    // GEQUAL(2)/GREATER(3)/NEVER(0)，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))。
+    if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
     {
         res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
         return res;
@@ -398,16 +390,17 @@ GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
 
     // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
     const uint32_t vCount = isSprite ? 2u : 3u;
-    float minX = batch.vertices[0].x;
-    float maxX = batch.vertices[0].x;
-    float minY = batch.vertices[0].y;
-    float maxY = batch.vertices[0].y;
+    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
+    float minX = batch.vertices[0].x - ofxPx;
+    float maxX = batch.vertices[0].x - ofxPx;
+    float minY = batch.vertices[0].y - ofyPx;
+    float maxY = batch.vertices[0].y - ofyPx;
     for (uint32_t i = 1u; i < vCount; ++i)
     {
-        minX = std::min(minX, batch.vertices[i].x);
-        maxX = std::max(maxX, batch.vertices[i].x);
-        minY = std::min(minY, batch.vertices[i].y);
-        maxY = std::max(maxY, batch.vertices[i].y);
+        minX = std::min(minX, batch.vertices[i].x - ofxPx);
+        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
+        minY = std::min(minY, batch.vertices[i].y - ofyPx);
+        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
     }
 
     const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
@@ -449,6 +442,8 @@ GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
     k.scissorY0 = ctx.scissor.y0;
     k.scissorX1 = ctx.scissor.x1;
     k.scissorY1 = ctx.scissor.y1;
+    k.xyOffX = ctx.xyoffset.ofx;
+    k.xyOffY = ctx.xyoffset.ofy;
     k.fba = ctx.fba;
     k.scanmsk = st.scanmsk;
 
diff --git a/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h b/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h
index 8e2a3e7..3c6fdbc 100644
--- a/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h
+++ b/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h
@@ -110,6 +110,8 @@ struct GSGlBatchKey
     uint16_t scissorY0 = 0u;
     uint16_t scissorX1 = 0u;
     uint16_t scissorY1 = 0u;
+    uint16_t xyOffX = 0u; // XYOFFSET (12.4 定点，存原始位域；变换层按 /16 扣减)
+    uint16_t xyOffY = 0u;
     uint64_t fba = 0u;
     uint64_t scanmsk = 0u;
 
diff --git a/ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp b/ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
index 6f337cd..c1f2d05 100644
--- a/ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
+++ b/ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
@@ -942,8 +942,9 @@ bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
     }
 
     const GSGlProcs &gl = device_->Procs();
-    // 优先尝试收割上一帧槽位；若无则仅在允许阻塞时收割当前槽位
-    const uint32_t readSlotIdx = presentWriteSlot_;
+    // 优先尝试收割上一帧槽位；提交时写入 presentWriteSlot_ 后再翻转，故最近已提交槽位为 writeSlot^1。
+    // round3 续修正：原实现读 presentWriteSlot_ 本身（尚未提交的空槽），导致收割到全黑/未初始化 PBO。
+    const uint32_t readSlotIdx = presentWriteSlot_ ^ 1u;
     PresentPboSlot &slot = presentPbos_[readSlotIdx];
     if (!slot.inFlight || slot.fence == nullptr)
     {
diff --git a/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp b/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp
index f42ccda..33f9b02 100644
--- a/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp
+++ b/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp
@@ -8,6 +8,8 @@
 #include "runtime/gs/ps2_gs_memory.h"
 #include "runtime/ps2_memory.h"
 #include "ps2_log.h"
+#include "gs_cpu_dirty_present.h"
+#include "gs_cpu_opt_helpers.h"
 #include <atomic>
 #include <algorithm>
 #include <chrono>
@@ -1870,6 +1872,9 @@ void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
     ClearPendingUnlocked();
     m_vram = vram;
     m_vramSize = vramSize;
+    // round3 C2：CPUID 探测 AVX2（PS2X_CPU_AVX2=0 强制关；不使用 -march=native）。
+    const bool reqAvx2 = ps2x::gs::cpu::ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true);
+    m_cpuAvx2 = reqAvx2 && ps2x::gs::cpu::ProbeCpuAvx2Support();
     ResetUnlocked();
 }
 
@@ -1893,6 +1898,11 @@ void GSCpuBackend::ResetUnlocked()
     m_localToHostBuffer.clear();
     m_localToHostReadPos = 0u;
     m_uploadCarryBytes = 0u;
+    // round3 C1：重置脏行簿记（行级复用解码路径尚未切换，先保持旧整帧行为）。
+    if (!m_dirtyPresent)
+        m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
+    m_dirtyPresent->ConfigureFromEnv();
+    m_dirtyPresent->InvalidateAll();
 }
 
 void GSCpuBackend::SubmitNow(const GSPrimitiveBatch &batch)
@@ -1906,6 +1916,26 @@ void GSCpuBackend::SubmitNow(const GSPrimitiveBatch &batch)
         if (batch.state.prim.tme)
             gsStats().texturedPrims.fetch_add(1u, std::memory_order_relaxed);
     }
+    // round3 C1：记录本图元触及的行（脏行缓存；行级复用解码路径尚未切换）。
+    if (m_dirtyPresent)
+    {
+        int32_t yMin = std::numeric_limits<int32_t>::max();
+        int32_t yMax = std::numeric_limits<int32_t>::min();
+        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
+        {
+            const int32_t y = static_cast<int32_t>(batch.vertices[vi].y);
+            yMin = std::min(yMin, y);
+            yMax = std::max(yMax, y);
+        }
+        if (yMin <= yMax)
+        {
+            m_dirtyPresent->MarkFrameRowsDirty(batch.state.context.frame.fbp,
+                                               batch.state.context.frame.fbw,
+                                               batch.state.context.frame.psm,
+                                               static_cast<uint32_t>(std::max(0, yMin)),
+                                               static_cast<uint32_t>(std::max(0, yMax)));
+        }
+    }
     if (RasterParticipants() > 1u)
         QueuePrimitive(batch);
     else
@@ -2077,6 +2107,8 @@ void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, u
         spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
         m_texturePageCache.Snapshot(m_vram);
     m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
+    if (m_dirtyPresent)
+        m_dirtyPresent->MarkSinglePixelDirty(psm, base, bw, x, y);
 }
 
 void GSCpuBackend::SnapshotVramNow(std::vector<uint8_t> &out) const
@@ -4076,6 +4108,10 @@ bool GSCpuBackend::ClearFramebufferNow(const GSContext &context, uint32_t rgba)
     if (context.frame.psm != GS_PSM_CT32 && context.frame.psm != GS_PSM_CT24 && context.frame.psm != GS_PSM_CT16 &&
         context.frame.psm != GS_PSM_CT16S)
         return false;
+    // round3 C1：记录清屏触及的行（脏行缓存；行级复用解码路径尚未切换）。
+    if (m_dirtyPresent)
+        m_dirtyPresent->MarkFrameRowsDirty(context.frame.fbp, context.frame.fbw,
+                                           context.frame.psm, y0, y1);
     // WriteVramUnlocked snapshots the texture cache's live page before the first write to it. A row writes
     // exactly the pages of its span and the live page keeps its bytes until then, so checking every row up
     // front is the same, and leaves the rows free to be written directly and in parallel.
diff --git a/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp b/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp
index 67d8544..30fcafb 100644
--- a/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp
+++ b/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp
@@ -3,6 +3,10 @@
 #include "runtime/gs/gs_frontend.h"
 #include "runtime/ps2_memory.h"
 #include "ps2_vu1_detail.h"
+// round3: 接入 VU1 安全守卫谓词头。当前 core 仍是精确解释器、尚无 native 编译入口，
+// 因此守卫暂不在热路径拦截；头文件随 TU 接入，待 native entry 落地后复用 ShouldDeclineNativeEntry。
+// 开关回退：删除此 include 即回到未接线状态。
+#include "ps2_vu1_safety_guards.h"
 
 #include <algorithm>
 #include <cfenv>
@@ -20,6 +24,43 @@ namespace
     {
         return static_cast<uint8_t>(1u << (3u - component));
     }
+
+    // round4 Q7：一次解析 VU1 native 总开关（默认 OFF，禁止热路径调用 getenv）。
+    bool IsVu1NativeEntryEnabledOnce() noexcept
+    {
+        static const bool enabled = []() noexcept -> bool
+        {
+            const char *raw = std::getenv("PS2X_VU1_NATIVE");
+            return raw != nullptr &&
+                   (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
+                    std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
+        }();
+        return enabled;
+    }
+
+    // round4 Q7：一次解析 VU1 安全调试开关（默认均 OFF）。
+    const ps2x::vu1::Vu1SafetyDebugConfig &GetVu1SafetyDebugConfigOnce() noexcept
+    {
+        static const ps2x::vu1::Vu1SafetyDebugConfig cfg =
+            ps2x::vu1::LoadVu1SafetyDebugConfigFromEnvOnce();
+        return cfg;
+    }
+
+    // 从解释器权威状态实时采样 E.12 入口守卫，不维护冗余副本以防状态漂移。
+    ps2x::vu1::Vu1EntryGuardState BuildVu1EntryGuardState(bool xgkickActive,
+                                                          bool branchPending,
+                                                          bool ebit,
+                                                          bool stopRequested,
+                                                          bool haltAfterDelaySlot) noexcept
+    {
+        ps2x::vu1::Vu1EntryGuardState st{};
+        st.xgkickActive = xgkickActive;
+        st.branchPending = branchPending;
+        st.ebit = ebit;
+        st.stopRequested = stopRequested;
+        st.haltAfterDelaySlot = haltAfterDelaySlot;
+        return st;
+    }
 }
 
 void VU1Interpreter::addVfRead(InstructionUsage &usage, uint8_t reg, uint8_t lanes)
@@ -1635,6 +1676,28 @@ void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,
     const bool useVuRounding = std::fesetround(FE_TOWARDZERO) == 0;
     const uint64_t budgetEnd = m_cycle + maxCycles;
     bool programEnded = false;
+
+    // round4 Q7：未来 native 块最小门控钩子。默认 OFF（PS2X_VU1_NATIVE=0），当前无 native 后端，
+    // 恒回退下方精确解释器循环；开关默认关闭 + 守卫未通过时不改变任何现有行为。
+    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1 && !pipelinesPending())
+    {
+        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
+            m_xgkick.active,
+            m_state.branchPending,
+            m_state.ebit,
+            m_stopRequested,
+            m_state.haltAfterDelaySlot);
+        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
+        (void)debugCfg; // 待 native 块落地后绑定 Vu1Mem16KBConcurrencyGuard 与 Vu1QwordUndoLog 回滚闭环
+        // 守卫未通过（ShouldDeclineNativeEntry==true）时必须留在精确解释器；当前仓库尚未接入 native
+        // 翻译块，即使守卫通过也安全落入下方解释器循环，不启用 UndoLog 开销。
+        if (!ps2x::vu1::ShouldDeclineNativeEntry(guardState))
+        {
+            // 未来接入顺序：concurrencyGuard.TryEnter -> undoLog.BeginRun -> nativeBlock(..., &undoLog)
+            // -> bailout/forceFallbackReplay 时 RollbackAndReturnFalse，否则 Commit()，最后 Leave。
+        }
+    }
+
     while (m_cycle < budgetEnd && !m_stopRequested)
     {
         commitReadyPipelines();
```

## §C. 真实自检输出（HD4400，本机实测，exit 0 除标注外）

### round3_selfcheck_gl3.txt
```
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
[selfcheck3] STATUS: PASS
```

### round3_selfcheck_hw.txt
```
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
```

### round3_selfcheck_pages.txt
```
[pages] rounds=4000 mismatches(Fast 漏标)=0 precisePages=23426 extraPages=22357
[pages] mixed elapsed=86.57 ms | Precise=82.84 ms | Fast=1.09 ms | Fast/Precise=0.01x
[pages] STATUS: PASS
```

### round3_selfcheck_vu1.txt
```
[vu1] main entered
[vu1] idle entry accepted                        OK
[vu1] xgkick active declines                     OK
[vu1] branch pending declines                    OK
[vu1] ebit declines                              OK
[vu1] normal pair supported                      OK
[vu1] branch not penultimate rejected            OK
[vu1] branch in delay slot rejected              OK
[vu1] branch with E-bit rejected                 OK
[vu1] CLIP+FCSET same pair rejected              OK
[vu1] upper/lower RW hazard rejected             OK
[vu1] same VF lower mask suppressed to 0         OK
[vu1] different VF lower mask kept               OK
[vu1] VF00 never writable                        OK
[vu1] speculated lanes satisfied                 OK
[vu1] unsatisfied lanes detected                 OK
[vu1] undo log rollback restores bytes           OK
[vu1] STATUS: PASS (failures=0)
```

### round3_selfcheck_dx11.txt
```
[selfcheck] exe dir: C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\smoke
[selfcheck] STATUS: device OK (HARDWARE, feature level 0xb100)
[selfcheck] STATUS: VS shader COMPILED
[selfcheck] STATUS: PS shader COMPILED
```

### round3_selfcheck_gl1.txt
```
[selfcheck] STATUS: context OK renderer=Intel(R) HD Graphics 4400 version=4.3.0 - Build 20.19.15.4531
[selfcheck] STATUS: VS COMPILED, FS COMPILED
[selfcheck] STATUS: program link LINKED
[selfcheck] STATUS: FBO COMPLETE (0x8CD5)
[selfcheck] STATUS: readback pixel RGBA=(51,102,204,255)
[selfcheck] STATUS: PASS
```

## §D. 已知未合入/后置清单（这些不是本轮必须改，请勿重复列为 P0；可在"可后置"栏复核其合理性）

- DX11 batcher（UAV 软路径 TRIPLESTRIP→TRIANGLELIST、独立三角 VB、实例化盒 IB、`PS2X_DX11_BATCHER_V2` 共存开关）：未接入，默认走现有 `FlushPending/BindAndDrawGroup`。
- DX11 tex_state / HLSL 闭式 swizzle / CLUT 512×1 R32_UINT / 镜像增量脏页：未接入；索引纹理(T8/T4)/CSM2/Z32/Z24 纹理路径默认关。
- DX11 双 staging + 双 EVENT 查询非阻塞收割、同步路径强制收割、显示区∩脏页回拷：未接入。
- glhw：strip/fan/SPRITE 顶点展开；深度附件脏页追踪/槽复用回写/解绑；纹理脏页增量上传；隐藏窗口独立 HGLRC + 互斥/跨线程检测；430 编译失败后自动重试 330 的降级路径；回放比对强制同步。
- CPU：脏行复用解码路径切换（簿记已接）；AVX2 span 填充开关打开并实测；UploadFrame 残影回归自检。
- VIF1 两枚守卫头（`ps2_vif1_path2_guard.h` / `ps2_runtime_arbiter_guard.h`）不接线、落树预留；无异步 worker 下 FLUSH 系列 no-op 即精确同步语义，严禁自旋。
- CPU↔GPU 逐像素回放对比自检未建（阻塞：DX11 后端像素未独立跑通）；真机挂 ELF 出帧未做。

## 请按以下格式逐条裁决

1. 每条结论标注级别：**P0 正确性 bug**（会出黑帧/残影/错色/越界/状态串扰）、**P1 风险**（特定 PSM/拓扑/边界条件下可能出错，或回退路径粘性/线程/资源生命周期问题）、**P2 性能或口径**（保守上界偏多、打包/字段口径、探测接线等不影响正确性的项）。
2. 每条给：`文件:行` + agx 原话要点 + "下一步最小修复"（具体到函数/字段/开关；若属可后置，写明前置条件）。
3. 单列一节"agx 确认通过"：逐项确认本轮已落地且口径正确的改动（PBO 槽位、块单位 *32u、深度门、xyoffset 状态键与 bbox 扣减、签名补全、Fast/Precise 等价性、AVX2 探针、VU1 钩子默认 OFF 安全性等）。
4. 重点复核项：
   - `base * 32u` 块单位换算在 ReadVram/WriteVram 是否与 `ComputeGsPagesForRect` 内部 `basePage=baseBlocks>>5` 完全一致；fbp≠0 时是否还有漏拉脏页路径。
   - PBO 收割槽位 `^1u` 在首帧/回退/设备丢失/双槽未满各种时序下是否仍能取到最近已提交槽。
   - xyoffset 口径：`>>4` 截断（整数像素）与 12.4 定点 `/16` 精确换算的差异；bbox 扣减、scissor 半开区间夹紧、uniform 传值三处是否同口径。
   - 深度门 `zmask==true && (!zte || ztst==1)` 是否漏掉合法 Always/不写 Z 组合；反深度未归一化前拒绝 GEQUAL/GREATER/NEVER 是否保守正确。
   - `DrawStateSig` 新增字段是否仍有漏键（CLUT 失效序号、texa、clamp、tex0 族等）；`tex1Pack` 中 k 为有符号 12 位打包是否有符号位/移位溢出；`fogPack`/`dimx`/`ctxt` 打包是否与 HLSL CB 同源。
   - Fast 估计上界：T8/T4 页宽 128、CT16/Z16 行高 64、T4 行高 128、默认 32；stridePages 与 `basePage` 按页线性铺瓦在 Z32/Z24/特殊 PSM 下是否真的 ⊇ Precise；行线性兜底是否覆盖瓦片遗漏。
   - CPU 脏行簿记：SubmitNow 的 y 范围是否应扣减 xyoffset；WriteVram/ClearFramebuffer 标脏口径与 Present 解码路径未来衔接是否一致；AVX2 探针失败/环境关闭时无空指针。
   - VU1 钩子：采样字段（xgkick/branchPending/ebit/stopRequested/haltAfterDelaySlot）是否与解释器权威状态一致；`!pipelinesPending()` 条件是否足以保证入口安全；空 native 块路径下是否有任何热路径额外开销。
   - 自检覆盖缺口：现有 4 个 harness 未覆盖 CLUT swizzle、纹理采样、ABE 混合、ZTST 深度回读、strip/fan/sprite；这些缺口对应的代码路径当前是拒绝回退 CPU 还是仍在放行。
5. 位/寄存器口径以仓库源码为准；若你认为仓库既有口径有误，单独标注"仓库既有口径疑问"，不要假设上游相反约定。


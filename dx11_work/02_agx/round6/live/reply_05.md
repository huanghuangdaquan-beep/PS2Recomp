生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 重构脏行簿记与 Present 解码路径
[Agent 状态] 持久化脏行簿记成员与接口
[Agent 状态] 升级 Present 从脏行解码
[Agent 状态] 闭环 UploadImage 与拷贝路径
[Agent 状态] 对齐隔行场与显存边界
[Agent 状态] 实现性能采样与开关控制
[思考] 阅读代码库中的 C++ 架构问题以规划重构方案
模型输出:
## ① 簿记持久化改造

### 结论与失败点定位
- **失败点 1（临时态丢失）**：`GSCpuBackend::Present` 每次调用都在 `thread_local GSCpuBackend snapshotBackend` 上执行 `snapshotBackend.Initialize(...)` → `ResetUnlocked()` → `m_dirtyPresent->ConfigureFromEnv(); InvalidateAll()`；写侧记脏全部写在活后端 `this->m_dirtyPresent`，而读侧 `PresentFromLocalMemory` 从未读取它，且 `snapshotBackend` 每帧被重置清空。
- **失败点 2（异步捕获竞态与吞脏）**：在 `m_async == true` 时，`CaptureFrameNow` 在 GS 线程抓历史 vblank 快照，而 `Present` 在前端线程读 `m_capturedVram`。若 `Present` 直接清活后端 `m_dirtyPresent`，会与 GS 线程发生数据竞争，并吞掉 `CaptureFrameNow` 之后的新写入。
- **架构裁决**：将簿记拆为两部分，均作为**活后端成员**持久化，不随 `snapshotBackend` 重建：
  1. **写侧增量累加器 `GSDirtyDelta`**：`m_liveDirtyDelta`（受 `m_mutex` 保护，供 GS 线程/写接口记脏）+ `m_capturedDirtyDelta`（受 `m_captureMutex` 保护，供 `CaptureFrameNow` 交接）。`CaptureFrameNow` 在 `m_mutex` 下原子抽走 `m_liveDirtyDelta` 并合入 `m_capturedDirtyDelta`；同步抓取（`!captured`）时合并两份增量，异步抓取（`captured`）时只消费 `m_capturedDirtyDelta`，确保增量与快照帧严格对齐。
  2. **读侧持久解码缓存 `m_dirtyPresent`**：挂在活后端，受独立 `m_presentCacheMutex` 保护（仅 Present 线程持锁，不阻塞 GS 栅格线程）。`snapshotBackend` 改为通过 `BindSnapshotMemoryView(ptr, size)` 绑定只读内存视图，不再走 `Initialize`/`ResetUnlocked`。
  3. **生命周期与失效**：构造（`GSCpuBackend()` → `Reset()`）、重新绑定 VRAM（`InitializeNow`）、显式重置（`ResetNow`）均通过 `ResetUnlocked()` 对两份 delta 置 `SetFullInvalidate()` 并对 `m_dirtyPresent` 调 `InvalidateAll()`；析构（`~GSCpuBackend()`）先 `SetAsync(false)` 停 GS 线程并 `WaitInFlightUnlocked()`，再由 `std::unique_ptr` 安全析构，无悬空引用。

### 补丁 1：`ps2xRuntime/include/runtime/gs/gs_cpu_backend.h`
- **落点 1**：替换文件顶部前向声明 `namespace ps2x { namespace gs { namespace cpu { class GSCpuDirtyPresentCache; } } }`（保留全部 `#include`，去除原文件第 14 行重复的 `#include <memory>`）。

```h
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_texture_page_cache.h"

#include <array>
#include <atomic>
#include <bitset>
#include <condition_variable>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

struct GSRegisters;

namespace ps2x
{
namespace gs
{
namespace cpu
{
class GSCpuDirtyPresentCache;
struct GSDirtyDelta;
struct GSDirtyScanlineMask;
} // namespace cpu
} // namespace gs
} // namespace ps2x
```

- **落点 2**：替换 `private:` 中 `WriteVramUnlocked`、`PresentFromLocalMemory`、`CopyFrameToHostRgba` 声明，并新增 `BindSnapshotMemoryView`、`SnapshotVramAndTakeDirtyNow`。

```h
    void WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value, bool recordDirty = true);

    void BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept;
    void SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out, ps2x::gs::cpu::GSDirtyDelta &outDelta) const;

    PresentationFrame PresentFromLocalMemory(const GSPresentationRequest &request,
                                             ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache = nullptr,
                                             const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta = nullptr,
                                             bool enableDirtyRead = false);
    bool CopyFrameToHostRgba(const GSFrameReg &frame,
                             uint32_t width,
                             uint32_t height,
                             std::vector<uint8_t> &outPixels,
                             bool preserveAlpha,
                             bool useLocalMemoryLayout,
                             bool frameBaseIsPages,
                             uint32_t sourceOriginX,
                             uint32_t sourceOriginY,
                             const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode = nullptr,
                             uint32_t *outDecodedRows = nullptr) const;
```

- **落点 3**：替换类尾 `m_dirtyPresent` 与 `m_cpuAvx2` 成员声明。

```h
    // 读侧持久脏行解码缓存（挂在活后端，不随 snapshotBackend 重建；仅 Present 线程持 m_presentCacheMutex 访问）。
    mutable std::mutex m_presentCacheMutex;
    std::unique_ptr<ps2x::gs::cpu::GSCpuDirtyPresentCache> m_dirtyPresent;
    // 写侧增量脏记录：m_liveDirtyDelta 受 m_mutex 保护，m_capturedDirtyDelta 受 m_captureMutex 保护。
    mutable std::unique_ptr<ps2x::gs::cpu::GSDirtyDelta> m_liveDirtyDelta;
    mutable std::unique_ptr<ps2x::gs::cpu::GSDirtyDelta> m_capturedDirtyDelta;
    // PS2X_CPU_DIRTY_PRESENT（写侧簿记，默认 false）与 PS2X_CPU_DIRTY_PRESENT_READ（读侧行级解码，默认 false）。
    bool m_dirtyPresentEnabled = false;
    bool m_dirtyPresentReadEnabled = false;
    // round3 C2：CPUID 探测到 AVX2（PS2X_CPU_AVX2=0 可强制关；不使用 -march=native）。
    bool m_cpuAvx2 = false;
```

### 补丁 2：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（构造 / Initialize / Reset / Shutdown 落点）
- **落点**：`GSCpuBackend::GSCpuBackend()`、`~GSCpuBackend()`、`InitializeNow`、`ResetNow` 保持现有调用链（均汇入 `ResetUnlocked()`，析构先停线程再释放成员）；完整替换 `ResetUnlocked()`，并在 `CaptureFrameNow` 处替换为带增量交接的实现并新增两个辅助函数。

```cpp
void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_cl
WebChannel 会话已建立并关闭 (SID=rWnlsP...ryMg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_106226de97045fc4 requestId=r_55463c4b9e7396ec responseId=rc_5806e301e4fcfff9
生成遥测: 出 1.6K tok · 解码 25.2 t/s (峰值 62) · 端到端 8.4 t/s · 首字 75.9s · 总 185.7s

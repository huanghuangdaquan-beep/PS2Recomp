生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 设计同步与线程安全机制保护异步线程状态
模型输出:
本轮交付 **DX11 修复 #6（同步、线程安全、异步 GS 排空语义保留与设备丢失粘性加固）**。

设计严格遵守第 E.11（VIF1 线程纪律）、E.12（VU1 回退纪律）、R2-45/46（停机顺序与禁止持锁 join）、R2-76（`DEVICE_HUNG` / `DRIVER_INTERNAL_ERROR` 粘性设备丢失）及 F.1/F.2 约束（不改动 `GSRasterBackend` 16 个纯虚接口，不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建，新路径默认 OFF）。

---

### 一、改动分级：线程安全关键 vs 纯性能优化

| 改动项 | 分类 | 原因与约束 |
| --- | --- | --- |
| **粘性 `deviceLost_` / `dxReady_` 原子化 + 覆盖 `DEVICE_HUNG` / `DRIVER_INTERNAL_ERROR` / `DEVICE_RESET`** | **线程安全关键** | Map 或驱动 TDR 失败后必须立即阻断后续 RTV/UAV/Draw 排队，防止野指针/死锁或驱动反复重置（R2-76） |
| **`GSDx11SafeFenceWaiter` 有界让出 + 设备丢失检测 + 超时熔断** | **线程安全关键** | 防止 GPU TDR 或驱动卡死把异步 GS 线程或 EE 线程拖入永久忙等（第 E.11） |
| **停机阶段先封入口、释放 `mtx_` 排空/join、再回收 D3D11 资源** | **线程安全关键** | 严禁持 `mtx_` 做 `join()`，遵守 R2-45/46 停机顺序（封提交入口 → 排空 `vif1/copier/arbiter GS/vpExec` → 探针 → 日志 daemon → 全部 join 后释放资源） |
| **`cpuSubmittedSinceSync_` 触发 `cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish);` 后再上传 GPU** | **线程安全关键** | 当 `GSCpuBackend` 运行在 `m_async=true` 异步模式时，确保异步软件光栅线程写完 `hostVram_` 后 GPU 才读，避免跨线程数据竞争 |
| **连续 GPU 批次跳过无意义的每图元 `cpu_->Sync(Finish)`** | **纯性能优化** | 仅在 `cpuSubmittedSinceSync_ == false` 时跳过 `WaitForQueue()`，不改变跨路径同步语义 |
| **减少 `Flush()` 内无必要的全量 `PullGpu`** | **纯性能优化** | 仅在读回边界按需拉回，不改变 `Sync(Finish/LocalToHost/DebugReadback)` 的全量排空语义 |

### 二、与 VIF1 / VU1 的隔离红线（第 E.11 / E.12）

- **VIF1（E.11）**：本补丁完全限定在 `ps2xRuntime/src/lib/gs/dx11/` 内，不触碰 VIF 解释循环、不引入自旋忙等、不修改 `t_onVif1Worker` fence 守卫与 EE 票据归属、不改动 `m_vif1PendingPath2ImageQwc` 记账与 `FLUSHE / FLUSH / FLUSHA` 语义；所有等待/排空沿用既有 worker 队列与 `g_waitTicks` 口径。
- **VU1（E.12）**：DX11 后端只读/写通过 `Initialize(vram, vramSize)` 传入的 4 MiB GS VRAM 与自身 D3D11 对象，绝不访问 VU1 寄存器、16 KB VU 内存、微码状态或 `UndoLog`；不支持的 VU1 block 仍留在精确引擎（`State::failed`），入口守卫与回滚纪律零改动。

---

=== FILE: src/lib/gs/dx11/gs_dx11_sync_safety.h ===
```cpp
#pragma once

#if defined(_WIN32)

#include <atomic>
#include <cstdint>
#include <d3d11.h>
#include <dxgi.h>

namespace ps2x::gs::dx11
{

// Comprehensive D3D11 / DXGI device-removed / TDR / OOM detector (R2-76).
// Covers DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_HUNG, DXGI_ERROR_DEVICE_RESET,
// DXGI_ERROR_DRIVER_INTERNAL_ERROR, and E_OUTOFMEMORY.
bool IsDeviceRemovedOrFatalHr(HRESULT hr) noexcept;

// Checks both the operation HRESULT and ID3D11Device::GetDeviceRemovedReason().
// If device is lost, writes the root HRESULT to outReasonHr (if non-null) and returns true.
bool CheckDeviceLost(ID3D11Device *device, HRESULT opHr, HRESULT *outReasonHr) noexcept;

// Bounded, non-busy-spinning GPU event fence waiter.
// Never hangs EE or async GS thread forever on Intel HD4400 TDR / driver deadlock:
// - Fast non-blocking poll (DONOTFLUSH)
// - Bounded short YieldProcessor (< 32 iterations), then Sleep(0) / Sleep(1)
// - Checks GetDeviceRemovedReason() every wait cycle
// - Trips sticky device-lost if timeoutMs elapses
enum class GSDx11FenceWaitStatus : uint8_t
{
    Signaled = 0,
    DeviceRemoved,
    TimedOut,
    InvalidArgs,
};

GSDx11FenceWaitStatus WaitForD3D11EventFenceSafe(ID3D11Device *device,
                                                 ID3D11DeviceContext *ctx,
                                                 ID3D11Query *eventQuery,
                                                 uint32_t timeoutMs,
                                                 HRESULT *outErrorHr) noexcept;

// Atomic sticky lifecycle gate for DX11 backend.
// Guarantees:
// 1. Once deviceLost_ becomes true, dxReady_ becomes false and stays sticky until explicit Reinit.
// 2. Once shuttingDown_ becomes true, new submissions are sealed before draining/joining workers.
class GSDx11StickyLifecycle
{
public:
    void MarkReady() noexcept
    {
        deviceLost_.store(false, std::memory_order_release);
        shuttingDown_.store(false, std::memory_order_release);
        lastFatalHr_.store(static_cast<uint32_t>(S_OK), std::memory_order_release);
        dxReady_.store(true, std::memory_order_release);
    }

    // Sticky: cannot be cleared by Reset(). Only a fresh Initialize() clears it.
    bool TripDeviceLost(HRESULT reasonHr) noexcept
    {
        dxReady_.store(false, std::memory_order_release);
        const bool firstTrip = !deviceLost_.exchange(true, std::memory_order_acq_rel);
        if (firstTrip)
        {
            lastFatalHr_.store(static_cast<uint32_t>(reasonHr), std::memory_order_release);
        }
        return firstTrip;
    }

    // Seals submission entry points BEFORE any thread join / resource teardown (R2-45/46).
    void SealForShutdown() noexcept
    {
        shuttingDown_.store(true, std::memory_order_release);
        dxReady_.store(false, std::memory_order_release);
    }

    bool CanUseGpu() const noexcept
    {
        return dxReady_.load(std::memory_order_acquire) &&
               !deviceLost_.load(std::memory_order_acquire) &&
               !shuttingDown_.load(std::memory_order_acquire);
    }

    bool IsDeviceLost() const noexcept
    {
        return deviceLost_.load(std::memory_order_acquire);
    }

    bool IsShuttingDown() const noexcept
    {
        return shuttingDown_.load(std::memory_order_acquire);
    }

    HRESULT LastFatalHr() const noexcept
    {
        return static_cast<HRESULT>(lastFatalHr_.load(std::memory_order_acquire));
    }

private:
    std::atomic<bool> dxReady_{false};
    std::atomic<bool> deviceLost_{false};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<uint32_t> lastFatalHr_{static_cast<uint32_t>(S_OK)};
};

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

=== FILE: src/lib/gs/dx11/gs_dx11_sync_safety.cpp ===
```cpp
#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gs_dx11_sync_safety.h"

#include <Windows.h>

namespace ps2x::gs::dx11
{
namespace
{

uint64_t QueryMonotonicMs() noexcept
{
    static const double kTicksToMs = []() noexcept -> double
    {
        LARGE_INTEGER freq{};
        ::QueryPerformanceFrequency(&freq);
        return (freq.QuadPart > 0) ? (1000.0 / static_cast<double>(freq.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return static_cast<uint64_t>(static_cast<double>(now.QuadPart) * kTicksToMs);
}

} // namespace

bool IsDeviceRemovedOrFatalHr(HRESULT hr) noexcept
{
    switch (hr)
    {
    case DXGI_ERROR_DEVICE_REMOVED:
    case DXGI_ERROR_DEVICE_HUNG:
    case DXGI_ERROR_DEVICE_RESET:
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
    case E_OUTOFMEMORY:
        return true;
    default:
        return false;
    }
}

bool CheckDeviceLost(ID3D11Device *device, HRESULT opHr, HRESULT *outReasonHr) noexcept
{
    if (IsDeviceRemovedOrFatalHr(opHr))
    {
        if (outReasonHr)
            *outReasonHr = opHr;
        return true;
    }

    if (device)
    {
        const HRESULT removedHr = device->GetDeviceRemovedReason();
        if (FAILED(removedHr))
        {
            if (outReasonHr)
                *outReasonHr = removedHr;
            return true;
        }
    }

    if (outReasonHr)
        *outReasonHr = S_OK;
    return false;
}

GSDx11FenceWaitStatus WaitForD3D11EventFenceSafe(ID3D11Device *device,
                                                 ID3D11DeviceContext *ctx,
                                                 ID3D11Query *eventQuery,
                                                 uint32_t timeoutMs,
                                                 HRESULT *outErrorHr) noexcept
{
    if (outErrorHr)
        *outErrorHr = S_OK;
    if (!device || !ctx || !eventQuery)
        return GSDx11FenceWaitStatus::InvalidArgs;

    // 1. Fast non-blocking check first.
    BOOL signaled = FALSE;
    HRESULT hr = ctx->GetData(eventQuery, &signaled, sizeof(signaled), D3D11_ASYNC_GETDATA_DONOTFLUSH);
    if (hr == S_OK && signaled)
        return GSDx11FenceWaitStatus::Signaled;

    if (CheckDeviceLost(device, hr, outErrorHr))
        return GSDx11FenceWaitStatus::DeviceRemoved;

    // 2. Flush command buffer once and wait with progressive yield (never busy-spin forever).
    ctx->Flush();
    const uint64_t startMs = QueryMonotonicMs();
    const uint64_t effectiveTimeoutMs = (timeoutMs > 0u) ? static_cast<uint64_t>(timeoutMs) : 2000ull;

    uint32_t iter = 0u;
    while (true)
    {
        hr = ctx->GetData(eventQuery, &signaled, sizeof(signaled), 0u);
        if (hr == S_OK && signaled)
            return GSDx11FenceWaitStatus::Signaled;

        if (CheckDeviceLost(device, hr, outErrorHr))
            return GSDx11FenceWaitStatus::DeviceRemoved;

        if (hr != S_FALSE && hr != S_OK)
        {
            if (outErrorHr)
                *outErrorHr = hr;
            return GSDx11FenceWaitStatus::DeviceRemoved;
        }

        const uint64_t elapsedMs = QueryMonotonicMs() - startMs;
        if (elapsedMs >= effectiveTimeoutMs)
        {
            if (outErrorHr)
                *outErrorHr = DXGI_ERROR_DEVICE_HUNG;
            return GSDx11FenceWaitStatus::TimedOut;
        }

        ++iter;
        if (iter < 32u)
        {
            YieldProcessor();
        }
        else if (iter < 128u)
        {
            ::Sleep(0u);
        }
        else
        {
            // On 2C/4T i3-4170, yield 1 ms under sustained GPU wait so EE/audio/VIF1 threads never starve.
            ::Sleep(1u);
        }
    }
}

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

---

### 现有 DX11 文件的落盘补丁

=== FILE: src/lib/gs/dx11/gs_dx11_device.cpp ===
```cpp
// === 完整替换：设备丢失判定与检查函数（覆盖 DEVICE_HUNG / DRIVER_INTERNAL_ERROR / DEVICE_RESET / DEVICE_REMOVED） ===
// 需包含：#include "gs_dx11_sync_safety.h"

bool GSDx11Device::IsDeviceRemovedHr(HRESULT hr) noexcept
{
    return ps2x::gs::dx11::IsDeviceRemovedOrFatalHr(hr);
}

bool GSDx11Device::CheckDeviceRemoved(HRESULT lastHr, HRESULT *outReasonHr) const noexcept
{
    return ps2x::gs::dx11::CheckDeviceLost(device_.Get(), lastHr, outReasonHr);
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// === 完整落盘函数块：Map / Staging 读回失败严格向上回报 HRESULT，由调用方立即触发粘性 OnDeviceLost ===
// 不在 Map 失败后静默继续排队 GPU 命令。

bool GSDx11Vram::MapStagingReadChecked(ID3D11Device *device,
                                       ID3D11DeviceContext *ctx,
                                       ID3D11Resource *stagingRes,
                                       D3D11_MAPPED_SUBRESOURCE &outMapped,
                                       HRESULT *outFatalHr) noexcept
{
    if (outFatalHr)
        *outFatalHr = S_OK;
    if (!device || !ctx || !stagingRes)
        return false;

    const HRESULT hr = ctx->Map(stagingRes, 0u, D3D11_MAP_READ, 0u, &outMapped);
    if (FAILED(hr))
    {
        HRESULT reason = hr;
        ps2x::gs::dx11::CheckDeviceLost(device, hr, &reason);
        if (outFatalHr)
            *outFatalHr = (reason != S_OK) ? reason : hr;
        return false;
    }
    return true;
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// === 完整落盘函数块：同步、异步 GS 排空语义保留、禁止持锁 join 的安全停机、粘性设备丢失 ===
// 需在 GSDx11Backend 成员中新增：
//   ps2x::gs::dx11::GSDx11StickyLifecycle lifecycle_{};
//   bool cpuSubmittedSinceSync_ = false;

// 1. 仅当自上次同步以来有 CPU 回退绘制提交时，才排空异步 GSCpuBackend 线程（保留 WaitForQueue() 语义）。
//    纯 GPU 连续批次下不触发多余的 WaitForQueue()，避免每图元卡死/反压 EE 线程。
void GSDx11Backend::DrainCpuAsyncBeforeGpuReadLocked() noexcept
{
    if (!cpuSubmittedSinceSync_)
        return;

    if (cpu_)
    {
        // 保留既有异步 GS 线程排空语义：Flush + Sync(Finish) -> WaitForQueue()。
        cpu_->Flush();
        cpu_->Sync(GSSyncReason::Finish);
    }
    cpuSubmittedSinceSync_ = false;
}

// 2. 粘性设备丢失处理（幂等、持 mtx_ 调用）：
//    一旦触发，立即置 dxReady_=false、deviceLost_=true，清掉待发批次并释放所有 GPU 资源；
//    后续不再使用任何 RTV/UAV，也不再排队 GPU 命令，100% 委托 cpu_。
void GSDx11Backend::OnDeviceLostLocked(HRESULT reasonHr) noexcept
{
    const bool firstTrip = lifecycle_.TripDeviceLost(reasonHr);
    dxReady_ = false;
    deviceLost_ = true;

    // 丢弃尚未发出的 GPU 批次，禁止继续排队命令。
    DiscardPendingBatchLocked();

    if (!firstTrip)
        return;

    if (device_ && device_->Context())
    {
        UnbindGpuStateLocked();
        device_->Context()->ClearState();
        device_->Context()->Flush();
    }

    if (vram_)
        vram_->Shutdown();
    if (vertexRing_)
        vertexRing_->Shutdown();
    if (constRing_)
        constRing_->Shutdown();
    if (shaders_)
        shaders_->Shutdown();
    if (device_)
        device_->Shutdown();
}

// 3. 安全停机（供析构函数调用；严禁持 mtx_ 执行线程 join，遵守 R2-45/46）：
//    步骤 1：原子封住提交入口（lifecycle_.SealForShutdown()）。
//    步骤 2：在不持有 mtx_ 的前提下让 cpu_ 完成异步队列排空（避免与异步回调互锁）。
//    步骤 3：确认所有工作线程已排空/join 后，再加锁释放 D3D11 资源。
void GSDx11Backend::ShutdownSafe() noexcept
{
    // 步骤 1：封提交入口
    lifecycle_.SealForShutdown();

    // 步骤 2：不持 mtx_ 排空被包裹的异步 CPU 后端
    if (cpu_)
    {
        cpu_->Flush();
        cpu_->Sync(GSSyncReason::Finish);
    }

    // 步骤 3：全部排空后再持锁销毁 D3D11 资源
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    dxReady_ = false;
    DiscardPendingBatchLocked();

    if (device_ && device_->Context())
    {
        UnbindGpuStateLocked();
        device_->Context()->ClearState();
        device_->Context()->Flush();
    }

    if (vram_)
        vram_->Shutdown();
    if (vertexRing_)
        vertexRing_->Shutdown();
    if (constRing_)
        constRing_->Shutdown();
    if (shaders_)
        shaders_->Shutdown();
    if (device_)
        device_->Shutdown();
}

// 4. Reset()：保留粘性 deviceLost_，绝不在设备已丢失时偷偷重新打开 dxReady_。
void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    DiscardPendingBatchLocked();
    cpuSubmittedSinceSync_ = false;

    if (lifecycle_.CanUseGpu())
    {
        if (hwBound_.valid)
            UnbindGpuStateLocked();
        if (vram_)
            vram_->Reset();
        if (vertexRing_)
            vertexRing_->Reset();
        if (constRing_)
            constRing_->Reset();
    }

    stats_.Reset();
    framePacing_.Reset();

    if (cpu_)
        cpu_->Reset();
}

// 5. Flush()：只在 CanUseGpu() 时刷新待发批次，并检查含 DEVICE_HUNG/DRIVER_INTERNAL_ERROR 的设备状态。
void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (lifecycle_.CanUseGpu())
    {
        FlushPending();
        HRESULT fatalHr = S_OK;
        if (device_ && device_->CheckDeviceRemoved(S_OK, &fatalHr))
        {
            OnDeviceLostLocked(fatalHr);
        }
    }
    if (cpu_)
        cpu_->Flush();
}
```

=== FILE: CMakeLists.txt ===
```cmake
# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_sync_safety.cpp ===
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_sync_safety.cpp
    )
endif()
```

---

### 三、最小实机验证步骤（并发与安全）

1. **异步 GS 开关对照**：分别在 `GSCpuBackend` 异步开关 OFF 与 ON（`m_async=true`）下运行同一场景，验证混合 GPU 批次 + CPU 回退图元交替绘制时无撕裂、无残留块（证明 `DrainCpuAsyncBeforeGpuReadLocked` 完整保留了 `WaitForQueue()` 排空语义）。
2. **VIF1 DMA 等待点与 `g_waitTicks` 验证**：开启既有 VIF1/DMA 诊断统计，对比 `PS2X_GS_BACKEND=cpu` 与 `PS2X_GS_BACKEND=dx11`，确认 EE 线程不会在 VIF1 DMA 等待点卡死或出现 `g_waitTicks` 异常飙升，且 `t_onVif1Worker` 路径无重入死锁。
3. **VU1 回退计数对照**：对比 CPU 后端与 DX11 后端运行同一段录制/场景时的 VU1 `State::failed` / 入口守卫 decline / UndoLog 回滚计数，确认两者完全一致（证明 DX11 后端零干扰 VU1 状态）。
4. **设备丢失与停机验证**：在调试器或人工注入 `DXGI_ERROR_DEVICE_HUNG` / `DXGI_ERROR_DRIVER_INTERNAL_ERROR` 后，确认 `OnDeviceLostLocked` 立即置 `dxReady_=false` 并无缝切回 `cpu_` 继续渲染，进程退出时无死锁、无 D3D11 调试层存活对象泄漏。

---

### 未验证 / 风险

1. **未实机编译与并发压测（待实测 / 未验证）**：本仓库的多线程运行时（`vif1` worker、`copier`、`arbiter GS`、`vpExec`、`GSCpuBackend` 异步队列）源码未在上下文中提供，上述 `ShutdownSafe()` 与 `DrainCpuAsyncBeforeGpuReadLocked()` 尚未在实际多线程负载下做 TSAN / 长时间停机循环压测。
2. **整机停机顺序依赖外部调用方（资料中未见 `ps2_runtime.cpp` 析构源码，需自行验证）**：`GSDx11Backend::ShutdownSafe()` 仅能封住 GS 后端自身入口并排空 `cpu_`；整机停机时仍需由上层运行时按 R2-45/46 顺序（封提交入口 → 排空 `vif1/copier/arbiter GS/vpExec` → 探针 → 日志 daemon → 全部 join 后再析构 `GSDx11Backend`）编排，避免在外部线程仍持有对 `GSDx11Backend` 指针时析构对象。
3. **`WaitForD3D11EventFenceSafe` 2000ms 超时阈值（待实测）**：2000 ms 为保守默认值（略低于 Windows 默认 TDR 阈值），在 i3-4170 + HD 4400 极端重载帧下若单帧 GPU 执行接近 2 秒可能误触发设备丢失回退，需在实机上根据最长慢帧实测值校准。
4. **`GSCpuBackend` 内部锁与 `GSDx11Backend::mtx_` 的锁序（资料中未见 `gs_cpu_backend.cpp` 源码，需自行验证）**：当前假设 `GSCpuBackend` 不会反向回调 `GSDx11Backend`；若存在任何回调路径，`DrainCpuAsyncBeforeGpuReadLocked()` 持 `mtx_` 调用 `cpu_->Sync(Finish)` 可能形成 AB-BA 死锁，落地前需核实 `GSCpuBackend` 无反向回调。
WebChannel 会话已建立并关闭 (SID=dMFF0o...5-_w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_58770379a45c6411 responseId=rc_67272a739beb1793
生成遥测: 出 5.1K tok · 解码 135.0 t/s (峰值 262) · 端到端 74.4 t/s · 首字 26.6s · 总 68.2s

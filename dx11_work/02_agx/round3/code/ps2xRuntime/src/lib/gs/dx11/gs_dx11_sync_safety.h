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
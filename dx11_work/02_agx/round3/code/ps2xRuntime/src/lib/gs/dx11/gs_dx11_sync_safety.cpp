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
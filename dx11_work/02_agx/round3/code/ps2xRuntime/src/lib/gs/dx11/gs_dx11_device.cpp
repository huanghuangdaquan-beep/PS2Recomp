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
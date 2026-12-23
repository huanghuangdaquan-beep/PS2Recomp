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
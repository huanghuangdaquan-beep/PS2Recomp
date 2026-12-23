// === 完整替换：GSDx11Vram::Initialize 中创建 gpuBuf_ 与视图的部分 ===
// 变更：gpuBuf_ 仅保留 D3D11_BIND_UNORDERED_ACCESS，彻底移除 D3D11_BIND_SHADER_RESOURCE 和 srv_；
//       同步初始化只读采样镜像 readMirror_ 与 fence 读回边界 rtResolve_。

bool GSDx11Vram::InitializeWritableAndReadMirror(ID3D11Device *dev, uint32_t vramSizeBytes)
{
    if (!dev || vramSizeBytes == 0u || (vramSizeBytes & 3u) != 0u)
        return false;

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = vramSizeBytes;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS; // 严禁再加 D3D11_BIND_SHADER_RESOURCE
    bd.CPUAccessFlags = 0u;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(uint32_t);

    HRESULT hr = dev->CreateBuffer(&bd, nullptr, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr))
        return false;

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = vramSizeBytes / sizeof(uint32_t);
    uavd.Buffer.Flags = 0u;

    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr))
    {
        gpuBuf_.Reset();
        return false;
    }

    if (!readMirror_.Initialize(dev, vramSizeBytes))
    {
        uav_.Reset();
        gpuBuf_.Reset();
        return false;
    }

    if (!rtResolve_.Initialize(dev, vramSizeBytes))
    {
        readMirror_.Shutdown();
        uav_.Reset();
        gpuBuf_.Reset();
        return false;
    }

    return true;
}

// === 在 PushGpu() / PushGpuPages(neededPages) 上传完成后追加 ===
// 每当 host -> gpuBuf_ 上传完成，把上传的页集合标记到 readMirror_（不标 rtResolve_，因来源是 host）。
void GSDx11Vram::NotifyHostUploadedPages(const ps2x::gs::dx11::GSDx11PageMask &uploadedPages) noexcept
{
    readMirror_.MarkPagesDirty(uploadedPages);
}
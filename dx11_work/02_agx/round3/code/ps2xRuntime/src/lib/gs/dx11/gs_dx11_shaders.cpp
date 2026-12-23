// === 完整落盘函数块：加入 gs_dx11_shaders.cpp ===
// 在既有 GSDx11Shaders::Initialize(device) 中调用 InitializeBlendAndDepthStates(device)，
// 在 Shutdown() 中调用 ShutdownBlendAndDepthStates()。

bool GSDx11Shaders::InitializeBlendAndDepthStates(ID3D11Device *device) noexcept
{
    ShutdownBlendAndDepthStates();
    if (!device)
        return false;

    supportsDualSourceBlend_ = ps2x::gs::dx11::ProbeDualSourceBlendSupport(device);
    blendStateCache_.reserve(16u);
    depthStateCache_.reserve(8u);
    return true;
}

void GSDx11Shaders::ShutdownBlendAndDepthStates() noexcept
{
    InvalidateBoundBlendDepthCache();
    blendStateCache_.clear();
    depthStateCache_.clear();
    supportsDualSourceBlend_ = false;
}

ID3D11BlendState *GSDx11Shaders::GetOrCreateBlendState(
    ID3D11Device *device,
    const ps2x::gs::dx11::GSDx11BlendStateKey &key) noexcept
{
    for (const auto &entry : blendStateCache_)
    {
        if (entry.key == key)
            return entry.state.Get();
    }
    if (!device)
        return nullptr;

    const D3D11_BLEND_DESC desc = ps2x::gs::dx11::BuildD3D11BlendDesc(key);
    Microsoft::WRL::ComPtr<ID3D11BlendState> state;
    if (FAILED(device->CreateBlendState(&desc, state.GetAddressOf())) || !state)
        return nullptr;

    ID3D11BlendState *raw = state.Get();
    blendStateCache_.push_back(BlendCacheEntry{key, std::move(state)});
    return raw;
}

ID3D11DepthStencilState *GSDx11Shaders::GetOrCreateDepthState(
    ID3D11Device *device,
    const ps2x::gs::dx11::GSDx11DepthStateKey &key) noexcept
{
    for (const auto &entry : depthStateCache_)
    {
        if (entry.key == key)
            return entry.state.Get();
    }
    if (!device)
        return nullptr;

    const D3D11_DEPTH_STENCIL_DESC desc = ps2x::gs::dx11::BuildD3D11DepthStencilDesc(key);
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
    if (FAILED(device->CreateDepthStencilState(&desc, state.GetAddressOf())) || !state)
        return nullptr;

    ID3D11DepthStencilState *raw = state.Get();
    depthStateCache_.push_back(DepthCacheEntry{key, std::move(state)});
    return raw;
}

bool GSDx11Shaders::BindBlendAndDepthState(
    ID3D11Device *device,
    ID3D11DeviceContext *ctx,
    const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
    const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept
{
    if (!device || !ctx || !blendMap.supported || !depthMap.supported)
        return false;

    ID3D11BlendState *bs = GetOrCreateBlendState(device, blendMap.stateKey);
    ID3D11DepthStencilState *ds = GetOrCreateDepthState(device, depthMap.stateKey);
    if (!bs || !ds)
        return false;

    const bool factorSame =
        boundBlendFactor_[0] == blendMap.blendFactor[0] &&
        boundBlendFactor_[1] == blendMap.blendFactor[1] &&
        boundBlendFactor_[2] == blendMap.blendFactor[2] &&
        boundBlendFactor_[3] == blendMap.blendFactor[3];

    if (!boundOmStatesValid_ || boundBlendState_ != bs || !factorSame)
    {
        ctx->OMSetBlendState(bs, blendMap.blendFactor, 0xFFFFFFFFu);
        boundBlendState_ = bs;
        boundBlendFactor_[0] = blendMap.blendFactor[0];
        boundBlendFactor_[1] = blendMap.blendFactor[1];
        boundBlendFactor_[2] = blendMap.blendFactor[2];
        boundBlendFactor_[3] = blendMap.blendFactor[3];
    }

    if (!boundOmStatesValid_ || boundDepthState_ != ds)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
        boundDepthState_ = ds;
    }

    boundOmStatesValid_ = true;
    return true;
}

void GSDx11Shaders::InvalidateBoundBlendDepthCache() noexcept
{
    boundBlendState_ = nullptr;
    boundDepthState_ = nullptr;
    boundBlendFactor_[0] = 0.0f;
    boundBlendFactor_[1] = 0.0f;
    boundBlendFactor_[2] = 0.0f;
    boundBlendFactor_[3] = 0.0f;
    boundOmStatesValid_ = false;
}
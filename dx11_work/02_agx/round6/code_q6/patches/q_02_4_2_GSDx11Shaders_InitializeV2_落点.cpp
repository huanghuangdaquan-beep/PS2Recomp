bool GSDx11Shaders::InitializeV2() noexcept
{
    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return false;

    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psBlob, vsInstBlob, psInstBlob;
    if (!CompileShaderFile("gs_v2_vs.hlsl", "vsV2Main", "vs_5_0", vsBlob.GetAddressOf()) ||
        !CompileShaderFile("gs_v2_ps.hlsl", "psV2Main", "ps_5_0", psBlob.GetAddressOf()))
        return false;

    static constexpr D3D11_INPUT_ELEMENT_DESC kV2Layout[] = {
        {"POSITION",  0u, DXGI_FORMAT_R32G32_FLOAT,   0u,  0u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  0u, DXGI_FORMAT_R32G32_FLOAT,   0u,  8u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"COLOR",     0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 16u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  1u, DXGI_FORMAT_R32_FLOAT,      0u, 20u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  2u, DXGI_FORMAT_R32G32_FLOAT,   0u, 24u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  3u, DXGI_FORMAT_R32_FLOAT,      0u, 32u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  4u, DXGI_FORMAT_R32_UINT,       0u, 36u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  5u, DXGI_FORMAT_R32G32_FLOAT,   0u, 40u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
    };
    if (FAILED(dev->CreateInputLayout(kV2Layout, static_cast<UINT>(std::size(kV2Layout)),
                                      vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                      layoutV2_.GetAddressOf())) ||
        FAILED(dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vsV2_.GetAddressOf())) ||
        FAILED(dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, psV2_.GetAddressOf())))
    {
        layoutV2_.Reset(); vsV2_.Reset(); psV2_.Reset();
        return false;
    }

    if (config_.useBatcherV2UavInst &&
        CompileShaderFile("gs_v2_vs.hlsl", "vsV2InstMain", "vs_5_0", vsInstBlob.GetAddressOf()) &&
        CompileShaderFile("gs_v2_ps.hlsl", "psV2InstMain", "ps_5_0", psInstBlob.GetAddressOf()))
    {
        (void)dev->CreateVertexShader(vsInstBlob->GetBufferPointer(), vsInstBlob->GetBufferSize(), nullptr, vsV2Inst_.GetAddressOf());
        (void)dev->CreatePixelShader(psInstBlob->GetBufferPointer(), psInstBlob->GetBufferSize(), nullptr, psV2Inst_.GetAddressOf());
    }
    v2Ready_ = true;
    return true;
}
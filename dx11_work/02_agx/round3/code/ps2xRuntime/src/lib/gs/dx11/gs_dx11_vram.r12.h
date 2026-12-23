// === 增量改动（替换 gpuBuf_ SRV 成员并暴露只读镜像/读回边界接口） ===
// 1. 删除 `Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;`（禁止 gpuBuf_ 同时持有 SRV 与 UAV）。
// 2. 在 GSDx11Vram 公有接口中新增以下方法声明，并持有 `ps2x::gs::dx11::GSDx11TexReadMirror readMirror_;`
//    与 `ps2x::gs::dx11::GSDx11RtResolveBoundary rtResolve_;`：

public:
    ID3D11Buffer *WritableBuffer() const noexcept { return gpuBuf_.Get(); }
    ID3D11UnorderedAccessView *WritableUav() const noexcept { return uav_.Get(); }

    ps2x::gs::dx11::GSDx11TexReadMirror &ReadMirror() noexcept { return readMirror_; }
    const ps2x::gs::dx11::GSDx11TexReadMirror &ReadMirror() const noexcept { return readMirror_; }

    ps2x::gs::dx11::GSDx11RtResolveBoundary &RtResolve() noexcept { return rtResolve_; }
    const ps2x::gs::dx11::GSDx11RtResolveBoundary &RtResolve() const noexcept { return rtResolve_; }

    void NotifyGpuPagesWritten(const ps2x::gs::dx11::GSDx11PageMask &writtenPages) noexcept
    {
        readMirror_.MarkPagesDirty(writtenPages);
        rtResolve_.MarkGpuWrittenPages(writtenPages);
    }

    bool ResolveDirtyPagesToHost(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 uint8_t *hostVram,
                                 uint32_t hostVramSize,
                                 const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept
    {
        return rtResolve_.ResolveGpuBufferPagesToHost(
            device, ctx, gpuBuf_.Get(), hostVram, hostVramSize, requestedPages);
    }
// =============================================================================
// 补丁块：合入 gs_dx11_vram.cpp，实现精确活跃页上传并让既有 PushGpu() 复用之
// =============================================================================
bool GSDx11Vram::PushGpuPages(const GSDx11PageSet &neededPages)
{
    if (!device_ || !device_->Context() || !vramBuf_ || !hostVram_)
    {
        return false;
    }

    const GSDx11PageSet activePages = hostNewer_.intersection(neededPages);
    if (!activePages.any())
    {
        return true;
    }

    // 严禁在存在 UAV 绑定时上传，先解绑 UAV 避免 SRV/UAV 资源冲突
    UnbindUav();

    ID3D11DeviceContext *ctx = device_->Context();
    constexpr uint32_t kPageBytes = 8192u;
    constexpr uint32_t kTotalPages = 512u;

    uint32_t page = 0u;
    while (page < kTotalPages)
    {
        if (!activePages.test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kTotalPages && activePages.test(page))
        {
            ++page;
        }

        const uint32_t byteOffset = runStart * kPageBytes;
        const uint32_t byteEnd = page * kPageBytes;
        if (byteEnd > vramSize_)
        {
            break;
        }

        D3D11_BOX dstBox{};
        dstBox.left = byteOffset;
        dstBox.top = 0u;
        dstBox.front = 0u;
        dstBox.right = byteEnd;
        dstBox.bottom = 1u;
        dstBox.back = 1u;

        // 仅提交真实脏页区间，不触发 4 MiB 全量拷贝与隐式整块 orphan
        ctx->UpdateSubresource(vramBuf_.Get(), 0u, &dstBox, hostVram_ + byteOffset, 0u, 0u);
    }

    hostNewer_.clearSet(activePages);
    return true;
}

bool GSDx11Vram::PushGpu()
{
    return PushGpuPages(hostNewer_);
}
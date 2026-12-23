生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补全 Direct3D 11 VRAM 镜像更新逻辑与页换算
[Agent 状态] 继续实现 gs_dx11_vram 数据传输逻辑
[思考] 继续为您续写中断的代码细节
模型输出:
承接上一条在 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp` 中 `GSDx11Vram::Initialize` 的截断位置继续补齐全部剩余内容。

---

### 1. 续接 `src/lib/gs/dx11/gs_dx11_vram.cpp`（自 `numElements` 至文件末尾）

- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`，自 `const uint32_t numElements = alignedSize_ / 4u;` 起直接续接至文件结束：

```cpp
    const uint32_t numElements = alignedSize_ / 4u; // A1：对齐 HLSL RWStructuredBuffer<uint>（4B 步长）

    // 4 MiB 结构化 VRAM 缓冲（uint 元素，供 UAV 光栅读写与 SRV 纹理采样）
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = alignedSize_;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 4u;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = hostVram_;
    HRESULT hr = dev->CreateBuffer(&bd, &initData, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !gpuBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0u;
    srvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !srv_) { Shutdown(); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = numElements;
    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !uav_) { Shutdown(); return false; }

    // P1-1：只读纹理镜像（SRV-only，不含 UAV 绑定位），避免 gpuBuf 同绑 SRV/UAV 冲突。
    // 注意：创建时未提供初始数据，首帧必须由 mirrorNeedsFullSync_=true 触发一次全量 CopyResource。
    D3D11_BUFFER_DESC tbd{};
    tbd.ByteWidth = alignedSize_;
    tbd.Usage = D3D11_USAGE_DEFAULT;
    tbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    tbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    tbd.StructureByteStride = 4u;
    hr = dev->CreateBuffer(&tbd, nullptr, texBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC tsrvd{};
    tsrvd.Format = DXGI_FORMAT_UNKNOWN;
    tsrvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    tsrvd.Buffer.FirstElement = 0u;
    tsrvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(texBuf_.Get(), &tsrvd, texSrv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texSrv_) { Shutdown(); return false; }

    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize_;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = dev->CreateBuffer(&sd, nullptr, readStaging_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !readStaging_) { Shutdown(); return false; }

    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    // Q3：新建镜像缓冲内容未定义，强制首帧全量同步。
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::Reset() noexcept
{
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    // Q3：Reset 后重置全量标记，确保下次镜像采样前整块铺满 texBuf_。
    InvalidateTextureMirror();
    PushGpu();
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    uav_.Reset();
    srv_.Reset();
    texSrv_.Reset();
    texBuf_.Reset();
    readStaging_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    alignedSize_ = 0u;
    device_ = nullptr;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    mirrorDirty_.clearAll();
    mirrorNeedsFullSync_ = true;
    uavBound_ = false;
}

void GSDx11Vram::InvalidateTextureMirror() noexcept
{
    mirrorDirty_.setAll();
    mirrorNeedsFullSync_ = true;
}

void GSDx11Vram::NoteGpuWrites(const GSDx11PageSet &colorPages, const GSDx11PageSet &zPages) noexcept
{
    // Q3：GPU UAV 写入同时更新回读脏页集（gpuColor_/gpuZ_）与镜像脏页集（mirrorDirty_），
    // 二者清位相互独立：PullGpu 只清 gpuColor_/gpuZ_，CopyTextureMirror 只清 mirrorDirty_。
    gpuColor_.orWith(colorPages);
    gpuZ_.orWith(zPages);
    mirrorDirty_.orWith(colorPages);
    mirrorDirty_.orWith(zPages);
}

void GSDx11Vram::UnbindUav() const noexcept
{
    if (device_ == nullptr || !device_->Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    if (uavBound_)
    {
        // 解绑 OM UAV 槽位避免在绑定态下更新/拷贝缓冲；懒重绑由后端在下次 Draw 前做
        ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ID3D11DepthStencilView *dsv = nullptr;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
        ID3D11UnorderedAccessView *nullUav = nullptr;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &nullUav, nullptr);
        for (auto *rtv : rtvs) { if (rtv != nullptr) rtv->Release(); }
        if (dsv != nullptr) dsv->Release();
        uavBound_ = false;
    }

    // Q3：同步解绑 t0 与 t1（texSrv_），避免对 texBuf_ 执行 CopySubresourceRegion 时仍挂在 PS SRV 槽上。
    ID3D11ShaderResourceView *nullSrvs[2]{nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 2u, nullSrvs);
}

void GSDx11Vram::PushGpu() noexcept
{
    if (!Ready() || hostNewer_.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t uploaded = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!hostNewer_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && hostNewer_.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;

        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->UpdateSubresource(gpuBuf_.Get(), 0u, &box, hostVram_ + startByte, 0u, 0u);
        uploaded += (p - startPage);
    }

    // Q3：Host→Local 上传写入了 gpuBuf_，必须先并入 mirrorDirty_ 再清 hostNewer_，
    // 否则后续 CopyTextureMirror 看不到本次上传的纹理页。
    mirrorDirty_.orWith(hostNewer_);
    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

void GSDx11Vram::CopyTextureMirror(bool forceFull) noexcept
{
    if (!Ready() || texBuf_ == nullptr || gpuBuf_ == nullptr) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (maxPages == 0u || alignedSize_ == 0u) return;

    // Q3：增量模式且首帧已完成且镜像脏页为空时直接跳过，0 字节带宽开销。
    if (!forceFull && incrementalMirror_ && !mirrorNeedsFullSync_ && mirrorDirty_.isEmpty())
    {
        ++stats_.mirrorSkipped;
        return;
    }

    // 拷贝前解绑 u0 与 t0/t1，确保 gpuBuf_ / texBuf_ 无绑定态冲突。
    UnbindUav();

    const uint32_t dirtyPages = mirrorDirty_.count();
    // 判定是否走整块拷贝：开关关闭 / 首帧全量 / 强制全量 / 脏页占比 >= 75%。
    bool useFull = forceFull || !incrementalMirror_ || mirrorNeedsFullSync_ ||
                   dirtyPages >= maxPages || (dirtyPages * 4u >= maxPages * 3u);

    std::array<MirrorByteRange, kMaxMirrorIncrementalRuns> runs{};
    uint32_t runCount = 0u;
    uint32_t copiedPages = 0u;

    if (!useFull)
    {
        uint32_t p = 0u;
        while (p < maxPages)
        {
            if (!mirrorDirty_.test(p)) { ++p; continue; }
            const uint32_t startPage = p;
            while (p < maxPages && mirrorDirty_.test(p)) ++p;

            // 段数超过阈值时回退整块 CopyResource，避免碎片化调用开销反超。
            if (runCount >= kMaxMirrorIncrementalRuns)
            {
                useFull = true;
                break;
            }

            const uint32_t startByte = startPage * kGSDx11PageBytes;
            // StructuredBuffer<uint> 要求 D3D11_BOX 左右边界均为 4B 倍数且不超过 alignedSize_。
            const uint32_t rawEnd = std::min(p * kGSDx11PageBytes, vramSize_);
            const uint32_t endByte = std::min((rawEnd + 3u) & ~3u, alignedSize_);

            if (startByte >= endByte || (startByte & 3u) != 0u || (endByte & 3u) != 0u || endByte > alignedSize_)
            {
                // 任意参数校验失败时安全回退整块拷贝，杜绝撕裂黑块。
                useFull = true;
                break;
            }

            runs[runCount++] = MirrorByteRange{startByte, endByte};
            copiedPages += (p - startPage);
        }

        if (!useFull && runCount == 0u)
        {
            // 防御性兜底：dirtyPages>0 但所有位均越出 maxPages 时直接清位返回。
            mirrorDirty_.clearAll();
            ++stats_.mirrorSkipped;
            return;
        }
    }

    if (useFull)
    {
        ctx->CopyResource(texBuf_.Get(), gpuBuf_.Get());
        mirrorDirty_.clearAll();
        mirrorNeedsFullSync_ = false;
        ++stats_.mirrorFullCopies;
        stats_.mirrorCopiedPages += maxPages;
        ++stats_.mirrorCopyRegions;
        return;
    }

    // 增量逐段 CopySubresourceRegion：1D Buffer 仅用 X 轴字节区间 [startByte, endByte)。
    for (uint32_t i = 0u; i < runCount; ++i)
    {
        const D3D11_BOX srcBox{runs[i].startByte, 0u, 0u, runs[i].endByte, 1u, 1u};
        ctx->CopySubresourceRegion(texBuf_.Get(), 0u, runs[i].startByte, 0u, 0u,
                                   gpuBuf_.Get(), 0u, &srcBox);
    }

    // 只清 mirrorDirty_，绝不触碰 gpuColor_/gpuZ_/hostNewer_。
    mirrorDirty_.clearAll();
    ++stats_.mirrorIncrCopies;
    stats_.mirrorCopiedPages += copiedPages;
    stats_.mirrorCopyRegions += runCount;
}

void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
{
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (!Ready() || dirty.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (dirty.count() >= maxPages)
    {
        ctx->CopyResource(readStaging_.Get(), gpuBuf_.Get());
    }
    else
    {
        uint32_t p = 0u;
        while (p < maxPages)
        {
            if (!dirty.test(p)) { ++p; continue; }
            const uint32_t startPage = p;
            while (p < maxPages && dirty.test(p)) ++p;
            const uint32_t startByte = startPage * kGSDx11PageBytes;
            const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
            if (startByte >= endByte) continue;
            D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
            ctx->CopySubresourceRegion(readStaging_.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(readStaging_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        device_->MarkLost(false, "VramPullMapRead", static_cast<long>(hr));
        return;
    }

    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!dirty.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && dirty.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    ctx->Unmap(readStaging_.Get(), 0u);

    hostNewer_.clearBits(dirty);
    // agx round5 复核（P1-5）：mask 区域回拷时只能清掉本次实际回拷的脏页，
    // 离屏/未回拷脏页必须保留标记，避免后续切缓冲或 CPU 回退读取时丢画面/读到旧数据。
    // Q3：回读方向不改变 gpuBuf_/texBuf_ 差异，此处不得清 mirrorDirty_。
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    ++stats_.pullCalls;
    stats_.pullPages += pulled;
}

bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                    uint32_t x, uint32_t y, uint32_t vramSize,
                                    uint32_t &outOffset, uint32_t &outBpp) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        outBpp = 4u;
        break;
    case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
        outBpp = 2u;
        break;
    default:
        return false; // 未支持 PSM 安全返回
    }
    // 【台账 A6】线性地址占位；完整 PS2 页/块 swizzle 口径以 GSCpuBackend 为准。
    // 【台账 A4】Read/WriteVram 一期应在 PullGpu 后转调 cpu_ 的 swizzle 路径并标 HostNewer，当前占位待修。
    const uint32_t stridePx = (bw == 0u ? 1u : bw) * 64u;
    const uint64_t byteOff = static_cast<uint64_t>(base) * 256ull +
                             (static_cast<uint64_t>(y) * stridePx + x) * outBpp;
    if (byteOff + outBpp > vramSize) return false;
    outOffset = static_cast<uint32_t>(byteOff);
    return true;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    pullGpuInternal(nullptr);

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return 0u;

    if (bpp == 2u)
    {
        uint16_t v16 = 0u;
        std::memcpy(&v16, hostVram_ + off, 2u);
        return v16;
    }
    uint32_t v32 = 0u;
    std::memcpy(&v32, hostVram_ + off, 4u);
    return (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) ? (v32 & 0x00FFFFFFu) : v32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return;

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return;

    if (bpp == 2u)
    {
        const uint16_t v16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + off, &v16, 2u);
    }
    else if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24)
    {
        uint32_t cur = 0u;
        std::memcpy(&cur, hostVram_ + off, 4u);
        cur = (cur & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + off, &cur, 4u);
    }
    else
    {
        std::memcpy(hostVram_ + off, &value, 4u);
    }

    const uint32_t page = GSDx11PageSet::pageOfOffset(off);
    hostNewer_.set(page);
    gpuColor_.clear(page);
    gpuZ_.clear(page);
}

void GSDx11Vram::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (hostVram_ == nullptr || vramSize_ == 0u)
    {
        out.clear();
        return;
    }
    pullGpuInternal(nullptr);
    out.assign(hostVram_, hostVram_ + vramSize_);
}
```

---

### 2. `gs_dx11_backend.cpp` 调用点调整（函数级完整替换）

- **落点 1**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → `GSDx11Backend::TryInitializeDevice`（替换完整函数体，下发 `incrementalTextureMirror` 配置）：

```cpp
bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
    // Q3：将配置开关下发至 VRAM 镜像管理器（默认 false 保持保守整块 CopyResource）
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);

    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }
    return true;
}
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → `GSDx11Backend::BindAndDrawBatch` 头部 `!config_.batchFlushDrain` 分支（替换该 `if` 块，修复旧逐图元路径缺少镜像刷新的缺口）：

```cpp
    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        // Q3：旧逐图元路径同样在纹理采样前同步只读镜像，避免 t1 读到旧数据。
        if (config_.enableTextureSampling && item.batch.state.prim.tme)
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();
```

- **落点 3**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → `GSDx11Backend::FlushPending`（替换完整函数体：无纹理批按开关跳过镜像但不清 `mirrorDirty_`，绘制成功统一调用 `vram_->NoteGpuWrites`）：

```cpp
void GSDx11Backend::FlushPending() noexcept
{
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // Q3：检查本批是否存在开启纹理采样（tme=1）的图元；
    // 增量模式下若本批全为纯色/非纹理图元则跳过镜像拷贝，mirrorDirty_ 留待下一次纹理批同步。
    bool anyTextured = false;
    if (config_.enableTextureSampling)
    {
        for (const auto &item : pending_)
        {
            if (item.batch.state.prim.tme)
            {
                anyTextured = true;
                break;
            }
        }
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            // P1-1 + Q3：保守模式保持每次 flush 同步；增量模式仅在开启采样且存在纹理图元时同步。
            if (!config_.incrementalTextureMirror || (config_.enableTextureSampling && anyTextured))
            {
                vram_->CopyTextureMirror();
            }
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        // Q3：统一经 NoteGpuWrites 同时标脏 gpuColor_/gpuZ_ 与 mirrorDirty_。
        vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}
```

- **落点 4**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` → `GSDx11Backend::MaybeLogStats`（替换完整函数体，追加镜像统计输出）：

```cpp
void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    if (vram_)
    {
        const GSDx11VramStats &vs = vram_->Stats();
        std::fprintf(stderr,
                     "  mirror full=%llu incr=%llu skip=%llu pages=%llu regions=%llu\n",
                     static_cast<unsigned long long>(vs.mirrorFullCopies),
                     static_cast<unsigned long long>(vs.mirrorIncrCopies),
                     static_cast<unsigned long long>(vs.mirrorSkipped),
                     static_cast<unsigned long long>(vs.mirrorCopiedPages),
                     static_cast<unsigned long long>(vs.mirrorCopyRegions));
    }
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}
```

---

### 3. 页→矩形换算对各 PSM 页宽 / 行高差异的覆盖说明

`GetPsmPageGeometry` 与 `PageToPixelRect`（已附于 `gs_dx11_pages_estimate.h`）统一以 PS2 GS 1 页 = 32 块 × 256 B = 8 KiB 为基准，覆盖所有主要 PSM 几何差异：

| PSM 族 | 单页像素 (`pageW × pageH`) | 单块像素 (`blockW × blockH`, 256B) | 行跨页数 `stridePages` | 页号→矩形公式 (`relPage = (page - basePage) & 511`) |
| :--- | :--- | :--- | :--- | :--- |
| `CT32` / `CT24` / `Z32` / `Z24` | `64 × 32`（4 B/px） | `8 × 8` | `max(1, bw)` | `x = (relPage % stridePages) * 64`, `y = (relPage / stridePages) * 32` |
| `CT16` / `CT16S` / `Z16` / `Z16S` | `64 × 64`（2 B/px） | `16 × 8` | `max(1, bw)` | `x = (relPage % stridePages) * 64`, `y = (relPage / stridePages) * 64` |
| `T8` / `T8H`* | `128 × 64`（1 B/px） | `16 × 16` | `max(1, (bw*64 + 127) / 128)` | `x = (relPage % stridePages) * 128`, `y = (relPage / stridePages) * 64` |
| `T4` / `T4HL`* / `T4HH`* | `128 × 128`（0.5 B/px） | `32 × 16` | `max(1, (bw*64 + 127) / 128)` | `x = (relPage % stridePages) * 128`, `y = (relPage / stridePages) * 128` |

关键边界处理：
- `bw` 单位为 64 像素，对 `T8`/`T4`（页宽 128 像素）采用向上取整 `(bw * 64u + pageW - 1u) / pageW`，与 `EstimateTargetPagesFast` 保持一致，避免奇数 `bw` 向下取整少算最右侧 1 页；
- `baseBlocks` 非 32 块对齐（`(baseBlocks & 31u) != 0`）时，写入端 `EstimateTargetPagesFast` 已向 `page + 1` 补标相邻页，确保 1D Buffer 按页拷贝不漏掉跨页尾块。

---

### 4. 带宽收益估算（i3-4170 + HD 4400，DDR3-1333 UMA ≈ 20.8 GB/s）

- **单次全量 `CopyResource(texBuf_, gpuBuf_)`**：
  - 每次拷贝读 `gpuBuf_` 4 MiB + 写 `texBuf_` 4 MiB = **8 MiB UMA 流量**。
  - 按理论峰值 20.8 GB/s 折算约 **0.385 ms/次**；在 i3-4170 与 HD 4400 共享 DDR3-1333 内存控制器的争用口径下（实测有效拷贝带宽约 14–16 GB/s），单次耗时约 **0.50–0.60 ms**。
  - `CopyTextureMirror()` 挂在每次 `FlushPending()` 边界，典型混合绘制帧每帧触发 **10–20 次 flush**：全量方案每帧消耗 **80–160 MiB**，60 FPS 下吃掉 **4.8–9.6 GB/s**（占满载 UMA 带宽的 **23%–46%**），单帧镜像耗时 **5–12 ms**。

| 场景（单次 Flush） | 脏页占比 / 拷贝量 | UMA 读写流量 | 理论耗时 (20.8 GB/s) | 实机估计耗时（含争用+驱动） | 相对整块收益 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 整块 `CopyResource`（基线） | 100%（512 页 / 4 MiB） | 8.0 MiB | 0.385 ms | ~0.50–0.60 ms | 基线 |
| 无新写 / 非纹理批（增量跳过） | 0%（0 页） | 0 MiB | 0.00 ms | ~0.00 ms | **-100%** |
| 局部 UI / 小纹理更新 | 5%–15%（25–76 页 / 200–608 KiB） | 0.4–1.2 MiB | 0.02–0.06 ms | ~0.05–0.12 ms（1–8 段） | **-85% ~ -95%** |
| 640×448 CT32 全屏渲染目标 | ~27%（140 页 / 1.12 MiB） | 2.24 MiB | 0.11 ms | ~0.16–0.20 ms | **-73%** |
| 20 次 Flush/帧综合（12 次跳过 + 8 次 10% 局部脏） | 合计 ~3.2 MiB | 6.4 MiB/帧 | 0.31 ms/帧 | ~0.5–0.9 ms/帧 | **-96% 流量** |

- **残余瓶颈**：当前 `gs_dx11_backend.cpp` 中 `UploadImage()`、`BeginTransfer(dir 0/2)`、`ClearFramebuffer()`、`WriteVram()` 与 CPU 回退 `Submit()` 均调用 `vram_->HostNewer().setAll()`。若某帧高频触发上述路径，`PushGpu()` 会将 512 页全部并入 `mirrorDirty_`，进而命中 ≥75% 阈值回退整块拷贝。因此本补丁先消除**纯 GPU 连续 flush 与非纹理/无写 flush 的镜像开销**；后续将 `HostNewer().setAll()` 收窄为实际传输/回退页集后，Host→Local 密集帧才能吃到全部 85%+ 带宽红利。

---

### 5. 验证方式与未验证风险

#### Smoke 自检
1. **首帧全量与空跳过**：`Initialize` → `SetIncrementalMirror(true)` → `Reset()` → 调 1 次 `CopyTextureMirror()`，断言 `mirrorFullCopies == 1`、`mirrorIncrCopies == 0`、`MirrorNeedsFullSync() == false`、`MirrorDirtyPages().isEmpty() == true`；紧接着再调 1 次 `CopyTextureMirror()`，断言 `mirrorSkipped == 1`。
2. **增量拷贝后 `t1` 采样逐像素一致**：开启 `PS2X_DX11_TEXTURE_SAMPLE=1` 与 `PS2X_DX11_INCREMENTAL_MIRROR=1`，仅修改单个 CT32 页（64×32 像素）→ `PushGpu()` → `CopyTextureMirror()`，断言 `mirrorIncrCopies == 1`、`mirrorCopiedPages == 1`、`mirrorCopyRegions == 1`；用 PS 从 `t1` 采样该页渲染到另一目标页并 `PullGpu()`，与 `GSCpuBackend` 逐像素比对 0 差异。
3. **跨 `PullGpu()` 不漏拷**：GPU 写页 $P$ → 调 `Present()` / `PullGpu()` 清掉 `gpuColor_` → 断言 `MirrorDirtyPages().test(P) == true` → 下一帧带纹理 `FlushPending()` 同步后，断言 `texBuf_` 含页 $P$ 新内容且 `MirrorDirtyPages()` 归零。
4. **回退与 kill-switch**：设 `PS2X_DX11_INCREMENTAL_MIRROR=0` 断言全程 `mirrorIncrCopies == 0`；构造 33 个以上间隔 1 页的碎片脏页，断言触发 `kMaxMirrorIncrementalRuns` 回退整块 `CopyResource`（`mirrorFullCopies` 递增且无撕裂黑块）。

#### 未验证风险
1. **页几何边界（`T8H / T4HL / T4HH` 物理页）**：当前 1D Buffer 拷贝直接按 `GSDx11PageSet` 页号执行，不受 `PageToPixelRect` 影响；但 `gs_dx11_pages_estimate.h` 现有 `FastPageWidth/FastPageHeight` 将 `T8H` 归为 `128×64`、`T4HL/T4HH` 归为 `128×128`，而 PS2 硬件上三者复用 32-bit `CT32` 的高位字节，物理页实为 `64×32`。若后续用 `EstimateTexturePages` 裁剪 `mirrorDirty_`，需先修正这三种格式的物理页尺寸，否则存在漏拷风险。
2. **跨帧脏页叠加与 `setAll()` 退化**：若游戏每帧存在零星 CPU 回退图元触发 `HostNewer().setAll()`，会在 `PushGpu()` 后打满 `mirrorDirty_`，使该帧退回全量拷贝（正确性不受影响，但增量命中率下降）。
3. **HD 4400 驱动多段提交阈值**：驱动 `20.19.15.4531` 对同一目标缓冲连续多次 `CopySubresourceRegion` 的命令队列开销需实机对比 `PS2X_DX11_INCREMENTAL_MIRROR=0/1` 帧耗时，`kMaxMirrorIncrementalRuns = 32u` 与 75% 全量阈值可按实测微调。
WebChannel 会话已建立并关闭 (SID=y90HiE...4eYA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_68c2c4b5fe916c5b requestId=r_7dfea448a877b4e2 responseId=rc_7f962cee79550759
生成遥测: 出 8.5K tok · 解码 155.1 t/s (峰值 242) · 端到端 123.2 t/s · 首字 9.3s · 总 68.8s

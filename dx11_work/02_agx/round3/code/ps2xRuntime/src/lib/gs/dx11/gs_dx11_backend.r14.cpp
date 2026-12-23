// === 完整替换：GSDx11Backend::Present（原 backend.cpp 338-351 行） ===
// 需在 GSDx11Config 中新增默认 OFF 的两项配置：
//   bool enableDisplayRectPresent = false; // 环境变量 PS2X_DX11_PRESENT_RECT=1 开启
//   bool enableAsyncPresentHarvest = false; // 环境变量 PS2X_DX11_PRESENT_ASYNC=1 开启（依赖前者）
// 并在 GSDx11Backend 成员中持有：
//   ps2x::gs::dx11::GSDx11FramePacingStats framePacing_{};

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    const ps2x::gs::dx11::GSDx11DisplayDecodeResult disp =
        ps2x::gs::dx11::DecodePresentationDisplayInfo(request);

    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (hwBound_.valid)
        {
            UnbindGpuStateLocked();
        }

        if (vram_ && device_ && device_->Device() && device_->Context())
        {
            bool pullOk = true;
            if (cfg_.enableDisplayRectPresent && disp.valid)
            {
                // 只回拷显示矩形脏页，避免每帧整块 4 MiB CopyResource + 阻塞全量 Map。
                pullOk = vram_->PullGpuDisplayRect(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_,
                    disp.combinedPages,
                    cfg_.enableAsyncPresentHarvest);
            }
            else
            {
                // 默认关闭新路径或显示矩形无效时，保持既有整块 PullGpu 语义。
                pullOk = vram_->PullGpuFull4MiB(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_);
            }

            if (!pullOk)
            {
                OnDeviceLostLocked();
            }
        }

        if (vertexRing_)
            vertexRing_->EndFrame();
        if (constRing_)
            constRing_->EndFrame();
    }

    // R2-27 / E.16：frameWall 时间戳严格打在 pull/收割完成之后，
    // 并将 guest_flip_hz (vsyncTick/sourceFbp) 与 host_hz 分开统计。
    framePacing_.RecordAfterHarvest(cfg_.diagEnabled, request.vsyncTick, disp.sourceFbp);

    // 一期仍由被包裹的 GSCpuBackend 产出最终 PresentationFrame RGBA8 交 raylib 呈现。
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

// === 明确整块 / 按页 PullGpu 触发点（供 ReadVram / SnapshotVram / Sync 调用） ===
uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        const ps2x::gs::dx11::GSDx11PageMask pixelPage =
            ps2x::gs::dx11::ComputeSinglePixelVramPage(psm, base, bw, x, y);
        if (vram_->RtResolve().IntersectsDirtyPages(pixelPage))
        {
            auto *self = const_cast<GSDx11Backend *>(this);
            self->FlushPending();
            if (self->hwBound_.valid)
                self->UnbindGpuStateLocked();
            if (!self->vram_->PullGpuSelectedPages(
                    self->device_->Device(),
                    self->device_->Context(),
                    self->hostVram_,
                    self->hostVramSize_,
                    pixelPage))
            {
                self->OnDeviceLostLocked();
            }
        }
    }
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        auto *self = const_cast<GSDx11Backend *>(this);
        self->FlushPending();
        if (self->hwBound_.valid)
            self->UnbindGpuStateLocked();
        if (!self->vram_->PullGpuFull4MiB(
                self->device_->Device(),
                self->device_->Context(),
                self->hostVram_,
                self->hostVramSize_))
        {
            self->OnDeviceLostLocked();
        }
    }
    if (cpu_)
        cpu_->SnapshotVram(out);
    else
        out.clear();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_ && vram_ && device_ && device_->Device() && device_->Context())
    {
        FlushPending();
        if (hwBound_.valid)
            UnbindGpuStateLocked();

        // Presentation 的读回交给 Present() 按显示矩形处理；
        // Finish / LocalToHost / DebugReadback 显式整块拉回，Reset 不拉回。
        if (reason == GSSyncReason::Finish ||
            reason == GSSyncReason::LocalToHost ||
            reason == GSSyncReason::DebugReadback)
        {
            if (!vram_->PullGpuFull4MiB(
                    device_->Device(),
                    device_->Context(),
                    hostVram_,
                    hostVramSize_))
            {
                OnDeviceLostLocked();
            }
        }
    }
    if (cpu_)
        cpu_->Sync(reason);
}
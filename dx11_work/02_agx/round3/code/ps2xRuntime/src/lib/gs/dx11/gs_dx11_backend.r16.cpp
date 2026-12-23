// === 完整落盘函数块：同步、异步 GS 排空语义保留、禁止持锁 join 的安全停机、粘性设备丢失 ===
// 需在 GSDx11Backend 成员中新增：
//   ps2x::gs::dx11::GSDx11StickyLifecycle lifecycle_{};
//   bool cpuSubmittedSinceSync_ = false;

// 1. 仅当自上次同步以来有 CPU 回退绘制提交时，才排空异步 GSCpuBackend 线程（保留 WaitForQueue() 语义）。
//    纯 GPU 连续批次下不触发多余的 WaitForQueue()，避免每图元卡死/反压 EE 线程。
void GSDx11Backend::DrainCpuAsyncBeforeGpuReadLocked() noexcept
{
    if (!cpuSubmittedSinceSync_)
        return;

    if (cpu_)
    {
        // 保留既有异步 GS 线程排空语义：Flush + Sync(Finish) -> WaitForQueue()。
        cpu_->Flush();
        cpu_->Sync(GSSyncReason::Finish);
    }
    cpuSubmittedSinceSync_ = false;
}

// 2. 粘性设备丢失处理（幂等、持 mtx_ 调用）：
//    一旦触发，立即置 dxReady_=false、deviceLost_=true，清掉待发批次并释放所有 GPU 资源；
//    后续不再使用任何 RTV/UAV，也不再排队 GPU 命令，100% 委托 cpu_。
void GSDx11Backend::OnDeviceLostLocked(HRESULT reasonHr) noexcept
{
    const bool firstTrip = lifecycle_.TripDeviceLost(reasonHr);
    dxReady_ = false;
    deviceLost_ = true;

    // 丢弃尚未发出的 GPU 批次，禁止继续排队命令。
    DiscardPendingBatchLocked();

    if (!firstTrip)
        return;

    if (device_ && device_->Context())
    {
        UnbindGpuStateLocked();
        device_->Context()->ClearState();
        device_->Context()->Flush();
    }

    if (vram_)
        vram_->Shutdown();
    if (vertexRing_)
        vertexRing_->Shutdown();
    if (constRing_)
        constRing_->Shutdown();
    if (shaders_)
        shaders_->Shutdown();
    if (device_)
        device_->Shutdown();
}

// 3. 安全停机（供析构函数调用；严禁持 mtx_ 执行线程 join，遵守 R2-45/46）：
//    步骤 1：原子封住提交入口（lifecycle_.SealForShutdown()）。
//    步骤 2：在不持有 mtx_ 的前提下让 cpu_ 完成异步队列排空（避免与异步回调互锁）。
//    步骤 3：确认所有工作线程已排空/join 后，再加锁释放 D3D11 资源。
void GSDx11Backend::ShutdownSafe() noexcept
{
    // 步骤 1：封提交入口
    lifecycle_.SealForShutdown();

    // 步骤 2：不持 mtx_ 排空被包裹的异步 CPU 后端
    if (cpu_)
    {
        cpu_->Flush();
        cpu_->Sync(GSSyncReason::Finish);
    }

    // 步骤 3：全部排空后再持锁销毁 D3D11 资源
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    dxReady_ = false;
    DiscardPendingBatchLocked();

    if (device_ && device_->Context())
    {
        UnbindGpuStateLocked();
        device_->Context()->ClearState();
        device_->Context()->Flush();
    }

    if (vram_)
        vram_->Shutdown();
    if (vertexRing_)
        vertexRing_->Shutdown();
    if (constRing_)
        constRing_->Shutdown();
    if (shaders_)
        shaders_->Shutdown();
    if (device_)
        device_->Shutdown();
}

// 4. Reset()：保留粘性 deviceLost_，绝不在设备已丢失时偷偷重新打开 dxReady_。
void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    DiscardPendingBatchLocked();
    cpuSubmittedSinceSync_ = false;

    if (lifecycle_.CanUseGpu())
    {
        if (hwBound_.valid)
            UnbindGpuStateLocked();
        if (vram_)
            vram_->Reset();
        if (vertexRing_)
            vertexRing_->Reset();
        if (constRing_)
            constRing_->Reset();
    }

    stats_.Reset();
    framePacing_.Reset();

    if (cpu_)
        cpu_->Reset();
}

// 5. Flush()：只在 CanUseGpu() 时刷新待发批次，并检查含 DEVICE_HUNG/DRIVER_INTERNAL_ERROR 的设备状态。
void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (lifecycle_.CanUseGpu())
    {
        FlushPending();
        HRESULT fatalHr = S_OK;
        if (device_ && device_->CheckDeviceRemoved(S_OK, &fatalHr))
        {
            OnDeviceLostLocked(fatalHr);
        }
    }
    if (cpu_)
        cpu_->Flush();
}
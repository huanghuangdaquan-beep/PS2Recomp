// R6-D2：非索引纹理入队前确保 hostVram 已排干在途异步回读，并预检解码槽就绪；
    // 失败仅粘性关闭本模块并回退本图元至 CPU，绝不触发整卡 OnDeviceLost。
    if (config_.enableTexMirrorLayout && st.prim.tme && !IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        if (vram_ && vram_->HasInFlightPull())
        {
            FlushPending();
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex drain device lost");
        }
        const bool texOk = nonIndexedTex_ && nonIndexedTex_->Ready() &&
                           (nonIndexedTex_->EnsureTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                         static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        if (!texOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            if (nonIndexedTex_) nonIndexedTex_->InvalidateVramCache();
            if (depthTarget_) depthTarget_->InvalidateVramCache();
            return;
        }
    }
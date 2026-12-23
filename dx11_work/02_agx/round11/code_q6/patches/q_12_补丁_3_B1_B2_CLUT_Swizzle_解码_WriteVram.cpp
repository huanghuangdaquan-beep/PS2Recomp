// 4) 完整替换 GSGlHwBackend::WriteVram：
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // base 为 GSMem 块单位（256B/块），直传页集计算
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    bool needFlushPending = false;
    if (pending_->active)
    {
        if (pending_->touchedPages.Intersects(pixelPage))
        {
            needFlushPending = true;
        }
        else if (pending_->key.tme != 0u)
        {
            // B1_B2：若挂起批次正在采样该纹理页或 CLUT 页，必须先冲刷旧批次，
            // 防止 WriteVram 提前改写 hostVram_ 污染尚未执行的旧图元。
            const GSGlBatchKey &k = pending_->key;
            const uint32_t texW = 1u << std::min<uint32_t>(k.tw, 10u);
            const uint32_t texH = 1u << std::min<uint32_t>(k.th, 10u);
            const GSGlPageSet pendingTexPages = ComputeGsPagesForRect(
                k.tbp0, std::max<uint32_t>(1u, k.tbw), k.tpsm, 0u, 0u, texW, texH);
            if (pendingTexPages.Intersects(pixelPage))
            {
                needFlushPending = true;
            }
            else if (k.tpsm == GS_PSM_T8 || k.tpsm == GS_PSM_T4 ||
                     k.tpsm == GS_PSM_T8H || k.tpsm == GS_PSM_T4HL || k.tpsm == GS_PSM_T4HH)
            {
                GSTex0Reg tmpTex0{};
                tmpTex0.cbp = k.cbp;
                tmpTex0.csm = k.csm;
                if (ComputeClutSourcePages(tmpTex0).Intersects(pixelPage))
                {
                    needFlushPending = true;
                }
            }
        }
    }

    if (needFlushPending)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，并递增页写序号以失效对应纹理缓存
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlHwBackend::WriteVram) ===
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
            // WAR 保护：改写待提交批正在采样的纹理页或 CLUT 源页前，必须先冲刷旧批
            const GSGlBatchKey &k = pending_->key;
            const uint32_t texW = 1u << std::min<uint32_t>(k.tw, 10u);
            const uint32_t texH = 1u << std::min<uint32_t>(k.th, 10u);
            const GSGlPageSet texPages = ComputeGsPagesForRect(
                k.tbp0, std::max<uint32_t>(1u, k.tbw), k.tpsm, 0u, 0u, texW, texH);
            if (texPages.Intersects(pixelPage))
            {
                needFlushPending = true;
            }
            else
            {
                GSTex0Reg clutProbe{};
                clutProbe.cbp = k.cbp;
                clutProbe.csm = k.csm;
                if (ComputeClutSourcePages(clutProbe).Intersects(pixelPage))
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
    // 严格按精确单页标脏，递增 pageWriteEpoch_ 驱动纹理缓存失效
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
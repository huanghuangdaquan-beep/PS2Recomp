// 落点：替换 GSGlHwBackend::ReadVram 完整函数体
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // 修正：ComputeGsPagesForRect 第一参数为 64-word block 单位，
        // 与 EvaluateGlBatch/Present/ClearFramebuffer 的 fbp * 32u 保持同一口径，避免 fbp!=0 时漏拉脏页
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// 落点：替换 GSGlHwBackend::WriteVram 完整函数体
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // 修正：base 为页号单位，统一换算为 block 单位（base * 32u）
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base * 32u, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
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
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
```

### 3.2 `SnapshotVram` 拉回
- **结论**：**现状核心逻辑正确**（先 `FlushPendingLocked()` 再 `vram_->PullAllGpuDirtyToHost()`，最后 `cpu_->SnapshotVram(out)`），仅在 `guard.IsBound()` 失败时补齐 `OnDeviceLostLocked` 保持粘性回退一致（可选低优）。

### 3.3 PBO 收割时机（`Present` 路径 C）
- **结论**：**双 PBO 流水收割主链路现状正确**（默认 `pboNonBlocking=false` 下首帧同步收割、后续帧异步流水），但存在**一处异常回退缺口**：
  - 在 `GSGlHwBackend::Present()` 尾部，若 `pboNonBlocking == false` 但 PBO 提交或收割失败（`harvested == false`），代码直接 `return cpu_->Present(request);`，**未将 `dispPages` 从 GPU 拉回 `hostVram_`**，导致回退产出黑屏/旧帧。
- **配置/开关**：复用现有 `cfg_.enablePboReadback`（默认 `true`）与 `cfg_.pboNonBlocking`（默认 `false`），不新增开关。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlHwBackend::Present` 尾部回退段）：
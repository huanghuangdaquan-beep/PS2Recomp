namespace
{
uint32_t PageHeightForPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return 32u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
    case GS_PSM_T8:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 64u;
    case GS_PSM_T4:
        return 128u;
    default:
        return 32u;
    }
}
} // namespace

void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    gpuDepthNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    // 精确推进受影响页的写序号，不破坏 hostNewer_ 的共享语义
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (pages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    gpuDepthNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进独立 texFlushEpoch_ 触发 R2T 屏障复核，
    // 但不伪造全 512 页 host 写，避免无关纹理全量重传
    ++texFlushEpoch_;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || vramBuf_ == 0u || hostVram_ == nullptr)
    {
        return;
    }
    GSGlPageSet toUpload = hostNewer_;
    toUpload.IntersectWith(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    if (!enableIncrementalTexUpload_)
    {
        // 旧路径默认行为：整块 4 MiB 上传，零改动
        gl.BufferSubData(gs_gl_const::kTextureBuffer, 0, static_cast<GSGlSizeiptr>(kGsVramSizeBytes), hostVram_);
        stats_.hostToGpuBytes += kGsVramSizeBytes;
        gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
        return;
    }

    // 增量路径：合并连续脏页段，以最少次数 glBufferSubData 上传（每页 8 KiB）
    uint32_t p = 0u;
    while (p < kGsTotalPages)
    {
        if (!toUpload.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t startPage = p;
        while (p < kGsTotalPages && toUpload.Test(p))
        {
            ++p;
        }
        const uint32_t byteOffset = startPage * kGsPageSizeBytes;
        const uint32_t byteSize = (p - startPage) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteSize),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteSize;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
}

void GSGlVram::CollectDirtyRowBands(uint32_t baseBlocks,
                                    uint32_t bwUnits,
                                    uint8_t psm,
                                    uint32_t width,
                                    uint32_t height,
                                    uint64_t sinceEpoch,
                                    std::vector<std::pair<uint32_t, uint32_t>> &outBands) const
{
    outBands.clear();
    if (width == 0u || height == 0u)
    {
        return;
    }
    const uint32_t stepY = std::min(height, PageHeightForPsm(psm));
    uint32_t dirtyRows = 0u;

    for (uint32_t y0 = 0u; y0 < height; y0 += stepY)
    {
        const uint32_t y1 = std::min(height, y0 + stepY);
        const GSGlPageSet bandPages = ComputeGsPagesForRect(baseBlocks, bwUnits, psm, 0u, y0, width, y1);
        bool bandDirty = false;
        for (uint32_t p = 0u; p < kGsTotalPages; ++p)
        {
            if (bandPages.Test(p) && pageWriteEpoch_[p] > sinceEpoch)
            {
                bandDirty = true;
                break;
            }
        }
        if (bandDirty)
        {
            dirtyRows += (y1 - y0);
            if (!outBands.empty() && outBands.back().second == y0)
            {
                outBands.back().second = y1;
            }
            else
            {
                outBands.emplace_back(y0, y1);
            }
        }
    }

    // 开关关闭或脏行占比 >= 75% 时合并为单次全图上传，避免碎提交
    if (!outBands.empty() && (!enableIncrementalTexUpload_ || dirtyRows * 4u >= height * 3u))
    {
        outBands.clear();
        outBands.emplace_back(0u, height);
    }
}

void GSGlVram::DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t y0,
                                       uint32_t bandH,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * bandH * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * width + x) * 4u];
            if (tex0.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (tex0.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(tex0.tbp0, bw, x, y);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, texa, dst);
            }
        }
    }
}

void GSGlVram::DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t y0,
                                      uint32_t bandH,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * bandH);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            if (tex0.psm == GS_PSM_T8)
            {
                idx = hostVram_[LinearByteAddr8(tex0.tbp0, bw, x, y)];
            }
            else if (tex0.psm == GS_PSM_T4)
            {
                const uint32_t byteOff = LinearByteAddr8(tex0.tbp0, bw, x >> 1u, y);
                const uint8_t b = hostVram_[byteOff];
                idx = (x & 1u) ? static_cast<uint8_t>((b >> 4u) & 0x0Fu) : static_cast<uint8_t>(b & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T8H)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = hostVram_[off + 3u];
            }
            else if (tex0.psm == GS_PSM_T4HL)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>(hostVram_[off + 3u] & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T4HH)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>((hostVram_[off + 3u] >> 4u) & 0x0Fu);
            }
            outIndices[static_cast<size_t>(row) * width + x] = idx;
        }
    }
}
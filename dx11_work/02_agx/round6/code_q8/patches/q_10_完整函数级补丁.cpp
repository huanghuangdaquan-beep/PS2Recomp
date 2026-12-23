// 在 exactRtMatch 分支内（非自采样）：
    if (overlappingRt != currentlyBoundDrawRt && gl.MemoryBarrier != nullptr)
    {
        // R2T 屏障：确保前序 FBO 颜色写入对后续采样可见
        gl.MemoryBarrier(gs_gl_const::kTextureFetchBarrierBit | gs_gl_const::kFramebufferBarrierBit);
    }

    // 调色板纹理（R8 索引）上传段：首次全量 glTexImage2D，后续按脏行带 glTexSubImage2D
    if (isFirstAlloc)
    {
        DecodePalettedBandToR8(tex0, texW, 0u, texH, scratchR8_);
        gl.PixelStorei(kGlUnpackAlignment, 1);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
        ++stats_.paletteTexUploads;
        stats_.hostToGpuBytes += scratchR8_.size();
    }
    else if (entry.uploadedEpoch < hostWriteEpoch_)
    {
        std::vector<std::pair<uint32_t, uint32_t>> bands;
        CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                             texW, texH, entry.uploadedEpoch, bands);
        if (!bands.empty())
        {
            gl.PixelStorei(kGlUnpackAlignment, 1);
            for (const auto &[by0, by1] : bands)
            {
                const uint32_t bh = by1 - by0;
                DecodePalettedBandToR8(tex0, texW, by0, bh, scratchR8_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                 static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                 kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
                stats_.hostToGpuBytes += scratchR8_.size();
            }
            ++stats_.paletteTexUploads;
        }
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }

    // 直接色纹理（RGBA8）上传段：首次全量 glTexImage2D，后续按脏行带 glTexSubImage2D
    if (isFirstAlloc)
    {
        DecodeDirectBandToRgba8(tex0, texa, texW, 0u, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else if (entry.uploadedEpoch < hostWriteEpoch_)
    {
        std::vector<std::pair<uint32_t, uint32_t>> bands;
        CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                             texW, texH, entry.uploadedEpoch, bands);
        if (!bands.empty())
        {
            gl.PixelStorei(kGlUnpackAlignment, 4);
            for (const auto &[by0, by1] : bands)
            {
                const uint32_t bh = by1 - by0;
                DecodeDirectBandToRgba8(tex0, texa, texW, by0, bh, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                 static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
            ++stats_.directTexUploads;
        }
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }
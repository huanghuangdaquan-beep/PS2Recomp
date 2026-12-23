// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// 新增辅助函数并在 Initialize/Reset 中 pageWriteEpoch_.fill(1u); texFlushEpoch_ = 0u;
void GSGlVram::StampPageWriteEpochs(const GSGlPageSet &pages, uint64_t epoch) noexcept
{
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            pageWriteEpoch_[p] = epoch;
            bits &= (bits - 1ull);
        }
    }
}

uint64_t GSGlVram::MaxPageWriteEpoch(const GSGlPageSet &pages) const noexcept
{
    uint64_t maxEp = texFlushEpoch_;
    for (uint32_t w = 0u; w < pages.words.size(); ++w)
    {
        uint64_t bits = pages.words[w];
        while (bits != 0ull)
        {
#ifdef _MSC_VER
            unsigned long bit = 0;
            _BitScanForward64(&bit, bits);
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(bit);
#else
            const uint32_t p = (w << 6u) + static_cast<uint32_t>(__builtin_ctzll(bits));
#endif
            if (pageWriteEpoch_[p] > maxEp)
            {
                maxEp = pageWriteEpoch_[p];
            }
            bits &= (bits - 1ull);
        }
    }
    return maxEp;
}

// 替换 MarkHostDirtyPages / MarkHostDirtyAll / OnTextureFlush：
void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    StampPageWriteEpochs(pages, hostWriteEpoch_); // 独立记录每页写序号，不受 hostNewer_ 清理影响
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 推进全局 texFlushEpoch_，强制下次采样核验最新 VRAM 内容
    ++hostWriteEpoch_;
    texFlushEpoch_ = hostWriteEpoch_;
}

// 在 ResolveRenderTargetToHost 结尾 ++hostWriteEpoch_; 之后补一句：
StampPageWriteEpochs(writtenPages, hostWriteEpoch_);

// 在 ResolveAndBindTexture 中，将调色板与直接色的 needUpload 统一改为：
const uint64_t requiredEpoch = MaxPageWriteEpoch(texPages);
// 调色板分支：
const bool needUpload = (entry.indexTex == 0u) || (entry.uploadedEpoch < requiredEpoch);
// 上传成功后：entry.uploadedEpoch = requiredEpoch;
// 直接色分支：
const bool needUpload = (entry.tex == 0u) || (entry.uploadedEpoch < requiredEpoch);
// 上传成功后：entry.uploadedEpoch = requiredEpoch;
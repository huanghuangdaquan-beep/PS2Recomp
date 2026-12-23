// === 1. 头文件引入与成员/非虚辅助方法（在 GSCpuBackend 声明区加入） ===
// #include "gs_cpu_dirty_present.h"
// 成员：ps2x::gs::cpu::GSCpuDirtyPresentCache m_dirtyPresentCache;
// 在 Initialize(...) 中调用：m_dirtyPresentCache.ConfigureFromEnv();
// 在 Reset() 中调用：m_dirtyPresentCache.InvalidateAll();
// 在 Submit 光栅落盘、ClearFramebuffer、UploadImage、WriteVram 处调用对应的
//   m_dirtyPresentCache.MarkFrameRowsDirty(...) / MarkSinglePixelDirty(...)。
//
// 非虚公有辅助查询（不改动 GSRasterBackend 16 个纯虚接口）：
// void GSCpuBackend::GetLastPresentDirtyRowBand(uint32_t &y0, uint32_t &y1, bool &fullFrame) const noexcept
// {
//     m_dirtyPresentCache.GetLastPresentDirtyRowBand(y0, y1, fullFrame);
// }

// === 2. 函数级替换：CopyFrameToHostRgba（原 4123-4199 行） ===
// 新增可选参数 dirtyRows（默认 nullptr = 旧路径全帧重建，100% 兼容既有调用方如 capture 快照）。
// 当 dirtyRows != nullptr 且 !dirtyRows->fullFrame 时：
//   - 不再调用 outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u)
//   - 仅解码 dirtyRows->TestRow(y) == true 的扫描行，其余行沿用持久槽内上一帧 RGBA 像素。
void GSCpuBackend::CopyFrameToHostRgba(uint32_t fbp,
                                       uint32_t fbw,
                                       uint8_t psm,
                                       uint32_t dbx,
                                       uint32_t dby,
                                       uint32_t width,
                                       uint32_t height,
                                       uint32_t hostFrameWidth,
                                       uint32_t hostFrameHeight,
                                       bool normalizeAlpha,
                                       std::vector<uint8_t> &outPixels,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *dirtyRows) const
{
    const size_t totalBytes =
        static_cast<size_t>(hostFrameWidth) * static_cast<size_t>(hostFrameHeight) * 4u;

    const bool fullDecode =
        (dirtyRows == nullptr) || dirtyRows->fullFrame || (outPixels.size() != totalBytes);

    if (fullDecode)
    {
        outPixels.assign(totalBytes, 0u);
    }

    const uint32_t copyW = std::min<uint32_t>(width, hostFrameWidth);
    const uint32_t copyH = std::min<uint32_t>(height, hostFrameHeight);

    for (uint32_t y = 0u; y < copyH; ++y)
    {
        if (!fullDecode && !dirtyRows->TestRow(y))
        {
            continue;
        }

        uint8_t *dst = outPixels.data() + static_cast<size_t>(y) * hostFrameWidth * 4u;
        const uint32_t srcY = dby + y;

        for (uint32_t x = 0u; x < copyW; ++x)
        {
            const uint32_t raw = ReadVram(psm, fbp, fbw, dbx + x, srcY);
            uint8_t r = 0u;
            uint8_t g = 0u;
            uint8_t b = 0u;
            uint8_t a = 255u;

            if (psm == GS_PSM_CT32)
            {
                r = static_cast<uint8_t>(raw & 0xFFu);
                g = static_cast<uint8_t>((raw >> 8u) & 0xFFu);
                b = static_cast<uint8_t>((raw >> 16u) & 0xFFu);
                const uint8_t rawA = static_cast<uint8_t>((raw >> 24u) & 0xFFu);
                a = normalizeAlpha
                        ? static_cast<uint8_t>(std::min<uint32_t>(255u, static_cast<uint32_t>(rawA) * 2u))
                        : rawA;
            }
            else if (psm == GS_PSM_CT24)
            {
                r = static_cast<uint8_t>(raw & 0xFFu);
                g = static_cast<uint8_t>((raw >> 8u) & 0xFFu);
                b = static_cast<uint8_t>((raw >> 16u) & 0xFFu);
                a = 255u;
            }
            else if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S)
            {
                const uint32_t c16 = raw & 0xFFFFu;
                r = static_cast<uint8_t>(((c16 & 0x1Fu) << 3u) | ((c16 & 0x1Cu) >> 2u));
                g = static_cast<uint8_t>((((c16 >> 5u) & 0x1Fu) << 3u) | (((c16 >> 5u) & 0x1Cu) >> 2u));
                b = static_cast<uint8_t>((((c16 >> 10u) & 0x1Fu) << 3u) | (((c16 >> 10u) & 0x1Cu) >> 2u));
                a = ((c16 & 0x8000u) != 0u) ? 255u : (normalizeAlpha ? 0u : 128u);
            }

            dst[x * 4u + 0u] = r;
            dst[x * 4u + 1u] = g;
            dst[x * 4u + 2u] = b;
            dst[x * 4u + 3u] = a;
        }
    }
}

// === 3. 函数级补丁：PresentFromLocalMemory 内 copySource 接入局部 scanline 缓存（原 4247-4365 行） ===
// 保持既有语义完全不变：
//   - 在进入本函数前已排空异步 GS 队列（WaitForQueue()），保证所有光栅/清屏脏行已登记完成。
//   - capture 快照调用 CopyFrameToHostRgba 时传 dirtyRows=nullptr，始终走完整全帧。
//   - preferredSource / 单 CRT 优先命中 2 槽持久 RGBA 缓存，只解码变动 scanline。
//   - 双 CRT（EN1 && EN2）分别用各自脏行掩码求并集，只对变动行做背景填充与逐通道混合。
PresentationFrame GSCpuBackend::PresentFromLocalMemoryWithDirtyScanlines(
    const GSPresentationRequest &request,
    uint32_t hostFrameWidth,
    uint32_t hostFrameHeight,
    const GSFrameReg &primaryFrame,
    uint32_t primaryDbx,
    uint32_t primaryDby,
    uint32_t primaryW,
    uint32_t primaryH,
    bool hasSecondCircuit,
    const GSFrameReg &secondFrame,
    uint32_t secondDbx,
    uint32_t secondDby,
    uint32_t secondW,
    uint32_t secondH,
    bool usedPreferred,
    uint32_t displayFbp)
{
    PresentationFrame result{};
    result.width = hostFrameWidth;
    result.height = hostFrameHeight;
    result.displayFbp = displayFbp;
    result.sourceFbp = primaryFrame.fbp;
    result.usedPreferred = usedPreferred;

    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);

    auto copySource = [&](const GSFrameReg &src,
                          uint32_t dbx,
                          uint32_t dby,
                          uint32_t w,
                          uint32_t h,
                          bool dualCrt,
                          bool normalizeAlpha,
                          std::vector<uint8_t> &dstPixels,
                          ps2x::gs::cpu::GSDirtyScanlineMask &outDecodedRows) -> bool
    {
        ps2x::gs::cpu::GSCpuPresentCacheKey key{};
        key.fbp = src.fbp;
        key.fbw = src.fbw;
        key.psm = src.psm;
        key.alphaNormalize = normalizeAlpha ? 1u : 0u;
        key.dualCrt = dualCrt ? 1u : 0u;
        key.interlaceMode = interlaceMode;
        key.dbx = dbx;
        key.dby = dby;
        key.width = w;
        key.height = h;
        key.hostWidth = hostFrameWidth;
        key.hostHeight = hostFrameHeight;
        key.bgcolor = dualCrt ? request.bgcolor : 0ull;
        key.pmode = dualCrt ? request.pmode : 0ull;

        ps2x::gs::cpu::GSCpuDirtyPresentCache::Slot *slot =
            m_dirtyPresentCache.BeginPresentSlot(key, outDecodedRows);
        if (slot != nullptr)
        {
            CopyFrameToHostRgba(
                src.fbp,
                src.fbw,
                src.psm,
                dbx,
                dby,
                w,
                h,
                hostFrameWidth,
                hostFrameHeight,
                normalizeAlpha,
                slot->rgba,
                &outDecodedRows);
            dstPixels = slot->rgba;
            return true;
        }

        // Feature OFF or interlaced field mode: exact legacy full-frame decode.
        outDecodedRows.SetFullFrame();
        CopyFrameToHostRgba(
            src.fbp,
            src.fbw,
            src.psm,
            dbx,
            dby,
            w,
            h,
            hostFrameWidth,
            hostFrameHeight,
            normalizeAlpha,
            dstPixels,
            nullptr);
        return false;
    };

    if (!hasSecondCircuit)
    {
        ps2x::gs::cpu::GSDirtyScanlineMask decodedRows{};
        copySource(primaryFrame, primaryDbx, primaryDby, primaryW, primaryH,
                   false, true, result.pixels, decodedRows);
        return result;
    }

    // Dual-CRT path: preserve exact bgcolor + PMODE alpha blending while skipping clean scanlines.
    std::vector<uint8_t> buf1;
    std::vector<uint8_t> buf2;
    ps2x::gs::cpu::GSDirtyScanlineMask rows1{};
    ps2x::gs::cpu::GSDirtyScanlineMask rows2{};

    const bool cached1 = copySource(primaryFrame, primaryDbx, primaryDby, primaryW, primaryH,
                                    true, false, buf1, rows1);
    const bool cached2 = copySource(secondFrame, secondDbx, secondDby, secondW, secondH,
                                    true, false, buf2, rows2);

    ps2x::gs::cpu::GSDirtyScanlineMask mergedRows = rows1;
    mergedRows.UnionWith(rows2);
    if (!cached1 || !cached2)
        mergedRows.SetFullFrame();

    const size_t totalBytes =
        static_cast<size_t>(hostFrameWidth) * static_cast<size_t>(hostFrameHeight) * 4u;
    if (m_dualCrtCompositeCache.size() != totalBytes || mergedRows.fullFrame)
    {
        m_dualCrtCompositeCache.resize(totalBytes);
        mergedRows.SetFullFrame();
    }

    const uint8_t bgR = static_cast<uint8_t>(request.bgcolor & 0xFFu);
    const uint8_t bgG = static_cast<uint8_t>((request.bgcolor >> 8u) & 0xFFu);
    const uint8_t bgB = static_cast<uint8_t>((request.bgcolor >> 16u) & 0xFFu);
    const bool useFixedAlpha = ((request.pmode >> 6u) & 0x1ull) != 0ull;
    const uint32_t fixedAlp = static_cast<uint32_t>((request.pmode >> 8u) & 0xFFull);

    for (uint32_t y = 0u; y < hostFrameHeight; ++y)
    {
        if (!mergedRows.TestRow(y))
            continue;

        const size_t rowOffset = static_cast<size_t>(y) * hostFrameWidth * 4u;
        uint8_t *dst = m_dualCrtCompositeCache.data() + rowOffset;
        const uint8_t *p1 = buf1.data() + rowOffset;
        const uint8_t *p2 = buf2.data() + rowOffset;

        for (uint32_t x = 0u; x < hostFrameWidth; ++x)
        {
            const size_t idx = static_cast<size_t>(x) * 4u;
            const uint32_t a = useFixedAlpha ? fixedAlp : static_cast<uint32_t>(p1[idx + 3u]);
            const uint32_t alphaClamped = std::min<uint32_t>(a, 128u);
            const uint32_t invAlpha = 128u - alphaClamped;

            const uint32_t r2 = (x < secondW && y < secondH) ? p2[idx + 0u] : bgR;
            const uint32_t g2 = (x < secondW && y < secondH) ? p2[idx + 1u] : bgG;
            const uint32_t b2 = (x < secondW && y < secondH) ? p2[idx + 2u] : bgB;

            dst[idx + 0u] = static_cast<uint8_t>((p1[idx + 0u] * alphaClamped + r2 * invAlpha) >> 7u);
            dst[idx + 1u] = static_cast<uint8_t>((p1[idx + 1u] * alphaClamped + g2 * invAlpha) >> 7u);
            dst[idx + 2u] = static_cast<uint8_t>((p1[idx + 2u] * alphaClamped + b2 * invAlpha) >> 7u);
            dst[idx + 3u] = 255u;
        }
    }

    result.pixels = m_dualCrtCompositeCache;
    return result;
}
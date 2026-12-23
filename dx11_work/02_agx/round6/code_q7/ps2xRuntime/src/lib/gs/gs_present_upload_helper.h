#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ps2x::gs::present
{

struct UploadFramePlanState
{
    uint32_t uploadDirtyW = 0u; // uploadBuffer 实际写入过的最大宽
    uint32_t uploadDirtyH = 0u; // uploadBuffer 实际写入过的最大高
    uint32_t lastDisplayFbp = 0xFFFFFFFFu;
    uint32_t lastSourceFbp = 0xFFFFFFFFu;
    bool lastPreferred = false;
    bool hasUploaded = false;
    bool uploadBufferClean = true;

    void Reset() noexcept
    {
        uploadDirtyW = 0u;
        uploadDirtyH = 0u;
        lastDisplayFbp = 0xFFFFFFFFu;
        lastSourceFbp = 0xFFFFFFFFu;
        lastPreferred = false;
        hasUploaded = false;
        uploadBufferClean = true;
    }
};

struct UploadFramePlanInput
{
    const uint8_t *scratchData = nullptr;
    size_t scratchSize = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t fbWidth = 640u;
    uint32_t fbHeight = 512u;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    bool usedPreferred = false;
    bool uploadOptimize = true;       // PS2X_UPLOAD_OPTIMIZE=0 回退全帧清零+逐行拷
    bool normalizeOpaqueAlpha = true; // 有效区 alpha 归一化为 0xFF
};

struct UploadFramePlanResult
{
    bool usedDirectUpload = false;
    const uint8_t *uploadPtr = nullptr;
    uint32_t outWidth = 0u;
    uint32_t outHeight = 0u;
    uint32_t copiedRows = 0u;
    size_t inferredSrcRowBytes = 0u;
    uint32_t nonOpaqueAlphaPixels = 0u;
    const char *clearReason = "none";
};

// 兼容紧打包 (width*4) 与固定宿主帧跨度 (fbWidth*4)
inline size_t InferScratchRowBytes(size_t scratchSize,
                                   uint32_t width,
                                   uint32_t height,
                                   uint32_t fbWidth,
                                   uint32_t fbHeight) noexcept
{
    if (width == 0u)
        return 0u;
    const size_t packedRow = static_cast<size_t>(width) * 4u;
    const size_t fullRow = static_cast<size_t>(fbWidth) * 4u;
    const size_t fullBytes = fullRow * static_cast<size_t>(fbHeight);
    if (width < fbWidth && scratchSize == fullBytes && fullBytes != packedRow * static_cast<size_t>(height))
        return fullRow;
    return packedRow;
}

inline UploadFramePlanResult PrepareUploadBuffer(const UploadFramePlanInput &in,
                                                 UploadFramePlanState &st,
                                                 std::vector<uint8_t> &uploadBuffer) noexcept
{
    UploadFramePlanResult res{};
    const size_t dstRowBytes = static_cast<size_t>(in.fbWidth) * 4u;
    const size_t fullBytes = dstRowBytes * static_cast<size_t>(in.fbHeight);
    if (uploadBuffer.size() != fullBytes)
    {
        uploadBuffer.assign(fullBytes, 0u);
        st.uploadDirtyW = 0u;
        st.uploadDirtyH = 0u;
        st.uploadBufferClean = true;
    }

    const uint32_t copyW = std::min<uint32_t>(in.width, in.fbWidth);
    const uint32_t copyH = std::min<uint32_t>(in.height, in.fbHeight);
    const size_t srcRowBytes = InferScratchRowBytes(in.scratchSize, in.width, in.height, in.fbWidth, in.fbHeight);
    res.inferredSrcRowBytes = srcRowBytes;
    res.outWidth = copyW;
    res.outHeight = copyH;

    const bool sourceChanged = !st.hasUploaded || in.displayFbp != st.lastDisplayFbp ||
                               in.sourceFbp != st.lastSourceFbp || in.usedPreferred != st.lastPreferred;

    bool canDirect = in.uploadOptimize && in.scratchData != nullptr &&
                     in.width == in.fbWidth && in.height == in.fbHeight &&
                     srcRowBytes == dstRowBytes && in.scratchSize >= fullBytes;

    // 确认整帧 alpha==0xFF 才直传，否则走 uploadBuffer 归一化避免改写 scratch
    if (canDirect && in.normalizeOpaqueAlpha)
    {
        for (size_t off = 3u; off < fullBytes; off += 4u)
        {
            if (in.scratchData[off] != 0xFFu)
            {
                ++res.nonOpaqueAlphaPixels;
                canDirect = false;
                break;
            }
        }
    }

    if (canDirect)
    {
        res.usedDirectUpload = true;
        res.uploadPtr = in.scratchData;
        res.copiedRows = copyH;
        res.clearReason = "direct";
    }
    else
    {
        const bool needFullClear = !in.uploadOptimize || !st.uploadBufferClean || sourceChanged ||
                                   copyW == 0u || copyH == 0u || !in.scratchData || in.scratchSize == 0u;
        if (needFullClear)
        {
            std::memset(uploadBuffer.data(), 0, fullBytes);
            st.uploadDirtyW = 0u;
            st.uploadDirtyH = 0u;
            st.uploadBufferClean = true;
            res.clearReason = !in.uploadOptimize ? "opt_off" : (sourceChanged ? "source_switch" : "empty_or_unclean");
        }
        else if (copyW < st.uploadDirtyW)
        {
            // 宽度收缩：精确清零右侧残余列 [copyW, uploadDirtyW)
            const size_t clearOff = static_cast<size_t>(copyW) * 4u;
            const size_t clearBytes = static_cast<size_t>(st.uploadDirtyW - copyW) * 4u;
            const uint32_t clearRows = std::min<uint32_t>(st.uploadDirtyH, in.fbHeight);
            for (uint32_t y = 0u; y < clearRows; ++y)
                std::memset(uploadBuffer.data() + static_cast<size_t>(y) * dstRowBytes + clearOff, 0, clearBytes);
            res.clearReason = "shrink_width";
        }

        const size_t copyRowBytes = static_cast<size_t>(copyW) * 4u;
        uint32_t copiedRows = 0u;
        if (in.scratchData && in.scratchSize > 0u && copyW > 0u && copyH > 0u && srcRowBytes > 0u)
        {
            for (uint32_t y = 0u; y < copyH; ++y)
            {
                const size_t srcOff = static_cast<size_t>(y) * srcRowBytes;
                const size_t dstOff = static_cast<size_t>(y) * dstRowBytes;
                if (srcOff >= in.scratchSize)
                    break;
                const size_t avail = std::min<size_t>(copyRowBytes, in.scratchSize - srcOff);
                uint8_t *dstRow = uploadBuffer.data() + dstOff;
                std::memcpy(dstRow, in.scratchData + srcOff, avail);
                if (avail < copyRowBytes)
                    std::memset(dstRow + avail, 0, copyRowBytes - avail);

                if (in.normalizeOpaqueAlpha)
                {
                    const uint32_t validPx = static_cast<uint32_t>(avail / 4u);
                    for (uint32_t x = 0u; x < validPx; ++x)
                    {
                        if (dstRow[x * 4u + 3u] != 0xFFu)
                        {
                            ++res.nonOpaqueAlphaPixels;
                            dstRow[x * 4u + 3u] = 0xFFu;
                        }
                    }
                }
                ++copiedRows;
            }
        }

        // 从实际拷贝行 copiedRows 清到底部脏水位，彻底修复截断 break 残影
        const uint32_t clearEndRow = std::min<uint32_t>(in.fbHeight, std::max(st.uploadDirtyH, copyH));
        if (copiedRows < clearEndRow)
        {
            std::memset(uploadBuffer.data() + static_cast<size_t>(copiedRows) * dstRowBytes,
                        0, static_cast<size_t>(clearEndRow - copiedRows) * dstRowBytes);
            if (std::strcmp(res.clearReason, "none") == 0)
                res.clearReason = (copiedRows < copyH) ? "scratch_truncated_tail" : "shrink_height_tail";
        }

        st.uploadDirtyW = copyW;
        st.uploadDirtyH = copiedRows;
        res.usedDirectUpload = false;
        res.uploadPtr = uploadBuffer.data();
        res.copiedRows = copiedRows;
    }

    st.lastDisplayFbp = in.displayFbp;
    st.lastSourceFbp = in.sourceFbp;
    st.lastPreferred = in.usedPreferred;
    st.hasUploaded = true;
    return res;
}

} // namespace ps2x::gs::present
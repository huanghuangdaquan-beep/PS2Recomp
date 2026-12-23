struct GSDx11PsmPageGeom
{
    uint32_t pageW = 64u;   // 单页（8192B = 32 blocks）像素宽
    uint32_t pageH = 32u;   // 单页像素高
    uint32_t blockW = 8u;   // 单块（256B）像素宽
    uint32_t blockH = 8u;   // 单块像素高
    uint32_t bitsPerPx = 32u;
};

struct GSDx11PixelRect
{
    uint32_t x0 = 0u; // 含
    uint32_t y0 = 0u; // 含
    uint32_t x1 = 0u; // 不含
    uint32_t y1 = 0u; // 不含
};

// R6-D5：按 PS2 GS 物理页（1 页 = 32 块 × 256B = 8192B）返回各 PSM 的页宽/行高几何。
// 注：T8H/T4HL/T4HH 硬件复用 32-bit CT32 高位通道，物理页尺寸为 64×32 而非 128×64/128×128。
inline constexpr GSDx11PsmPageGeom GetPsmPageGeometry(uint32_t psm) noexcept
{
    switch (psm & 0x3Fu)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return GSDx11PsmPageGeom{64u, 32u, 8u, 8u, 32u};
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return GSDx11PsmPageGeom{64u, 64u, 16u, 8u, 16u};
    case GS_PSM_T8:
        return GSDx11PsmPageGeom{128u, 64u, 16u, 16u, 8u};
    case GS_PSM_T4:
        return GSDx11PsmPageGeom{128u, 128u, 32u, 16u, 4u};
    default:
        // 未知 PSM 按最保守 32-bit 物理页（64×32）处理
        return GSDx11PsmPageGeom{64u, 32u, 8u, 8u, 32u};
    }
}

// R6-D5：将单个物理页号（0..511，每页 8192B）换算为给定基址（单位：256B 块）与缓冲宽（单位：64px）下的像素矩形。
inline constexpr GSDx11PixelRect PageToPixelRect(uint32_t page, uint32_t baseBlocks,
                                                 uint32_t bw64, uint32_t psm) noexcept
{
    const GSDx11PsmPageGeom geom = GetPsmPageGeometry(psm);
    const uint32_t basePage = (baseBlocks >> 5u) & (kGSDx11PageCount - 1u);
    const uint32_t relPage = (page - basePage) & (kGSDx11PageCount - 1u);
    // bw64 单位为 64 像素；对 T8/T4（pageW=128）向上取整避免奇数 bw 少算最右页
    const uint32_t stridePx = (bw64 == 0u ? 1u : bw64) * 64u;
    const uint32_t stridePages = (stridePx + geom.pageW - 1u) / geom.pageW;
    const uint32_t pageCol = relPage % stridePages;
    const uint32_t pageRow = relPage / stridePages;
    return GSDx11PixelRect{
        pageCol * geom.pageW,
        pageRow * geom.pageH,
        (pageCol + 1u) * geom.pageW,
        (pageRow + 1u) * geom.pageH,
    };
}
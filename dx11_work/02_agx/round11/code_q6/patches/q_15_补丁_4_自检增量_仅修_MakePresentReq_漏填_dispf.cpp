// 完整替换 dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp 中的 CompareFrames（需 #include <cstdlib>）：
uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    constexpr uint32_t kHostW = 640u;
    const uint32_t w = std::min(a.width, b.width);
    const uint32_t h = std::min(a.height, b.height);
    const size_t strideA = a.pixels.size() > static_cast<size_t>(a.width) * a.height * 4u ? kHostW : a.width;
    const size_t strideB = b.pixels.size() > static_cast<size_t>(b.width) * b.height * 4u ? kHostW : b.width;
    if (w == 0u || h == 0u ||
        a.pixels.size() < static_cast<size_t>(h) * strideA * 4u ||
        b.pixels.size() < static_cast<size_t>(h) * strideB * 4u)
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] GEOM a=(%ux%u,px=%zu) b=(%ux%u,px=%zu) fbp=%u/%u\n",
                     a.width, a.height, a.pixels.size(), b.width, b.height, b.pixels.size(),
                     a.sourceFbp, b.sourceFbp);
        return 0xFFFFFFFFu;
    }

    // 默认关的逐像素分类诊断开关（PS2X_GL_DUMP_DIFF=1）
    static const bool dumpDiff = []() noexcept
    {
        const char *v = std::getenv("PS2X_GL_DUMP_DIFF");
        return v != nullptr && (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0);
    }();

    uint32_t diff = 0u;
    uint32_t oneLsbDiff = 0u;
    uint32_t edgeZeroVsNonZero = 0u;
    uint32_t otherDiff = 0u;
    uint32_t printedCount = 0u;
    const uint32_t maxPrint = dumpDiff ? 8u : 1u;

    for (uint32_t y = 0u; y < h; ++y)
    {
        const uint8_t *rowA = a.pixels.data() + static_cast<size_t>(y) * strideA * 4u;
        const uint8_t *rowB = b.pixels.data() + static_cast<size_t>(y) * strideB * 4u;
        for (uint32_t x = 0u; x < w; ++x)
        {
            const uint8_t *pa = rowA + x * 4u;
            const uint8_t *pb = rowB + x * 4u;
            if (std::memcmp(pa, pb, 4u) != 0)
            {
                const int dr = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0]));
                const int dg = std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1]));
                const int db = std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
                const int da = std::abs(static_cast<int>(pa[3]) - static_cast<int>(pb[3]));
                const bool aBlack = (pa[0] == 0u && pa[1] == 0u && pa[2] == 0u);
                const bool bBlack = (pb[0] == 0u && pb[1] == 0u && pb[2] == 0u);

                if (dr <= 1 && dg <= 1 && db <= 1 && da <= 1)
                {
                    ++oneLsbDiff;
                }
                else if (aBlack != bBlack)
                {
                    ++edgeZeroVsNonZero;
                }
                else
                {
                    ++otherDiff;
                }

                if (printedCount < maxPrint)
                {
                    ++printedCount;
                    std::fprintf(stderr,
                                 "[selfcheck_b1_b8] %s @(%u,%u) fbp=(%u/%u) CPU=(%02X,%02X,%02X,%02X) GL=(%02X,%02X,%02X,%02X)\n",
                                 (printedCount == 1u) ? "FIRSTDIFF" : "DIFF",
                                 x, y, a.sourceFbp, b.sourceFbp,
                                 pa[0], pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
                }
                ++diff;
            }
        }
    }
    if (dumpDiff && diff > 0u)
    {
        std::fprintf(stderr,
                     "[selfcheck_b1_b8] DIFF_SUMMARY total=%u oneLsb=%u edgeZeroVsNonZero=%u other=%u fbp=(%u/%u)\n",
                     diff, oneLsbDiff, edgeZeroVsNonZero, otherDiff, a.sourceFbp, b.sourceFbp);
    }
    return diff;
}
// 落点 1：dx11_compare_selfcheck.cpp，在 struct ZPix 之后新增诊断结构，并在 struct CompareResult 末尾追加成员
struct DiffPix
{
    uint32_t x = 0u, y = 0u;
    uint32_t cpuRaw = 0u, dxRaw = 0u;
};

// 在 struct CompareResult 末尾追加：
    uint64_t c16Fallback = 0u;       // UnsupportedC16Layout 显式拒收计数
    std::vector<DiffPix> diffSamples; // 仅 DIFF 时打印前 8 个差异像素，不改任何断言

// 落点 2：CompareCase 中 `res.fallback = dxBackend.FallbackCount();` 后追加：
    res.c16Fallback = dxBackend.RejectCount(GSDx11RejectReason::UnsupportedC16Layout);

// 落点 3：CompareCase 主循环 `if (cpuPx != dxHost)` 内追加：
    if (res.diffSamples.size() < 8u)
        res.diffSamples.push_back(DiffPix{x, y, cpuPx, dxHost});

// 落点 4：CompareCase 末尾替换 `std::printf(" -> %s\n", ...)` 及其后 1 行：
    if (res.c16Fallback > 0u)
        std::printf(" c16Fallback=%llu", static_cast<unsigned long long>(res.c16Fallback));
    std::printf(" -> %s\n", passed ? "PASS" : "DIFF");
    if (!passed && !res.diffSamples.empty())
    {
        std::printf("  [diag] frame=%ux%u psm=0x%02X first %zu diff pixels:\n",
                    kWidth, kHeight, static_cast<unsigned>(fbPsm), res.diffSamples.size());
        for (const DiffPix &d : res.diffSamples)
        {
            if (fbPsm == GS_PSM_CT16 || fbPsm == GS_PSM_CT16S)
            {
                const uint32_t cr = (d.cpuRaw & 0x1Fu) << 3u, cg = ((d.cpuRaw >> 5u) & 0x1Fu) << 3u,
                               cb = ((d.cpuRaw >> 10u) & 0x1Fu) << 3u, ca = (d.cpuRaw >> 15u) & 1u;
                const uint32_t dr = (d.dxRaw & 0x1Fu) << 3u, dg = ((d.dxRaw >> 5u) & 0x1Fu) << 3u,
                               db = ((d.dxRaw >> 10u) & 0x1Fu) << 3u, da = (d.dxRaw >> 15u) & 1u;
                std::printf("    (%u,%u) cpu=0x%04X(R=%u,G=%u,B=%u,A1=%u) dx=0x%04X(R=%u,G=%u,B=%u,A1=%u)\n",
                            d.x, d.y, d.cpuRaw, cr, cg, cb, ca, d.dxRaw, dr, dg, db, da);
            }
            else
            {
                std::printf("    (%u,%u) cpu=0x%08X dx=0x%08X\n", d.x, d.y, d.cpuRaw, d.dxRaw);
            }
        }
    }
    std::fflush(stdout);
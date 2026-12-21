// round3 B5 脏页估计等价性自检（不进运行时构建）。
// 对随机 bbox / PSM，比较 Precise（逐像素 swizzle）与 Fast（页步长保守上界）：
//   断言 Fast ⊇ Precise（Fast 绝不漏标 Precise 命中的页）；
//   统计 Fast 相对 Precise 多标的页数（保守上界的额外开销）；
//   计时两套估计在 N 轮随机矩形上的耗时。
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"

#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <chrono>

namespace
{
// 简单 LCG，保证可复现，不依赖 <random>。
uint32_t g_rng = 0x243F6A8Bu;
uint32_t NextU32()
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng;
}

const uint8_t kPsms[] = {
    GS_PSM_CT32, GS_PSM_CT24, GS_PSM_CT16, GS_PSM_CT16S,
    GS_PSM_T8, GS_PSM_T4, GS_PSM_Z32, GS_PSM_Z16,
};

bool FastContains(const GSDx11PageSet &fast, const GSDx11PageSet &precise)
{
    for (uint32_t w = 0u; w < kGSDx11PageWords; ++w)
    {
        if ((precise.words[w] & ~fast.words[w]) != 0ull)
            return false;
    }
    return true;
}
} // namespace

int main()
{
    constexpr uint32_t kRounds = 4000u;
    uint32_t mismatches = 0u;
    uint32_t totalPrecisePages = 0u;
    uint32_t totalExtraPages = 0u;

    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t i = 0u; i < kRounds; ++i)
    {
        const uint8_t psm = kPsms[NextU32() % (sizeof(kPsms) / sizeof(kPsms[0]))];
        const uint32_t fbp = NextU32() & 0x1FFu;
        const uint32_t fbw = 1u + (NextU32() % 16u);
        int32_t x0 = static_cast<int32_t>(NextU32() % 256u);
        int32_t y0 = static_cast<int32_t>(NextU32() % 256u);
        int32_t x1 = x0 + static_cast<int32_t>(NextU32() % 96u);
        int32_t y1 = y0 + static_cast<int32_t>(NextU32() % 96u);
        if (x1 >= 256) x1 = 255;
        if (y1 >= 256) y1 = 255;

        GSDx11Bbox box{};
        box.minX = x0; box.minY = y0; box.maxX = x1; box.maxY = y1; box.valid = true;

        const GSDx11PageSet precise = EstimateTargetPagesPrecise(fbp, fbw, psm, box);
        const GSDx11PageSet fast = EstimateTargetPagesFast(fbp, fbw, psm, box);

        totalPrecisePages += precise.count();
        totalExtraPages += fast.count() - precise.count();
        if (!FastContains(fast, precise))
            ++mismatches;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    // 单独再跑一轮纯计时，分别统计两套估计耗时。
    volatile uint32_t sink = 0u;
    const auto p0 = std::chrono::steady_clock::now();
    for (uint32_t i = 0u; i < kRounds; ++i)
    {
        const uint8_t psm = kPsms[NextU32() % (sizeof(kPsms) / sizeof(kPsms[0]))];
        const uint32_t fbp = NextU32() & 0x1FFu;
        const uint32_t fbw = 1u + (NextU32() % 16u);
        GSDx11Bbox box{};
        box.minX = static_cast<int32_t>(NextU32() % 256u);
        box.minY = static_cast<int32_t>(NextU32() % 256u);
        box.maxX = box.minX + static_cast<int32_t>(NextU32() % 96u);
        box.maxY = box.minY + static_cast<int32_t>(NextU32() % 96u);
        if (box.maxX >= 256) box.maxX = 255;
        if (box.maxY >= 256) box.maxY = 255;
        box.valid = true;
        sink += EstimateTargetPagesPrecise(fbp, fbw, psm, box).count();
    }
    const auto p1 = std::chrono::steady_clock::now();
    const auto f0 = std::chrono::steady_clock::now();
    for (uint32_t i = 0u; i < kRounds; ++i)
    {
        const uint8_t psm = kPsms[NextU32() % (sizeof(kPsms) / sizeof(kPsms[0]))];
        const uint32_t fbp = NextU32() & 0x1FFu;
        const uint32_t fbw = 1u + (NextU32() % 16u);
        GSDx11Bbox box{};
        box.minX = static_cast<int32_t>(NextU32() % 256u);
        box.minY = static_cast<int32_t>(NextU32() % 256u);
        box.maxX = box.minX + static_cast<int32_t>(NextU32() % 96u);
        box.maxY = box.minY + static_cast<int32_t>(NextU32() % 96u);
        if (box.maxX >= 256) box.maxX = 255;
        if (box.maxY >= 256) box.maxY = 255;
        box.valid = true;
        sink += EstimateTargetPagesFast(fbp, fbw, psm, box).count();
    }
    const auto f1 = std::chrono::steady_clock::now();
    (void)sink;

    const double preciseMs = std::chrono::duration<double, std::milli>(p1 - p0).count();
    const double fastMs = std::chrono::duration<double, std::milli>(f1 - f0).count();

    std::printf("[pages] rounds=%u mismatches(Fast 漏标)=%u precisePages=%u extraPages=%u\n",
                kRounds, mismatches, totalPrecisePages, totalExtraPages);
    std::printf("[pages] mixed elapsed=%.2f ms | Precise=%.2f ms | Fast=%.2f ms | Fast/Precise=%.2fx\n",
                elapsedMs, preciseMs, fastMs, preciseMs > 0 ? fastMs / preciseMs : 0.0);
    const bool pass = mismatches == 0u;
    std::printf("[pages] STATUS: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 3;
}

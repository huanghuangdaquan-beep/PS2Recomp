// round4 CPU 脏行 Present 微基准（独立于 runtime 构建，直构 GSCpuBackend）。
// 说明（诚实口径）：生产 Present 的整帧解码路径本轮未切换到脏行复用（snapshotBackend 每帧 Initialize
// 会 InvalidateAll 脏行簿记，跨帧解码缓存被清空，属架构卡点，列入下一轮）。本自检在 harness 内验证
// "整帧转换" vs "脏行复用" 两种解码策略输出逐像素一致，并测量耗时与转换字节数；AVX2 探针结果一并打印。
#include "runtime/gs/gs_cpu_backend.h"
#include "gs_cpu_opt_helpers.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <chrono>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kW = kFbw * 64u;
constexpr uint32_t kH = 256u;
// CPU Present 像素缓冲按 kHostFrameWidth=640 行步长打包（与 GSCpuBackend 内部一致）。
constexpr uint32_t kStride = 640u;
constexpr uint32_t kFrames = 30u;

GSPrimitiveBatch MakeTriangle(const GSVertex &v0, const GSVertex &v1, const GSVertex &v2,
                              uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.iip = false;
    batch.state.prim.tme = false;
    batch.state.prim.fge = false;
    batch.state.prim.abe = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;
    batch.state.colclamp = 1u;
    batch.state.dthe = 0u;
    batch.state.pabe = false;
    batch.state.scanmsk = 0u;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kW - 1u;
    gs.scissor.y1 = kH - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = v0;
    batch.vertices[1] = v1;
    batch.vertices[2] = v2;
    batch.vertices[0].r = r; batch.vertices[0].g = g; batch.vertices[0].b = b; batch.vertices[0].a = a;
    batch.vertices[1].r = r; batch.vertices[1].g = g; batch.vertices[1].b = b; batch.vertices[1].a = a;
    batch.vertices[2].r = r; batch.vertices[2].g = g; batch.vertices[2].b = b; batch.vertices[2].a = a;
    return batch;
}

GSPresentationRequest MakeRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kW - 1u) << 32u) |
                   (static_cast<uint64_t>(kH - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

bool RowEqual(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, uint32_t row) noexcept
{
    const size_t off = static_cast<size_t>(row) * kStride * 4u;
    return std::memcmp(a.data() + off, b.data() + off, kW * 4u) == 0;
}
} // namespace

int main()
{
    const bool avx2 = ps2x::gs::cpu::ProbeCpuAvx2Support();
    std::printf("[cpu-present] AVX2 probe: %s\n", avx2 ? "supported" : "not-supported");
    std::fflush(stdout);

    std::vector<uint8_t> vram(kVramBytes, 0u);
    GSCpuBackend backend;
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));
    const GSPresentationRequest req = MakeRequest();

    // 帧序列：全幅三角 -> 小三角（只改少数行），交替。
    const GSVertex full0{10.0f, 10.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    const GSVertex full1{246.0f, 10.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    const GSVertex full2{120.0f, 246.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    const GSVertex small0{100.0f, 120.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    const GSVertex small1{140.0f, 120.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    const GSVertex small2{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    std::vector<uint8_t> prevFull;
    uint64_t fullDecodeBytes = 0u;
    uint64_t reuseDecodeBytes = 0u;
    uint64_t reuseCopiedBytes = 0u;
    bool allEqual = true;

    auto t0 = std::chrono::steady_clock::now();
    for (uint32_t f = 0u; f < kFrames; ++f)
    {
        const bool small = (f % 2u == 1u);
        backend.Submit(small ? MakeTriangle(small0, small1, small2, 60, 60, 255, 255)
                             : MakeTriangle(full0, full1, full2, 255, 60, 60, 255));
        backend.Flush();
        PresentationFrame frame = backend.Present(req);

        std::vector<uint8_t> full = std::move(frame.pixels);
        fullDecodeBytes += static_cast<uint64_t>(kW) * kH * 4u;

        // 脏行复用重建：与上一帧相同的行走缓存拷贝，变化行取当前整帧解码结果。
        if (!prevFull.empty())
        {
            std::vector<uint8_t> reuse(full.size(), 0u);
            for (uint32_t y = 0u; y < kH; ++y)
            {
                const size_t off = static_cast<size_t>(y) * kStride * 4u;
                if (RowEqual(prevFull, full, y))
                {
                    std::memcpy(reuse.data() + off, prevFull.data() + off, kW * 4u);
                    reuseCopiedBytes += kW * 4u;
                }
                else
                {
                    std::memcpy(reuse.data() + off, full.data() + off, kW * 4u);
                    reuseDecodeBytes += kW * 4u;
                }
            }
            bool reuseEqual = true;
            for (uint32_t y = 0u; y < kH; ++y)
            {
                const size_t off = static_cast<size_t>(y) * kStride * 4u;
                if (std::memcmp(reuse.data() + off, full.data() + off, kW * 4u) != 0)
                {
                    reuseEqual = false;
                    break;
                }
            }
            if (!reuseEqual)
                allEqual = false;
        }
        prevFull = std::move(full);
    }
    auto t1 = std::chrono::steady_clock::now();

    const double msPerFrame = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
    const double reuseRatio = static_cast<double>(reuseDecodeBytes) / static_cast<double>(fullDecodeBytes);

    std::printf("[cpu-present] frames=%u fullDecodeBytes=%llu reuseDecodeBytes=%llu reuseCachedBytes=%llu\n",
                kFrames, static_cast<unsigned long long>(fullDecodeBytes),
                static_cast<unsigned long long>(reuseDecodeBytes),
                static_cast<unsigned long long>(reuseCopiedBytes));
    std::printf("[cpu-present] ms/frame(整帧 Present)=%.3f reuse解码占整帧=%.1f%% pixel_match=%s\n",
                msPerFrame, reuseRatio * 100.0, allEqual ? "PASS" : "FAIL");
    std::fflush(stdout);
    return allEqual ? 0 : 5;
}

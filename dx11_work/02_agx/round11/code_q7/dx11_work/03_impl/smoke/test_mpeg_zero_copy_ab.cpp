#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <vector>

#if !defined(PS2X_MPEG_AB_OFFLINE_ONLY)
#define PS2X_MPEG_AB_OFFLINE_ONLY 0
#endif

#if !PS2X_MPEG_AB_OFFLINE_ONLY
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"
#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif
#endif

namespace
{
    void setEnvVar(const char *name, const char *value)
    {
#ifdef _WIN32
        _putenv_s(name, value ? value : "");
#else
        if (value && value[0] != '\0')
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

    struct DiffStats
    {
        uint32_t maxChannelDiff = 0u;
        uint64_t diffPixels = 0u;
        int firstX = -1;
        int firstY = -1;
        int firstCh = -1;
    };

    // 逐字节比较两帧 RGBA，返回最大通道差、差像素数与首差坐标 (x, y, ch)。
    DiffStats compareRgba(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, int width)
    {
        DiffStats st{};
        assert(a.size() == b.size());
        assert(width > 0);
        for (size_t i = 0; i + 3u < a.size(); i += 4u)
        {
            bool pxDiff = false;
            for (int c = 0; c < 4; ++c)
            {
                const uint32_t va = a[i + static_cast<size_t>(c)];
                const uint32_t vb = b[i + static_cast<size_t>(c)];
                const uint32_t d = va > vb ? (va - vb) : (vb - va);
                if (d > 0u)
                {
                    pxDiff = true;
                    if (d > st.maxChannelDiff)
                        st.maxChannelDiff = d;
                    if (st.firstX < 0)
                    {
                        const size_t p = i / 4u;
                        st.firstX = static_cast<int>(p % static_cast<size_t>(width));
                        st.firstY = static_cast<int>(p / static_cast<size_t>(width));
                        st.firstCh = c;
                    }
                }
            }
            if (pxDiff)
                ++st.diffPixels;
        }
        return st;
    }

    // =========================================================================
    // Layer 1：离线纯函数与可注入失败环形池状态机自检（零 FFmpeg 依赖）
    // =========================================================================
    struct OfflineYuvFrame
    {
        int width = 0;
        int height = 0;
        int strideY = 0;
        int repeatPict = 0;
        int64_t pts = -1;
        int64_t dts = -1;
        std::vector<uint8_t> yPlane;
    };

    OfflineYuvFrame makeOfflineSyntheticFrame(int width, int height, int stridePad, uint32_t frameId)
    {
        OfflineYuvFrame f{};
        f.width = width;
        f.height = height;
        f.strideY = width + stridePad;
        f.repeatPict = static_cast<int>(frameId % 3u);
        f.pts = static_cast<int64_t>(frameId) * 3003;
        f.dts = f.pts - 1500;
        f.yPlane.assign(static_cast<size_t>(f.strideY) * static_cast<size_t>(height), 0xEEu);
        for (int y = 0; y < height; ++y)
        {
            uint8_t *row = f.yPlane.data() + static_cast<size_t>(y) * static_cast<size_t>(f.strideY);
            for (int x = 0; x < width; ++x)
            {
                row[x] = static_cast<uint8_t>((x * 5 + y * 3 + static_cast<int>(frameId) * 19) & 0xFF);
            }
        }
        return f;
    }

    std::vector<uint8_t> convertOfflineLumaToRgba(const OfflineYuvFrame &f)
    {
        std::vector<uint8_t> out(static_cast<size_t>(f.width) * static_cast<size_t>(f.height) * 4u, 0xCCu);
        for (int y = 0; y < f.height; ++y)
        {
            const uint8_t *src = f.yPlane.data() + static_cast<size_t>(y) * static_cast<size_t>(f.strideY);
            uint8_t *dst = out.data() + static_cast<size_t>(y) * static_cast<size_t>(f.width) * 4u;
            for (int x = 0; x < f.width; ++x)
            {
                const uint8_t v = src[x];
                dst[x * 4 + 0] = v;
                dst[x * 4 + 1] = v;
                dst[x * 4 + 2] = v;
                dst[x * 4 + 3] = 0x80u;
            }
        }
        return out;
    }

    class OfflineRingPoolModel
    {
    public:
        explicit OfflineRingPoolModel(size_t cap) : m_slots(cap) {}

        bool pushMove(OfflineYuvFrame &src, bool failAlloc)
        {
            if (m_count >= m_slots.size())
            {
                ++m_missFull;
                return false;
            }
            if (failAlloc)
            {
                ++m_missAlloc;
                return false;
            }
            // 模拟 av_frame_move_ref：转移后清空源帧（验证调用方必须在 push 前捕获 repeatPict）。
            m_slots[m_tail] = std::move(src);
            src = OfflineYuvFrame{};
            m_tail = (m_tail + 1u) % m_slots.size();
            ++m_count;
            ++m_pushed;
            return true;
        }

        const OfflineYuvFrame *peekFront() const
        {
            return m_count == 0u ? nullptr : &m_slots[m_head];
        }

        void popFront()
        {
            if (m_count == 0u)
                return;
            m_slots[m_head] = OfflineYuvFrame{};
            m_head = (m_head + 1u) % m_slots.size();
            --m_count;
            ++m_popped;
        }

        void resetQueue()
        {
            m_releasedOnReset += m_count;
            for (auto &s : m_slots)
                s = OfflineYuvFrame{};
            m_head = 0u;
            m_tail = 0u;
            m_count = 0u;
        }

        size_t count() const noexcept { return m_count; }
        uint64_t pushed() const noexcept { return m_pushed; }
        uint64_t popped() const noexcept { return m_popped; }
        uint64_t missFull() const noexcept { return m_missFull; }
        uint64_t missAlloc() const noexcept { return m_missAlloc; }
        uint64_t releasedOnReset() const noexcept { return m_releasedOnReset; }

    private:
        std::vector<OfflineYuvFrame> m_slots;
        size_t m_head = 0u;
        size_t m_tail = 0u;
        size_t m_count = 0u;
        uint64_t m_pushed = 0u;
        uint64_t m_popped = 0u;
        uint64_t m_missFull = 0u;
        uint64_t m_missAlloc = 0u;
        uint64_t m_releasedOnReset = 0u;
    };

    void runOfflineLayerTests()
    {
        // 1) 验证 compareRgba 首差坐标与最大差报告
        {
            std::vector<uint8_t> a(16u * 8u * 4u, 0x40u);
            std::vector<uint8_t> b = a;
            b[(3u * 16u + 5u) * 4u + 2u] = 0x47u; // (x=5, y=3, ch=2, diff=7)
            const DiffStats st = compareRgba(a, b, 16);
            assert(st.maxChannelDiff == 7u && st.diffPixels == 1u);
            assert(st.firstX == 5 && st.firstY == 3 && st.firstCh == 2);
        }

        // 2) 验证环形槽复用 + 池满/分配失败回退 + repeat_pict 预捕获语义
        {
            OfflineRingPoolModel pool(4u);
            struct OrderEntry
            {
                bool inPool = false;
                int width = 0;
                int repeatPict = 0;
                int64_t pts = -1;
                int64_t dts = -1;
                std::vector<uint8_t> fallbackRgba;
                std::vector<uint8_t> expectedRgba;
            };
            std::deque<OrderEntry> order;

            for (uint32_t i = 0; i < 12u; ++i)
            {
                const int w = (i % 2u == 0u) ? 32 : 48;
                const int h = (i % 2u == 0u) ? 24 : 32;
                OfflineYuvFrame f = makeOfflineSyntheticFrame(w, h, 17, i);
                const int capturedRepeat = f.repeatPict; // 模拟在 pushDecodedFrame 前捕获
                const int64_t pts = f.pts;
                const int64_t dts = f.dts;
                std::vector<uint8_t> expected = convertOfflineLumaToRgba(f);
                const bool injectAllocFail = (i == 2u);
                if (pool.pushMove(f, injectAllocFail))
                {
                    // move_ref 后原帧已清空，验证预捕获的 capturedRepeat 仍正确。
                    assert(f.repeatPict == 0 && f.yPlane.empty());
                    order.push_back({true, w, capturedRepeat, pts, dts, {}, std::move(expected)});
                }
                else
                {
                    // 入池失败时源帧完好，精确回退旧路径。
                    assert(!f.yPlane.empty());
                    order.push_back({false, w, capturedRepeat, pts, dts, convertOfflineLumaToRgba(f), std::move(expected)});
                }
            }
            assert(pool.pushed() == 4u && pool.missAlloc() == 1u && pool.missFull() == 7u);

            int64_t prevPts = -1;
            for (uint32_t idx = 0; !order.empty(); ++idx)
            {
                OrderEntry e = std::move(order.front());
                order.pop_front();
                assert(e.pts > prevPts);
                prevPts = e.pts;
                assert(e.repeatPict == static_cast<int>(idx % 3u));

                std::vector<uint8_t> actual;
                if (e.inPool)
                {
                    const OfflineYuvFrame *front = pool.peekFront();
                    assert(front != nullptr && front->pts == e.pts && front->dts == e.dts);
                    actual = convertOfflineLumaToRgba(*front);
                    pool.popFront();
                }
                else
                {
                    actual = std::move(e.fallbackRgba);
                }
                const DiffStats st = compareRgba(actual, e.expectedRgba, e.width);
                assert(st.maxChannelDiff == 0u && st.diffPixels == 0u);
            }
            assert(pool.count() == 0u && pool.popped() == 4u);

            // resetQueue 清理校验
            OfflineYuvFrame f1 = makeOfflineSyntheticFrame(32, 24, 8, 99);
            assert(pool.pushMove(f1, false));
            pool.resetQueue();
            assert(pool.count() == 0u && pool.peekFront() == nullptr && pool.releasedOnReset() == 1u);
        }

        std::cout << "[LAYER1:OfflinePureBufferAndStateMachine] PASS\n";
    }

#if !PS2X_MPEG_AB_OFFLINE_ONLY && PS2X_HAS_FFMPEG
    // 构造带非对齐 stride 的确定性 YUV420P / YUVJ420P 测试帧
    AVFrame *makeSyntheticYuvFrame(int width, int height, AVPixelFormat fmt, uint32_t frameId, int alignBytes)
    {
        AVFrame *f = av_frame_alloc();
        assert(f != nullptr);
        f->format = fmt;
        f->width = width;
        f->height = height;
        const int align = std::max(32, alignBytes);
        const int ret = av_frame_get_buffer(f, align);
        assert(ret == 0);
        assert(av_frame_make_writable(f) == 0);

        for (int y = 0; y < height; ++y)
        {
            uint8_t *row = f->data[0] + y * f->linesize[0];
            for (int x = 0; x < width; ++x)
            {
                row[x] = static_cast<uint8_t>(16 + ((x * 3 + y * 5 + static_cast<int>(frameId) * 17) % 219));
            }
        }
        const int cw = (width + 1) / 2;
        const int ch = (height + 1) / 2;
        for (int y = 0; y < ch; ++y)
        {
            uint8_t *uRow = f->data[1] + y * f->linesize[1];
            uint8_t *vRow = f->data[2] + y * f->linesize[2];
            for (int x = 0; x < cw; ++x)
            {
                uRow[x] = static_cast<uint8_t>(16 + ((x * 7 + static_cast<int>(frameId) * 11) % 224));
                vRow[x] = static_cast<uint8_t>(16 + ((y * 9 + static_cast<int>(frameId) * 13) % 224));
            }
        }
        f->repeat_pict = static_cast<int>(frameId % 2u);
        f->pts = static_cast<int64_t>(frameId) * 3003;
        f->pkt_dts = f->pts - 1001;
        return f;
    }

    // 精确复现 HEAD 旧路径 MpegFfmpegDecoder::convertFrame + writeDecodedFrameToGuest Alpha=0x80
    std::vector<uint8_t> convertLegacyReference(const AVFrame *f)
    {
        SwsContext *ctx = sws_getContext(
            f->width, f->height, static_cast<AVPixelFormat>(f->format),
            f->width, f->height, AV_PIX_FMT_RGBA,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        assert(ctx != nullptr);
        std::vector<uint8_t> rgba(static_cast<size_t>(f->width) * static_cast<size_t>(f->height) * 4u, 0xAAu);
        uint8_t *dstData[4] = {rgba.data(), nullptr, nullptr, nullptr};
        int dstLinesize[4] = {f->width * 4, 0, 0, 0};
        const int rows = sws_scale(ctx, f->data, f->linesize, 0, f->height, dstData, dstLinesize);
        sws_freeContext(ctx);
        assert(rows == f->height);
        for (size_t i = 3u; i < rgba.size(); i += 4u)
            rgba[i] = 0x80u;
        return rgba;
    }

    void runFfmpegIntegrationTests()
    {
        // Case 1：PS2X_MPEG_ZERO_COPY=0 时零启用、零 move_ref、原帧完好
        setEnvVar("PS2X_MPEG_ZERO_COPY", "0");
        setEnvVar("PS2X_MPEG_AB_VERIFY", "0");
        setEnvVar("PS2X_MPEG_POOL_CAPACITY", "4");
        ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
        ps2x::reloadFfmpegRuntimeConfig();
        assert(!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
        {
            ps2x::MpegZeroCopyPipeline disabledPool;
            assert(!disabledPool.enabled());
            AVFrame *f = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 0, 32);
            assert(!disabledPool.pushDecodedFrame(f, f->pts, f->pkt_dts));
            assert(f->data[0] != nullptr);
            av_frame_free(&f);
        }

        // Case 2：PS2X_MPEG_ZERO_COPY=1 固定 YUV420P（非 16 对齐 322x242 + 64B 对齐 stride）逐字节 A/B
        setEnvVar("PS2X_MPEG_ZERO_COPY", "1");
        setEnvVar("PS2X_MPEG_AB_VERIFY", "1");
        setEnvVar("PS2X_MPEG_POOL_CAPACITY", "4");
        ps2x::reloadFfmpegRuntimeConfig();
        assert(ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
        assert(ps2x::getFfmpegRuntimeConfig().mpegAbVerify);
        {
            ps2x::MpegZeroCopyPipeline pool;
            assert(pool.capacity() == 4u);

            AVFrame *f = makeSyntheticYuvFrame(322, 242, AV_PIX_FMT_YUV420P, 7, 64);
            const int capturedRepeat = f->repeat_pict;
            const std::vector<uint8_t> legacyRef = convertLegacyReference(f);
            assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
            // move_ref 后 f 已清空，验证预捕获的 capturedRepeat 与槽内帧一致。
            assert(f->data[0] == nullptr);
            assert(pool.peekFront() != nullptr && pool.peekFront()->repeat_pict == capturedRepeat);
            av_frame_free(&f);

            // 目标缓冲预填 0xCC 哨兵，验证无未初始化残留字节。
            std::vector<uint8_t> poolOut(322u * 242u * 4u, 0xCCu);
            assert(pool.convertFrontToRgba32(poolOut.data(), 322 * 4, 322, 242, 0x80u));
            const DiffStats st = compareRgba(poolOut, legacyRef, 322);
            std::cout << "[Case2:FixedYUV] size=322x242 maxDiff=" << st.maxChannelDiff
                      << " diffPixels=" << st.diffPixels
                      << " first=(" << st.firstX << "," << st.firstY << ",ch=" << st.firstCh << ")\n";
            assert(st.maxChannelDiff == 0u && st.diffPixels == 0u);
            pool.popFront();
            assert(pool.isEmpty());
        }

        // Case 3：多帧循环（24 帧穿过 4 槽）+ 尺寸/stride/格式(YUV420P<->YUVJ420P) 变化 + 池满溢出回退
        {
            ps2x::MpegZeroCopyPipeline pool(4u);
            struct OrderItem
            {
                bool inPool = false;
                int width = 0;
                int height = 0;
                int64_t pts = -1;
                int64_t dts = -1;
                std::vector<uint8_t> expected;
            };
            std::deque<OrderItem> order;
            std::deque<std::vector<uint8_t>> legacyFallbackQueue;

            for (uint32_t round = 0; round < 4u; ++round)
            {
                const int w = (round % 2u == 0u) ? 320 : 352;
                const int h = (round % 2u == 0u) ? 240 : 256;
                const int align = (round % 2u == 0u) ? 32 : 64;
                const AVPixelFormat fmt = (round < 2u) ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_YUVJ420P;

                for (uint32_t k = 0; k < 6u; ++k)
                {
                    const uint32_t id = round * 6u + k;
                    AVFrame *f = makeSyntheticYuvFrame(w, h, fmt, id, align);
                    const int64_t pts = f->pts;
                    const int64_t dts = f->pkt_dts;
                    std::vector<uint8_t> ref = convertLegacyReference(f);
                    if (pool.pushDecodedFrame(f, pts, dts))
                    {
                        order.push_back({true, w, h, pts, dts, std::move(ref)});
                    }
                    else
                    {
                        assert(f->data[0] != nullptr);
                        legacyFallbackQueue.push_back(convertLegacyReference(f));
                        order.push_back({false, w, h, pts, dts, std::move(ref)});
                    }
                    av_frame_free(&f);
                }

                int64_t lastPts = -1;
                std::vector<uint8_t> reusableScratch;
                while (!order.empty())
                {
                    OrderItem item = std::move(order.front());
                    order.pop_front();
                    assert(item.pts > lastPts);
                    lastPts = item.pts;

                    std::vector<uint8_t> actual;
                    if (item.inPool)
                    {
                        int64_t gotPts = -1;
                        int64_t gotDts = -1;
                        const AVFrame *front = pool.peekFront(&gotPts, &gotDts);
                        assert(front != nullptr && gotPts == item.pts && gotDts == item.dts);
                        reusableScratch.assign(
                            static_cast<size_t>(item.width) * static_cast<size_t>(item.height) * 4u, 0xCCu);
                        assert(pool.convertFrontToRgba32(
                            reusableScratch.data(), item.width * 4, item.width, item.height, 0x80u));
                        actual = reusableScratch;
                        pool.popFront();
                    }
                    else
                    {
                        actual = std::move(legacyFallbackQueue.front());
                        legacyFallbackQueue.pop_front();
                    }
                    const DiffStats st = compareRgba(actual, item.expected, item.width);
                    assert(st.maxChannelDiff == 0u && st.diffPixels == 0u);
                }
            }
            const auto s = pool.perfSample();
            assert(s.framesPushed == 16u && s.framesPopped == 16u && s.poolMissFull == 8u && s.swsRebuilds >= 3u);
            std::cout << "[Case3:RingCycle+FormatChange+Overflow] pushed=" << s.framesPushed
                      << " popped=" << s.framesPopped << " missFull=" << s.poolMissFull
                      << " swsRebuilds=" << s.swsRebuilds << "\n";
        }

        // Case 4：resetQueue 清理后重新推帧无残留
        {
            ps2x::MpegZeroCopyPipeline pool(4u);
            for (uint32_t i = 0; i < 3u; ++i)
            {
                AVFrame *f = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 100u + i, 32);
                assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
                av_frame_free(&f);
            }
            pool.resetQueue();
            assert(pool.isEmpty() && pool.peekFront() == nullptr);
            assert(pool.perfSample().framesReleasedOnReset == 3u);

            AVFrame *f = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 200u, 32);
            const auto ref = convertLegacyReference(f);
            assert(pool.pushDecodedFrame(f, f->pts, f->pkt_dts));
            av_frame_free(&f);
            std::vector<uint8_t> out(320u * 240u * 4u, 0xCCu);
            assert(pool.convertFrontToRgba32(out.data(), 320 * 4, 320, 240, 0x80u));
            assert(compareRgba(out, ref, 320).maxChannelDiff == 0u);
            pool.popFront();
            std::cout << "[Case4:ResetClean] releasedOnReset=" << pool.perfSample().framesReleasedOnReset << "\n";
        }

        // Case 5：故障注入（failPushAlloc / failSwsContext / failSwsScale / 缺 swscale DLL）精确回退不丢帧
        {
            ps2x::MpegZeroCopyPipeline pool(4u);
            // 5a) push 分配失败
            pool.setFaultInjectionForTesting({true, false, false});
            AVFrame *f1 = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 300u, 32);
            assert(!pool.pushDecodedFrame(f1, f1->pts, f1->pkt_dts));
            assert(f1->data[0] != nullptr);
            const auto refA = convertLegacyReference(f1);
            av_frame_free(&f1);
            assert(pool.perfSample().poolMissAlloc == 1u);

            // 5b) sws_getCachedContext 失败 -> peekFront 兜底并弹出
            pool.setFaultInjectionForTesting({false, true, false});
            AVFrame *f2 = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 300u, 32);
            assert(pool.pushDecodedFrame(f2, f2->pts, f2->pkt_dts));
            av_frame_free(&f2);
            std::vector<uint8_t> out(320u * 240u * 4u, 0xCCu);
            assert(!pool.convertFrontToRgba32(out.data(), 320 * 4, 320, 240, 0x80u));
            const auto fallbackB = convertLegacyReference(pool.peekFront());
            pool.popFront();
            assert(pool.isEmpty());
            assert(compareRgba(refA, fallbackB, 320).maxChannelDiff == 0u);

            // 5c) sws_scale 失败 -> peekFront 兜底并弹出
            pool.setFaultInjectionForTesting({false, false, true});
            AVFrame *f3 = makeSyntheticYuvFrame(320, 240, AV_PIX_FMT_YUV420P, 300u, 32);
            assert(pool.pushDecodedFrame(f3, f3->pts, f3->pkt_dts));
            av_frame_free(&f3);
            assert(!pool.convertFrontToRgba32(out.data(), 320 * 4, 320, 240, 0x80u));
            const auto fallbackC = convertLegacyReference(pool.peekFront());
            pool.popFront();
            assert(pool.isEmpty());
            assert(compareRgba(refA, fallbackC, 320).maxChannelDiff == 0u);

            // 5d) 缺 swscale DLL -> 自动降级，enabled() 变 false
            ps2x::FfmpegDllProbeResult missingSws{};
            missingSws.compiledWithFfmpeg = true;
            missingSws.avcodec = true;
            missingSws.avutil = true;
            missingSws.swscale = false;
            ps2x::setFfmpegRuntimeProbeOverrideForTesting(missingSws);
            assert(!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy);
            assert(!pool.enabled());
            ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
            std::cout << "[Case5:FaultAndMissingDllFallback] PASS\n";
        }

        std::cout << "[LAYER2:FfmpegIntegrationAB] PASS\n";
    }
#endif
} // namespace

int main()
{
    runOfflineLayerTests();

#if PS2X_MPEG_AB_OFFLINE_ONLY
    std::cout << "[INFO] Built with PS2X_MPEG_AB_OFFLINE_ONLY=1; Layer 2 FFmpeg integration skipped.\n";
#elif !PS2X_HAS_FFMPEG
    std::cout << "[INFO] Built with PS2X_HAS_FFMPEG=0; verifying zero-copy disabled by default.\n";
    ps2x::MpegZeroCopyPipeline pool;
    assert(!pool.enabled());
    std::cout << "[LAYER2:NoFfmpegDegrade] PASS\n";
#else
    runFfmpegIntegrationTests();
#endif

    std::cout << "[SKIP/TODO] sceMpegGetPictureRAW8 / RAW8xy remain TODO_NAMED in HEAD; excluded from verified scope.\n";
    return 0;
}

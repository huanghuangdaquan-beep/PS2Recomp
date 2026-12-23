生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现YUV帧池与RGBA转换缓存以减少内存拷贝
[Agent 状态] 配置MPEG零拷贝帧池与转换缓存
[Agent 状态] 修改解码Sink实现帧池化与消费点转换
[Agent 状态] 设置异常回退机制保持默认行为一致性
[Agent 状态] 编写test_mpeg_zero_copy_ab进行逐像素验证
[思考] 审阅您的代码以测试补丁
模型输出:
### 结论与现状裁决

#### 1. 现状核对（对照本次嵌入的 HEAD）
与首轮旧记录不同，**当前嵌入的 HEAD `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` 已经接入了初版 `m_zeroCopyPool` 与 `materializeZeroCopyFrame()`**，`av_frame_alloc()` 仅在 `ensureInitialized()` 与 `MpegZeroCopyPipeline` 构造时调用（不再每帧分配），`SwsContext* m_swsCtx` 也已缓存。

但逐行审计当前 HEAD `MPEG.cpp` 与 `ps2_mpeg_frame_pool.cpp`，定位到 **6 个必须收口的失败点/隐患**：

1. **`!PS2X_HAS_FFMPEG` 编译断链（阻断）**：`sceMpegGetPicture()` 无条件调用 `playback.decoder->materializeZeroCopyFrame(frame)`，但 `#else` 桩类 `MpegFfmpegDecoder` 缺少该方法。
2. **`repeat_pict` 在 `av_frame_move_ref` 后读取恒为 0（时序 bug）**：`receiveFrames()` 先调用 `pool->pushDecodedFrame(m_frame, pts90k, dts90k)`（内部执行 `av_frame_move_ref` 重置 `m_frame`），之后再读 `m_frame->repeat_pict`，导致 3:2 pulldown / 隔行场间隔丢失。
3. **`feed()` 失败路径破坏已入池帧（画面/丢帧 bug）**：`feedElementaryStream()` 在 `playback.decoder->feed(...)` 返回 `false` 时直接 `playback.decoder.reset()` 销毁 `m_zeroCopyPool`，但未处理 `playback.decodedFrames` 中仍标记 `fromZeroCopyPool=true` 的未消费帧，后续 `sceMpegGetPicture()` 会将它们全部渲染成 `0x80` 灰屏。
4. **消费点异常分支漏 `popFront()` + 每帧堆分配 RGBA + 未接 `PS2X_MPEG_AB_VERIFY` / `PS2X_MPEG_PERF_LOG`**：
   - `materializeZeroCopyFrame()` 在 `width <= 0 || height <= 0` 时直接返回 `false` 而未弹出池槽，造成队列与池 FIFO 错位；
   - `frame.rgba` 每次出队都在临时 `MpegDecodedFrame` 上重新堆分配并在函数返回时释放，未复用 scratch 缓冲；
   - `ps2_ffmpeg_config.h` 已定义 `mpegAbVerify` / `mpegPerfLog`，`MPEG.cpp` 尚未消费。
5. **`mpegDemuxBackpressured()` 未感知池满**：`kMaxDecodedPicturesAhead = 8`，而 `PS2X_MPEG_POOL_CAPACITY` 默认 `4`，开启零拷贝后稳态下后 4 帧必然溢出到旧 `convertFrame()` 路径。应在 `PS2X_MPEG_ZERO_COPY=1` 时以池满作为背压（`=0` 时保持 8 帧不变）。
6. **`ps2_mpeg_frame_pool.cpp` 边界加固**：`PS2X_MPEG_ZERO_COPY=0` 时构造函数仍预分配 `AVFrame` 壳体；`pushDecodedFrame()` 未拦截 `data[0] == nullptr` 的无效帧；`convertFrontToRgba32()` 未校验 `slot.occupied && f->data[0] != nullptr`；`popFront()` 未清零 `pts/dts` 与非 FFmpeg 分支的 `occupied`。

#### 2. 前情参考（`round11/code_q3`）裁决
- **废弃**：`q_01`–`q_04` 的 `MpegDecodeSink` + 双队列 `frameOrder` 大范围重构。当前 HEAD 已有更轻量的 `MpegDecodedFrame::fromZeroCopyPool` 单队列方案，只需做最小函数级收口。
- **复用并微调**：`ps2_ffmpeg_config.{h,cpp}` 零改动沿用（无需新增配置字段或环境变量）；`ps2_mpeg_frame_pool.h` 零改动沿用；`ps2_mpeg_frame_pool.cpp` 做 3 处最小边界补丁。
- **升级**：`test_mpeg_zero_copy_ab.cpp` 拆为“Layer 1 离线纯函数/状态机自检 + Layer 2 真机 FFmpeg 集成 A/B 自检”双层结构，配独立 `compile_mpeg_zero_copy_ab.bat`。
- **RAW8 边界**：`sceMpegGetPictureRAW8` / `sceMpegGetPictureRAW8xy` 在 HEAD 中保持 `TODO_NAMED` 原样，不声称支持。

---

### 最小函数级补丁

#### 文件 1：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`

##### 补丁 1A：`MpegFfmpegDecoder` 池管理、消费点复用 scratch 转换、A/B 校验与队列物化

**上锚点（原 HEAD 保留）：**
```cpp
                const bool ok = receiveFrames(frames);
                m_drained = true;
                return ok;
            }
```

**下锚点（原 HEAD 保留）：**
```cpp
        private:
            bool ensureInitialized()
            {
                if (m_initialized)
```

**替换中间全部内容（原 `reset()`、`ensureZeroCopyPool()`、`materializeZeroCopyFrame()`）为：**
```cpp
            void reset()
            {
                logPerfSummary("reset");
                // 解码上下文重置时，池内尚未消费的 AVFrame 引用也必须释放，避免跨序列残留。
                if (m_zeroCopyPool)
                {
                    m_zeroCopyPool->resetQueue();
                }
                if (m_swsCtx)
                {
                    sws_freeContext(m_swsCtx);
                    m_swsCtx = nullptr;
                }
                if (m_frame)
                {
                    av_frame_free(&m_frame);
                }
                if (m_packet)
                {
                    av_packet_free(&m_packet);
                }
                if (m_codecCtx)
                {
                    avcodec_free_context(&m_codecCtx);
                }
                if (m_parser)
                {
                    av_parser_close(m_parser);
                    m_parser = nullptr;
                }

                m_abVerifyScratch.clear();
                m_swsWidth = 0;
                m_swsHeight = 0;
                m_swsFormat = AV_PIX_FMT_NONE;
                m_initialized = false;
                m_drained = false;
            }

            ps2x::MpegZeroCopyPipeline *ensureZeroCopyPool()
            {
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();
                // 默认 PS2X_MPEG_ZERO_COPY=0 时绝不创建帧池，保持与旧路径调用序列等价。
                if (!cfg.mpegZeroCopy || !cfg.dllProbe.hasCoreVideo())
                {
                    return nullptr;
                }
                if (!m_zeroCopyPool)
                {
                    m_zeroCopyPool = std::make_unique<ps2x::MpegZeroCopyPipeline>(cfg.mpegPoolCapacity);
                }
                return m_zeroCopyPool.get();
            }

            bool isZeroCopyPoolFull() const noexcept
            {
                return m_zeroCopyPool && m_zeroCopyPool->enabled() && m_zeroCopyPool->isFull();
            }

            void logPerfSummary(const char *reason) const
            {
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();
                if (!cfg.mpegPerfLog || !m_zeroCopyPool)
                {
                    return;
                }
                const ps2x::MpegPerfSample s = m_zeroCopyPool->perfSample();
                std::cerr << "[MPEG:ZeroCopyPerf:" << (reason ? reason : "periodic") << "]"
                          << " pushed=" << s.framesPushed
                          << " popped=" << s.framesPopped
                          << " resetReleased=" << s.framesReleasedOnReset
                          << " missFull=" << s.poolMissFull
                          << " missAlloc=" << s.poolMissAlloc
                          << " convertedRgba=" << s.framesConvertedRgba
                          << " swsRebuilds=" << s.swsRebuilds
                          << " fallback=" << s.fallbackCount
                          << " totalConvertUs=" << s.totalConvertUs
                          << std::endl;
            }

            // 消费点转换：仅零拷贝描述符需要。支持复用外部 scratch 缓冲避免每帧堆分配；
            // 任何异常均回退到本 decoder 缓存的 m_swsCtx，并保证无条件弹出池槽维持 FIFO 对齐。
            bool materializeZeroCopyFrame(MpegDecodedFrame &frame, std::vector<uint8_t> *reusableScratch = nullptr)
            {
                if (!frame.fromZeroCopyPool)
                {
                    return true;
                }

                frame.fromZeroCopyPool = false;
                const int width = frame.width;
                const int height = frame.height;
                if (width <= 0 || height <= 0)
                {
                    // 即使元数据异常也必须弹出对应池槽，防止后续帧 FIFO 错位。
                    if (m_zeroCopyPool)
                    {
                        m_zeroCopyPool->popFront();
                    }
                    frame.rgba.clear();
                    return false;
                }

                const size_t requiredBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
                if (reusableScratch != nullptr)
                {
                    // 接管可复用缓冲容量，写回 guest 后再归还，实现稳态 0 次 RGBA 堆分配。
                    std::swap(frame.rgba, *reusableScratch);
                }
                frame.rgba.resize(requiredBytes);

                bool converted = false;
                if (m_zeroCopyPool && m_zeroCopyPool->enabled())
                {
                    converted = m_zeroCopyPool->convertFrontToRgba32(
                        frame.rgba.data(), width * 4, width, height, 0x80u);
                }

                const AVFrame *source = m_zeroCopyPool ? m_zeroCopyPool->peekFront() : nullptr;
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();

                // 开启 PS2X_MPEG_AB_VERIFY=1 时，与本 decoder 的旧 sws_scale 路径做逐像素比对。
                if (converted && cfg.mpegAbVerify && source != nullptr &&
                    source->width == width && source->height == height)
                {
                    m_abVerifyScratch.resize(requiredBytes);
                    if (convertAvFrameWithLocalSws(source, width, height, m_abVerifyScratch.data()))
                    {
                        uint32_t maxDiff = 0u;
                        uint64_t diffPixels = 0u;
                        int firstX = -1;
                        int firstY = -1;
                        int firstCh = -1;
                        for (size_t i = 0; i + 3u < requiredBytes; i += 4u)
                        {
                            bool pxDiff = false;
                            for (int c = 0; c < 4; ++c)
                            {
                                const uint32_t a = frame.rgba[i + static_cast<size_t>(c)];
                                const uint32_t b = m_abVerifyScratch[i + static_cast<size_t>(c)];
                                const uint32_t d = a > b ? (a - b) : (b - a);
                                if (d > 0u)
                                {
                                    pxDiff = true;
                                    if (d > maxDiff)
                                        maxDiff = d;
                                    if (firstX < 0)
                                    {
                                        const size_t p = i / 4u;
                                        firstX = static_cast<int>(p % static_cast<size_t>(width));
                                        firstY = static_cast<int>(p / static_cast<size_t>(width));
                                        firstCh = c;
                                    }
                                }
                            }
                            if (pxDiff)
                                ++diffPixels;
                        }
                        if (diffPixels > 0u)
                        {
                            static uint32_t s_abMismatchLogCount = 0u;
                            if (s_abMismatchLogCount < 16u)
                            {
                                std::cerr << "[MPEG:AB_MISMATCH] size=" << width << "x" << height
                                          << " maxDiff=" << maxDiff
                                          << " diffPixels=" << diffPixels
                                          << " first=(" << firstX << "," << firstY << ",ch=" << firstCh << ")"
                                          << std::endl;
                                ++s_abMismatchLogCount;
                            }
                        }
                    }
                }

                // 池内 sws_scale 失败时，直接拿队首 AVFrame 走本 decoder 缓存的 m_swsCtx 兜底。
                if (!converted && source != nullptr &&
                    source->width == width && source->height == height)
                {
                    converted = convertAvFrameWithLocalSws(source, width, height, frame.rgba.data());
                }

                if (m_zeroCopyPool)
                {
                    m_zeroCopyPool->popFront();
                    const uint64_t popped = m_zeroCopyPool->perfSample().framesPopped;
                    if (cfg.mpegPerfLog && popped > 0u && (popped % 120u) == 0u)
                    {
                        logPerfSummary("periodic");
                    }
                }

                if (!converted)
                {
                    static uint32_t s_consumerConvertFailCount = 0u;
                    if (s_consumerConvertFailCount < 32u)
                    {
                        std::cerr << "[MPEG] zero-copy consumer conversion failed; emitted blank frame."
                                  << std::endl;
                        ++s_consumerConvertFailCount;
                    }
                    std::fill(frame.rgba.begin(), frame.rgba.end(), 0u);
                    for (int y = 0; y < height; ++y)
                    {
                        uint8_t *row = frame.rgba.data() + static_cast<size_t>(y) * width * 4u;
                        for (int x = 0; x < width; ++x)
                        {
                            row[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
                return converted;
            }

            // 解码器异常退出/重置前调用：将队列中尚未消费的零拷贝帧按 FIFO 提前物化到各自 rgba，
            // 防止销毁 m_zeroCopyPool 后残留帧丢失像素或退化成 0x80 灰屏。
            void materializePendingZeroCopyFrames(std::deque<MpegDecodedFrame> &frames)
            {
                for (MpegDecodedFrame &pending : frames)
                {
                    if (pending.fromZeroCopyPool)
                    {
                        materializeZeroCopyFrame(pending, nullptr);
                    }
                }
            }
```

---

##### 补丁 1B：`MpegFfmpegDecoder::receiveFrames()` 修复 `repeat_pict` 预捕获 + 抽离 `convertAvFrameWithLocalSws`

**上锚点（原 HEAD 保留）：**
```cpp
                    return true;
                }

                return receiveFrames(frames);
            }
```

**下锚点（原 HEAD 保留）：**
```cpp
            bool convertFrame(std::deque<MpegDecodedFrame> &frames)
            {
                const int width = m_frame->width;
```

**替换中间全部内容（原 `receiveFrames()`）为：**
```cpp
            bool convertAvFrameWithLocalSws(const AVFrame *source, int width, int height, uint8_t *dstRgba)
            {
                if (!source || !dstRgba || width <= 0 || height <= 0)
                {
                    return false;
                }
                const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(source->format);
                if (srcFormat == AV_PIX_FMT_NONE)
                {
                    return false;
                }
                if (!m_swsCtx || m_swsWidth != width || m_swsHeight != height || m_swsFormat != srcFormat)
                {
                    if (m_swsCtx)
                    {
                        sws_freeContext(m_swsCtx);
                        m_swsCtx = nullptr;
                    }
                    m_swsCtx = sws_getContext(
                        width, height, srcFormat,
                        width, height, AV_PIX_FMT_RGBA,
                        SWS_BILINEAR, nullptr, nullptr, nullptr);
                    if (!m_swsCtx)
                    {
                        return false;
                    }
                    m_swsWidth = width;
                    m_swsHeight = height;
                    m_swsFormat = srcFormat;
                }

                uint8_t *dstData[4] = {dstRgba, nullptr, nullptr, nullptr};
                int dstLinesize[4] = {width * 4, 0, 0, 0};
                const int rows = sws_scale(
                    m_swsCtx, source->data, source->linesize, 0, height,
                    dstData, dstLinesize);
                if (rows != height)
                {
                    return false;
                }
                for (int y = 0; y < height; ++y)
                {
                    uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
                    for (int x = 0; x < width; ++x)
                    {
                        row[x * 4u + 3u] = 0x80u;
                    }
                }
                return true;
            }

            bool receiveFrames(std::deque<MpegDecodedFrame> &frames)
            {
                while (true)
                {
                    const int ret = avcodec_receive_frame(m_codecCtx, m_frame);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                    {
                        return true;
                    }
                    if (ret < 0)
                    {
                        static uint32_t s_receiveErrorLogCount = 0u;
                        if (s_receiveErrorLogCount < 32u)
                        {
                            std::cerr << "[MPEG] decoder receive failed, dropping: "
                                      << ffmpegErrorString(ret) << std::endl;
                            ++s_receiveErrorLogCount;
                        }
                        return true;
                    }

                    const int width = m_frame->width;
                    const int height = m_frame->height;
                    // 必须在 pushDecodedFrame(av_frame_move_ref) 之前捕获 repeat_pict，
                    // 否则 move_ref 会重置 m_frame 导致 repeat_pict 恒读为 0。
                    const int repeatPict = std::max(0, m_frame->repeat_pict);
                    const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
                    const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                               ? m_frame->best_effort_timestamp
                                               : -1;
                    const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE
                                               ? m_frame->pkt_dts
                                               : -1;

                    ps2x::MpegZeroCopyPipeline *pool = ensureZeroCopyPool();
                    const bool zeroCopyEligible =
                        pool != nullptr &&
                        width > 0 && height > 0 &&
                        (srcFormat == AV_PIX_FMT_YUV420P || srcFormat == AV_PIX_FMT_YUVJ420P);

                    // 入池成功时 AVBufferRef 已转移；入池失败（满/分配失败/格式不支持）时
                    // m_frame 仍有效，立即走旧 RGBA 转换路径，不丢帧、不打乱帧序。
                    if (zeroCopyEligible && pool->pushDecodedFrame(m_frame, pts90k, dts90k))
                    {
                        MpegDecodedFrame meta;
                        meta.width = width;
                        meta.height = height;
                        meta.repeatPict = repeatPict;
                        meta.pts90k = pts90k;
                        meta.fromZeroCopyPool = true;
                        frames.push_back(std::move(meta));
                        av_frame_unref(m_frame);
                        continue;
                    }

                    if (!convertFrame(frames))
                    {
                        av_frame_unref(m_frame);
                        return false;
                    }
                    av_frame_unref(m_frame);
                }
            }
```

---

##### 补丁 1C：`MpegFfmpegDecoder` 成员变量新增 `m_abVerifyScratch` + 修复 `#else` 无 FFmpeg 桩类编译断链

**上锚点（原 HEAD 保留）：**
```cpp
            int m_swsWidth = 0;
            int m_swsHeight = 0;
            AVPixelFormat m_swsFormat = AV_PIX_FMT_NONE;
            std::unique_ptr<ps2x::MpegZeroCopyPipeline> m_zeroCopyPool;
```

**下锚点（原 HEAD 保留）：**
```cpp
        struct MpegRegisteredCallback
        {
            uint32_t type = 0u;
```

**替换中间全部内容（含 `#else` 分支）为：**
```cpp
            std::vector<uint8_t> m_abVerifyScratch;
            bool m_initialized = false;
            bool m_drained = false;
        };
#else
        // TODO
        class MpegFfmpegDecoder
        {
        public:
            bool feed(const uint8_t *, size_t, std::deque<MpegDecodedFrame> &, int64_t = -1, int64_t = -1)
            {
                static bool s_warnedNoFfmpeg = false;
                if (!s_warnedNoFfmpeg)
                {
                    std::cerr << "[MPEG] runtime built without FFmpeg; MPEG video decode is disabled." << std::endl;
                    s_warnedNoFfmpeg = true;
                }
                return false;
            }

            bool flush(std::deque<MpegDecodedFrame> &)
            {
                return true;
            }

            void reset() {}

            bool isZeroCopyPoolFull() const noexcept { return false; }

            bool materializeZeroCopyFrame(MpegDecodedFrame &frame, std::vector<uint8_t> * = nullptr)
            {
                frame.fromZeroCopyPool = false;
                return false;
            }

            void materializePendingZeroCopyFrames(std::deque<MpegDecodedFrame> &) {}

            void logPerfSummary(const char *) const {}
        };
#endif
```

---

##### 补丁 1D：`MpegPlaybackState` 增加零拷贝复用 scratch 缓冲

**上锚点（原 HEAD 保留）：**
```cpp
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
```

**下锚点（原 HEAD 保留）：**
```cpp
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
```

**在上下锚点之间插入 1 行：**
```cpp
            // 仅 PS2X_MPEG_ZERO_COPY=1 在消费点复用，默认关闭时保持空向量零分配。
            std::vector<uint8_t> zeroCopyRgbaScratch;
```

---

##### 补丁 1E：`feedElementaryStream()` 失败分支保护已入池的未消费帧

**上锚点（原 HEAD 保留）：**
```cpp
            if (!playback.decoder)
            {
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();
            }
```

**下锚点（原 HEAD 保留）：**
```cpp
            playback.videoSequenceSyncBuffer.clear();
            flushDecoderIfEnded(playback);
        }
```

**替换中间 `if (!playback.decoder->feed(...))` 块为：**
```cpp
            if (!playback.decoder->feed(data, size, playback.decodedFrames, pts90k, dts90k))
            {
                // 销毁 decoder 前先物化队列中残留的零拷贝帧，防止池被销毁后后续取帧变灰屏。
                playback.decoder->materializePendingZeroCopyFrames(playback.decodedFrames);
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }
```

---

##### 补丁 1F：`mpegDemuxBackpressured()` 在零拷贝启用时感知池满

**上锚点（原 HEAD 保留）：**
```cpp
            // still propagates naturally to sceCdStRead because the ring does not
            // advance while this is true.
            return !g_mpeg_stub_state.currentCdStreamEofSeen &&
```

**下锚点（原 HEAD 保留）：**
```cpp
        void recordCdStreamBytesDemuxedUnlocked(
            size_t consumed,
            std::vector<uint32_t> &completedMpegIds,
```

**替换 `mpegDemuxBackpressured` 的 return 语句至函数闭合为：**
```cpp
            if (g_mpeg_stub_state.currentCdStreamEofSeen)
            {
                return false;
            }
            // PS2X_MPEG_ZERO_COPY=0 时 isZeroCopyPoolFull() 恒为 false，与原 8 帧上限完全等价；
            // =1 时池满即背压，避免稳态帧溢出到旧 convertFrame 路径产生每帧堆分配。
            const bool poolFull = playback.decoder && playback.decoder->isZeroCopyPoolFull();
            return poolFull || playback.decodedFrames.size() >= kMaxDecodedPicturesAhead;
        }
```

---

##### 补丁 1G：`sceMpegGetPicture()` 复用 `zeroCopyRgbaScratch` 并在写回 RDRAM 后归还容量

**上锚点 1（原 HEAD 保留）：**
```cpp
        uint32_t frameCount = 0u;
        bool haveFrame = false;
        MpegDecodedFrame frame;
```

**下锚点 1（原 HEAD 保留）：**
```cpp
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
```

**在上下锚点 1 之间插入 1 行：**
```cpp
        bool usedZeroCopyScratch = false;
```

**上锚点 2（原 HEAD 保留）：**
```cpp
                frame = std::move(playback.decodedFrames.front());
                playback.decodedFrames.pop_front();
                if (frame.fromZeroCopyPool)
```

**下锚点 2（原 HEAD 保留）：**
```cpp
                playback.width = static_cast<uint32_t>(frame.width);
                playback.height = static_cast<uint32_t>(frame.height);
                width = playback.width;
```

**替换 `if (frame.fromZeroCopyPool) { ... }` 块为：**
```cpp
                if (frame.fromZeroCopyPool)
                {
                    if (playback.decoder)
                    {
                        playback.decoder->materializeZeroCopyFrame(frame, &playback.zeroCopyRgbaScratch);
                        usedZeroCopyScratch = true;
                    }
                    else if (frame.width > 0 && frame.height > 0)
                    {
                        frame.fromZeroCopyPool = false;
                        frame.rgba.assign(
                            static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4u,
                            0x80u);
                    }
                }
```

**上锚点 3（原 HEAD 保留）：**
```cpp
        if (haveFrame)
        {
            writeDecodedFrameToGuest(rdram, imageAddr, frame);
        }
```

**下锚点 3（原 HEAD 保留）：**
```cpp
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }

        setReturnS32(ctx, 0);
```

**在 `writeDecodedFrameToGuest(rdram, imageAddr, frame);` 后、`}` 前插入归还逻辑（仅 `usedZeroCopyScratch` 为真时执行，`=0` 路径零额外锁开销）：**
```cpp
            if (usedZeroCopyScratch)
            {
                std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
                // 使用 find 防止并发 sceMpegDelete 后重新插入僵尸项。
                if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
                    it != g_mpeg_stub_state.playbackByMpeg.end())
                {
                    if (it->second.zeroCopyRgbaScratch.capacity() < frame.rgba.capacity())
                    {
                        std::swap(it->second.zeroCopyRgbaScratch, frame.rgba);
                    }
                }
            }
```

---

#### 文件 2：`ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp`

##### 补丁 2A：构造函数在 `PS2X_MPEG_ZERO_COPY=0` 时不预分配 `AVFrame` 壳体

**上锚点（原 HEAD 保留）：**
```cpp
        const size_t configured = capacity != 0u ? capacity : getFfmpegRuntimeConfig().mpegPoolCapacity;
        const size_t clamped = std::clamp(configured, kMinRingCapacity, kMaxRingCapacity);
        m_ring.resize(clamped);
```

**下锚点（原 HEAD 保留）：**
```cpp
    }

    MpegZeroCopyPipeline::~MpegZeroCopyPipeline()
    {
```

**替换中间 `#if PS2X_HAS_FFMPEG ... #endif` 为：**
```cpp
#if PS2X_HAS_FFMPEG
        // 仅当开关开启且核心 DLL 就绪时预分配 AVFrame 壳体；
        // PS2X_MPEG_ZERO_COPY=0 时零分配（若运行期热开，pushDecodedFrame 会按需补齐）。
        const auto &cfg = getFfmpegRuntimeConfig();
        if (cfg.mpegZeroCopy && cfg.dllProbe.hasCoreVideo())
        {
            for (auto &slot : m_ring)
                slot.frame = av_frame_alloc();
        }
#endif
```

---

##### 补丁 2B：`pushDecodedFrame()` 拦截空帧/无效尺寸

**上锚点（原 HEAD 保留）：**
```cpp
#else
        if (!enabled() || decodedFrame == nullptr)
            return false;
        if (isFull())
```

**下锚点（原 HEAD 保留）：**
```cpp
        if (m_fault.failPushAlloc)
        {
            ++m_perf.poolMissAlloc;
```

**替换 `if (!enabled() || decodedFrame == nullptr)` 至 `if (isFull()) { ... }` 为：**
```cpp
        if (!enabled() || decodedFrame == nullptr ||
            decodedFrame->width <= 0 || decodedFrame->height <= 0 ||
            decodedFrame->data[0] == nullptr)
        {
            return false;
        }
        if (isFull())
        {
            ++m_perf.poolMissFull;
            ++m_perf.fallbackCount;
            return false;
        }
```

---

##### 补丁 2C：`convertFrontToRgba32()` 校验 `occupied && data[0]` + `popFront()` 清理元数据

**上锚点 1（原 HEAD 保留）：**
```cpp
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 ||
            dstStrideBytes < dstWidth * 4 || m_count == 0u)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
```

**下锚点 1（原 HEAD 保留）：**
```cpp
        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 与 MPEG 旧 convertFrame 的 SWS_BILINEAR 保持一致，保证逐像素 A/B。
        const int swsFlags = SWS_BILINEAR;
```

**替换中间 `if (f == nullptr ...)` 块为：**
```cpp
        if (!m_ring[m_head].occupied || f == nullptr || f->data[0] == nullptr ||
            f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE)
        {
            ++m_perf.fallbackCount;
            return false;
        }
```

**上锚点 2（原 HEAD 保留）：**
```cpp
    void MpegZeroCopyPipeline::popFront()
    {
        if (m_count == 0u || m_ring.empty())
            return;
```

**下锚点 2（原 HEAD 保留）：**
```cpp
        m_head = (m_head + 1u) % m_ring.size();
        --m_count;
        ++m_perf.framesPopped;
    }
```

**替换中间 `#if PS2X_HAS_FFMPEG ... #endif` 为：**
```cpp
        Slot &slot = m_ring[m_head];
#if PS2X_HAS_FFMPEG
        if (slot.frame != nullptr)
            av_frame_unref(slot.frame);
#endif
        slot.pts = 0;
        slot.dts = 0;
        slot.occupied = false;
```

---

### 独立双层 A/B 自检与编译脚本

- **Layer 1（离线纯函数/状态机层，`/DPS2X_MPEG_AB_OFFLINE_ONLY=1`）**：零 FFmpeg 依赖，可在无 FFmpeg 环境独立编译运行，验证 RGBA 逐像素比对器（最大差、差像素数、首差坐标）、可注入失败的环形槽状态机（池满/分配失败/转换失败回退、PTS/DTS FIFO、`repeat_pict` 预捕获、reset 清理、串帧/哨兵字节越界检查）。
- **Layer 2（真机 FFmpeg 集成层，`/DPS2X_HAS_FFMPEG=1`）**：链接 `ps2_runtime.lib` 与 FFmpeg 5 库，对真实 `ps2x::MpegZeroCopyPipeline` 运行全部 A/B、格式变化（`YUV420P` / `YUVJ420P` / 非 YUV 拒绝回退）、尺寸/stride 变化、池满溢出、`failPushAlloc`/`failSwsContext`/`failSwsScale`/缺 DLL 注入以及 `PS2X_MPEG_ZERO_COPY=0` vs `=1` 对照。

=== FILE: dx11_work/03_impl/smoke/test_mpeg_zero_copy_ab.cpp ===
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
=== END FILE ===

=== FILE: dx11_work/03_impl/smoke/compile_mpeg_zero_copy_ab.bat ===
@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

set ROOT=C:\Users\nb\Desktop\ps2recomp
set INC=%ROOT%\ps2xRuntime\include
set RT_LIB=%ROOT%\dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib
set FFMPEG_ROOT=%ROOT%\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external
set FFMPEG_INC=%FFMPEG_ROOT%\include
set FFMPEG_BIN=%FFMPEG_ROOT%\bin
set SMOKE=%ROOT%\dx11_work\03_impl\smoke

set MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207
set SDK=C:\Program Files (x86)\Windows Kits\10\Lib\10.0.22621.0
set LIB=%MSVC%\lib\x64;%MSVC%\lib\onecore\x64;%SDK%\um\x64;%SDK%\ucrt\x64

echo [1/2] Building Layer 1 offline test (no FFmpeg dependency)...
cl /nologo /std:c++20 /EHsc /MD /utf-8 /DPS2X_MPEG_AB_OFFLINE_ONLY=1 ^
   /Fe:"%SMOKE%\test_mpeg_zero_copy_ab_offline.exe" ^
   /Fo:"%SMOKE%\test_mpeg_zero_copy_ab_offline.obj" ^
   "%SMOKE%\test_mpeg_zero_copy_ab.cpp"
if errorlevel 1 exit /b %errorlevel%

echo [2/2] Building Layer 2 FFmpeg integration A/B test...
cl /nologo /std:c++20 /EHsc /MD /utf-8 /DPS2X_HAS_FFMPEG=1 ^
   /I "%INC%" /I "%FFMPEG_INC%" ^
   /Fe:"%SMOKE%\test_mpeg_zero_copy_ab.exe" ^
   /Fo:"%SMOKE%\test_mpeg_zero_copy_ab.obj" ^
   "%SMOKE%\test_mpeg_zero_copy_ab.cpp" ^
   "%RT_LIB%" ^
   "%FFMPEG_BIN%\avcodec.lib" "%FFMPEG_BIN%\avformat.lib" "%FFMPEG_BIN%\avutil.lib" ^
   "%FFMPEG_BIN%\swscale.lib" "%FFMPEG_BIN%\swresample.lib"
endlocal
=== END FILE ===

---

### 本机验证命令（未在本环境执行，需在目标 Windows 机上实跑）

```powershell
# 1. 重新编译 ps2xRuntime（含上述 MPEG.cpp 与 ps2_mpeg_frame_pool.cpp 补丁）
cmake --build dx11_work\baseline_build --config Release --target ps2_runtime

# 2. 编译两层自检（离线层 + 真机 FFmpeg 层）
cmd /c dx11_work\03_impl\smoke\compile_mpeg_zero_copy_ab.bat

# 3. 运行离线纯函数层
.\dx11_work\03_impl\smoke\test_mpeg_zero_copy_ab_offline.exe

# 4. 运行真机 FFmpeg 集成层（把 FFmpeg DLL 目录临时加入 PATH，避免污染系统环境）
$env:PATH = "C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ThirdParty\ffmpeg-prefix\src\ffmpeg_external\bin;$env:PATH"
.\dx11_work\03_impl\smoke\test_mpeg_zero_copy_ab.exe
```

通过判据：离线层输出 `[LAYER1:OfflinePureBufferAndStateMachine] PASS`；真机层输出 `[Case2:FixedYUV] ... maxDiff=0 diffPixels=0`、`[Case3:RingCycle+FormatChange+Overflow]`、`[Case4:ResetClean]`、`[Case5:FaultAndMissingDllFallback] PASS`、`[LAYER2:FfmpegIntegrationAB] PASS` 以及 `[SKIP/TODO] sceMpegGetPictureRAW8 / RAW8xy ...`。
WebChannel 会话已建立并关闭 (SID=w90Jb2...YqDg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_fc0875a08c22621a requestId=r_23357c21b832bfa8 responseId=rc_6f80b1e2e048cde8
生成遥测: 出 14.0K tok · 解码 150.4 t/s (峰值 380) · 端到端 74.1 t/s · 首字 85.5s · 总 188.8s

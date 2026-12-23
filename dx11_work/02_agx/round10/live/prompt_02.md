# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q2 · FFmpeg 剩余：MPEG 零拷贝池最小子集 + 音频 resample 混音点 + 缺 DLL 实机降级验证

## 现状（round9 落地报告 §14）

权威版 `ps2_ffmpeg_config.h/.cpp` 已覆盖 HEAD（分库探针 avcodec/avformat/avutil/swscale/swresample + `PS2X_FFMPEG_FORCE_MISSING_DLL` 注入 + `setFfmpegRuntimeProbeOverrideForTesting`）；capture hook 三后端已接（CPU/DX11/GLHW `GsCaptureHookScope` 外层作用域）；音频轨挂钩 `ps2_audio_stream.cpp` Spu2AudioOutput::submit 喂 `onAudioPcmS16`；离线降级自检 `test_ffmpeg_degrade_offline.cpp` 在树。

**未落地**：
- MPEG 零拷贝池未接线：`ps2_mpeg_frame_pool.{h,cpp}` 脚手架在树但 `MPEG.cpp` 未引用，`convertFrame` 每帧 rgba vector resize。
- 音频 swresample 混音点声道布局/帧计数待真机对照。
- 缺 DLL 真机降级对照未做（`CopyFfmpegDlls.cmake` 保留 HEAD 版，权威版变量名不兼容 POST_BUILD 拷贝）。

参考：round9 `code_q4`（MPEG/audio hook/config/降级测试）、round8 `code_q5`、round7 `code_q1`（pool/resampler/config 初版）。

## 交付要求（先结论后完整代码；新路径默认 0；保留旧路径/手写混音回退）

### ① MPEG.cpp 取画/写回点零拷贝帧池最小可编译/可回退子集

- 精确定位 HEAD `MPEG.cpp` 取画/写回点（函数名+行号）；给完整函数体替换片段。
- 接入 `ps2_mpeg_frame_pool`：帧获取/回收/帧序（按解码顺序与显示顺序口径）/清池/异常路径；申请失败或帧池不可用时**回退旧路径**（每帧 rgba vector 现有逻辑），不丢帧不越界。
- 默认 0 开关 `PS2X_MPEG_ZERO_COPY`（env 名+配置字段+默认值+读取落点齐全）；说明帧池容量、复用口径与内存上限（12GB UMA 口径）。

### ② 音频混音/输出点挂 swresample 完整补丁

- 挂接点：`ps2_audio_stream.cpp` Spu2AudioOutput::submit / `onAudioPcmS16` 现有混音与输出点；给完整函数体。
- 参数：源/目标采样率、声道布局、样本格式（S16/FLT 口径）、frame 计数与缓冲；重采样前/后混音顺序；手写混音回退路径。
- AB 对照开关 `PS2X_AUDIO_SWR_AB_VERIFY`（默认 0）：开启时对 swresample 路径与手写路径输出做样本级/容差对照并记录偏差；偏差超阈值回退手写。
- 默认 0 开关 `PS2X_AUDIO_SWR_RESAMPLE`；不改变默认音频输出口径。

### ③ 缺 DLL 实机降级验证方案（不改/不删真实 DLL）

- 用 env 隔离指向空目录：`PS2X_FFMPEG_DIR`、`PS2X_FFMPEG_DISABLE`、PATH 隔离；给 `ps2_ffmpeg_config` 改造补丁（探针路径解析、强制缺失判定、开关自动关闭与日志口径）。
- 预期：任一库缺失时对应功能开关自动关闭、日志标明缺失库名、不弹加载失败、回退 CPU/无 FFmpeg 路径；离线自检如何在空目录隔离下复现；真机验证步骤与断言。
- 说明 `CopyFfmpegDlls.cmake` 与权威版变量名不兼容问题的最小处置（不破坏 HEAD POST_BUILD 拷贝）。

### ④ capture/recorder 现状复核

- 现有三后端 capture hook 与 recorder submit 时机、截图参数是否需要补：给出结论（需要/不需要）；如需要，给最小补丁（submit 帧边界、pts/帧序、截图尺寸/格式）；不需要则说明现有口径为何足够。

## 嵌入源码（核对用，禁止照抄旧 ABI）


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp -----
#include "Common.h"
#include "MPEG.h"
#include "runtime/ee_scheduler.h"

#if !defined(PS2X_HAS_FFMPEG)
#define PS2X_HAS_FFMPEG 1
#endif

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libswscale/swscale.h>
}
#endif

#include <deque>
#include <memory>

#include "Syscalls/Helpers/State.h"

namespace ps2_stubs
{
    namespace
    {
        struct MpegDecodedFrame
        {
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
            std::vector<uint8_t> rgba;
        };

#if PS2X_HAS_FFMPEG
        std::string ffmpegErrorString(int err)
        {
            std::array<char, AV_ERROR_MAX_STRING_SIZE> buffer{};
            if (av_strerror(err, buffer.data(), buffer.size()) < 0)
            {
                return "unknown FFmpeg error";
            }
            return std::string(buffer.data());
        }

        void configureFfmpegLogLevel()
        {
            static std::once_flag s_once;
            std::call_once(s_once, []
                           {
#if AGRESSIVE_LOGS
                               av_log_set_level(AV_LOG_WARNING);
#else
                               av_log_set_level(AV_LOG_ERROR);
#endif
                           });
        }

        class MpegFfmpegDecoder
        {
        public:
            MpegFfmpegDecoder() = default;

            ~MpegFfmpegDecoder()
            {
                reset();
            }

            MpegFfmpegDecoder(const MpegFfmpegDecoder &) = delete;
            MpegFfmpegDecoder &operator=(const MpegFfmpegDecoder &) = delete;

            bool feed(const uint8_t *data, size_t size, std::deque<MpegDecodedFrame> &frames, int64_t pts90k = -1, int64_t dts90k = -1)
            {
                if (!data || size == 0)
                {
                    return true;
                }

                if (!ensureInitialized())
                {
                    return false;
                }

                static uint32_t s_feedLogCount = 0u;
                const bool shouldLog = (s_feedLogCount < 32u);
                if (shouldLog)
                    ++s_feedLogCount;

                size_t totalParsed = 0u;
                size_t totalPacketsSent = 0u;
                size_t framesBefore = frames.size();

                const uint8_t *cursor = data;
                size_t remaining = size;
                int64_t parserPts = pts90k >= 0 ? pts90k : AV_NOPTS_VALUE;
                int64_t parserDts = dts90k >= 0 ? dts90k : AV_NOPTS_VALUE;
                while (remaining > 0)
                {
                    uint8_t *packetData = nullptr;
                    int packetSize = 0;
                    const int chunk = static_cast<int>(std::min<size_t>(
                        remaining, static_cast<size_t>(std::numeric_limits<int>::max())));
                    const int used = av_parser_parse2(
                        m_parser,
                        m_codecCtx,
                        &packetData,
                        &packetSize,
                        cursor,
                        chunk,
                        parserPts,
                        parserDts,
                        0);
                    if (used < 0)
                    {
                        std::cerr << "[MPEG] parser failed: " << ffmpegErrorString(used) << std::endl;
                        return false;
                    }
                    if (used == 0 && packetSize == 0)
                    {
                        break;
                    }

                    totalParsed += static_cast<size_t>(used);
                    cursor += used;
                    remaining -= static_cast<size_t>(used);

                    if (used > 0)
                    {
                        parserPts = AV_NOPTS_VALUE;
                        parserDts = AV_NOPTS_VALUE;
                    }

                    if (packetSize > 0)
                    {
                        ++totalPacketsSent;
                        if (!sendPacket(packetData, static_cast<size_t>(packetSize), frames, m_parser->pts, m_parser->dts))
                        {
                            return false;
                        }
                    }
                }

                if (shouldLog)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:feed] inSize=" << size
                                  << " parsed=" << totalParsed
                                  << " packets=" << totalPacketsSent
                                  << " newFrames=" << (frames.size() - framesBefore)
                                  << " totalFrames=" << frames.size()
                                  << std::endl;
                    });
                }

                return true;
            }

            bool flush(std::deque<MpegDecodedFrame> &frames)
            {
                if (!m_initialized || m_drained)
                {
                    return true;
                }

                if (m_parser)
                {
                    uint8_t *packetData = nullptr;
                    int packetSize = 0;
                    const int used = av_parser_parse2(
                        m_parser,
                        m_codecCtx,
                        &packetData,
                        &packetSize,
                        nullptr,
                        0,
                        AV_NOPTS_VALUE,
                        AV_NOPTS_VALUE,
                        0);
                    (void)used;
                    if (packetSize > 0 && !sendPacket(packetData, static_cast<size_t>(packetSize), frames, m_parser->pts, m_parser->dts))
                    {
                        return false;
                    }
                }

                const int sendRet = avcodec_send_packet(m_codecCtx, nullptr);
                if (sendRet < 0 && sendRet != AVERROR_EOF)
                {
                    std::cerr << "[MPEG] decoder flush failed: " << ffmpegErrorString(sendRet) << std::endl;
                    return false;
                }

                const bool ok = receiveFrames(frames);
                m_drained = true;
                return ok;
            }

            void reset()
            {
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

                m_swsWidth = 0;
                m_swsHeight = 0;
                m_swsFormat = AV_PIX_FMT_NONE;
                m_initialized = false;
                m_drained = false;
            }

        private:
            bool ensureInitialized()
            {
                if (m_initialized)
                {
                    return true;
                }

                configureFfmpegLogLevel();

                const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
                if (!codec)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-2 decoder not found." << std::endl;
                    return false;
                }

                m_parser = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
                if (!m_parser)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-video parser not found." << std::endl;
                    return false;
                }

                m_codecCtx = avcodec_alloc_context3(codec);
                m_frame = av_frame_alloc();
                m_packet = av_packet_alloc();
                if (!m_codecCtx || !m_frame || !m_packet)
                {
                    std::cerr << "[MPEG] failed to allocate FFmpeg decoder state." << std::endl;
                    reset();
                    return false;
                }

                m_codecCtx->thread_count = 1;
                m_codecCtx->pkt_timebase = AVRational{1, 90000};
                // feedElementaryStream() does not create the decoder until a valid
                // MPEG sequence header has been found.  Dropping non-key pictures
                // here therefore throws away real presentation frames and makes
                // movies finish early once the EE is fast enough to drain them.
                m_codecCtx->skip_frame = AVDISCARD_DEFAULT;
                m_codecCtx->err_recognition = 0;
                const int ret = avcodec_open2(m_codecCtx, codec, nullptr);
                if (ret < 0)
                {
                    std::cerr << "[MPEG] failed to open MPEG decoder: " << ffmpegErrorString(ret) << std::endl;
                    reset();
                    return false;
                }

                m_initialized = true;
                m_drained = false;
                return true;
            }

            bool sendPacket(const uint8_t *data,
                            size_t size,
                            std::deque<MpegDecodedFrame> &frames,
                            int64_t pts = AV_NOPTS_VALUE,
                            int64_t dts = AV_NOPTS_VALUE)
            {
                if (!data || size == 0)
                {
                    return true;
                }

                av_packet_unref(m_packet);
                const int allocRet = av_new_packet(m_packet, static_cast<int>(size));
                if (allocRet < 0)
                {
                    std::cerr << "[MPEG] failed to allocate packet: " << ffmpegErrorString(allocRet) << std::endl;
                    return false;
                }
                std::memcpy(m_packet->data, data, size);
                m_packet->pts = pts;
                m_packet->dts = dts;

                int ret = avcodec_send_packet(m_codecCtx, m_packet);
                if (ret == AVERROR(EAGAIN))
                {
                    if (!receiveFrames(frames))
                    {
                        av_packet_unref(m_packet);
                        return false;
                    }
                    ret = avcodec_send_packet(m_codecCtx, m_packet);
                }
                av_packet_unref(m_packet);
                if (ret < 0 && ret != AVERROR(EAGAIN))
                {
                    static uint32_t s_rejectedPacketLogCount = 0u;
                    if (s_rejectedPacketLogCount < 32u)
                    {
                        std::cerr << "[MPEG] decoder rejected packet, dropping: "
                                  << ffmpegErrorString(ret) << std::endl;
                        ++s_rejectedPacketLogCount;
                    }
                    return true;
                }

                return receiveFrames(frames);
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

                    if (!convertFrame(frames))
                    {
                        av_frame_unref(m_frame);
                        return false;
                    }
                    av_frame_unref(m_frame);
                }
            }

            bool convertFrame(std::deque<MpegDecodedFrame> &frames)
            {
                const int width = m_frame->width;
                const int height = m_frame->height;
                const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
                if (width <= 0 || height <= 0 || srcFormat == AV_PIX_FMT_NONE)
                {
                    return false;
                }

                if (!m_swsCtx ||
                    m_swsWidth != width ||
                    m_swsHeight != height ||
                    m_swsFormat != srcFormat)
                {
                    if (m_swsCtx)
                    {
                        sws_freeContext(m_swsCtx);
                        m_swsCtx = nullptr;
                    }
                    m_swsCtx = sws_getContext(
                        width,
                        height,
                        srcFormat,
                        width,
                        height,
                        AV_PIX_FMT_RGBA,
                        SWS_BILINEAR,
                        nullptr,
                        nullptr,
                        nullptr);
                    if (!m_swsCtx)
                    {
                        std::cerr << "[MPEG] failed to create FFmpeg scaler." << std::endl;
                        return false;
                    }
                    m_swsWidth = width;
                    m_swsHeight = height;
                    m_swsFormat = srcFormat;
                }

                MpegDecodedFrame decoded;
                decoded.width = width;
                decoded.height = height;
                decoded.repeatPict = std::max(0, m_frame->repeat_pict);
                decoded.pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                     ? m_frame->best_effort_timestamp
                                     : -1;
                decoded.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

                uint8_t *dstData[4] = {decoded.rgba.data(), nullptr, nullptr, nullptr};
                int dstLinesize[4] = {width * 4, 0, 0, 0};
                const int scaledRows = sws_scale(
                    m_swsCtx,
                    m_frame->data,
                    m_frame->linesize,
                    0,
                    height,
                    dstData,
                    dstLinesize);
                if (scaledRows <= 0)
                {
                    std::cerr << "[MPEG] FFmpeg scaler produced no rows." << std::endl;
                    return false;
                }

                frames.push_back(std::move(decoded));
                return true;
            }

            AVCodecParserContext *m_parser = nullptr;
            AVCodecContext *m_codecCtx = nullptr;
            AVFrame *m_frame = nullptr;
            AVPacket *m_packet = nullptr;
            SwsContext *m_swsCtx = nullptr;
            int m_swsWidth = 0;
            int m_swsHeight = 0;
            AVPixelFormat m_swsFormat = AV_PIX_FMT_NONE;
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
        };
#endif

        struct MpegRegisteredCallback
        {
            uint32_t type = 0u;
            uint32_t streamId = 0u;
            uint32_t func = 0u;
            uint32_t data = 0u;
            uint32_t handle = 0u;
            bool stream = false;
        };

        constexpr uint64_t kPictureClockOne = 1ull << 32u;
        // NTSC-style fields at ~59.94 Hz to keep MPEG timing yet (29.97 fps).
        constexpr uint64_t kDefaultPictureIntervalQ32 = 2ull * kPictureClockOne;
        constexpr size_t kMpegTimingScanLimit = 4096u;
        constexpr size_t kMaxDecodedPicturesAhead = 8u;

        struct MpegPlaybackState
        {
            uint32_t picturesServed = 0u;
            uint32_t width = 320u;
            uint32_t height = 240u;
            uint32_t decodeMode = 0u;
            uint32_t imageBufferAddr = 0u;
            bool sawInput = false;
            bool sawSequenceEnd = false;
            bool streamEnded = false;
            bool decoderFailed = false;
            uint64_t cdStreamGeneration = 0u;
            bool waitingForVideoSequenceHeader = true;
            std::vector<uint8_t> videoSequenceSyncBuffer;
            std::vector<uint8_t> pssBuffer;
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
            bool hasFrameRateExtension = false;
            std::vector<uint8_t> videoTimingScanBuffer;
            uint64_t pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            uint64_t nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
            uint64_t presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
            int64_t firstPresentedPts90k = -1;
            uint64_t ptsPresentationBaseTickQ32 = 0u;
        };

        struct MpegStreamCallbackEvent
        {
            uint32_t mpegAddr = 0u;
            uint32_t streamType = 0u;
            uint32_t dataAddr = 0u;
            uint32_t len = 0u;
            uint64_t pts = 0xFFFFFFFFFFFFFFFFull;
            uint64_t dts = 0xFFFFFFFFFFFFFFFFull;
            std::vector<MpegRegisteredCallback> callbacks;
        };

        struct MpegStubState
        {
            bool initialized = false;
            uint32_t nextCallbackHandle = 1u;
            uint64_t cdStreamGeneration = 0u;
            uint64_t cdStreamBytesProduced = 0u;
            uint64_t cdStreamBytesDemuxed = 0u;
            bool cdStreamEofPending = false;
            bool currentCdStreamEofSeen = false;
            uint32_t feedEsTraceCount = 0u;
            uint32_t demuxPssTraceCount = 0u;
            uint32_t demuxRingTraceCount = 0u;
            uint32_t getPictureWaitTraceCount = 0u;
            uint32_t pictureTraceCount = 0u;
            uint32_t isEndTraceCount = 0u;
            std::unordered_map<uint32_t, std::vector<MpegRegisteredCallback>> callbacksByMpeg;
            std::unordered_map<uint32_t, MpegPlaybackState> playbackByMpeg;
        };

        std::mutex g_mpeg_stub_mutex;
        constexpr uint32_t kMpegPictureWaitType = 1u;
        MpegStubState g_mpeg_stub_state;

        // TODO this resolution should follow runtime resolution
        constexpr uint32_t kStubMovieWidth = 320u;
        constexpr uint32_t kStubMovieHeight = 240u;
        constexpr uint32_t kMpegStrM2V = 0u;
        constexpr uint32_t kMpegStrPCM = 1u;
        constexpr uint32_t kMpegStrADPCM = 2u;
        constexpr uint8_t kMpegPackHeader = 0xBAu;
        constexpr uint8_t kMpegSystemHeader = 0xBBu;
        constexpr uint8_t kMpegProgramEnd = 0xB9u;
        constexpr uint8_t kMpegSequenceEnd = 0xB7u;
        constexpr uint8_t kMpegPrivateStream1 = 0xBDu;
        constexpr size_t kStartCodeNotFound = std::numeric_limits<size_t>::max();
        constexpr uint32_t kMpegCallbackDataSize = 0x20u;

        uint64_t mpegPictureIntervalQ32(uint8_t frameRateCode, uint8_t frameRateExtensionN = 0u, uint8_t frameRateExtensionD = 0u)
        {
            uint64_t frameRateNumerator = 0u;
            uint64_t frameRateDenominator = 1u;
            switch (frameRateCode)
            {
            case 1u:
                frameRateNumerator = 24000u;
                frameRateDenominator = 1001u;
                break;
            case 2u:
                frameRateNumerator = 24u;
                break;
            case 3u:
                frameRateNumerator = 25u;
                break;
            case 4u:
                frameRateNumerator = 30000u;
                frameRateDenominator = 1001u;
                break;
            case 5u:
                frameRateNumerator = 30u;
                break;
            case 6u:
                frameRateNumerator = 50u;
                break;
            case 7u:
                frameRateNumerator = 60000u;
                frameRateDenominator = 1001u;
                break;
            case 8u:
                frameRateNumerator = 60u;
                break;
            default:
                return 0u;
            }

            const uint64_t extensionNumerator = static_cast<uint64_t>(frameRateExtensionN) + 1u;
            const uint64_t extensionDenominator = static_cast<uint64_t>(frameRateExtensionD) + 1u;
            const uint64_t denominator = 1001u * frameRateNumerator * extensionNumerator;
            const uint64_t numerator = (60000u * frameRateDenominator * extensionDenominator) << 32u;
            return std::max(kPictureClockOne, (numerator + denominator / 2u) / denominator);
        }

        uint32_t readMpegBits(const uint8_t *data, size_t bitOffset, uint32_t bitCount)
        {
            uint32_t value = 0u;
            for (uint32_t bit = 0u; bit < bitCount; ++bit)
            {
                const size_t absoluteBit = bitOffset + bit;
                const uint8_t source = data[absoluteBit >> 3u];
                value = (value << 1u) | ((source >> (7u - static_cast<uint32_t>(absoluteBit & 7u))) & 1u);
            }
            return value;
        }

        void updateMpegPictureTiming(MpegPlaybackState &playback, const uint8_t *data, size_t size)
        {
            if (!data || size == 0u)
            {
                return;
            }

            playback.videoTimingScanBuffer.insert(playback.videoTimingScanBuffer.end(), data, data + size);
            if (playback.videoTimingScanBuffer.size() > kMpegTimingScanLimit)
            {
                const size_t discard = playback.videoTimingScanBuffer.size() - kMpegTimingScanLimit;
                playback.videoTimingScanBuffer.erase(playback.videoTimingScanBuffer.begin(), playback.videoTimingScanBuffer.begin() + static_cast<std::ptrdiff_t>(discard));
            }

            const std::vector<uint8_t> &buffer = playback.videoTimingScanBuffer;
            size_t lastSequenceHeader = kStartCodeNotFound;
            for (size_t i = 0u; i + 7u < buffer.size(); ++i)
            {
                if (buffer[i + 0u] == 0x00u &&
                    buffer[i + 1u] == 0x00u &&
                    buffer[i + 2u] == 0x01u &&
                    buffer[i + 3u] == 0xB3u)
                {
                    const uint8_t frameRateCode = buffer[i + 7u] & 0x0Fu;
                    if (mpegPictureIntervalQ32(frameRateCode) != 0u)
                    {
                        lastSequenceHeader = i;
                    }
                }
            }

            if (lastSequenceHeader == kStartCodeNotFound)
            {
                return;
            }

            playback.frameRateCode = buffer[lastSequenceHeader + 7u] & 0x0Fu;
            playback.frameRateExtensionN = 0u;
            playback.frameRateExtensionD = 0u;
            playback.hasFrameRateExtension = false;
            playback.pictureIntervalQ32 = mpegPictureIntervalQ32(playback.frameRateCode);

            for (size_t i = lastSequenceHeader + 8u; i + 9u < buffer.size(); ++i)
            {
                if (buffer[i + 0u] != 0x00u ||
                    buffer[i + 1u] != 0x00u ||
                    buffer[i + 2u] != 0x01u)
                {
                    continue;
                }

                if (buffer[i + 3u] == 0xB3u)
                {
                    break;
                }
                if (buffer[i + 3u] != 0xB5u)
                {
                    continue;
                }

                const uint8_t *extension = buffer.data() + i + 4u;
                if (readMpegBits(extension, 0u, 4u) != 1u)
                {
                    continue;
                }

                playback.frameRateExtensionN = static_cast<uint8_t>(readMpegBits(extension, 41u, 2u));
                playback.frameRateExtensionD = static_cast<uint8_t>(readMpegBits(extension, 43u, 5u));
                playback.hasFrameRateExtension = true;
                playback.pictureIntervalQ32 = mpegPictureIntervalQ32(
                    playback.frameRateCode,
                    playback.frameRateExtensionN,
                    playback.frameRateExtensionD);
                break;
            }

            if (playback.pictureIntervalQ32 == 0u)
            {
                playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            }
        }

        uint64_t decodedFrameIntervalQ32(const MpegPlaybackState &playback,
                                         const MpegDecodedFrame &frame)
        {
            const uint64_t base = playback.pictureIntervalQ32 != 0u
                                      ? playback.pictureIntervalQ32
                                      : kDefaultPictureIntervalQ32;
            const uint64_t fields = static_cast<uint64_t>(2 + std::max(0, frame.repeatPict));
            return std::max(kPictureClockOne, (base * fields + 1u) / 2u);
        }

        constexpr uint64_t kMpegPtsWrap = 1ull << 33u;
        constexpr uint64_t kMpegPtsHalfWrap = 1ull << 32u;

        int64_t mpegPtsDelta90k(int64_t fromPts, int64_t toPts)
        {
            if (fromPts < 0 || toPts < 0)
            {
                return 0;
            }

            uint64_t from = static_cast<uint64_t>(fromPts) & (kMpegPtsWrap - 1u);
            uint64_t to = static_cast<uint64_t>(toPts) & (kMpegPtsWrap - 1u);
            uint64_t delta = (to - from) & (kMpegPtsWrap - 1u);
            if (delta >= kMpegPtsHalfWrap)
            {
                return -static_cast<int64_t>(kMpegPtsWrap - delta);
            }
            return static_cast<int64_t>(delta);
        }

        uint64_t mpegPtsDeltaToVSyncQ32(uint64_t delta90k)
        {
            // 90 kHz MPEG clock -> NTSC field clock (60000/1001 Hz):
            // fields = pts * 60000 / (90000 * 1001) = pts * 2 / 3003.
            constexpr uint64_t kPtsDivisor = 3003u;
            const uint64_t whole = delta90k / kPtsDivisor;
            const uint64_t remainder = delta90k % kPtsDivisor;
            const uint64_t wholeQ32 = whole * 2u * kPictureClockOne;
            const uint64_t remainderQ32 = ((remainder * 2u * kPictureClockOne) + kPtsDivisor / 2u) / kPtsDivisor;
            return wholeQ32 + remainderQ32;
        }

        uint64_t presentationTickForFrame(MpegPlaybackState &playback, const MpegDecodedFrame &frame, uint64_t currentTickQ32)
        {
            if (frame.pts90k < 0)
            {
                if (playback.nextPictureTickQ32 == std::numeric_limits<uint64_t>::max())
                {
                    playback.nextPictureTickQ32 = currentTickQ32;
                }
                return playback.nextPictureTickQ32;
            }

            if (playback.firstPresentedPts90k < 0)
            {
                playback.firstPresentedPts90k = frame.pts90k;
                playback.ptsPresentationBaseTickQ32 = currentTickQ32;
                return currentTickQ32;
            }

            const int64_t delta = mpegPtsDelta90k(playback.firstPresentedPts90k, frame.pts90k);
            if (delta >= 0)
            {
                return playback.ptsPresentationBaseTickQ32 + mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(delta));
            }

            const uint64_t backwards = mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(-delta));
            return playback.ptsPresentationBaseTickQ32 > backwards
                       ? playback.ptsPresentationBaseTickQ32 - backwards
                       : 0u;
        }

        uint32_t align16(uint32_t value)
        {
            return (value + 15u) & ~15u;
        }

        uint32_t readStackArg(uint8_t *rdram, R5900Context *ctx, uint32_t offset)
        {
            if (!rdram || !ctx)
            {
                return 0u;
            }
            return FAST_READ32(getRegU32(ctx, 29) + offset);
        }

        uint32_t readAbiArg4(uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t regArg = getRegU32(ctx, 8);
            if (regArg != 0u)
            {
                return regArg;
            }
            return readStackArg(rdram, ctx, 0x10u);
        }

        MpegPlaybackState &getPlaybackState(uint32_t mpegAddr)
        {
            return g_mpeg_stub_state.playbackByMpeg[mpegAddr];
        }

        MpegPlaybackState makeFreshPlaybackState()
        {
            MpegPlaybackState playback{};
            playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            return playback;
        }

        MpegPlaybackState makeFreshPlaybackStatePreservingConfig(const MpegPlaybackState &oldPlayback)
        {
            MpegPlaybackState playback = makeFreshPlaybackState();
            playback.decodeMode = oldPlayback.decodeMode;
            playback.imageBufferAddr = oldPlayback.imageBufferAddr;
            playback.width = oldPlayback.width;
            playback.height = oldPlayback.height;
            return playback;
        }

        uint16_t readBe16(const uint8_t *p)
        {
            return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8u) | static_cast<uint16_t>(p[1]));
        }

        bool isVideoStreamId(uint8_t streamId)
        {
            return streamId >= 0xE0u && streamId <= 0xEFu;
        }

        bool isAudioStreamId(uint8_t streamId)
        {
            return streamId == kMpegPrivateStream1 || (streamId >= 0xC0u && streamId <= 0xDFu);
        }

        bool isLengthPrefixedHeader(uint8_t streamId)
        {
            switch (streamId)
            {
            case kMpegSystemHeader:
            case 0xBCu: // program_stream_map
            case 0xBEu: // padding_stream
            case 0xBFu: // private_stream_2
            case 0xF0u: // ECM
            case 0xF1u: // EMM
            case 0xF2u: // DSMCC
            case 0xF8u: // ITU-T H.222.1 type E
            case 0xFFu: // program_stream_directory
                return true;
            default:
                return false;
            }
        }

        size_t findStartCode(const std::vector<uint8_t> &buffer, size_t from)
        {
            if (buffer.size() < 4 || from >= buffer.size() - 3u)
            {
                return kStartCodeNotFound;
            }

            for (size_t i = from; i + 3u < buffer.size(); ++i)
            {
                if (buffer[i] == 0x00u && buffer[i + 1u] == 0x00u && buffer[i + 2u] == 0x01u)
                {
                    return i;
                }
            }
            return kStartCodeNotFound;
        }

        bool containsMpegSequenceEnd(const uint8_t *data, size_t size)
        {
            if (!data || size < 4)
            {
                return false;
            }

            for (size_t i = 0; i + 3u < size; ++i)
            {
                if (data[i] == 0x00u &&
                    data[i + 1u] == 0x00u &&
                    data[i + 2u] == 0x01u &&
                    data[i + 3u] == kMpegSequenceEnd)
                {
                    return true;
                }
            }
            return false;
        }

        size_t findMpegSequenceHeader(const uint8_t *data, size_t size)
        {
            if (!data || size < 8u)
            {
                return kStartCodeNotFound;
            }

            for (size_t i = 0; i + 7u < size; ++i)
            {
                if (data[i] == 0x00u &&
                    data[i + 1u] == 0x00u &&
                    data[i + 2u] == 0x01u &&
                    data[i + 3u] == 0xB3u)
                {
                    const uint32_t width = (static_cast<uint32_t>(data[i + 4u]) << 4u) |
                                           (static_cast<uint32_t>(data[i + 5u]) >> 4u);
                    const uint32_t height = ((static_cast<uint32_t>(data[i + 5u]) & 0x0Fu) << 8u) |
                                            static_cast<uint32_t>(data[i + 6u]);
                    const uint8_t frameRateCode = data[i + 7u] & 0x0Fu;
                    if (width != 0u && height != 0u && width <= 4096u && height <= 4096u &&
                        mpegPictureIntervalQ32(frameRateCode) != 0u)
                    {
                        return i;
                    }
                }
            }
            return kStartCodeNotFound;
        }

        struct MpegPesHeader
        {
            size_t payloadOffset = 0u;
            int64_t pts90k = -1;
            int64_t dts90k = -1;
        };

        int64_t decodePesTimestamp90k(const uint8_t *p, size_t remaining)
        {
            if (!p || remaining < 5u)
            {
                return -1;
            }

            const uint64_t value =
                (static_cast<uint64_t>((p[0] >> 1u) & 0x07u) << 30u) |
                (static_cast<uint64_t>(p[1]) << 22u) |
                (static_cast<uint64_t>((p[2] >> 1u) & 0x7Fu) << 15u) |
                (static_cast<uint64_t>(p[3]) << 7u) |
                static_cast<uint64_t>((p[4] >> 1u) & 0x7Fu);
            return static_cast<int64_t>(value & (kMpegPtsWrap - 1u));
        }

        MpegPesHeader parsePesHeader(const uint8_t *packet, size_t packetSize)
        {
            MpegPesHeader result{};
            result.payloadOffset = packetSize;
            if (!packet || packetSize <= 6u)
            {
                return result;
            }

            size_t pos = 6u;
            if (packetSize >= 9u && (packet[pos] & 0xC0u) == 0x80u)
            {
                const uint8_t ptsDtsFlags = packet[pos + 1u] & 0xC0u;
                const size_t headerDataLength = static_cast<size_t>(packet[pos + 2u]);
                const size_t optionalStart = 9u;
                const size_t optionalEnd = std::min(packetSize, optionalStart + headerDataLength);
                if ((ptsDtsFlags == 0x80u || ptsDtsFlags == 0xC0u) && optionalEnd >= optionalStart + 5u)
                {
                    result.pts90k = decodePesTimestamp90k(packet + optionalStart, optionalEnd - optionalStart);
                }
                if (ptsDtsFlags == 0xC0u && optionalEnd >= optionalStart + 10u)
                {
                    result.dts90k = decodePesTimestamp90k(packet + optionalStart + 5u, optionalEnd - optionalStart - 5u);
                }
                result.payloadOffset = optionalEnd;
                return result;
            }

            // MPEG-1 PES.
            while (pos < packetSize && packet[pos] == 0xFFu)
            {
                ++pos;
            }
            if (pos + 1u < packetSize && (packet[pos] & 0xC0u) == 0x40u)
            {
                pos += 2u;
            }
            if (pos >= packetSize)
            {
                return result;
            }

            const uint8_t marker = packet[pos] & 0xF0u;
            if (marker == 0x20u && pos + 5u <= packetSize)
            {
                result.pts90k = decodePesTimestamp90k(packet + pos, packetSize - pos);
                pos += 5u;
            }
            else if (marker == 0x30u && pos + 10u <= packetSize)
            {
                result.pts90k = decodePesTimestamp90k(packet + pos, packetSize - pos);
                result.dts90k = decodePesTimestamp90k(packet + pos + 5u, packetSize - pos - 5u);
                pos += 10u;
            }
            else if (packet[pos] == 0x0Fu)
            {
                ++pos;
            }

            result.payloadOffset = std::min(packetSize, pos);
            return result;
        }

        void flushDecoderIfEnded(MpegPlaybackState &playback)
        {
            if (playback.streamEnded && playback.decoder)
            {
                playback.decoder->flush(playback.decodedFrames);
            }
        }

        void feedElementaryStream(MpegPlaybackState &playback, const uint8_t *data, size_t size, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return;
            }

            const uint32_t feedEsIdx = g_mpeg_stub_state.feedEsTraceCount++;
            if (feedEsIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    char hexBuf[16] = {};
                    for (size_t i = 0; i < std::min<size_t>(4u, size); ++i)
                    {
                        ::snprintf(hexBuf + i * 2, 3, "%02x", data[i]);
                    }
                    std::cerr << "[MPEG:feedES] #" << feedEsIdx
                              << " size=" << size
                              << " first4=" << hexBuf
                              << " decoderFailed=" << playback.decoderFailed
                              << " waitSeq=" << playback.waitingForVideoSequenceHeader
                              << std::endl;
                });
            }

            playback.sawInput = true;
            updateMpegPictureTiming(playback, data, size);
            if (playback.waitingForVideoSequenceHeader)
            {
                playback.videoSequenceSyncBuffer.insert(
                    playback.videoSequenceSyncBuffer.end(),
                    data,
                    data + size);

                constexpr size_t kMaxVideoSequenceSyncBytes = 2u * 1024u * 1024u;
                if (playback.videoSequenceSyncBuffer.size() > kMaxVideoSequenceSyncBytes)
                {
                    const size_t keepFrom = playback.videoSequenceSyncBuffer.size() - 3u;
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(keepFrom));
                }

                const size_t sequenceHeader = findMpegSequenceHeader(
                    playback.videoSequenceSyncBuffer.data(),
                    playback.videoSequenceSyncBuffer.size());
                if (sequenceHeader == kStartCodeNotFound)
                {
                    return;
                }

                if (sequenceHeader != 0u)
                {
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(sequenceHeader));
                }

                data = playback.videoSequenceSyncBuffer.data();
                size = playback.videoSequenceSyncBuffer.size();
                if (playback.pictureIntervalQ32 == 0u)
                {
                    playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
                }
                playback.nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.firstPresentedPts90k = -1;
                playback.ptsPresentationBaseTickQ32 = 0u;
                playback.waitingForVideoSequenceHeader = false;
                playback.decoderFailed = false;
                playback.decoder.reset();
                playback.decodedFrames.clear();
            }

            if (containsMpegSequenceEnd(data, size))
            {
                playback.sawSequenceEnd = true;
                playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            }

            if (!playback.decoder)
            {
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();
            }

            if (!playback.decoder->feed(data, size, playback.decodedFrames, pts90k, dts90k))
            {
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }

            playback.videoSequenceSyncBuffer.clear();
            flushDecoderIfEnded(playback);
        }

        void erasePssPrefix(MpegPlaybackState &playback, size_t count)
        {
            std::vector<uint8_t> &buffer = playback.pssBuffer;
            std::vector<uint32_t> &guestAddrs = playback.pssGuestAddrs;
            const size_t clamped = std::min(count, buffer.size());
            if (clamped == 0u)
            {
                return;
            }

            buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(clamped));
            if (guestAddrs.size() >= clamped)
            {
                guestAddrs.erase(guestAddrs.begin(), guestAddrs.begin() + static_cast<std::ptrdiff_t>(clamped));
            }
            else
            {
                guestAddrs.clear();
            }
        }

        std::vector<MpegRegisteredCallback> matchingStreamCallbacks(uint32_t mpegAddr, uint32_t streamType)
        {
            std::vector<MpegRegisteredCallback> out;
            auto it = g_mpeg_stub_state.callbacksByMpeg.find(mpegAddr);
            if (it == g_mpeg_stub_state.callbacksByMpeg.end())
            {
                return out;
            }

            for (const MpegRegisteredCallback &callback : it->second)
            {
                if (callback.stream && callback.type == streamType)
                {
                    out.push_back(callback);
                }
            }
            return out;
        }

        void queueStreamCallbackEvent(uint32_t mpegAddr,
                                      uint32_t streamType,
                                      uint32_t dataAddr,
                                      uint32_t len,
                                      std::vector<MpegStreamCallbackEvent> &callbackEvents,
                                      int64_t pts90k = -1,
                                      int64_t dts90k = -1)
        {
            MpegStreamCallbackEvent event{};
            event.mpegAddr = mpegAddr;
            event.streamType = streamType;
            event.dataAddr = dataAddr;
            event.len = len;
            event.pts = pts90k >= 0 ? static_cast<uint64_t>(pts90k) : 0xFFFFFFFFFFFFFFFFull;
            event.dts = dts90k >= 0 ? static_cast<uint64_t>(dts90k) : 0xFFFFFFFFFFFFFFFFull;
            event.callbacks = matchingStreamCallbacks(mpegAddr, streamType);
            if (!event.callbacks.empty())
            {
                callbackEvents.push_back(std::move(event));
            }
        }

        void processPssBuffer(uint32_t mpegAddr,
                              MpegPlaybackState &playback,
                              std::vector<MpegStreamCallbackEvent> &callbackEvents,
                              bool finalChunk = false)
        {
            std::vector<uint8_t> &buffer = playback.pssBuffer;

            while (true)
            {
                if (playback.streamEnded)
                {
                    erasePssPrefix(playback, buffer.size());
                    return;
                }

                const size_t start = findStartCode(buffer, 0u);
                if (start == kStartCodeNotFound)
                {
                    if (finalChunk)
                    {
                        erasePssPrefix(playback, buffer.size());
                        return;
                    }
                    if (buffer.size() > 3u)
                    {
                        erasePssPrefix(playback, buffer.size() - 3u);
                    }
                    return;
                }

                if (start > 0u)
                {
                    erasePssPrefix(playback, start);
                }

                if (buffer.size() < 4u)
                {
                    return;
                }

                const uint8_t streamId = buffer[3u];

                if (streamId == kMpegProgramEnd)
                {
                    playback.streamEnded = true;
                    playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
                    flushDecoderIfEnded(playback);
                    erasePssPrefix(playback, buffer.size());
                    return;
                }

                if (streamId == kMpegPackHeader)
                {
                    if (buffer.size() < 12u)
                    {
                        if (finalChunk)
                        {
                            erasePssPrefix(playback, buffer.size());
                        }
                        return;
                    }

                    size_t packSize = 12u;
                    if ((buffer[4u] & 0xC0u) == 0x40u)
                    {
                        if (buffer.size() < 14u)
                        {
                            if (finalChunk)
                            {
                                erasePssPrefix(playback, buffer.size());
                            }
                            return;
                        }
                        packSize = 14u + static_cast<size_t>(buffer[13u] & 0x07u);
                    }
                    if (buffer.size() < packSize)
                    {
                        if (finalChunk)
                        {
                            erasePssPrefix(playback, buffer.size());
                        }
                        return;
                    }
                    erasePssPrefix(playback, packSize);
                    continue;
                }

                if (buffer.size() < 6u)
                {
                    if (finalChunk)
                    {
                        erasePssPrefix(playback, buffer.size());
                    }
                    return;
                }

                const uint16_t packetLength = readBe16(buffer.data() + 4u);
                if (isLengthPrefixedHeader(streamId))
                {
                    const size_t packetEnd = 6u + static_cast<size_t>(packetLength);
                    if (buffer.size() < packetEnd)
                    {
                        if (finalChunk)
                        {
                            erasePssPrefix(playback, buffer.size());
                        }
                        return;
                    }
                    erasePssPrefix(playback, packetEnd);
                    continue;
                }

                size_t packetEnd = 0u;
                if (packetLength != 0u)
                {
                    packetEnd = 6u + static_cast<size_t>(packetLength);
                    if (buffer.size() < packetEnd)
                    {
                        if (!finalChunk)
                        {
                            return;
                        }
                        packetEnd = buffer.size();
                    }
                }
                else
                {
                    const size_t next = findStartCode(buffer, 6u);
                    if (next == kStartCodeNotFound)
                    {
                        if (!finalChunk)
                        {
                            return;
                        }
                        packetEnd = buffer.size();
                    }
                    else
                    {
                        packetEnd = next;
                    }
                }

                if (isVideoStreamId(streamId))
                {
                    const MpegPesHeader pes = parsePesHeader(buffer.data(), packetEnd);
                    const size_t payloadStart = pes.payloadOffset;
                    if (payloadStart < packetEnd)
                    {
                        if (payloadStart < playback.pssGuestAddrs.size())
                        {
                            queueStreamCallbackEvent(
                                mpegAddr,
                                kMpegStrM2V,
                                playback.pssGuestAddrs[payloadStart],
                                static_cast<uint32_t>(packetEnd - payloadStart),
                                callbackEvents,
                                pes.pts90k,
                                pes.dts90k);
                        }
                        feedElementaryStream(
                            playback,
                            buffer.data() + payloadStart,
                            packetEnd - payloadStart,
                            pes.pts90k,
                            pes.dts90k);
                    }
                }
                else if (isAudioStreamId(streamId))
                {
                    const MpegPesHeader pes = parsePesHeader(buffer.data(), packetEnd);
                    const size_t payloadStart = pes.payloadOffset;
                    if (payloadStart < packetEnd && payloadStart < playback.pssGuestAddrs.size())
                    {
                        queueStreamCallbackEvent(
                            mpegAddr,
                            kMpegStrPCM,
                            playback.pssGuestAddrs[payloadStart],
                            static_cast<uint32_t>(packetEnd - payloadStart),
                            callbackEvents,
                            pes.pts90k,
                            pes.dts90k);
                        queueStreamCallbackEvent(
                            mpegAddr,
                            kMpegStrADPCM,
                            playback.pssGuestAddrs[payloadStart],
                            static_cast<uint32_t>(packetEnd - payloadStart),
                            callbackEvents,
                            pes.pts90k,
                            pes.dts90k);
                    }
                }

                erasePssPrefix(playback, packetEnd);
            }
        }

        void finishPlaybackStream(uint32_t mpegAddr, MpegPlaybackState &playback)
        {
            std::vector<MpegStreamCallbackEvent> ignoredCallbacks;
            processPssBuffer(mpegAddr, playback, ignoredCallbacks, true);
            playback.streamEnded = true;
            playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            flushDecoderIfEnded(playback);
        }

        void finalizeCdStreamEofUnlocked(std::vector<uint32_t> &completedMpegIds, bool &changed)
        {
            g_mpeg_stub_state.cdStreamEofPending = false;
            g_mpeg_stub_state.currentCdStreamEofSeen = true;
            for (auto &[mpegAddr, playback] : g_mpeg_stub_state.playbackByMpeg)
            {
                completedMpegIds.push_back(mpegAddr);
                if (!playback.sawInput || playback.streamEnded)
                {
                    continue;
                }

                finishPlaybackStream(mpegAddr, playback);
                changed = true;
            }
        }

        bool mpegDemuxBackpressured(const MpegPlaybackState &playback)
        {
            // Let EOF finalization drain any tail that is already in the guest
            // ring, otherwise bound decode lead to a handful of pictures.
            //
            // Important: do not park sceMpegDemuxPss/Ring here. Code Veronica
            // explicitly wakes its video thread before every demux call and that
            // thread sleeps again after presenting one picture. A single host
            // decoder feed can enqueue more than kMaxDecodedPicturesAhead frames;
            // parking the producer then leaves the consumer asleep after draining
            // just one frame, with nobody left to issue the next WakeupThread.
            // Returning 0 bytes consumed instead leaves the guest ring intact and
            // lets the game's producer loop wake the consumer again. Backpressure
            // still propagates naturally to sceCdStRead because the ring does not
            // advance while this is true.
            return !g_mpeg_stub_state.currentCdStreamEofSeen &&
                   playback.decodedFrames.size() >= kMaxDecodedPicturesAhead;
        }

        void recordCdStreamBytesDemuxedUnlocked(
            size_t consumed,
            std::vector<uint32_t> &completedMpegIds,
            bool &changed)
        {
            g_mpeg_stub_state.cdStreamBytesDemuxed += consumed;
            if (g_mpeg_stub_state.cdStreamEofPending &&
                g_mpeg_stub_state.cdStreamBytesDemuxed >= g_mpeg_stub_state.cdStreamBytesProduced)
            {
                finalizeCdStreamEofUnlocked(completedMpegIds, changed);
            }
        }

        void appendPssBytes(uint32_t mpegAddr,
                            MpegPlaybackState &playback,
                            const uint8_t *data,
                            size_t size,
                            uint32_t guestAddr,
                            std::vector<MpegStreamCallbackEvent> &callbackEvents)
        {
            if (!data || size == 0)
            {
                return;
            }

            if (playback.sawInput && playback.cdStreamGeneration != g_mpeg_stub_state.cdStreamGeneration)
            {
                playback = makeFreshPlaybackState();
            }

            if (playback.streamEnded)
            {
                if (playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration)
                {
                    playback.sawInput = true;
                    return;
                }

                playback = makeFreshPlaybackState();
            }

            if (!playback.sawInput)
            {
                playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            }
            playback.sawInput = true;

            playback.pssBuffer.insert(playback.pssBuffer.end(), data, data + size);
            playback.pssGuestAddrs.reserve(playback.pssGuestAddrs.size() + size);
            for (size_t i = 0; i < size; ++i)
            {
                playback.pssGuestAddrs.push_back(guestAddr + static_cast<uint32_t>(i));
            }
            processPssBuffer(mpegAddr, playback, callbackEvents);
        }

        size_t appendGuestBytes(uint32_t mpegAddr,
                                MpegPlaybackState &playback,
                                const uint8_t *rdram,
                                uint32_t addr,
                                size_t size,
                                std::vector<MpegStreamCallbackEvent> &callbackEvents)
        {
            size_t copied = 0u;
            while (copied < size)
            {
                const uint32_t curAddr = addr + static_cast<uint32_t>(copied);
                const uint32_t offset = curAddr & PS2_RAM_MASK;
                size_t chunk = std::min<size_t>(size - copied, PS2_RAM_SIZE - offset);
                if (chunk == 0u)
                {
                    break;
                }

                const uint8_t *src = getConstMemPtr(rdram, curAddr);
                if (!src)
                {
                    break;
                }

                appendPssBytes(
                    mpegAddr,
                    playback,
                    src,
                    chunk,
                    curAddr,
                    callbackEvents);
                copied += chunk;
            }
            return copied;
        }

        size_t appendGuestRingBytes(uint32_t mpegAddr,
                                    MpegPlaybackState &playback,
                                    const uint8_t *rdram,
                                    uint32_t dataAddr,
                                    uint32_t byteCount,
                                    uint32_t ringBaseAddr,
                                    uint32_t ringSize,
                                    std::vector<MpegStreamCallbackEvent> &callbackEvents)
        {
            if (byteCount == 0u)
            {
                return 0u;
            }

            const uint32_t base = ringBaseAddr & PS2_RAM_MASK;
            const uint32_t data = dataAddr & PS2_RAM_MASK;
            if (ringBaseAddr != 0u && ringSize != 0u && ringSize <= PS2_RAM_SIZE)
            {
                const uint32_t ringOffset = (data - base) & PS2_RAM_MASK;
                if (ringOffset < ringSize)
                {
                    const uint32_t first = std::min<uint32_t>(byteCount, ringSize - ringOffset);
                    size_t copied = appendGuestBytes(
                        mpegAddr,
                        playback,
                        rdram,
                        dataAddr,
                        first,
                        callbackEvents);
                    if (copied < first)
                    {
                        return copied;
                    }

                    const uint32_t remaining = byteCount - first;
                    if (remaining != 0u)
                    {
                        copied += appendGuestBytes(
                            mpegAddr,
                            playback,
                            rdram,
                            ringBaseAddr,
                            remaining,
                            callbackEvents);
                    }
                    return copied;
                }
            }

            return appendGuestBytes(mpegAddr, playback, rdram, dataAddr, byteCount, callbackEvents);
        }

        bool writeMpegCallbackData(uint8_t *rdram, uint32_t addr, const MpegStreamCallbackEvent &event)
        {
            if (!rdram || addr == 0u)
            {
                return false;
            }

            uint8_t *data = getMemPtr(rdram, addr);
            if (!data)
            {
                return false;
            }

            std::memset(data, 0, kMpegCallbackDataSize);
            *reinterpret_cast<uint32_t *>(data + 0x00u) = event.streamType;
            *reinterpret_cast<uint32_t *>(data + 0x08u) = event.dataAddr;
            *reinterpret_cast<uint32_t *>(data + 0x0Cu) = event.len;
            *reinterpret_cast<uint64_t *>(data + 0x10u) = event.pts;
            *reinterpret_cast<uint64_t *>(data + 0x18u) = event.dts;
            return true;
        }

        void dispatchGuestStreamCallback(uint8_t *rdram,
                                         R5900Context *callerCtx,
                                         PS2Runtime *runtime,
                                         const MpegStreamCallbackEvent &event,
                                         const MpegRegisteredCallback &callback)
        {
            if (!rdram || !callerCtx || !runtime || callback.func == 0u || !runtime->hasFunction(callback.func))
            {
                return;
            }

            const uint32_t cbDataAddr = runtime->guestMalloc(kMpegCallbackDataSize, 16u);
            if (cbDataAddr == 0u)
            {
                return;
            }
            if (!writeMpegCallbackData(rdram, cbDataAddr, event))
            {
                runtime->guestFree(cbDataAddr);
                return;
            }

            R5900Context callbackCtx = *callerCtx;
            SET_GPR_U32(&callbackCtx, 4, event.mpegAddr);
            SET_GPR_U32(&callbackCtx, 5, cbDataAddr);
            SET_GPR_U32(&callbackCtx, 6, callback.data);
            SET_GPR_U32(&callbackCtx, 7, 0u);
            SET_GPR_U32(&callbackCtx, 29, 0u);
            SET_GPR_U32(&callbackCtx, 31, 0u);
            callbackCtx.pc = callback.func;

            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::RpcCallback;
            invocation.context = callbackCtx;
            invocation.onComplete = [runtime, cbDataAddr](const R5900Context &, R5900Context &)
            {
                runtime->guestFree(cbDataAddr);
            };
            runtime->eeScheduler().queueInvocation(std::move(invocation));
        }

        void dispatchStreamCallbacks(uint8_t *rdram,
                                     R5900Context *ctx,
                                     PS2Runtime *runtime,
                                     const std::vector<MpegStreamCallbackEvent> &events)
        {
            if (events.empty())
            {
                return;
            }

            for (const MpegStreamCallbackEvent &event : events)
            {
                for (const MpegRegisteredCallback &callback : event.callbacks)
                {
                    dispatchGuestStreamCallback(rdram, ctx, runtime, event, callback);
                }
            }
        }

        void dispatchStreamCallbacksUnlocked(uint8_t *rdram,
                                             R5900Context *ctx,
                                             PS2Runtime *runtime,
                                             const std::vector<MpegStreamCallbackEvent> &events)
        {
            if (events.empty())
            {
                return;
            }

            dispatchStreamCallbacks(rdram, ctx, runtime, events);
        }

        void writeBlankMpegFrame(uint8_t *rdram, uint32_t destAddr, uint32_t width, uint32_t height)
        {
            if (!rdram || destAddr == 0u)
            {
                return;
            }

            const uint32_t outWidth = align16(width == 0u ? kStubMovieWidth : width);
            const uint32_t outHeight = align16(height == 0u ? kStubMovieHeight : height);
            const uint32_t macroblockColumns = outWidth / 16u;
            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset =
                    static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }
                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        dst[x * 4u + 0u] = 0u;
                        dst[x * 4u + 1u] = 0u;
                        dst[x * 4u + 2u] = 0u;
                        dst[x * 4u + 3u] = 0x80u;
                    }
                }
            }
        }

        void writeDecodedFrameToGuest(uint8_t *rdram, uint32_t destAddr, const MpegDecodedFrame &frame)
        {
            if (!rdram || destAddr == 0u || frame.rgba.empty() || frame.width <= 0 || frame.height <= 0)
            {
                return;
            }

            const uint32_t width = static_cast<uint32_t>(frame.width);
            const uint32_t height = static_cast<uint32_t>(frame.height);
            const uint32_t outWidth = align16(width);
            const uint32_t outHeight = align16(height);
            const uint32_t macroblockColumns = outWidth / 16u;

            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset =
                    static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }

                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        const uint32_t srcX = mbx * 16u + x;
                        const uint8_t *src = nullptr;
                        if (srcX < width && y < height)
                        {
                            src = frame.rgba.data() +
                                  (static_cast<size_t>(y) * static_cast<size_t>(width) + srcX) * 4u;
                        }

                        if (src)
                        {
                            dst[x * 4u + 0u] = src[0u];
                            dst[x * 4u + 1u] = src[1u];
                            dst[x * 4u + 2u] = src[2u];
                            dst[x * 4u + 3u] = 0x80u;
                        }
                        else
                        {
                            dst[x * 4u + 0u] = 0u;
                            dst[x * 4u + 1u] = 0u;
                            dst[x * 4u + 2u] = 0u;
                            dst[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
            }
        }

        void resetMpegStubStateUnlocked()
        {
            g_mpeg_stub_state.initialized = false;
            g_mpeg_stub_state.nextCallbackHandle = 1u;
            g_mpeg_stub_state.cdStreamGeneration = 0u;
            g_mpeg_stub_state.cdStreamBytesProduced = 0u;
            g_mpeg_stub_state.cdStreamBytesDemuxed = 0u;
            g_mpeg_stub_state.cdStreamEofPending = false;
            g_mpeg_stub_state.currentCdStreamEofSeen = false;
            g_mpeg_stub_state.feedEsTraceCount = 0u;
            g_mpeg_stub_state.demuxPssTraceCount = 0u;
            g_mpeg_stub_state.demuxRingTraceCount = 0u;
            g_mpeg_stub_state.getPictureWaitTraceCount = 0u;
            g_mpeg_stub_state.pictureTraceCount = 0u;
            g_mpeg_stub_state.isEndTraceCount = 0u;
            g_mpeg_stub_state.callbacksByMpeg.clear();
            g_mpeg_stub_state.playbackByMpeg.clear();
        }
    }

    void resetMpegStubState()
    {
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        resetMpegStubStateUnlocked();
    }

    void enqueueMpegDecodedFrameForTesting(uint32_t mpegAddr)
    {
        constexpr int kTestFrameWidth = 16;
        constexpr int kTestFrameHeight = 16;

        MpegDecodedFrame frame;
        frame.width = kTestFrameWidth;
        frame.height = kTestFrameHeight;
        frame.rgba.resize(static_cast<size_t>(kTestFrameWidth * kTestFrameHeight * 4), 0x80u);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        playback.sawInput = true;
        playback.decodedFrames.push_back(std::move(frame));
    }

    void notifyMpegCdStreamStart(PS2Runtime *runtime)
    {
        (void)runtime;
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        ++g_mpeg_stub_state.cdStreamGeneration;
        g_mpeg_stub_state.cdStreamBytesProduced = 0u;
        g_mpeg_stub_state.cdStreamBytesDemuxed = 0u;
        g_mpeg_stub_state.cdStreamEofPending = false;
        g_mpeg_stub_state.currentCdStreamEofSeen = false;
        g_mpeg_stub_state.feedEsTraceCount = 0u;
        g_mpeg_stub_state.demuxPssTraceCount = 0u;
        g_mpeg_stub_state.demuxRingTraceCount = 0u;
        g_mpeg_stub_state.getPictureWaitTraceCount = 0u;
        g_mpeg_stub_state.pictureTraceCount = 0u;
        g_mpeg_stub_state.isEndTraceCount = 0u;

        for (auto &[mpegAddr, playback] : g_mpeg_stub_state.playbackByMpeg)
        {
            playback = makeFreshPlaybackStatePreservingConfig(playback);
        }
        PS2_IF_AGRESSIVE_LOGS({
            std::cerr << "[MPEG:CdStreamStart] generation=" << g_mpeg_stub_state.cdStreamGeneration
                      << " reopened=" << g_mpeg_stub_state.playbackByMpeg.size() << std::endl;
        });
    }

    void notifyMpegCdStreamDataProduced(uint32_t byteCount, bool endOfStream)
    {
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.cdStreamBytesProduced += byteCount;
        if (endOfStream)
        {
            g_mpeg_stub_state.cdStreamEofPending = true;
        }
    }

    void notifyMpegCdStreamEof(PS2Runtime *runtime)
    {
        std::vector<uint32_t> completedMpegIds;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            finalizeCdStreamEofUnlocked(completedMpegIds, changed);
        }

        if (changed)
        {
            static uint32_t s_eofLogCount = 0u;
            if (s_eofLogCount < 8u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:CdStreamEof] finalized active MPEG playback" << std::endl;
                });
                ++s_eofLogCount;
            }
        }
        if (runtime)
        {
            for (const uint32_t mpegAddr : completedMpegIds)
            {
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
            }
        }
    }

    void sceMpegFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.decodedFrames.size();
            if (playback.decoder)
            {
                playback.decoder->flush(playback.decodedFrames);
            }
            wakePictureWaiter = playback.decodedFrames.size() != framesBefore ||
                                playback.streamEnded ||
                                playback.decoderFailed;
        }
        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegAddBs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);

        size_t copied = 0u;
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.decodedFrames.size();
            while (copied < byteCount)
            {
                const uint32_t curAddr = dataAddr + static_cast<uint32_t>(copied);
                const uint32_t offset = curAddr & PS2_RAM_MASK;
                const size_t chunk = std::min<size_t>(static_cast<size_t>(byteCount) - copied, PS2_RAM_SIZE - offset);
                const uint8_t *src = getConstMemPtr(rdram, curAddr);
                if (!src || chunk == 0u)
                {
                    break;
                }
                feedElementaryStream(playback, src, chunk);
                copied += chunk;
            }
            wakePictureWaiter = playback.decodedFrames.size() != framesBefore || playback.streamEnded || playback.decoderFailed;
        }

        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, static_cast<int32_t>(copied));
    }

    void sceMpegAddCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;

        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t callbackType = getRegU32(ctx, 5);
        const uint32_t callbackFunc = getRegU32(ctx, 6);
        const uint32_t callbackData = getRegU32(ctx, 7);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        (void)getPlaybackState(mpegAddr);

        const uint32_t handle = g_mpeg_stub_state.nextCallbackHandle++;
        g_mpeg_stub_state.callbacksByMpeg[mpegAddr].push_back(
            MpegRegisteredCallback{callbackType, 0u, callbackFunc, callbackData, handle, false});

        setReturnU32(ctx, handle);
    }

    void sceMpegAddStrCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t streamType = getRegU32(ctx, 5);
        const uint32_t streamId = getRegU32(ctx, 6);
        const uint32_t callbackFunc = getRegU32(ctx, 7);
        const uint32_t callbackData = readAbiArg4(rdram, ctx);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        (void)getPlaybackState(mpegAddr);
        const uint32_t handle = g_mpeg_stub_state.nextCallbackHandle++;
        g_mpeg_stub_state.callbacksByMpeg[mpegAddr].push_back(
            MpegRegisteredCallback{streamType, streamId, callbackFunc, callbackData, handle, true});
        setReturnU32(ctx, 0u);
    }

    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)ctx;
        (void)runtime;
        static const uint32_t kRefGlobalAddrs[] = {
            0x171800u, 0x17180Cu, 0x171818u, 0x171804u, 0x171810u, 0x17181Cu};
        for (uint32_t addr : kRefGlobalAddrs)
        {
            uint8_t *p = getMemPtr(rdram, addr);
            if (!p)
                continue;
            uint32_t ptr = *reinterpret_cast<uint32_t *>(p);
            if (ptr != 0u)
            {
                uint8_t *q = getMemPtr(rdram, ptr + 0x28u);
                if (q)
                    *reinterpret_cast<uint32_t *>(q) = 0u;
            }
        }
        setReturnU32(ctx, 1u);
    }

    static void mpegGuestWrite32(uint8_t *rdram, uint32_t addr, uint32_t value)
    {
        if (uint8_t *p = getMemPtr(rdram, addr))
            *reinterpret_cast<uint32_t *>(p) = value;
    }
    static void mpegGuestWrite64(uint8_t *rdram, uint32_t addr, uint64_t value)
    {
        if (uint8_t *p = getMemPtr(rdram, addr))
        {
            *reinterpret_cast<uint32_t *>(p) = static_cast<uint32_t>(value);
            *reinterpret_cast<uint32_t *>(p + 4) = static_cast<uint32_t>(value >> 32);
        }
    }

    void sceMpegCreate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t param_1 = getRegU32(ctx, 4); // a0
        const uint32_t param_2 = getRegU32(ctx, 5); // a1
        const uint32_t param_3 = getRegU32(ctx, 6); // a2

        const uint32_t uVar3 = (param_2 + 3u) & 0xFFFFFFFCu;
        const int32_t iVar2_signed = static_cast<int32_t>(param_3) - static_cast<int32_t>(uVar3 - param_2);

        if (iVar2_signed <= 0x117)
        {
            setReturnU32(ctx, 0u);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            getPlaybackState(param_1) = makeFreshPlaybackState();
        }

        const uint32_t puVar4 = uVar3 + 0x108u;
        const uint32_t innerSize = static_cast<uint32_t>(iVar2_signed) - 0x118u;

        mpegGuestWrite32(rdram, param_1 + 0x40, uVar3);

        const uint32_t a1_init = uVar3 + 0x118u;
        mpegGuestWrite32(rdram, puVar4 + 0x0, a1_init);
        mpegGuestWrite32(rdram, puVar4 + 0x4, innerSize);
        mpegGuestWrite32(rdram, puVar4 + 0x8, a1_init);
        mpegGuestWrite32(rdram, puVar4 + 0xC, a1_init);

        const uint32_t allocResult = runtime ? runtime->guestMalloc(0x600, 8u) : (uVar3 + 0x200u);
        mpegGuestWrite32(rdram, uVar3 + 0x44, allocResult);

        // param_1[0..2] = 0; param_1[4..0xe] = 0xffffffff/0 as per decompilation
        mpegGuestWrite32(rdram, param_1 + 0x00, 0);
        mpegGuestWrite32(rdram, param_1 + 0x04, 0);
        mpegGuestWrite32(rdram, param_1 + 0x08, 0);
        mpegGuestWrite64(rdram, param_1 + 0x10, 0xFFFFFFFFFFFFFFFFULL);
        mpegGuestWrite64(rdram, param_1 + 0x18, 0xFFFFFFFFFFFFFFFFULL);
        mpegGuestWrite64(rdram, param_1 + 0x20, 0);
        mpegGuestWrite64(rdram, param_1 + 0x28, 0xFFFFFFFFFFFFFFFFULL);
        mpegGuestWrite64(rdram, param_1 + 0x30, 0xFFFFFFFFFFFFFFFFULL);
        mpegGuestWrite64(rdram, param_1 + 0x38, 0);

        static const unsigned s_zeroOffsets[] = {
            0xB4, 0xB8, 0xBC, 0xC0, 0xC4, 0xC8, 0xCC, 0xD0, 0xD4, 0xD8, 0xDC, 0xE0, 0xE4, 0xE8, 0xF8,
            0x0C, 0x14, 0x2C, 0x34, 0x3C,
            0x48, 0xFC, 0x100, 0x104, 0x70, 0x90, 0xAC};
        for (unsigned off : s_zeroOffsets)
            mpegGuestWrite32(rdram, uVar3 + off, 0u);
        mpegGuestWrite64(rdram, uVar3 + 0x78, 0);
        mpegGuestWrite64(rdram, uVar3 + 0x88, 0);

        mpegGuestWrite64(rdram, uVar3 + 0xF0, 0xFFFFFFFFFFFFFFFFULL);
        mpegGuestWrite32(rdram, uVar3 + 0x1C, 0x1209F8u);
        mpegGuestWrite32(rdram, uVar3 + 0x24, 0x120A08u);
        mpegGuestWrite32(rdram, uVar3 + 0xB0, 1u);
        mpegGuestWrite32(rdram, uVar3 + 0x9C, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, uVar3 + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, uVar3 + 0x94, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, uVar3 + 0x98, 0xFFFFFFFFu);

        mpegGuestWrite32(rdram, 0x1717BCu, param_1);

        static const uint32_t s_refValues[] = {
            0x171A50u, 0x171C58u, 0x171CC0u, 0x171D28u, 0x171D90u,
            0x171AB8u, 0x171B20u, 0x171B88u, 0x171BF0u};
        for (unsigned i = 0; i < 9u; ++i)
            mpegGuestWrite32(rdram, 0x171800u + i * 4u, s_refValues[i]);

        uint32_t setDynamicRet = a1_init;
        if (uint8_t *p = getMemPtr(rdram, puVar4 + 8))
            setDynamicRet = *reinterpret_cast<uint32_t *>(p);
        mpegGuestWrite32(rdram, puVar4 + 12, setDynamicRet);

        setReturnU32(ctx, setDynamicRet);
    }

    void sceMpegDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;

        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            g_mpeg_stub_state.callbacksByMpeg.erase(mpegAddr);
            g_mpeg_stub_state.playbackByMpeg.erase(mpegAddr);
        }
        runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_WAIT_DELETE);
        setReturnU32(ctx, 0u);
    }

    void sceMpegDemuxPss(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);

        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u;
        size_t decodedBefore = 0u;
        size_t decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false;
        bool backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.decodedFrames.size();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestBytes(mpegAddr, playback, rdram, dataAddr, byteCount, callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.decodedFrames.size();
            traceIdx = g_mpeg_stub_state.demuxPssTraceCount++;
        }

        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPss:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr << std::dec << " decoded=" << decodedCount << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
            {
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
            }
        }

        if (traceIdx < 32u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPss] mpeg=0x" << std::hex << mpegAddr
                          << " data=0x" << dataAddr << std::dec
                          << " bytes=" << byteCount
                          << " consumed=" << consumed
                          << " decoded=" << decodedCount
                          << " callbacks=" << callbackEvents.size()
                          << std::endl;
            });
        }

        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegDemuxPssRing(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static std::atomic<uint32_t> s_demuxRingEntryCount{0u};
        const uint32_t entryIdx = s_demuxRingEntryCount.fetch_add(1u, std::memory_order_relaxed);
        if (entryIdx < 4u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPssRing:ENTER] call #" << entryIdx
                          << " pc=0x" << std::hex << ctx->pc
                          << " ra=0x" << getRegU32(ctx, 31)
                          << std::dec << std::endl;
            });
        }

        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t availableBytes = getRegU32(ctx, 6);
        const uint32_t ringBaseAddr = getRegU32(ctx, 7);
        const uint32_t ringSize = readAbiArg4(rdram, ctx);

        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u;
        size_t decodedBefore = 0u;
        size_t decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false;
        bool backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.decodedFrames.size();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestRingBytes(
                    mpegAddr,
                    playback,
                    rdram,
                    dataAddr,
                    availableBytes,
                    ringBaseAddr,
                    ringSize,
                    callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.decodedFrames.size();
            traceIdx = g_mpeg_stub_state.demuxRingTraceCount++;
        }

        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPssRing:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr
                              << std::dec << " decoded=" << decodedCount
                              << " avail=" << availableBytes << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
            {
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
            }
        }

        if (traceIdx < 32u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:DemuxPssRing] mpeg=0x" << std::hex << mpegAddr
                          << " data=0x" << dataAddr
                          << " ring=0x" << ringBaseAddr << std::dec
                          << " avail=" << availableBytes
                          << " consumed=" << consumed
                          << " decoded=" << decodedCount
                          << " callbacks=" << callbackEvents.size()
                          << std::endl;
            });
        }

        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegDispCenterOffX(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 0);
    }

    void sceMpegDispCenterOffY(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 0);
    }

    void sceMpegDispHeight(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        setReturnU32(ctx, getPlaybackState(mpegAddr).height);
    }

    void sceMpegDispWidth(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        setReturnU32(ctx, getPlaybackState(mpegAddr).width);
    }

    void sceMpegGetDecodeMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        setReturnU32(ctx, getPlaybackState(mpegAddr).decodeMode);
    }

    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        uint32_t width = kStubMovieWidth;
        uint32_t height = kStubMovieHeight;
        uint32_t frameCount = 0u;
        bool haveFrame = false;
        MpegDecodedFrame frame;
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (playback.decodedFrames.empty() &&
                !g_mpeg_stub_state.currentCdStreamEofSeen &&
                !playback.streamEnded &&
                !playback.decoderFailed)
            {
                if (g_mpeg_stub_state.getPictureWaitTraceCount < 32u)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:GetPicture] waiting for frames, mpeg=0x" << std::hex << mpegAddr
                                  << std::dec << " ended=" << playback.streamEnded
                                  << " failed=" << playback.decoderFailed
                                  << " sawInput=" << playback.sawInput << std::endl;
                    });
                    ++g_mpeg_stub_state.getPictureWaitTraceCount;
                }
                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,
                    [rdram, runtime](R5900Context &resumeContext)
                    {
                        if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                        {
                            return;
                        }
                        sceMpegGetPicture(rdram, &resumeContext, runtime);
                    });
            }

            if (!playback.decodedFrames.empty())
            {
                const uint64_t currentTick = runtime->eeScheduler().currentVSyncTick();
                const uint64_t currentTickQ32 = currentTick << 32u;
                const MpegDecodedFrame &nextFrame = playback.decodedFrames.front();
                const uint64_t frameIntervalQ32 = decodedFrameIntervalQ32(playback, nextFrame);
                uint64_t presentationTargetQ32 = presentationTickForFrame(playback, nextFrame, currentTickQ32);

                if (currentTickQ32 > presentationTargetQ32 && currentTickQ32 - presentationTargetQ32 >= frameIntervalQ32)
                {
                    const uint64_t correction = currentTickQ32 - presentationTargetQ32;
                    presentationTargetQ32 = currentTickQ32;
                    if (nextFrame.pts90k >= 0 && playback.firstPresentedPts90k >= 0)
                    {
                        playback.ptsPresentationBaseTickQ32 += correction;
                    }
                    playback.nextPictureTickQ32 = currentTickQ32;
                }

                if (currentTickQ32 < presentationTargetQ32)
                {
                    const uint64_t eligibleTick = (presentationTargetQ32 + kPictureClockOne - 1u) >> 32u;
                    lock.unlock();
                    runtime->eeScheduler().waitVSync(
                        eligibleTick - 1u,
                        -1,
                        [rdram, runtime](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                            {
                                return;
                            }
                            sceMpegGetPicture(rdram, &resumeContext, runtime);
                        });
                }

                frame = std::move(playback.decodedFrames.front());
                playback.decodedFrames.pop_front();
                playback.width = static_cast<uint32_t>(frame.width);
                playback.height = static_cast<uint32_t>(frame.height);
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
                playback.picturesServed += 1u;
                playback.nextPictureTickQ32 = presentationTargetQ32 + frameIntervalQ32;
                playback.presentationEndTickQ32 = playback.nextPictureTickQ32;
                haveFrame = true;
                if (g_mpeg_stub_state.pictureTraceCount < 32u)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:GetPicture:FRAME] mpeg=0x" << std::hex << mpegAddr
                                  << std::dec << " generation=" << g_mpeg_stub_state.cdStreamGeneration
                                  << " frame=" << frameCount
                                  << " queued=" << playback.decodedFrames.size()
                                  << " size=" << width << "x" << height << std::endl;
                    });
                    ++g_mpeg_stub_state.pictureTraceCount;
                }
            }
            else
            {
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
            }
        }

        mpegGuestWrite32(rdram, mpegAddr + 0x00u, width);
        mpegGuestWrite32(rdram, mpegAddr + 0x04u, height);
        mpegGuestWrite32(rdram, mpegAddr + 0x08u, frameCount);

        if (uint8_t *base = getMemPtr(rdram, mpegAddr))
        {
            const uint32_t iVar1 = *reinterpret_cast<uint32_t *>(base + 0x40);
            if (uint8_t *inner = getMemPtr(rdram, iVar1))
            {
                *reinterpret_cast<uint32_t *>(inner + 0xb0) = 1;
                *reinterpret_cast<uint32_t *>(inner + 0xd8) = (getRegU32(ctx, 5) & 0x0FFFFFFFu) | 0x20000000u;
                *reinterpret_cast<uint32_t *>(inner + 0xe4) = getRegU32(ctx, 6);
                *reinterpret_cast<uint32_t *>(inner + 0xdc) = 0;
                *reinterpret_cast<uint32_t *>(inner + 0xe0) = 0;
            }
        }

        if (haveFrame)
        {
            writeDecodedFrameToGuest(rdram, imageAddr, frame);
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }

        setReturnS32(ctx, 0);
    }

    void sceMpegGetPictureRAW8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceMpegGetPictureRAW8", rdram, ctx, runtime);
    }

    void sceMpegGetPictureRAW8xy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceMpegGetPictureRAW8xy", rdram, ctx, runtime);
    }

    void sceMpegInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        const uint64_t cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
        const uint64_t cdStreamBytesProduced = g_mpeg_stub_state.cdStreamBytesProduced;
        const uint64_t cdStreamBytesDemuxed = g_mpeg_stub_state.cdStreamBytesDemuxed;
        const bool cdStreamEofPending = g_mpeg_stub_state.cdStreamEofPending;
        const bool currentCdStreamEofSeen = g_mpeg_stub_state.currentCdStreamEofSeen;
        resetMpegStubStateUnlocked();
        g_mpeg_stub_state.initialized = true;
        g_mpeg_stub_state.cdStreamGeneration = cdStreamGeneration;
        g_mpeg_stub_state.cdStreamBytesProduced = cdStreamBytesProduced;
        g_mpeg_stub_state.cdStreamBytesDemuxed = cdStreamBytesDemuxed;
        g_mpeg_stub_state.cdStreamEofPending = cdStreamEofPending;
        g_mpeg_stub_state.currentCdStreamEofSeen = currentCdStreamEofSeen;
        setReturnU32(ctx, 0u);
    }

    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        // Only the producer/demux EOF is authoritative. A sequence_end_code can
        // be observed while more PSS data is still buffered, and a decoder
        // failure before producer EOF may still recover on a later sequence.
        const bool producerEnded =
            g_mpeg_stub_state.currentCdStreamEofSeen &&
            playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration;
        const bool ended = producerEnded &&
                           (playback.streamEnded || (playback.decoderFailed && playback.sawInput));
        const uint64_t presentationEnd = playback.presentationEndTickQ32;
        const uint64_t currentTickQ32 = runtime != nullptr
                                            ? (runtime->eeScheduler().currentVSyncTick() << 32u)
                                            : std::numeric_limits<uint64_t>::max();
        const bool presentationComplete =
            presentationEnd == std::numeric_limits<uint64_t>::max() ||
            currentTickQ32 >= presentationEnd;

        if (g_mpeg_stub_state.isEndTraceCount < 16u)
        {
            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[MPEG:IsEnd] mpeg=0x" << std::hex << mpegAddr << std::dec
                          << " ended=" << ended
                          << " producerEof=" << producerEnded
                          << " seqEnd=" << playback.sawSequenceEnd
                          << " streamEnded=" << playback.streamEnded
                          << " presentationComplete=" << presentationComplete
                          << " frames=" << playback.decodedFrames.size()
                          << " sawInput=" << playback.sawInput << std::endl;
            });
            ++g_mpeg_stub_state.isEndTraceCount;
        }

        setReturnS32(ctx, (ended && playback.decodedFrames.empty() && presentationComplete) ? 1 : 0);
    }

    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        const MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        setReturnS32(ctx, playback.decodedFrames.empty() ? 1 : 0);
    }

    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t param_1 = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(param_1);
            MpegPlaybackState resetState = makeFreshPlaybackStatePreservingConfig(playback);
            if (playback.streamEnded || playback.decoderFailed)
            {
                resetState.sawInput = true;
                resetState.streamEnded = true;
                resetState.cdStreamGeneration = playback.cdStreamGeneration;
            }
            playback = std::move(resetState);
        }
        uint8_t *base = getMemPtr(rdram, param_1);
        if (!base)
        {
            return;
        }
        uint32_t inner = *reinterpret_cast<uint32_t *>(base + 0x40);
        if (inner == 0u)
            return;
        mpegGuestWrite32(rdram, param_1 + 0x00u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x04u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08u, 0u);
        mpegGuestWrite32(rdram, inner + 0x00, 0u);
        mpegGuestWrite32(rdram, inner + 0x04, 0u);
        mpegGuestWrite32(rdram, inner + 0x08, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08, 0u);
        mpegGuestWrite32(rdram, inner + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, inner + 0xAC, 0u);
        mpegGuestWrite32(rdram, 0x171904u, 0u);
    }

    void sceMpegResetDefaultPtsGap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 0);
    }

    void sceMpegSetDecodeMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t mode = getRegU32(ctx, 5);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        getPlaybackState(mpegAddr).decodeMode = mode;
        setReturnS32(ctx, 0);
    }

    void sceMpegSetDefaultPtsGap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 0);
    }

    void sceMpegSetImageBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageBufferAddr = getRegU32(ctx, 5);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        getPlaybackState(mpegAddr).imageBufferAddr = imageBufferAddr;
        setReturnS32(ctx, 0);
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_audio_stream.cpp -----
#include "ps2_audio_stream.h"

#include "ps2_host_backend.h"
#include "runtime/gs/gs_capture_hook.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

Spu2FrameRing::Spu2FrameRing(size_t capacityFrames, size_t prebufferFrames, size_t maxLatencyFrames, size_t targetLatencyFrames)
    : m_samples((capacityFrames + 1u) * 2u),
      m_capacity(capacityFrames + 1u),
      m_prebuffer(std::min(prebufferFrames, capacityFrames)),
      m_maxLatency(std::min(maxLatencyFrames, capacityFrames)),
      m_targetLatency(std::min(targetLatencyFrames, capacityFrames))
{
}

size_t Spu2FrameRing::available() const noexcept
{
    const size_t write = m_writeIndex.load(std::memory_order_acquire);
    const size_t read = m_readIndex.load(std::memory_order_acquire);
    return (write + m_capacity - read) % m_capacity;
}

size_t Spu2FrameRing::push(const int16_t *samples, size_t frames)
{
    const size_t write = m_writeIndex.load(std::memory_order_relaxed);
    const size_t read = m_readIndex.load(std::memory_order_acquire);
    const size_t free = m_capacity - 1u - (write + m_capacity - read) % m_capacity;
    const size_t count = std::min(frames, free);
    for (size_t i = 0; i < count;)
    {
        const size_t index = (write + i) % m_capacity;
        const size_t run = std::min(count - i, m_capacity - index);
        std::memcpy(&m_samples[index * 2u], samples + i * 2u, run * 2u * sizeof(int16_t));
        i += run;
    }
    m_writeIndex.store((write + count) % m_capacity, std::memory_order_release);
    return count;
}

size_t Spu2FrameRing::pop(int16_t *out, size_t frames)
{
    size_t read = m_readIndex.load(std::memory_order_relaxed);
    const size_t write = m_writeIndex.load(std::memory_order_acquire);
    size_t queued = (write + m_capacity - read) % m_capacity;

    if (m_starving && queued < m_prebuffer)
    {
        std::memset(out, 0, frames * 2u * sizeof(int16_t));
        return 0u;
    }
    m_starving = false;

    if (queued > m_maxLatency)
    {
        m_latencyDroppedFrames.fetch_add(queued - m_maxLatency, std::memory_order_relaxed);
        read = (read + queued - m_maxLatency) % m_capacity;
        queued = m_maxLatency;
    }

    // Playback rate: 1.0 within 10% of the target, otherwise up to 5% faster (queue long) or slower
    // (queue short). The rate only moves with the fill level, so steady producers converge quietly.
    double ratio = 1.0;
    if (m_targetLatency != 0u)
    {
        constexpr double kDeadBand = 0.1;
        constexpr double kMaxDeviation = 0.05;
        const double deviation = (static_cast<double>(queued) - static_cast<double>(m_targetLatency)) /
                                 static_cast<double>(m_targetLatency);
        if (deviation > kDeadBand || deviation < -kDeadBand)
            ratio = 1.0 + std::clamp(deviation, -1.0, 1.0) * kMaxDeviation;
    }

    size_t produced = 0u;
    double phase = (ratio == 1.0) ? 0.0 : m_phase;
    while (produced < frames)
    {
        const size_t base = static_cast<size_t>(phase);
        const double frac = phase - static_cast<double>(base);
        if (base >= queued || (frac > 0.0 && base + 1u >= queued))
            break;
        const size_t index0 = (read + base) % m_capacity;
        const size_t index1 = (read + base + 1u) % m_capacity;
        for (size_t channel = 0; channel < 2u; ++channel)
        {
            const int16_t s0 = m_samples[index0 * 2u + channel];
            const int16_t s1 = (frac > 0.0) ? m_samples[index1 * 2u + channel] : s0;
            out[produced * 2u + channel] = static_cast<int16_t>(std::lrint(s0 + (s1 - s0) * frac));
        }
        ++produced;
        phase += ratio;
    }
    size_t consumed = static_cast<size_t>(phase);
    if (consumed > queued)
        consumed = queued;
    m_phase = (ratio == 1.0) ? 0.0 : phase - static_cast<double>(consumed);
    m_readIndex.store((read + consumed) % m_capacity, std::memory_order_release);

    if (produced < frames)
    {
        std::memset(out + produced * 2u, 0, (frames - produced) * 2u * sizeof(int16_t));
        m_starving = true;
        m_phase = 0.0;
        m_underruns.fetch_add(1u, std::memory_order_relaxed);
    }
    return produced;
}

namespace
{
    constexpr unsigned int kSpu2SampleRate = 48000u;
    // 250 ms of headroom, 40 ms to (re)start, playback rate held around 100 ms of queue, and never more
    // than 200 ms behind the game. A 5% rate swing covers the few percent the IOP's emulated 48 kHz
    // drifts from the device (fast at the title, slow when the EE misses vblanks) without cutting audio.
    constexpr size_t kRingFrames = kSpu2SampleRate / 4u;
    constexpr size_t kPrebufferFrames = kSpu2SampleRate / 25u;
    constexpr size_t kTargetLatencyFrames = kSpu2SampleRate / 10u;
    constexpr size_t kMaxLatencyFrames = kSpu2SampleRate / 5u;

    // raylib audio callbacks carry no user pointer.
    std::atomic<Spu2FrameRing *> g_activeRing{nullptr};

#if !defined(PLATFORM_VITA)
    void fillHostAudio(void *buffer, unsigned int frames)
    {
        Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);
        if (!ring)
        {
            std::memset(buffer, 0, static_cast<size_t>(frames) * 2u * sizeof(int16_t));
            return;
        }
        ring->pop(static_cast<int16_t *>(buffer), frames);
    }
#endif
}

namespace
{
    std::atomic<uint64_t> g_pushedFrames{0};
}

uint64_t spu2AudioPushedFrames()
{
    return g_pushedFrames.load(std::memory_order_relaxed);
}

uint64_t spu2AudioUnderruns()
{
    const Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);
    return ring ? ring->underruns() : 0u;
}

uint64_t spu2AudioLatencyDroppedFrames()
{
    const Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);
    return ring ? ring->latencyDroppedFrames() : 0u;
}

struct Spu2AudioOutput::Impl
{
    Spu2FrameRing ring{kRingFrames, kPrebufferFrames, kMaxLatencyFrames, kTargetLatencyFrames};
    bool started = false;
    bool unavailable = false;
#if !defined(PLATFORM_VITA)
    AudioStream stream{};
#endif

    void start()
    {
#if defined(PLATFORM_VITA)
        unavailable = true;
#else
        // The device is opened with the window; until then audio is dropped, like on a muted TV.
        if (!IsAudioDeviceReady())
            return;
        stream = LoadAudioStream(kSpu2SampleRate, 16u, 2u);
        if (!IsAudioStreamValid(stream))
        {
            unavailable = true;
            return;
        }
        g_activeRing.store(&ring, std::memory_order_release);
        SetAudioStreamCallback(stream, &fillHostAudio);
        PlayAudioStream(stream);
        started = true;
#endif
    }

    ~Impl()
    {
#if !defined(PLATFORM_VITA)
        if (started)
        {
            StopAudioStream(stream);
            g_activeRing.store(nullptr, std::memory_order_release);
            UnloadAudioStream(stream);
        }
#endif
    }
};

Spu2AudioOutput::Spu2AudioOutput() : m_impl(std::make_unique<Impl>())
{
}

Spu2AudioOutput::~Spu2AudioOutput() = default;

namespace
{
    // PS2X_AUDIO_CAPTURE=<file.wav> records the SPU2 mix as the runtime produces it, independent
    // of the host device, so audio regressions can be compared offline.
    class Spu2WavCapture
    {
    public:
        Spu2WavCapture()
        {
            const char *path = std::getenv("PS2X_AUDIO_CAPTURE");
            if (!path || !*path)
                return;
            m_file = std::fopen(path, "wb");
            if (!m_file)
            {
                std::fprintf(stderr, "[audio] PS2X_AUDIO_CAPTURE: cannot open '%s' for writing\n", path);
                return;
            }
            writeHeader();
        }

        ~Spu2WavCapture()
        {
            if (m_file)
                std::fclose(m_file);
        }

        void append(const int16_t *samples, size_t frames)
        {
            if (!m_file || frames == 0u)
                return;
            std::fwrite(samples, sizeof(int16_t) * 2u, frames, m_file);
            m_dataBytes += static_cast<uint32_t>(frames * sizeof(int16_t) * 2u);
            // Keep the header valid so a killed process still leaves a playable file.
            writeHeader();
            std::fseek(m_file, 0, SEEK_END);
        }

    private:
        static void put32(uint8_t *p, uint32_t v)
        {
            p[0] = static_cast<uint8_t>(v);
            p[1] = static_cast<uint8_t>(v >> 8u);
            p[2] = static_cast<uint8_t>(v >> 16u);
            p[3] = static_cast<uint8_t>(v >> 24u);
        }

        void writeHeader()
        {
            uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
                             16, 0, 0, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 16, 0,
                             'd', 'a', 't', 'a', 0, 0, 0, 0};
            put32(h + 4, 36u + m_dataBytes);
            put32(h + 24, kSpu2SampleRate);
            put32(h + 28, kSpu2SampleRate * 4u);
            put32(h + 40, m_dataBytes);
            std::fseek(m_file, 0, SEEK_SET);
            std::fwrite(h, 1, sizeof(h), m_file);
        }

        std::FILE *m_file = nullptr;
        uint32_t m_dataBytes = 0u;
    };
}

void Spu2AudioOutput::submit(const int16_t *samples, size_t frames)
{
    static Spu2WavCapture capture;
    capture.append(samples, frames);
    if (!m_impl->started && !m_impl->unavailable)
        m_impl->start();
    if (m_impl->started)
    {
        g_pushedFrames.fetch_add(frames, std::memory_order_relaxed);
        // 录像开启时同步喂音频轨；未录像时为单次原子读空操作（hook 内部判空）。
        // 宿主流按 kSpu2SampleRate/2ch 打开，与源同率同声道，remap 为直通 no-op。
        ps2x::GsCaptureHook::instance().onAudioPcmS16(samples, frames);
        m_impl->ring.push(samples, frames);
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_audio_stream.h -----
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Single-producer/single-consumer ring of stereo 16-bit frames: the IOP mixes into it on the EE
// thread and the host audio callback drains it, so neither side ever blocks the other.
class Spu2FrameRing
{
public:
    // `targetLatencyFrames` (0 disables it) makes the consumer resample toward that fill level: the IOP
    // mixes at 48 kHz of *emulated* time, which runs a few percent fast or slow against the device,
    // so a fixed rate would alternate between skipping audio and running dry.
    Spu2FrameRing(size_t capacityFrames, size_t prebufferFrames, size_t maxLatencyFrames, size_t targetLatencyFrames = 0u);

    // Producer side. Frames that do not fit are dropped: the host is behind and old audio is stale anyway.
    size_t push(const int16_t *samples, size_t frames);

    // Consumer side. Always fills `frames`, padding with silence. After running dry it waits for
    // `prebufferFrames` before resuming, so a slow producer gives gaps instead of a buzz of tiny chunks;
    // beyond `maxLatencyFrames` queued, the oldest frames are skipped to keep audio in sync. With a
    // target latency, playback speeds up or slows down by up to 5% to hold the queue near it.
    // Returns the frames produced.
    size_t pop(int16_t *out, size_t frames);

    [[nodiscard]] size_t available() const noexcept;
    [[nodiscard]] uint64_t underruns() const noexcept { return m_underruns.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t latencyDroppedFrames() const noexcept { return m_latencyDroppedFrames.load(std::memory_order_relaxed); }

private:
    std::vector<int16_t> m_samples;
    size_t m_capacity;
    size_t m_prebuffer;
    size_t m_maxLatency;
    size_t m_targetLatency;
    double m_phase = 0.0; // fractional read position for resampling
    std::atomic<size_t> m_readIndex{0};
    std::atomic<size_t> m_writeIndex{0};
    bool m_starving = true;
    std::atomic<uint64_t> m_underruns{0};
    std::atomic<uint64_t> m_latencyDroppedFrames{0};
};

// Counters of the active host audio ring for the perf log: callbacks that found it empty, and frames
// skipped because the game ran more than the latency budget ahead of the device. Both are audible.
uint64_t spu2AudioPushedFrames();
uint64_t spu2AudioUnderruns();
uint64_t spu2AudioLatencyDroppedFrames();

// Plays SPU2 output through the host audio device.
class Spu2AudioOutput
{
public:
    Spu2AudioOutput();
    ~Spu2AudioOutput();

    Spu2AudioOutput(const Spu2AudioOutput &) = delete;
    Spu2AudioOutput &operator=(const Spu2AudioOutput &) = delete;

    void submit(const int16_t *samples, size_t frames);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_ffmpeg_config.h -----
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    // 分库运行期 DLL 探针结果
    struct FfmpegDllProbeResult
    {
        bool compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
        bool avcodec = false;
        bool avformat = false;
        bool avutil = false;
        bool swscale = false;
        bool swresample = false;

        bool hasCoreIpu() const noexcept { return compiledWithFfmpeg && avcodec && avutil; }
        bool hasCoreVideo() const noexcept { return compiledWithFfmpeg && avcodec && avutil && swscale; }
        bool hasCoreAudio() const noexcept { return compiledWithFfmpeg && avutil && swresample; }
        bool hasCoreRecord() const noexcept { return compiledWithFfmpeg && avcodec && avformat && avutil && swscale; }
        bool allCoreReady() const noexcept { return hasCoreRecord() && swresample; }
    };

    struct FfmpegRuntimeConfig
    {
        FfmpegDllProbeResult dllProbe{};

        // ① IPU FFmpeg 快路径开关（PS2X_IPU_FFMPEG_DECODE，默认 0）
        bool ipuFfmpegDecode = false;
        // ① IPU 手写 vs FFmpeg 逐像素 A/B 对照开关（PS2X_IPU_FFMPEG_AB_VERIFY，默认 0）
        bool ipuFfmpegAbVerify = false;

        // ② MPEG 零拷贝帧池开关（PS2X_MPEG_ZERO_COPY，默认 0）
        bool mpegZeroCopy = false;
        // ② MPEG 性能诊断计数日志开关（PS2X_MPEG_PERF_LOG，默认 0）
        bool mpegPerfLog = false;

        // ③ 音频 libswresample 重采样开关（PS2X_AUDIO_SWR_RESAMPLE，默认 0）
        bool audioSwrResample = false;
        // ③ 音频重采样 A/B 校验开关（PS2X_AUDIO_SWR_AB_VERIFY，默认 0；无 FFmpeg 强制 false）
        bool audioSwrAbVerify = false;

        // ④ 录像开关与目标路径（PS2X_RECORD_MP4，默认 0）
        bool recordEnabled = false;
        std::string recordPath;
        // ④ 录像码率（PS2X_RECORD_BITRATE，默认 4 Mbps）
        int64_t recordBitrate = 4000000;
        // ④ 录像编码线程数（PS2X_RECORD_THREADS，2C4T 默认 1，钳制 [1, 2]）
        int recordThreads = 1;
        // ④ 截图落盘目录（PS2X_SCREENSHOT_DIR，默认 "captures"；无 FFmpeg 仍走 24-bit BMP）
        std::string screenshotDir = "captures";
    };

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();
    void reloadFfmpegRuntimeConfig();
    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult);
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp -----
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/version_major.h>
#include <libavformat/version_major.h>
#include <libavutil/version.h>
#include <libswresample/version_major.h>
#include <libswscale/version_major.h>
}
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ps2x
{
    namespace
    {
        std::mutex g_cfgMutex;
        FfmpegRuntimeConfig g_cfg{};
        bool g_cfgLoaded = false;
        std::optional<FfmpegDllProbeResult> g_probeOverride;

        std::string readEnvString(const char *name)
        {
            std::string out;
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
            {
                out.assign(buf);
                std::free(buf);
            }
#else
            if (const char *v = std::getenv(name); v != nullptr)
            {
                out.assign(v);
            }
#endif
            return out;
        }

        bool parseEnvBool(const char *name, bool defaultVal = false)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            return v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON";
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultVal, int64_t minVal, int64_t maxVal)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            char *end = nullptr;
            const long long parsed = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str())
            {
                return defaultVal;
            }
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        bool isForceMissingDll(const std::string &forceMissingCsv, const char *libName)
        {
            if (forceMissingCsv.empty())
            {
                return false;
            }
            if (forceMissingCsv == "all" || forceMissingCsv == "1")
            {
                return true;
            }
            return forceMissingCsv.find(libName) != std::string::npos;
        }

        bool probeSingleDll(const char *baseName, int majorVersion, const std::string &forceMissingCsv)
        {
            if (isForceMissingDll(forceMissingCsv, baseName))
            {
                return false;
            }
#if !PS2X_HAS_FFMPEG
            (void)majorVersion;
            return false;
#elif defined(_WIN32)
            std::string versioned = std::string(baseName) + "-" + std::to_string(majorVersion) + ".dll";
            std::string plain = std::string(baseName) + ".dll";
            const char *candidates[2] = {versioned.c_str(), plain.c_str()};
            for (const char *name : candidates)
            {
                if (GetModuleHandleA(name) != nullptr)
                {
                    return true;
                }
                HMODULE h = LoadLibraryExA(name, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (h != nullptr)
                {
                    FreeLibrary(h);
                    return true;
                }
            }
            return false;
#else
            (void)majorVersion;
            return true;
#endif
        }

        FfmpegDllProbeResult runDllProbeLocked()
        {
            if (g_probeOverride.has_value())
            {
                return *g_probeOverride;
            }
            FfmpegDllProbeResult r{};
            r.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
            if (!r.compiledWithFfmpeg)
            {
                return r;
            }
            const std::string forceMissing = readEnvString("PS2X_FFMPEG_FORCE_MISSING_DLL");
#if PS2X_HAS_FFMPEG
            r.avcodec = probeSingleDll("avcodec", LIBAVCODEC_VERSION_MAJOR, forceMissing);
            r.avformat = probeSingleDll("avformat", LIBAVFORMAT_VERSION_MAJOR, forceMissing);
            r.avutil = probeSingleDll("avutil", LIBAVUTIL_VERSION_MAJOR, forceMissing);
            r.swscale = probeSingleDll("swscale", LIBSWSCALE_VERSION_MAJOR, forceMissing);
            r.swresample = probeSingleDll("swresample", LIBSWRESAMPLE_VERSION_MAJOR, forceMissing);
#else
            (void)forceMissing;
#endif
            return r;
        }

        FfmpegRuntimeConfig buildConfigLocked()
        {
            FfmpegRuntimeConfig cfg{};
            cfg.dllProbe = runDllProbeLocked();

            cfg.ipuFfmpegDecode = cfg.dllProbe.hasCoreIpu() && parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            cfg.ipuFfmpegAbVerify = cfg.ipuFfmpegDecode && parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);

            cfg.mpegZeroCopy = cfg.dllProbe.hasCoreVideo() && parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            cfg.mpegPerfLog = parseEnvBool("PS2X_MPEG_PERF_LOG", false);

            cfg.audioSwrResample = cfg.dllProbe.hasCoreAudio() && parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            cfg.audioSwrAbVerify = cfg.audioSwrResample && parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);

            const std::string recEnv = readEnvString("PS2X_RECORD_MP4");
            if (cfg.dllProbe.hasCoreRecord() && !recEnv.empty() && recEnv != "0" && recEnv != "false")
            {
                cfg.recordEnabled = true;
                cfg.recordPath = (recEnv == "1" || recEnv == "true" || recEnv == "on") ? std::string{} : recEnv;
            }
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const std::string shotDir = readEnvString("PS2X_SCREENSHOT_DIR");
            cfg.screenshotDir = (!shotDir.empty() && shotDir != "0") ? shotDir : "captures";
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfgLoaded)
        {
            g_cfg = buildConfigLocked();
            g_cfgLoaded = true;
        }
        return g_cfg;
    }

    void reloadFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }

    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult)
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_probeOverride = overrideResult;
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h -----
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

struct AVFrame;

namespace ps2x
{
    struct MpegPerfSample
    {
        uint64_t framesPushed = 0;
        uint64_t framesPopped = 0;
        uint64_t framesDirectRaw8 = 0;
        uint64_t framesConvertedRgba = 0;
        uint64_t swsRebuilds = 0;
        uint64_t fallbackCount = 0;
        uint64_t totalConvertUs = 0;
    };

    // 固定容量预分配 AVFrame 环形池 + SwsContext 缓存 + YUV 直通打包器。
    // 受环境变量 PS2X_MPEG_ZERO_COPY（默认 0）控制；不支持的像素格式或边界异常返回 false 由 MPEG.cpp 回退旧路径。
    class MpegZeroCopyPipeline
    {
    public:
        static constexpr size_t kRingCapacity = 4;

        MpegZeroCopyPipeline();
        ~MpegZeroCopyPipeline();

        MpegZeroCopyPipeline(const MpegZeroCopyPipeline &) = delete;
        MpegZeroCopyPipeline &operator=(const MpegZeroCopyPipeline &) = delete;

        // 是否启用零拷贝路径（编译期含 FFmpeg 且 PS2X_MPEG_ZERO_COPY=1）
        bool enabled() const noexcept;

        // 清空队列中尚未消费的帧（对应 sceMpegFlush / sceMpegClearRefBuff），不释放预分配槽位
        void resetQueue();

        size_t queuedCount() const noexcept { return m_count; }
        bool isEmpty() const noexcept { return m_count == 0; }
        bool isFull() const noexcept { return m_count >= kRingCapacity; }

        // 零分配接管刚解码出的 AVFrame（内部用 av_frame_move_ref 移入环形槽位，保留 PTS/DTS）
        // 队列满时返回 false（不覆盖未消费帧，维持 ref buffer 背压语义）。
        bool pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts);

        // 查看队首帧（不弹出），用于查询宽高/PTS
        const AVFrame *peekFront(int64_t *outPts = nullptr, int64_t *outDts = nullptr) const;

        // 直接从队首 YUV420P AVFrame 打包 PS2 RAW8 宏块（16x16 Y + 8x8 Cb + 8x8 Cr = 384B/MB），
        // 完全跳过 swscale 与 RGBA 转换。支持 RAW8xy 局部区域（mbX, mbY, mbW, mbH）。
        bool extractFrontRaw8(uint8_t *dstBuffer, size_t dstBytes,
                              uint32_t startMbX, uint32_t startMbY,
                              uint32_t mbWidth, uint32_t mbHeight);

        // 仅当调用 sceMpegGetPicture 需要 RGBA32 时，复用缓存 SwsContext 一次性写入目标缓冲区
        bool convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                  int dstWidth, int dstHeight, uint8_t fixedAlpha = 0x80u);

        // 弹出并 unref 队首槽位
        void popFront();

        MpegPerfSample perfSample() const noexcept { return m_perf; }

    private:
        struct Slot
        {
            AVFrame *frame = nullptr;
            int64_t pts = 0;
            int64_t dts = 0;
            bool occupied = false;
        };

        struct SwsCache;
        std::unique_ptr<SwsCache> m_swsCache;
        std::array<Slot, kRingCapacity> m_ring{};
        size_t m_head = 0;
        size_t m_tail = 0;
        size_t m_count = 0;
        MpegPerfSample m_perf{};
    };
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp -----
#include "runtime/ps2_mpeg_frame_pool.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}
#endif

namespace ps2x
{
    struct MpegZeroCopyPipeline::SwsCache
    {
#if PS2X_HAS_FFMPEG
        SwsContext *ctx = nullptr;
        int srcW = 0;
        int srcH = 0;
        AVPixelFormat srcFmt = AV_PIX_FMT_NONE;
        int dstW = 0;
        int dstH = 0;
        AVPixelFormat dstFmt = AV_PIX_FMT_NONE;
        int flags = 0;
#endif
        ~SwsCache()
        {
#if PS2X_HAS_FFMPEG
            if (ctx != nullptr)
            {
                sws_freeContext(ctx);
                ctx = nullptr;
            }
#endif
        }
    };

    MpegZeroCopyPipeline::MpegZeroCopyPipeline()
        : m_swsCache(std::make_unique<SwsCache>())
    {
#if PS2X_HAS_FFMPEG
        // 启动时一次性预分配 4 个 AVFrame 壳体，避免播放期间每帧 av_frame_alloc/free
        for (auto &slot : m_ring)
            slot.frame = av_frame_alloc();
#endif
    }

    MpegZeroCopyPipeline::~MpegZeroCopyPipeline()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.frame != nullptr)
            {
                av_frame_free(&slot.frame);
                slot.frame = nullptr;
            }
        }
#endif
    }

    bool MpegZeroCopyPipeline::enabled() const noexcept
    {
#if PS2X_HAS_FFMPEG
        return getFfmpegRuntimeConfig().mpegZeroCopy;
#else
        return false;
#endif
    }

    void MpegZeroCopyPipeline::resetQueue()
    {
#if PS2X_HAS_FFMPEG
        for (auto &slot : m_ring)
        {
            if (slot.frame != nullptr)
                av_frame_unref(slot.frame);
            slot.pts = 0;
            slot.dts = 0;
            slot.occupied = false;
        }
#endif
        m_head = 0;
        m_tail = 0;
        m_count = 0;
    }

    bool MpegZeroCopyPipeline::pushDecodedFrame(AVFrame *decodedFrame, int64_t pts, int64_t dts)
    {
#if !PS2X_HAS_FFMPEG
        (void)decodedFrame;
        (void)pts;
        (void)dts;
        return false;
#else
        if (!enabled() || decodedFrame == nullptr || isFull())
            return false;

        Slot &slot = m_ring[m_tail];
        if (slot.frame == nullptr)
        {
            slot.frame = av_frame_alloc();
            if (slot.frame == nullptr)
                return false;
        }

        // 零拷贝引用转移：仅转移 AVBufferRef 引用计数，不复制像素数据
        av_frame_unref(slot.frame);
        av_frame_move_ref(slot.frame, decodedFrame);
        slot.pts = pts;
        slot.dts = dts;
        slot.occupied = true;

        m_tail = (m_tail + 1u) % kRingCapacity;
        ++m_count;
        ++m_perf.framesPushed;
        return true;
#endif
    }

    const AVFrame *MpegZeroCopyPipeline::peekFront(int64_t *outPts, int64_t *outDts) const
    {
        if (m_count == 0)
            return nullptr;
        const Slot &slot = m_ring[m_head];
        if (!slot.occupied || slot.frame == nullptr)
            return nullptr;
        if (outPts != nullptr)
            *outPts = slot.pts;
        if (outDts != nullptr)
            *outDts = slot.dts;
        return slot.frame;
    }

    bool MpegZeroCopyPipeline::extractFrontRaw8(uint8_t *dstBuffer, size_t dstBytes,
                                                uint32_t startMbX, uint32_t startMbY,
                                                uint32_t mbWidth, uint32_t mbHeight)
    {
#if !PS2X_HAS_FFMPEG
        (void)dstBuffer;
        (void)dstBytes;
        (void)startMbX;
        (void)startMbY;
        (void)mbWidth;
        (void)mbHeight;
        return false;
#else
        if (!enabled() || dstBuffer == nullptr || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P))
        {
            // 非 YUV420P 格式安全回退旧路径
            ++m_perf.fallbackCount;
            return false;
        }

        const size_t totalMbs = static_cast<size_t>(mbWidth) * static_cast<size_t>(mbHeight);
        if (dstBytes < totalMbs * 384u)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const int frameW = f->width;
        const int frameH = f->height;
        const int chromaW = (frameW + 1) / 2;
        const int chromaH = (frameH + 1) / 2;

        // 按 PS2 RAW8 宏块顺序（每块 256B Y + 64B Cb + 64B Cr）直接从 YUV 平面切出，零 swscale 开销
        uint8_t *out = dstBuffer;
        for (uint32_t my = 0; my < mbHeight; ++my)
        {
            for (uint32_t mx = 0; mx < mbWidth; ++mx)
            {
                const int px = static_cast<int>((startMbX + mx) * 16u);
                const int py = static_cast<int>((startMbY + my) * 16u);

                // 16x16 Luma
                for (int y = 0; y < 16; ++y)
                {
                    const int sy = std::min(py + y, frameH - 1);
                    const uint8_t *srcRow = f->data[0] + sy * f->linesize[0];
                    if (px + 16 <= frameW)
                    {
                        std::memcpy(out, srcRow + px, 16u);
                    }
                    else
                    {
                        for (int x = 0; x < 16; ++x)
                            out[x] = srcRow[std::min(px + x, frameW - 1)];
                    }
                    out += 16;
                }

                // 8x8 Cb 与 8x8 Cr
                const int cx = px / 2;
                const int cy = py / 2;
                for (int plane = 1; plane <= 2; ++plane)
                {
                    for (int y = 0; y < 8; ++y)
                    {
                        const int sy = std::min(cy + y, chromaH - 1);
                        const uint8_t *srcRow = f->data[plane] + sy * f->linesize[plane];
                        if (cx + 8 <= chromaW)
                        {
                            std::memcpy(out, srcRow + cx, 8u);
                        }
                        else
                        {
                            for (int x = 0; x < 8; ++x)
                                out[x] = srcRow[std::min(cx + x, chromaW - 1)];
                        }
                        out += 8;
                    }
                }
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        m_perf.totalConvertUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        ++m_perf.framesDirectRaw8;
        return true;
#endif
    }

    bool MpegZeroCopyPipeline::convertFrontToRgba32(uint8_t *dstRgba, int dstStrideBytes,
                                                    int dstWidth, int dstHeight, uint8_t fixedAlpha)
    {
#if !PS2X_HAS_FFMPEG
        (void)dstRgba;
        (void)dstStrideBytes;
        (void)dstWidth;
        (void)dstHeight;
        (void)fixedAlpha;
        return false;
#else
        if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 || m_count == 0)
            return false;

        const AVFrame *f = m_ring[m_head].frame;
        if (f == nullptr || f->width <= 0 || f->height <= 0)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 同分辨率时用 SWS_POINT 跳过缩放滤波；需要缩放时用 SWS_FAST_BILINEAR 适配 2C4T
        const int swsFlags = (f->width == dstWidth && f->height == dstHeight) ? SWS_POINT : SWS_FAST_BILINEAR;

        if (m_swsCache->ctx == nullptr ||
            m_swsCache->srcW != f->width || m_swsCache->srcH != f->height ||
            m_swsCache->srcFmt != srcFmt ||
            m_swsCache->dstW != dstWidth || m_swsCache->dstH != dstHeight ||
            m_swsCache->dstFmt != AV_PIX_FMT_RGBA || m_swsCache->flags != swsFlags)
        {
            m_swsCache->ctx = sws_getCachedContext(
                m_swsCache->ctx,
                f->width, f->height, srcFmt,
                dstWidth, dstHeight, AV_PIX_FMT_RGBA,
                swsFlags, nullptr, nullptr, nullptr);
            if (m_swsCache->ctx == nullptr)
            {
                ++m_perf.fallbackCount;
                return false;
            }
            m_swsCache->srcW = f->width;
            m_swsCache->srcH = f->height;
            m_swsCache->srcFmt = srcFmt;
            m_swsCache->dstW = dstWidth;
            m_swsCache->dstH = dstHeight;
            m_swsCache->dstFmt = AV_PIX_FMT_RGBA;
            m_swsCache->flags = swsFlags;
            ++m_perf.swsRebuilds;
        }

        const auto t0 = std::chrono::steady_clock::now();
        uint8_t *dstData[4] = {dstRgba, nullptr, nullptr, nullptr};
        int dstLinesize[4] = {dstStrideBytes, 0, 0, 0};

        const int outH = sws_scale(m_swsCache->ctx, f->data, f->linesize, 0, f->height, dstData, dstLinesize);
        if (outH != dstHeight)
        {
            ++m_perf.fallbackCount;
            return false;
        }

        // 若目标需要 PS2 0x80 Alpha，原地修正 Alpha 通道，避免额外整帧拷贝
        if (fixedAlpha != 0xFFu)
        {
            for (int y = 0; y < dstHeight; ++y)
            {
                uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(dstStrideBytes);
                for (int x = 0; x < dstWidth; ++x)
                    row[x * 4 + 3] = fixedAlpha;
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        m_perf.totalConvertUs += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        ++m_perf.framesConvertedRgba;
        return true;
#endif
    }

    void MpegZeroCopyPipeline::popFront()
    {
        if (m_count == 0)
            return;
#if PS2X_HAS_FFMPEG
        Slot &slot = m_ring[m_head];
        if (slot.frame != nullptr)
            av_frame_unref(slot.frame);
        slot.occupied = false;
#endif
        m_head = (m_head + 1u) % kRingCapacity;
        --m_count;
        ++m_perf.framesPopped;
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_audio_resampler.h -----
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ps2x
{
    struct AudioResampleAbMetrics
    {
        double rmsDiff = 0.0;
        int32_t maxAbsDiff = 0;
        bool passed = true;
    };

    // 基于 libswresample 的可选 PCM 重采样器（默认关闭，PS2X_AUDIO_SWR_RESAMPLE=1 开启）。
    // 仅处理已解码的 S16 PCM（VAG 解码与 SPU2 混音严格保留手写）。
    class Ps2AudioResampler
    {
    public:
        // 将交织 S16 PCM 从 srcRate/srcChannels 重采样到 dstRate/dstChannels。
        // 失败或开关关闭时返回 false，调用方应直接回退手写重采样/原始样本。
        static bool resampleS16(const std::vector<int16_t> &srcPcm,
                                uint32_t srcRate, uint32_t srcChannels,
                                uint32_t dstRate, uint32_t dstChannels,
                                std::vector<int16_t> &dstPcm);

        // 手写线性重采样参考实现（用于回退与 A/B 基准对比）
        static void resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                               uint32_t srcRate, uint32_t srcChannels,
                                               uint32_t dstRate, uint32_t dstChannels,
                                               std::vector<int16_t> &dstPcm);

        // A/B 误差对照（检查能量/峰值异常，防止声道交织错误或静音）
        static AudioResampleAbMetrics verifyAb(const std::vector<int16_t> &refPcm,
                                               const std::vector<int16_t> &swrPcm);
    };
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_audio_resampler.cpp -----
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cmath>
#include <iostream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#endif

namespace ps2x
{
    void Ps2AudioResampler::resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                                       uint32_t srcRate, uint32_t srcChannels,
                                                       uint32_t dstRate, uint32_t dstChannels,
                                                       std::vector<int16_t> &dstPcm)
    {
        dstPcm.clear();
        if (srcPcm.empty() || srcRate == 0 || dstRate == 0 || srcChannels == 0 || dstChannels == 0)
            return;

        const size_t srcFrames = srcPcm.size() / srcChannels;
        if (srcFrames == 0)
            return;

        const size_t dstFrames = std::max<size_t>(
            1u, static_cast<size_t>(std::llround(static_cast<double>(srcFrames) * dstRate / srcRate)));
        dstPcm.resize(dstFrames * dstChannels);

        const double step = static_cast<double>(srcRate) / static_cast<double>(dstRate);
        for (size_t i = 0; i < dstFrames; ++i)
        {
            const double pos = static_cast<double>(i) * step;
            const size_t idx0 = std::min(static_cast<size_t>(pos), srcFrames - 1u);
            const size_t idx1 = std::min(idx0 + 1u, srcFrames - 1u);
            const double frac = pos - static_cast<double>(idx0);

            for (uint32_t ch = 0; ch < dstChannels; ++ch)
            {
                const uint32_t srcCh = std::min(ch, srcChannels - 1u);
                const double s0 = static_cast<double>(srcPcm[idx0 * srcChannels + srcCh]);
                const double s1 = static_cast<double>(srcPcm[idx1 * srcChannels + srcCh]);
                const int32_t val = static_cast<int32_t>(std::lround(s0 + (s1 - s0) * frac));
                dstPcm[i * dstChannels + ch] = static_cast<int16_t>(std::clamp(val, -32768, 32767));
            }
        }
    }

    AudioResampleAbMetrics Ps2AudioResampler::verifyAb(const std::vector<int16_t> &refPcm,
                                                       const std::vector<int16_t> &swrPcm)
    {
        AudioResampleAbMetrics m;
        const size_t n = std::min(refPcm.size(), swrPcm.size());
        if (n == 0)
        {
            m.passed = refPcm.empty() && swrPcm.empty();
            return m;
        }

        double sumSq = 0.0;
        double refEnergy = 0.0;
        double swrEnergy = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const int32_t r = refPcm[i];
            const int32_t s = swrPcm[i];
            const int32_t d = std::abs(r - s);
            if (d > m.maxAbsDiff)
                m.maxAbsDiff = d;
            sumSq += static_cast<double>(d) * static_cast<double>(d);
            refEnergy += static_cast<double>(r) * static_cast<double>(r);
            swrEnergy += static_cast<double>(s) * static_cast<double>(s);
        }
        m.rmsDiff = std::sqrt(sumSq / static_cast<double>(n));

        // 检查能量异常（例如全静音或声道错位导致的严重能量衰减）
        if (refEnergy > 1e6 && (swrEnergy < refEnergy * 0.25 || swrEnergy > refEnergy * 4.0))
            m.passed = false;
        return m;
    }

    bool Ps2AudioResampler::resampleS16(const std::vector<int16_t> &srcPcm,
                                        uint32_t srcRate, uint32_t srcChannels,
                                        uint32_t dstRate, uint32_t dstChannels,
                                        std::vector<int16_t> &dstPcm)
    {
#if !PS2X_HAS_FFMPEG
        (void)srcPcm;
        (void)srcRate;
        (void)srcChannels;
        (void)dstRate;
        (void)dstChannels;
        (void)dstPcm;
        return false;
#else
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.audioSwrResample)
            return false;

        if (srcPcm.empty() || srcRate == 0 || dstRate == 0 ||
            (srcChannels != 1 && srcChannels != 2) ||
            (dstChannels != 1 && dstChannels != 2))
            return false;

        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            dstPcm = srcPcm;
            return true;
        }

        // FFmpeg 7.x 使用 AVChannelLayout 新 API（避免已弃用的 channel_layout uint64 API）
        AVChannelLayout inLayout{};
        AVChannelLayout outLayout{};
        av_channel_layout_default(&inLayout, static_cast<int>(srcChannels));
        av_channel_layout_default(&outLayout, static_cast<int>(dstChannels));

        SwrContext *swr = nullptr;
        const int allocRet = swr_alloc_set_opts2(
            &swr,
            &outLayout, AV_SAMPLE_FMT_S16, static_cast<int>(dstRate),
            &inLayout, AV_SAMPLE_FMT_S16, static_cast<int>(srcRate),
            0, nullptr);
        av_channel_layout_uninit(&inLayout);
        av_channel_layout_uninit(&outLayout);

        if (allocRet < 0 || swr == nullptr)
            return false;

        if (swr_init(swr) < 0)
        {
            swr_free(&swr);
            return false;
        }

        const int srcFrames = static_cast<int>(srcPcm.size() / srcChannels);
        const int64_t delay = swr_get_delay(swr, static_cast<int64_t>(srcRate));
        const int maxOutFrames = static_cast<int>(
            av_rescale_rnd(delay + srcFrames, static_cast<int64_t>(dstRate), static_cast<int64_t>(srcRate), AV_ROUND_UP)) + 32;

        dstPcm.resize(static_cast<size_t>(maxOutFrames) * dstChannels);
        uint8_t *outPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data())};
        const uint8_t *inPtr[1] = {reinterpret_cast<const uint8_t *>(srcPcm.data())};

        const int converted = swr_convert(swr, outPtr, maxOutFrames, inPtr, srcFrames);
        if (converted < 0)
        {
            swr_free(&swr);
            dstPcm.clear();
            return false;
        }

        // Flush 滤波器尾部剩余样本，防止循环/短音效截断爆音
        int totalFrames = converted;
        const int remaining = maxOutFrames - totalFrames;
        if (remaining > 0)
        {
            uint8_t *tailPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data() + static_cast<size_t>(totalFrames) * dstChannels)};
            const int flushed = swr_convert(swr, tailPtr, remaining, nullptr, 0);
            if (flushed > 0)
                totalFrames += flushed;
        }
        swr_free(&swr);
        dstPcm.resize(static_cast<size_t>(totalFrames) * dstChannels);

        // 若开启 A/B 对照，异常能量漂移时自动回退手写参考结果
        if (cfg.audioSwrAbVerify)
        {
            std::vector<int16_t> refPcm;
            resampleS16LinearReference(srcPcm, srcRate, srcChannels, dstRate, dstChannels, refPcm);
            const auto metrics = verifyAb(refPcm, dstPcm);
            if (!metrics.passed)
            {
                std::cerr << "[Audio][A/B] swresample 能量异常 (rmsDiff=" << metrics.rmsDiff
                          << ")，已回退手写重采样" << std::endl;
                dstPcm = std::move(refPcm);
            }
        }

        return true;
#endif
    }
}
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ps2_recorder.h -----
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ps2x
{
    struct RecorderStats
    {
        uint64_t encodedVideoFrames = 0;
        uint64_t droppedVideoFrames = 0;
        uint64_t encodedAudioFrames = 0;
        bool active = false;
        std::string activeCodec;
        std::string outputPath;
    };

    // 后台线程视频录像（MP4/MKV）与单帧截图（PNG，无 FFmpeg 回退 BMP）模块。
    // 严格遵守 LGPL（不依赖 GPL libx264）、2C4T 线程上限与非阻塞背压（满队列丢帧）。
    class Ps2Recorder
    {
    public:
        Ps2Recorder();
        ~Ps2Recorder();

        Ps2Recorder(const Ps2Recorder &) = delete;
        Ps2Recorder &operator=(const Ps2Recorder &) = delete;

        // 按 PS2X_RECORD_MP4 配置自动启动（未开启或无 FFmpeg 时返回 false，不报错）
        bool startFromEnvIfEnabled(int width, int height, int fps = 60,
                                   uint32_t audioSampleRate = 0, uint32_t audioChannels = 0);

        // 显式启动录像；任何初始化失败均自动清理并返回 false（回退不录像）
        bool start(const std::string &outputPath, int width, int height, int fps,
                   int64_t bitrate, int threads,
                   uint32_t audioSampleRate = 0, uint32_t audioChannels = 0);

        // 停止录像并冲刷编码器与容器尾（确保 MP4 moov / MKV Cue 完整落盘）
        void stop();

        bool isRecording() const noexcept { return m_running.load(std::memory_order_acquire); }

        // Present 抓屏钩子（非阻塞）：队列满直接丢帧，绝不阻塞渲染线程。
        void submitVideoFrameRgba(const uint8_t *rgba, int width, int height, int strideBytes);

        // 可选音频轨钩子（交织 S16 PCM）
        void submitAudioPcmS16(const int16_t *pcm, size_t frameCount);

        // 单帧截图：优先 FFmpeg PNG 编码，无 FFmpeg 或编码失败自动回退无依赖 24-bit BMP
        static bool saveScreenshotRgba(const std::string &filePath,
                                       const uint8_t *rgba, int width, int height, int strideBytes);

        // 在 screenshotDir 下生成时间戳文件名（ext 如 ".mp4" / ".png"）
        static std::string makeTimestampedPath(const std::string &dir, const std::string &ext);

        RecorderStats stats() const;

    private:
        struct VideoSlot
        {
            std::vector<uint8_t> rgba;
            int width = 0;
            int height = 0;
            int64_t pts = 0;
            bool ready = false;
        };

        void workerLoop();

        struct Impl;
        std::unique_ptr<Impl> m_impl;

        static constexpr size_t kVideoQueueSlots = 3;
        std::mutex m_queueMutex;
        std::condition_variable m_queueCv;
        VideoSlot m_slots[kVideoQueueSlots];
        size_t m_readIdx = 0;
        size_t m_writeIdx = 0;
        size_t m_queuedCount = 0;

        std::atomic<bool> m_running{false};
        std::atomic<bool> m_stopRequested{false};
        std::atomic<uint64_t> m_encodedVideoFrames{0};
        std::atomic<uint64_t> m_droppedVideoFrames{0};
        std::atomic<uint64_t> m_encodedAudioFrames{0};
        int64_t m_nextVideoPts = 0;
        std::thread m_worker;
    };
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/ps2_recorder.cpp -----
#include "runtime/ps2_recorder.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

namespace ps2x
{
    namespace
    {
        // 无 FFmpeg 兜底：无外部依赖写入标准 24-bit BMP（自底向上）
        bool writeBmp24(const std::string &path, const uint8_t *rgba, int width, int height, int strideBytes)
        {
            if (rgba == nullptr || width <= 0 || height <= 0)
                return false;

            const uint32_t rowBytes = static_cast<uint32_t>(width) * 3u;
            const uint32_t padBytes = (4u - (rowBytes & 3u)) & 3u;
            const uint32_t bmpStride = rowBytes + padBytes;
            const uint32_t pixelBytes = bmpStride * static_cast<uint32_t>(height);
            const uint32_t fileSize = 54u + pixelBytes;

            uint8_t header[54] = {};
            header[0] = 'B';
            header[1] = 'M';
            std::memcpy(header + 2, &fileSize, 4);
            const uint32_t dataOffset = 54u;
            std::memcpy(header + 10, &dataOffset, 4);
            const uint32_t infoSize = 40u;
            std::memcpy(header + 14, &infoSize, 4);
            const int32_t w = width;
            const int32_t h = height;
            std::memcpy(header + 18, &w, 4);
            std::memcpy(header + 22, &h, 4);
            const uint16_t planes = 1u;
            const uint16_t bpp = 24u;
            std::memcpy(header + 26, &planes, 2);
            std::memcpy(header + 28, &bpp, 2);
            std::memcpy(header + 34, &pixelBytes, 4);

            std::ofstream ofs(path, std::ios::binary);
            if (!ofs)
                return false;
            ofs.write(reinterpret_cast<const char *>(header), sizeof(header));

            std::vector<uint8_t> row(bmpStride, 0u);
            for (int y = height - 1; y >= 0; --y)
            {
                const uint8_t *src = rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes);
                for (int x = 0; x < width; ++x)
                {
                    row[x * 3 + 0] = src[x * 4 + 2]; // B
                    row[x * 3 + 1] = src[x * 4 + 1]; // G
                    row[x * 3 + 2] = src[x * 4 + 0]; // R
                }
                ofs.write(reinterpret_cast<const char *>(row.data()), static_cast<std::streamsize>(bmpStride));
            }
            return ofs.good();
        }
    }

    struct Ps2Recorder::Impl
    {
        std::string outputPath;
        std::string activeCodec;
        int width = 0;
        int height = 0;
        int fps = 60;
        uint32_t audioSampleRate = 0;
        uint32_t audioChannels = 0;

#if PS2X_HAS_FFMPEG
        AVFormatContext *fmtCtx = nullptr;
        AVStream *videoStream = nullptr;
        AVCodecContext *videoCodecCtx = nullptr;
        AVFrame *yuvFrame = nullptr;
        AVPacket *videoPkt = nullptr;
        SwsContext *swsCtx = nullptr;
        int swsSrcW = 0;
        int swsSrcH = 0;

        AVStream *audioStream = nullptr;
        AVCodecContext *audioCodecCtx = nullptr;
        AVFrame *audioFrame = nullptr;
        AVPacket *audioPkt = nullptr;
        SwrContext *swrCtx = nullptr;
        int64_t nextAudioPts = 0;
        std::mutex muxMutex;
        std::vector<int16_t> audioAccum;

        void cleanup()
        {
            if (swsCtx != nullptr)
            {
                sws_freeContext(swsCtx);
                swsCtx = nullptr;
            }
            if (swrCtx != nullptr)
            {
                swr_free(&swrCtx);
                swrCtx = nullptr;
            }
            if (videoPkt != nullptr)
                av_packet_free(&videoPkt);
            if (audioPkt != nullptr)
                av_packet_free(&audioPkt);
            if (yuvFrame != nullptr)
                av_frame_free(&yuvFrame);
            if (audioFrame != nullptr)
                av_frame_free(&audioFrame);
            if (videoCodecCtx != nullptr)
                avcodec_free_context(&videoCodecCtx);
            if (audioCodecCtx != nullptr)
                avcodec_free_context(&audioCodecCtx);
            if (fmtCtx != nullptr)
            {
                if (!(fmtCtx->oformat->flags & AVFMT_NOFILE) && fmtCtx->pb != nullptr)
                    avio_closep(&fmtCtx->pb);
                avformat_free_context(fmtCtx);
                fmtCtx = nullptr;
            }
            videoStream = nullptr;
            audioStream = nullptr;
            swsSrcW = 0;
            swsSrcH = 0;
            nextAudioPts = 0;
            audioAccum.clear();
        }
#endif
        ~Impl()
        {
#if PS2X_HAS_FFMPEG
            cleanup();
#endif
        }
    };

    Ps2Recorder::Ps2Recorder()
        : m_impl(std::make_unique<Impl>())
    {
    }

    Ps2Recorder::~Ps2Recorder()
    {
        stop();
    }

    std::string Ps2Recorder::makeTimestampedPath(const std::string &dir, const std::string &ext)
    {
        std::error_code ec;
        if (!dir.empty())
            std::filesystem::create_directories(dir, ec);

        const auto now = std::chrono::system_clock::now();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        const std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm localTm{};
#if defined(_WIN32)
        localtime_s(&localTm, &tt);
#else
        localtime_r(&tt, &localTm);
#endif
        std::ostringstream oss;
        oss << "ps2x_" << std::put_time(&localTm, "%Y%m%d_%H%M%S")
            << "_" << std::setw(3) << std::setfill('0') << ms.count() << ext;

        return dir.empty() ? oss.str() : (std::filesystem::path(dir) / oss.str()).string();
    }

    bool Ps2Recorder::startFromEnvIfEnabled(int width, int height, int fps,
                                            uint32_t audioSampleRate, uint32_t audioChannels)
    {
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return false;

        const std::string path = cfg.recordPath.empty()
                                     ? makeTimestampedPath(cfg.screenshotDir, ".mp4")
                                     : cfg.recordPath;
        return start(path, width, height, fps, cfg.recordBitrate, cfg.recordThreads,
                     audioSampleRate, audioChannels);
    }

    bool Ps2Recorder::start(const std::string &outputPath, int width, int height, int fps,
                            int64_t bitrate, int threads,
                            uint32_t audioSampleRate, uint32_t audioChannels)
    {
#if !PS2X_HAS_FFMPEG
        (void)outputPath;
        (void)width;
        (void)height;
        (void)fps;
        (void)bitrate;
        (void)threads;
        (void)audioSampleRate;
        (void)audioChannels;
        return false;
#else
        stop();
        if (outputPath.empty() || width <= 0 || height <= 0 || fps <= 0)
            return false;

        // 强制偶数分辨率以满足 YUV420P 编码器要求
        const int encW = width & ~1;
        const int encH = height & ~1;
        if (encW <= 0 || encH <= 0)
            return false;

        std::error_code ec;
        const auto parentDir = std::filesystem::path(outputPath).parent_path();
        if (!parentDir.empty())
            std::filesystem::create_directories(parentDir, ec);

        if (avformat_alloc_output_context2(&m_impl->fmtCtx, nullptr, nullptr, outputPath.c_str()) < 0 ||
            m_impl->fmtCtx == nullptr)
        {
            m_impl->cleanup();
            return false;
        }

        // LGPL 软编能力探针：按优先级选择（不依赖 GPL libx264，不在 HD4400 启用硬编）
        const AVCodec *vCodec = avcodec_find_encoder_by_name("libopenh264");
        if (vCodec == nullptr)
            vCodec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
        if (vCodec == nullptr)
            vCodec = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
        if (vCodec == nullptr)
        {
            std::cerr << "[Recorder] 未找到可用 LGPL 视频编码器，已跳过录像。" << std::endl;
            m_impl->cleanup();
            return false;
        }

        m_impl->videoStream = avformat_new_stream(m_impl->fmtCtx, vCodec);
        m_impl->videoCodecCtx = avcodec_alloc_context3(vCodec);
        if (m_impl->videoStream == nullptr || m_impl->videoCodecCtx == nullptr)
        {
            m_impl->cleanup();
            return false;
        }

        m_impl->videoCodecCtx->codec_id = vCodec->id;
        m_impl->videoCodecCtx->width = encW;
        m_impl->videoCodecCtx->height = encH;
        m_impl->videoCodecCtx->time_base = AVRational{1, fps};
        m_impl->videoCodecCtx->framerate = AVRational{fps, 1};
        m_impl->videoCodecCtx->bit_rate = bitrate;
        m_impl->videoCodecCtx->gop_size = fps;
        m_impl->videoCodecCtx->max_b_frames = 0; // 降低延迟与内存占用
        m_impl->videoCodecCtx->pix_fmt = (vCodec->id == AV_CODEC_ID_MJPEG) ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P;
        m_impl->videoCodecCtx->thread_count = std::clamp(threads, 1, 2);

        if (m_impl->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
            m_impl->videoCodecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

        if (avcodec_open2(m_impl->videoCodecCtx, vCodec, nullptr) < 0 ||
            avcodec_parameters_from_context(m_impl->videoStream->codecpar, m_impl->videoCodecCtx) < 0)
        {
            m_impl->cleanup();
            return false;
        }
        m_impl->videoStream->time_base = m_impl->videoCodecCtx->time_base;

        m_impl->yuvFrame = av_frame_alloc();
        m_impl->videoPkt = av_packet_alloc();
        if (m_impl->yuvFrame == nullptr || m_impl->videoPkt == nullptr)
        {
            m_impl->cleanup();
            return false;
        }
        m_impl->yuvFrame->format = m_impl->videoCodecCtx->pix_fmt;
        m_impl->yuvFrame->width = encW;
        m_impl->yuvFrame->height = encH;
        if (av_frame_get_buffer(m_impl->yuvFrame, 32) < 0)
        {
            m_impl->cleanup();
            return false;
        }

        // 可选音频轨（内置 LGPL AAC 编码器）
        if (audioSampleRate > 0 && (audioChannels == 1 || audioChannels == 2))
        {
            const AVCodec *aCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
            if (aCodec != nullptr)
            {
                m_impl->audioStream = avformat_new_stream(m_impl->fmtCtx, aCodec);
                m_impl->audioCodecCtx = avcodec_alloc_context3(aCodec);
                if (m_impl->audioStream != nullptr && m_impl->audioCodecCtx != nullptr)
                {
                    m_impl->audioCodecCtx->sample_rate = static_cast<int>(audioSampleRate);
                    av_channel_layout_default(&m_impl->audioCodecCtx->ch_layout, static_cast<int>(audioChannels));
                    m_impl->audioCodecCtx->sample_fmt = AV_SAMPLE_FMT_FLTP;
                    m_impl->audioCodecCtx->bit_rate = 128000;
                    m_impl->audioCodecCtx->time_base = AVRational{1, static_cast<int>(audioSampleRate)};
                    if (m_impl->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER)
                        m_impl->audioCodecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

                    if (avcodec_open2(m_impl->audioCodecCtx, aCodec, nullptr) >= 0 &&
                        avcodec_parameters_from_context(m_impl->audioStream->codecpar, m_impl->audioCodecCtx) >= 0)
                    {
                        m_impl->audioStream->time_base = m_impl->audioCodecCtx->time_base;
                        m_impl->audioFrame = av_frame_alloc();
                        m_impl->audioPkt = av_packet_alloc();
                        m_impl->audioFrame->format = m_impl->audioCodecCtx->sample_fmt;
                        av_channel_layout_copy(&m_impl->audioFrame->ch_layout, &m_impl->audioCodecCtx->ch_layout);
                        m_impl->audioFrame->sample_rate = m_impl->audioCodecCtx->sample_rate;
                        m_impl->audioFrame->nb_samples = m_impl->audioCodecCtx->frame_size > 0
                                                             ? m_impl->audioCodecCtx->frame_size
                                                             : 1024;
                        av_frame_get_buffer(m_impl->audioFrame, 0);

                        swr_alloc_set_opts2(
                            &m_impl->swrCtx,
                            &m_impl->audioCodecCtx->ch_layout, AV_SAMPLE_FMT_FLTP, m_impl->audioCodecCtx->sample_rate,
                            &m_impl->audioCodecCtx->ch_layout, AV_SAMPLE_FMT_S16, static_cast<int>(audioSampleRate),
                            0, nullptr);
                        if (m_impl->swrCtx != nullptr && swr_init(m_impl->swrCtx) < 0)
                            swr_free(&m_impl->swrCtx);
                    }
                }
            }
        }

        if (!(m_impl->fmtCtx->oformat->flags & AVFMT_NOFILE))
        {
            if (avio_open(&m_impl->fmtCtx->pb, outputPath.c_str(), AVIO_FLAG_WRITE) < 0)
            {
                m_impl->cleanup();
                return false;
            }
        }

        AVDictionary *muxOpts = nullptr;
        // 对 MP4 启用 faststart，提升播放器兼容度
        if (outputPath.size() >= 4 && outputPath.substr(outputPath.size() - 4) == ".mp4")
            av_dict_set(&muxOpts, "movflags", "+faststart", 0);

        if (avformat_write_header(m_impl->fmtCtx, &muxOpts) < 0)
        {
            av_dict_free(&muxOpts);
            m_impl->cleanup();
            return false;
        }
        av_dict_free(&muxOpts);

        m_impl->outputPath = outputPath;
        m_impl->activeCodec = vCodec->name != nullptr ? vCodec->name : "unknown";
        m_impl->width = encW;
        m_impl->height = encH;
        m_impl->fps = fps;
        m_impl->audioSampleRate = audioSampleRate;
        m_impl->audioChannels = audioChannels;

        m_readIdx = 0;
        m_writeIdx = 0;
        m_queuedCount = 0;
        m_nextVideoPts = 0;
        m_encodedVideoFrames.store(0, std::memory_order_relaxed);
        m_droppedVideoFrames.store(0, std::memory_order_relaxed);
        m_encodedAudioFrames.store(0, std::memory_order_relaxed);
        m_stopRequested.store(false, std::memory_order_release);
        m_running.store(true, std::memory_order_release);

        m_worker = std::thread(&Ps2Recorder::workerLoop, this);
        return true;
#endif
    }

    void Ps2Recorder::submitVideoFrameRgba(const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (!m_running.load(std::memory_order_acquire) || rgba == nullptr || width <= 0 || height <= 0)
            return;

        std::lock_guard<std::mutex> lock(m_queueMutex);
        // 非阻塞背压：3 帧环形缓冲满时直接丢弃新帧，保护 Present 帧率
        if (m_queuedCount >= kVideoQueueSlots)
        {
            m_droppedVideoFrames.fetch_add(1, std::memory_order_relaxed);
            return;
        }

        VideoSlot &slot = m_slots[m_writeIdx];
        const size_t tightRow = static_cast<size_t>(width) * 4u;
        const size_t totalBytes = tightRow * static_cast<size_t>(height);
        if (slot.rgba.size() != totalBytes)
            slot.rgba.resize(totalBytes);

        if (strideBytes == static_cast<int>(tightRow))
        {
            std::memcpy(slot.rgba.data(), rgba, totalBytes);
        }
        else
        {
            for (int y = 0; y < height; ++y)
                std::memcpy(slot.rgba.data() + static_cast<size_t>(y) * tightRow,
                            rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes), tightRow);
        }

        slot.width = width;
        slot.height = height;
        slot.pts = m_nextVideoPts++;
        slot.ready = true;
        m_writeIdx = (m_writeIdx + 1u) % kVideoQueueSlots;
        ++m_queuedCount;
        m_queueCv.notify_one();
    }

    void Ps2Recorder::submitAudioPcmS16(const int16_t *pcm, size_t frameCount)
    {
#if !PS2X_HAS_FFMPEG
        (void)pcm;
        (void)frameCount;
#else
        if (!m_running.load(std::memory_order_acquire) || pcm == nullptr || frameCount == 0)
            return;
        if (m_impl->audioCodecCtx == nullptr || m_impl->swrCtx == nullptr)
            return;

        std::lock_guard<std::mutex> lock(m_impl->muxMutex);
        const size_t ch = m_impl->audioChannels;
        m_impl->audioAccum.insert(m_impl->audioAccum.end(), pcm, pcm + frameCount * ch);

        const size_t neededFrames = static_cast<size_t>(m_impl->audioFrame->nb_samples);
        while (m_impl->audioAccum.size() >= neededFrames * ch)
        {
            if (av_frame_make_writable(m_impl->audioFrame) < 0)
                break;

            const uint8_t *inData[1] = {reinterpret_cast<const uint8_t *>(m_impl->audioAccum.data())};
            swr_convert(m_impl->swrCtx, m_impl->audioFrame->data, static_cast<int>(neededFrames),
                        inData, static_cast<int>(neededFrames));
            m_impl->audioFrame->pts = m_impl->nextAudioPts;
            m_impl->nextAudioPts += static_cast<int64_t>(neededFrames);

            if (avcodec_send_frame(m_impl->audioCodecCtx, m_impl->audioFrame) >= 0)
            {
                while (avcodec_receive_packet(m_impl->audioCodecCtx, m_impl->audioPkt) == 0)
                {
                    av_packet_rescale_ts(m_impl->audioPkt, m_impl->audioCodecCtx->time_base, m_impl->audioStream->time_base);
                    m_impl->audioPkt->stream_index = m_impl->audioStream->index;
                    av_interleaved_write_frame(m_impl->fmtCtx, m_impl->audioPkt);
                    av_packet_unref(m_impl->audioPkt);
                    m_encodedAudioFrames.fetch_add(1, std::memory_order_relaxed);
                }
            }

            m_impl->audioAccum.erase(m_impl->audioAccum.begin(),
                                     m_impl->audioAccum.begin() + static_cast<std::ptrdiff_t>(neededFrames * ch));
        }
#endif
    }

    void Ps2Recorder::workerLoop()
    {
#if PS2X_HAS_FFMPEG
        auto drainVideoPackets = [this]()
        {
            while (avcodec_receive_packet(m_impl->videoCodecCtx, m_impl->videoPkt) == 0)
            {
                std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
                av_packet_rescale_ts(m_impl->videoPkt, m_impl->videoCodecCtx->time_base, m_impl->videoStream->time_base);
                m_impl->videoPkt->stream_index = m_impl->videoStream->index;
                av_interleaved_write_frame(m_impl->fmtCtx, m_impl->videoPkt);
                av_packet_unref(m_impl->videoPkt);
                m_encodedVideoFrames.fetch_add(1, std::memory_order_relaxed);
            }
        };

        for (;;)
        {
            VideoSlot localSlot;
            {
                std::unique_lock<std::mutex> lock(m_queueMutex);
                m_queueCv.wait(lock, [this]()
                               { return m_queuedCount > 0 || m_stopRequested.load(std::memory_order_acquire); });
                if (m_queuedCount == 0 && m_stopRequested.load(std::memory_order_acquire))
                    break;

                std::swap(localSlot, m_slots[m_readIdx]);
                m_slots[m_readIdx].ready = false;
                m_readIdx = (m_readIdx + 1u) % kVideoQueueSlots;
                --m_queuedCount;
            }

            if (av_frame_make_writable(m_impl->yuvFrame) < 0)
                continue;

            // 按输入帧尺寸懒缓存 SwsContext（RGBA -> YUV420P），仅在后台线程执行
            if (m_impl->swsCtx == nullptr || m_impl->swsSrcW != localSlot.width || m_impl->swsSrcH != localSlot.height)
            {
                const int swsFlags = (localSlot.width == m_impl->width && localSlot.height == m_impl->height)
                                         ? SWS_POINT
                                         : SWS_FAST_BILINEAR;
                m_impl->swsCtx = sws_getCachedContext(
                    m_impl->swsCtx,
                    localSlot.width, localSlot.height, AV_PIX_FMT_RGBA,
                    m_impl->width, m_impl->height, m_impl->videoCodecCtx->pix_fmt,
                    swsFlags, nullptr, nullptr, nullptr);
                m_impl->swsSrcW = localSlot.width;
                m_impl->swsSrcH = localSlot.height;
            }

            if (m_impl->swsCtx == nullptr)
                continue;

            const uint8_t *srcSlice[4] = {localSlot.rgba.data(), nullptr, nullptr, nullptr};
            const int srcStride[4] = {localSlot.width * 4, 0, 0, 0};
            sws_scale(m_impl->swsCtx, srcSlice, srcStride, 0, localSlot.height,
                      m_impl->yuvFrame->data, m_impl->yuvFrame->linesize);

            m_impl->yuvFrame->pts = localSlot.pts;
            if (avcodec_send_frame(m_impl->videoCodecCtx, m_impl->yuvFrame) >= 0)
                drainVideoPackets();
        }

        // 冲刷编码器缓冲并写入容器尾
        if (m_impl->videoCodecCtx != nullptr)
        {
            avcodec_send_frame(m_impl->videoCodecCtx, nullptr);
            drainVideoPackets();
        }
        if (m_impl->fmtCtx != nullptr)
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            av_write_trailer(m_impl->fmtCtx);
        }
#endif
    }

    void Ps2Recorder::stop()
    {
        if (!m_running.exchange(false, std::memory_order_acq_rel))
            return;

        m_stopRequested.store(true, std::memory_order_release);
        m_queueCv.notify_all();
        if (m_worker.joinable())
            m_worker.join();
#if PS2X_HAS_FFMPEG
        m_impl->cleanup();
#endif
    }

    bool Ps2Recorder::saveScreenshotRgba(const std::string &filePath,
                                         const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (filePath.empty() || rgba == nullptr || width <= 0 || height <= 0)
            return false;

        std::error_code ec;
        const auto parentDir = std::filesystem::path(filePath).parent_path();
        if (!parentDir.empty())
            std::filesystem::create_directories(parentDir, ec);

#if PS2X_HAS_FFMPEG
        // 优先使用 FFmpeg 内置 LGPL PNG 编码器写无损 PNG
        const AVCodec *pngCodec = avcodec_find_encoder(AV_CODEC_ID_PNG);
        if (pngCodec != nullptr)
        {
            AVCodecContext *ctx = avcodec_alloc_context3(pngCodec);
            AVFrame *frame = av_frame_alloc();
            AVPacket *pkt = av_packet_alloc();
            bool ok = false;
            if (ctx != nullptr && frame != nullptr && pkt != nullptr)
            {
                ctx->width = width;
                ctx->height = height;
                ctx->pix_fmt = AV_PIX_FMT_RGBA;
                ctx->time_base = AVRational{1, 25};
                if (avcodec_open2(ctx, pngCodec, nullptr) >= 0)
                {
                    frame->format = AV_PIX_FMT_RGBA;
                    frame->width = width;
                    frame->height = height;
                    if (av_frame_get_buffer(frame, 32) >= 0)
                    {
                        for (int y = 0; y < height; ++y)
                            std::memcpy(frame->data[0] + static_cast<size_t>(y) * static_cast<size_t>(frame->linesize[0]),
                                        rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes),
                                        static_cast<size_t>(width) * 4u);
                        if (avcodec_send_frame(ctx, frame) >= 0 && avcodec_receive_packet(ctx, pkt) == 0)
                        {
                            std::ofstream ofs(filePath, std::ios::binary);
                            if (ofs)
                            {
                                ofs.write(reinterpret_cast<const char *>(pkt->data), pkt->size);
                                ok = ofs.good();
                            }
                        }
                    }
                }
            }
            if (pkt != nullptr)
                av_packet_free(&pkt);
            if (frame != nullptr)
                av_frame_free(&frame);
            if (ctx != nullptr)
                avcodec_free_context(&ctx);
            if (ok)
                return true;
        }
#endif
        // 无 FFmpeg 或 PNG 编码失败时自动回退无依赖 BMP
        const std::string bmpPath = std::filesystem::path(filePath).replace_extension(".bmp").string();
        return writeBmp24(bmpPath, rgba, width, height, strideBytes);
    }

    RecorderStats Ps2Recorder::stats() const
    {
        RecorderStats s;
        s.encodedVideoFrames = m_encodedVideoFrames.load(std::memory_order_relaxed);
        s.droppedVideoFrames = m_droppedVideoFrames.load(std::memory_order_relaxed);
        s.encodedAudioFrames = m_encodedAudioFrames.load(std::memory_order_relaxed);
        s.active = m_running.load(std::memory_order_acquire);
        s.activeCodec = m_impl->activeCodec;
        s.outputPath = m_impl->outputPath;
        return s;
    }
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round9/code_q4/ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp -----
// -----------------------------------------------------------------------------
// 补丁段 2：替换 MpegFfmpegDecoder 的 feed / flush / sendPacket / receiveFrames / convertFrame
// 落点：ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp — class MpegFfmpegDecoder（含 #else 桩）
// -----------------------------------------------------------------------------
        struct MpegDecodeSink
        {
            std::deque<MpegDecodedFrame> *legacyFrames = nullptr;
            std::deque<MpegFrameOrderEntry> *frameOrder = nullptr;
            ps2x::MpegZeroCopyPipeline *zeroCopyPool = nullptr;
            MpegPerfCounters *perf = nullptr;
        };

#if PS2X_HAS_FFMPEG
        // 替换 MpegFfmpegDecoder::feed
        bool feed(const uint8_t *data, size_t size, MpegDecodeSink &sink, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return true;
            }
            // 运行期 DLL 探针防线：核心视频库缺失时直接返回 false，由上层走安全回退
            if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
            {
                return false;
            }
            if (!ensureInitialized())
            {
                return false;
            }

            const uint8_t *cursor = data;
            size_t remaining = size;
            int64_t parserPts = pts90k >= 0 ? pts90k : AV_NOPTS_VALUE;
            int64_t parserDts = dts90k >= 0 ? dts90k : AV_NOPTS_VALUE;
            while (remaining > 0)
            {
                uint8_t *packetData = nullptr;
                int packetSize = 0;
                const int chunk = static_cast<int>(std::min<size_t>(
                    remaining, static_cast<size_t>(std::numeric_limits<int>::max())));
                const int used = av_parser_parse2(
                    m_parser, m_codecCtx, &packetData, &packetSize,
                    cursor, chunk, parserPts, parserDts, 0);
                if (used < 0)
                {
                    std::cerr << "[MPEG] parser failed: " << ffmpegErrorString(used) << std::endl;
                    return false;
                }
                if (used == 0 && packetSize == 0)
                {
                    break;
                }

                cursor += used;
                remaining -= static_cast<size_t>(used);
                if (used > 0)
                {
                    parserPts = AV_NOPTS_VALUE;
                    parserDts = AV_NOPTS_VALUE;
                }
                if (packetSize > 0)
                {
                    if (!sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        // 替换 MpegFfmpegDecoder::flush
        bool flush(MpegDecodeSink &sink)
        {
            if (!m_initialized || m_drained)
            {
                return true;
            }
            if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
            {
                m_drained = true;
                return false;
            }
            if (m_parser)
            {
                uint8_t *packetData = nullptr;
                int packetSize = 0;
                (void)av_parser_parse2(
                    m_parser, m_codecCtx, &packetData, &packetSize,
                    nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
                if (packetSize > 0 && !sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                {
                    return false;
                }
            }
            const int sendRet = avcodec_send_packet(m_codecCtx, nullptr);
            if (sendRet < 0 && sendRet != AVERROR_EOF)
            {
                std::cerr << "[MPEG] decoder flush failed: " << ffmpegErrorString(sendRet) << std::endl;
                return false;
            }
            const bool ok = receiveFrames(sink);
            m_drained = true;
            return ok;
        }

        // 替换 MpegFfmpegDecoder::sendPacket
        bool sendPacket(const uint8_t *data,
                        size_t size,
                        MpegDecodeSink &sink,
                        int64_t pts = AV_NOPTS_VALUE,
                        int64_t dts = AV_NOPTS_VALUE)
        {
            if (!data || size == 0)
            {
                return true;
            }

            av_packet_unref(m_packet);
            const int allocRet = av_new_packet(m_packet, static_cast<int>(size));
            if (allocRet < 0)
            {
                std::cerr << "[MPEG] failed to allocate packet: " << ffmpegErrorString(allocRet) << std::endl;
                return false;
            }
            std::memcpy(m_packet->data, data, size);
            m_packet->pts = pts;
            m_packet->dts = dts;

            int ret = avcodec_send_packet(m_codecCtx, m_packet);
            if (ret == AVERROR(EAGAIN))
            {
                if (!receiveFrames(sink))
                {
                    av_packet_unref(m_packet);
                    return false;
                }
                ret = avcodec_send_packet(m_codecCtx, m_packet);
            }
            av_packet_unref(m_packet);
            if (ret < 0 && ret != AVERROR(EAGAIN))
            {
                static uint32_t s_rejectedPacketLogCount = 0u;
                if (s_rejectedPacketLogCount < 32u)
                {
                    std::cerr << "[MPEG] decoder rejected packet, dropping: "
                              << ffmpegErrorString(ret) << std::endl;
                    ++s_rejectedPacketLogCount;
                }
                return true;
            }
            return receiveFrames(sink);
        }

        // 替换 MpegFfmpegDecoder::receiveFrames：优先进 4 槽 AVFrame 环形池；不支持或池满回退旧 RGBA 队列
        bool receiveFrames(MpegDecodeSink &sink)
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
                const int repeatPict = std::max(0, m_frame->repeat_pict);
                const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                           ? m_frame->best_effort_timestamp
                                           : -1;
                const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE
                                           ? m_frame->pkt_dts
                                           : -1;

                const AVPixelFormat srcFmt = static_cast<AVPixelFormat>(m_frame->format);
                const bool zeroCopyEligible =
                    sink.zeroCopyPool != nullptr &&
                    sink.zeroCopyPool->enabled() &&
                    width > 0 && height > 0 &&
                    (srcFmt == AV_PIX_FMT_YUV420P || srcFmt == AV_PIX_FMT_YUVJ420P);

                // pushDecodedFrame 内部通过 av_frame_move_ref 移入 4 槽环形池，满时返回 false 不覆盖旧槽
                if (zeroCopyEligible && sink.zeroCopyPool->pushDecodedFrame(m_frame, pts90k, dts90k))
                {
                    sink.frameOrder->push_back(MpegFrameOrderEntry{true, width, height, repeatPict, pts90k});
                    if (sink.perf)
                    {
                        ++sink.perf->queuedZeroCopy;
                    }
                    av_frame_unref(m_frame);
                    continue;
                }

                // 开关关闭、像素格式不支持或单次 feed 突发超过 4 槽：无缝回退旧 RGBA 分配队列并保持 FIFO
                if (!convertFrame(*sink.legacyFrames))
                {
                    av_frame_unref(m_frame);
                    return false;
                }
                sink.frameOrder->push_back(MpegFrameOrderEntry{false, width, height, repeatPict, pts90k});
                if (sink.perf)
                {
                    ++sink.perf->queuedLegacyFallback;
                }
                av_frame_unref(m_frame);
            }
        }

        // 保留并完整列出 MpegFfmpegDecoder::convertFrame（作为旧路径与格式不支持回退）
        bool convertFrame(std::deque<MpegDecodedFrame> &frames)
        {
            const int width = m_frame->width;
            const int height = m_frame->height;
            const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
            if (width <= 0 || height <= 0 || srcFormat == AV_PIX_FMT_NONE)
            {
                return false;
            }

            if (!m_swsCtx ||
                m_swsWidth != width ||
                m_swsHeight != height ||
                m_swsFormat != srcFormat)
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
                    std::cerr << "[MPEG] failed to create FFmpeg scaler." << std::endl;
                    return false;
                }
                m_swsWidth = width;
                m_swsHeight = height;
                m_swsFormat = srcFormat;
            }

            MpegDecodedFrame decoded;
            decoded.width = width;
            decoded.height = height;
            decoded.repeatPict = std::max(0, m_frame->repeat_pict);
            decoded.pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                 ? m_frame->best_effort_timestamp
                                 : -1;
            decoded.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

            uint8_t *dstData[4] = {decoded.rgba.data(), nullptr, nullptr, nullptr};
            int dstLinesize[4] = {width * 4, 0, 0, 0};
            const int scaledRows = sws_scale(
                m_swsCtx, m_frame->data, m_frame->linesize, 0, height, dstData, dstLinesize);
            if (scaledRows <= 0)
            {
                std::cerr << "[MPEG] FFmpeg scaler produced no rows." << std::endl;
                return false;
            }

            frames.push_back(std::move(decoded));
            return true;
        }
#else
        class MpegFfmpegDecoder
        {
        public:
            bool feed(const uint8_t *, size_t, MpegDecodeSink &, int64_t = -1, int64_t = -1)
            {
                static bool s_warnedNoFfmpeg = false;
                if (!s_warnedNoFfmpeg)
                {
                    std::cerr << "[MPEG] runtime built without FFmpeg; MPEG video decode is disabled." << std::endl;
                    s_warnedNoFfmpeg = true;
                }
                return false;
            }
            bool flush(MpegDecodeSink &) { return true; }
            void reset() {}
        };
#endif

// -----------------------------------------------------------------------------
// 补丁段 3：替换 MpegPlaybackState / 时序计算 / 背压 / 喂流 / 帧上传与全部生命周期 stub
// -----------------------------------------------------------------------------
        struct MpegPlaybackState
        {
            uint32_t picturesServed = 0u;
            uint32_t width = 320u;
            uint32_t height = 240u;
            uint32_t decodeMode = 0u;
            uint32_t imageBufferAddr = 0u;
            bool sawInput = false;
            bool sawSequenceEnd = false;
            bool streamEnded = false;
            bool decoderFailed = false;
            uint64_t cdStreamGeneration = 0u;
            bool waitingForVideoSequenceHeader = true;
            std::vector<uint8_t> videoSequenceSyncBuffer;
            std::vector<uint8_t> pssBuffer;
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::deque<MpegFrameOrderEntry> frameOrder;
            ps2x::MpegZeroCopyPipeline zeroCopyPool;
            std::vector<uint8_t> rgbaScratch; // 零拷贝转 RGBA 复用缓冲，消除每帧 heap 分配
            MpegPerfCounters perf;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
            bool hasFrameRateExtension = false;
            std::vector<uint8_t> videoTimingScanBuffer;
            uint64_t pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            uint64_t nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
            uint64_t presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
            int64_t firstPresentedPts90k = -1;
            uint64_t ptsPresentationBaseTickQ32 = 0u;

            MpegDecodeSink makeSink()
            {
                return MpegDecodeSink{&decodedFrames, &frameOrder, &zeroCopyPool, &perf};
            }

            void clearDecodedQueues()
            {
                zeroCopyPool.resetQueue();
                decodedFrames.clear();
                frameOrder.clear();
            }
        };

        uint64_t decodedFrameIntervalQ32(const MpegPlaybackState &playback,
                                         const MpegFrameOrderEntry &frame)
        {
            const uint64_t base = playback.pictureIntervalQ32 != 0u
                                      ? playback.pictureIntervalQ32
                                      : kDefaultPictureIntervalQ32;
            const uint64_t fields = static_cast<uint64_t>(2 + std::max(0, frame.repeatPict));
            return std::max(kPictureClockOne, (base * fields + 1u) / 2u);
        }

        uint64_t presentationTickForFrame(MpegPlaybackState &playback,
                                          const MpegFrameOrderEntry &frame,
                                          uint64_t currentTickQ32)
        {
            if (frame.pts90k < 0)
            {
                if (playback.nextPictureTickQ32 == std::numeric_limits<uint64_t>::max())
                {
                    playback.nextPictureTickQ32 = currentTickQ32;
                }
                return playback.nextPictureTickQ32;
            }
            if (playback.firstPresentedPts90k < 0)
            {
                playback.firstPresentedPts90k = frame.pts90k;
                playback.ptsPresentationBaseTickQ32 = currentTickQ32;
                return currentTickQ32;
            }
            const int64_t delta = mpegPtsDelta90k(playback.firstPresentedPts90k, frame.pts90k);
            if (delta >= 0)
            {
                return playback.ptsPresentationBaseTickQ32 + mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(delta));
            }
            const uint64_t backwards = mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(-delta));
            return playback.ptsPresentationBaseTickQ32 > backwards
                       ? playback.ptsPresentationBaseTickQ32 - backwards
                       : 0u;
        }

        void flushDecoderIfEnded(MpegPlaybackState &playback)
        {
            if (playback.streamEnded && playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
        }

        void feedElementaryStream(MpegPlaybackState &playback, const uint8_t *data, size_t size, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return;
            }

            playback.sawInput = true;
            updateMpegPictureTiming(playback, data, size);
            if (playback.waitingForVideoSequenceHeader)
            {
                playback.videoSequenceSyncBuffer.insert(playback.videoSequenceSyncBuffer.end(), data, data + size);
                constexpr size_t kMaxVideoSequenceSyncBytes = 2u * 1024u * 1024u;
                if (playback.videoSequenceSyncBuffer.size() > kMaxVideoSequenceSyncBytes)
                {
                    const size_t keepFrom = playback.videoSequenceSyncBuffer.size() - 3u;
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(keepFrom));
                }

                const size_t sequenceHeader = findMpegSequenceHeader(
                    playback.videoSequenceSyncBuffer.data(),
                    playback.videoSequenceSyncBuffer.size());
                if (sequenceHeader == kStartCodeNotFound)
                {
                    return;
                }
                if (sequenceHeader != 0u)
                {
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(sequenceHeader));
                }

                data = playback.videoSequenceSyncBuffer.data();
                size = playback.videoSequenceSyncBuffer.size();
                if (playback.pictureIntervalQ32 == 0u)
                {
                    playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
                }
                playback.nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.firstPresentedPts90k = -1;
                playback.ptsPresentationBaseTickQ32 = 0u;
                playback.waitingForVideoSequenceHeader = false;
                playback.decoderFailed = false;
                playback.decoder.reset();
                playback.clearDecodedQueues();
            }

            if (containsMpegSequenceEnd(data, size))
            {
                playback.sawSequenceEnd = true;
                playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            }

            if (!playback.decoder)
            {
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();
            }

            MpegDecodeSink sink = playback.makeSink();
            if (!playback.decoder->feed(data, size, sink, pts90k, dts90k))
            {
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }

            playback.videoSequenceSyncBuffer.clear();
            flushDecoderIfEnded(playback);
        }

        // 4 槽环形池满即施加背压返回 0 字节，绝不覆盖未消费槽位
        bool mpegDemuxBackpressured(MpegPlaybackState &playback)
        {
            if (g_mpeg_stub_state.currentCdStreamEofSeen)
            {
                return false;
            }
            const bool poolFull = playback.zeroCopyPool.enabled() && playback.zeroCopyPool.isFull();
            const bool hit = poolFull || playback.frameOrder.size() >= kMaxDecodedPicturesAhead;
            if (hit)
            {
                ++playback.perf.backpressureHits;
            }
            return hit;
        }

        void writeRgbaBufferToGuest(uint8_t *rdram, uint32_t destAddr,
                                    const uint8_t *rgba, uint32_t width, uint32_t height)
        {
            if (!rdram || destAddr == 0u || !rgba || width == 0u || height == 0u)
            {
                return;
            }
            const uint32_t outWidth = align16(width);
            const uint32_t outHeight = align16(height);
            const uint32_t macroblockColumns = outWidth / 16u;

            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset =
                    static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }
                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        const uint32_t srcX = mbx * 16u + x;
                        if (srcX < width && y < height)
                        {
                            const uint8_t *src = rgba + (static_cast<size_t>(y) * static_cast<size_t>(width) + srcX) * 4u;
                            dst[x * 4u + 0u] = src[0u];
                            dst[x * 4u + 1u] = src[1u];
                            dst[x * 4u + 2u] = src[2u];
                            dst[x * 4u + 3u] = 0x80u;
                        }
                        else
                        {
                            dst[x * 4u + 0u] = 0u;
                            dst[x * 4u + 1u] = 0u;
                            dst[x * 4u + 2u] = 0u;
                            dst[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
            }
        }
    } // anonymous namespace

    void enqueueMpegDecodedFrameForTesting(uint32_t mpegAddr)
    {
        constexpr int kTestFrameWidth = 16;
        constexpr int kTestFrameHeight = 16;

        MpegDecodedFrame frame;
        frame.width = kTestFrameWidth;
        frame.height = kTestFrameHeight;
        frame.rgba.resize(static_cast<size_t>(kTestFrameWidth * kTestFrameHeight * 4), 0x80u);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        playback.sawInput = true;
        playback.decodedFrames.push_back(std::move(frame));
        playback.frameOrder.push_back(MpegFrameOrderEntry{false, kTestFrameWidth, kTestFrameHeight, 0, -1});
    }

    void sceMpegFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.frameOrder.size();
            if (playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
            wakePictureWaiter = playback.frameOrder.size() != framesBefore ||
                                playback.streamEnded ||
                                playback.decoderFailed;
        }
        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
            if (it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                // 清空未消费帧槽位，但不销毁预分配环形池
                it->second.clearDecodedQueues();
            }
        }
        static const uint32_t kRefGlobalAddrs[] = {
            0x171800u, 0x17180Cu, 0x171818u, 0x171804u, 0x171810u, 0x17181Cu};
        for (uint32_t addr : kRefGlobalAddrs)
        {
            uint8_t *p = getMemPtr(rdram, addr);
            if (!p)
                continue;
            uint32_t ptr = *reinterpret_cast<uint32_t *>(p);
            if (ptr != 0u)
            {
                uint8_t *q = getMemPtr(rdram, ptr + 0x28u);
                if (q)
                    *reinterpret_cast<uint32_t *>(q) = 0u;
            }
        }
        setReturnU32(ctx, 1u);
    }

    void sceMpegDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
            if (it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                maybeEmitMpegPerfLog(mpegAddr, it->second.zeroCopyPool, it->second.perf, true);
                it->second.clearDecodedQueues();
            }
            g_mpeg_stub_state.callbacksByMpeg.erase(mpegAddr);
            g_mpeg_stub_state.playbackByMpeg.erase(mpegAddr);
        }
        runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_WAIT_DELETE);
        setReturnU32(ctx, 0u);
    }

    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        uint32_t width = kStubMovieWidth;
        uint32_t height = kStubMovieHeight;
        uint32_t frameCount = 0u;
        bool haveFrame = false;
        bool convertedFromPool = false;
        MpegDecodedFrame legacyFrame;
        std::vector<uint8_t> poolRgbaOut;
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (playback.frameOrder.empty() &&
                !g_mpeg_stub_state.currentCdStreamEofSeen &&
                !playback.streamEnded &&
                !playback.decoderFailed)
            {
                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,
                    [rdram, runtime](R5900Context &resumeContext)
                    {
                        if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                        {
                            return;
                        }
                        sceMpegGetPicture(rdram, &resumeContext, runtime);
                    });
                return;
            }

            if (!playback.frameOrder.empty())
            {
                const uint64_t currentTick = runtime->eeScheduler().currentVSyncTick();
                const uint64_t currentTickQ32 = currentTick << 32u;
                const MpegFrameOrderEntry &nextMeta = playback.frameOrder.front();
                const uint64_t frameIntervalQ32 = decodedFrameIntervalQ32(playback, nextMeta);
                uint64_t presentationTargetQ32 = presentationTickForFrame(playback, nextMeta, currentTickQ32);

                if (currentTickQ32 > presentationTargetQ32 && currentTickQ32 - presentationTargetQ32 >= frameIntervalQ32)
                {
                    const uint64_t correction = currentTickQ32 - presentationTargetQ32;
                    presentationTargetQ32 = currentTickQ32;
                    if (nextMeta.pts90k >= 0 && playback.firstPresentedPts90k >= 0)
                    {
                        playback.ptsPresentationBaseTickQ32 += correction;
                    }
                    playback.nextPictureTickQ32 = currentTickQ32;
                }

                if (currentTickQ32 < presentationTargetQ32)
                {
                    const uint64_t eligibleTick = (presentationTargetQ32 + kPictureClockOne - 1u) >> 32u;
                    lock.unlock();
                    runtime->eeScheduler().waitVSync(
                        eligibleTick - 1u,
                        -1,
                        [rdram, runtime](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                            {
                                return;
                            }
                            sceMpegGetPicture(rdram, &resumeContext, runtime);
                        });
                    return;
                }

                const MpegFrameOrderEntry meta = playback.frameOrder.front();
                playback.frameOrder.pop_front();

                if (meta.fromZeroCopyPool)
                {
                    // 零拷贝路径：复用 SwsContext 缓存一次性转 RGBA 到复用缓冲，随后释放槽位
                    const size_t needBytes = static_cast<size_t>(meta.width) * static_cast<size_t>(meta.height) * 4u;
                    playback.rgbaScratch.resize(needBytes);
                    const bool ok = playback.zeroCopyPool.convertFrontToRgba32(
                        playback.rgbaScratch.data(), meta.width * 4, meta.width, meta.height, 0x80u);
                    playback.zeroCopyPool.popFront();
                    if (ok)
                    {
                        poolRgbaOut = playback.rgbaScratch;
                        convertedFromPool = true;
                        haveFrame = true;
                    }
                    else
                    {
                        ++playback.perf.convertFallbackFrames;
                    }
                }
                else if (!playback.decodedFrames.empty())
                {
                    legacyFrame = std::move(playback.decodedFrames.front());
                    playback.decodedFrames.pop_front();
                    haveFrame = true;
                }

                playback.width = static_cast<uint32_t>(meta.width);
                playback.height = static_cast<uint32_t>(meta.height);
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
                playback.picturesServed += 1u;
                playback.nextPictureTickQ32 = presentationTargetQ32 + frameIntervalQ32;
                playback.presentationEndTickQ32 = playback.nextPictureTickQ32;
            }
            else
            {
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
            }
        }

        mpegGuestWrite32(rdram, mpegAddr + 0x00u, width);
        mpegGuestWrite32(rdram, mpegAddr + 0x04u, height);
        mpegGuestWrite32(rdram, mpegAddr + 0x08u, frameCount);

        if (uint8_t *base = getMemPtr(rdram, mpegAddr))
        {
            const uint32_t iVar1 = *reinterpret_cast<uint32_t *>(base + 0x40);
            if (uint8_t *inner = getMemPtr(rdram, iVar1))
            {
                *reinterpret_cast<uint32_t *>(inner + 0xb0) = 1;
                *reinterpret_cast<uint32_t *>(inner + 0xd8) = (getRegU32(ctx, 5) & 0x0FFFFFFFu) | 0x20000000u;
                *reinterpret_cast<uint32_t *>(inner + 0xe4) = getRegU32(ctx, 6);
                *reinterpret_cast<uint32_t *>(inner + 0xdc) = 0;
                *reinterpret_cast<uint32_t *>(inner + 0xe0) = 0;
            }
        }

        const auto t0 = std::chrono::steady_clock::now();
        if (haveFrame)
        {
            if (convertedFromPool)
            {
                writeRgbaBufferToGuest(rdram, imageAddr, poolRgbaOut.data(), width, height);
            }
            else
            {
                writeRgbaBufferToGuest(rdram, imageAddr, legacyFrame.rgba.data(),
                                       static_cast<uint32_t>(legacyFrame.width),
                                       static_cast<uint32_t>(legacyFrame.height));
            }
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }
        const uint64_t uploadUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());

        if (haveFrame)
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            ++playback.perf.guestUploadFrames;
            playback.perf.guestUploadTotalUs += uploadUs;
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool, playback.perf, false);
        }

        setReturnS32(ctx, 0);
    }

    static void handleGetPictureRaw8Common(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, bool hasRegionArgs)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        const uint32_t mbX = hasRegionArgs ? getRegU32(ctx, 6) : 0u;
        const uint32_t mbY = hasRegionArgs ? getRegU32(ctx, 7) : 0u;
        const uint32_t mbW = hasRegionArgs ? readAbiArg4(rdram, ctx) : 0u;
        const uint32_t mbH = hasRegionArgs ? readStackArg(rdram, ctx, 0x14u) : 0u;

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        if (playback.frameOrder.empty())
        {
            setReturnS32(ctx, 0);
            return;
        }

        const MpegFrameOrderEntry meta = playback.frameOrder.front();
        const uint32_t reqMbW = (hasRegionArgs && mbW > 0u) ? mbW : (align16(static_cast<uint32_t>(meta.width)) / 16u);
        const uint32_t reqMbH = (hasRegionArgs && mbH > 0u) ? mbH : (align16(static_cast<uint32_t>(meta.height)) / 16u);
        const size_t dstBytes = static_cast<size_t>(reqMbW) * static_cast<size_t>(reqMbH) * 384u;
        uint8_t *dst = getMemPtr(rdram, imageAddr);

        const auto t0 = std::chrono::steady_clock::now();
        bool raw8Ok = false;
        if (meta.fromZeroCopyPool && dst && dstBytes > 0u)
        {
            // YUV420P AVFrame 直接打包 16x16 Y + 8x8 Cb + 8x8 Cr，跳过 sws_scale 与 RGBA 转换
            raw8Ok = playback.zeroCopyPool.extractFrontRaw8(dst, dstBytes, mbX, mbY, reqMbW, reqMbH);
            playback.zeroCopyPool.popFront();
            playback.frameOrder.pop_front();
        }
        else if (!meta.fromZeroCopyPool && !playback.decodedFrames.empty())
        {
            // 未开启零拷贝或无 FFmpeg 回退：消费旧帧并填充中性灰防 guest 读脏内存
            playback.decodedFrames.pop_front();
            playback.frameOrder.pop_front();
            if (dst && dstBytes > 0u)
            {
                std::memset(dst, 0x80, dstBytes);
            }
            ++playback.perf.convertFallbackFrames;
        }

        if (raw8Ok)
        {
            const uint64_t uploadUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            ++playback.perf.guestUploadRaw8Frames;
            playback.perf.guestUploadTotalUs += uploadUs;
            playback.width = static_cast<uint32_t>(meta.width);
            playback.height = static_cast<uint32_t>(meta.height);
            playback.picturesServed += 1u;
            mpegGuestWrite32(rdram, mpegAddr + 0x00u, playback.width);
            mpegGuestWrite32(rdram, mpegAddr + 0x04u, playback.height);
            mpegGuestWrite32(rdram, mpegAddr + 0x08u, playback.picturesServed);
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool, playback.perf, false);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegGetPictureRAW8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        handleGetPictureRaw8Common(rdram, ctx, runtime, false);
    }

    void sceMpegGetPictureRAW8xy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        handleGetPictureRaw8Common(rdram, ctx, runtime, true);
    }

    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        const bool producerEnded =
            g_mpeg_stub_state.currentCdStreamEofSeen &&
            playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration;
        const bool ended = producerEnded &&
                           (playback.streamEnded || (playback.decoderFailed && playback.sawInput));
        const uint64_t presentationEnd = playback.presentationEndTickQ32;
        const uint64_t currentTickQ32 = runtime != nullptr
                                            ? (runtime->eeScheduler().currentVSyncTick() << 32u)
                                            : std::numeric_limits<uint64_t>::max();
        const bool presentationComplete =
            presentationEnd == std::numeric_limits<uint64_t>::max() ||
            currentTickQ32 >= presentationEnd;

        setReturnS32(ctx, (ended && playback.frameOrder.empty() && presentationComplete) ? 1 : 0);
    }

    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        const MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        setReturnS32(ctx, playback.frameOrder.empty() ? 1 : 0);
    }

    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t param_1 = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(param_1);
            maybeEmitMpegPerfLog(param_1, playback.zeroCopyPool, playback.perf, true);
            playback.clearDecodedQueues();
            MpegPlaybackState resetState = makeFreshPlaybackStatePreservingConfig(playback);
            if (playback.streamEnded || playback.decoderFailed)
            {
                resetState.sawInput = true;
                resetState.streamEnded = true;
                resetState.cdStreamGeneration = playback.cdStreamGeneration;
            }
            playback = std::move(resetState);
        }
        uint8_t *base = getMemPtr(rdram, param_1);
        if (!base)
        {
            return;
        }
        uint32_t inner = *reinterpret_cast<uint32_t *>(base + 0x40);
        if (inner == 0u)
            return;
        mpegGuestWrite32(rdram, param_1 + 0x00u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x04u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08u, 0u);
        mpegGuestWrite32(rdram, inner + 0x00, 0u);
        mpegGuestWrite32(rdram, inner + 0x04, 0u);
        mpegGuestWrite32(rdram, inner + 0x08, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08, 0u);
        mpegGuestWrite32(rdram, inner + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, inner + 0xAC, 0u);
        mpegGuestWrite32(rdram, 0x171904u, 0u);
    }
----- END FILE -----


----- FILE: dx11_work/02_agx/round9/code_q4/ps2xRuntime/src/lib/ps2_audio_output_hook.snippet.cpp -----
// 落点：宿主音频输出文件（ps2_audio*.cpp）将已混音 SPU2 S16 PCM 送往 raylib AudioStream 前
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_audio_output_remapper.h"

void submitMixedSpu2PcmToHost(const std::vector<int16_t> &mixedS16,
                              uint32_t spu2SampleRate, uint32_t spu2Channels,
                              uint32_t hostSampleRate, uint32_t hostChannels)
{
    thread_local std::vector<int16_t> hostPcm;
    const size_t dstFrames = ps2x::Ps2AudioOutputRemapper::remapMixedPcmS16(
        mixedS16, spu2SampleRate, spu2Channels, hostSampleRate, hostChannels, hostPcm);
    if (dstFrames == 0u)
    {
        return;
    }
    // 录像开启时同步喂音频轨；未录像时为单次原子读空操作
    ps2x::GsCaptureHook::instance().onAudioPcmS16(hostPcm.data(), dstFrames);
    // 随后按原有逻辑提交 hostPcm.data() 与 dstFrames 至宿主音频设备（如 UpdateAudioStream）
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round9/code_q4/ps2xRuntime/tests/test_ffmpeg_degrade_offline.cpp -----
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_audio_output_remapper.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"
#include "runtime/ps2_recorder.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

static void setEnvVar(const char *k, const char *v)
{
#ifdef _WIN32
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1);
    else unsetenv(k);
#endif
}

int main()
{
    // 1. 全开关置 1 + 探针注入缺库（不删改磁盘真实 DLL）
    setEnvVar("PS2X_IPU_FFMPEG_DECODE", "1");
    setEnvVar("PS2X_IPU_FFMPEG_AB_VERIFY", "1");
    setEnvVar("PS2X_MPEG_ZERO_COPY", "1");
    setEnvVar("PS2X_AUDIO_SWR_RESAMPLE", "1");
    setEnvVar("PS2X_AUDIO_SWR_AB_VERIFY", "1");
    setEnvVar("PS2X_RECORD_MP4", "1");
    setEnvVar("PS2X_RECORD_THREADS", "8");
    setEnvVar("PS2X_SCREENSHOT_DIR", "test_captures_offline");

    ps2x::FfmpegDllProbeResult missingAll{};
    missingAll.compiledWithFfmpeg = true;
    ps2x::setFfmpegRuntimeProbeOverrideForTesting(missingAll);

    const auto &cfg = ps2x::getFfmpegRuntimeConfig();
    assert(!cfg.ipuFfmpegDecode);
    assert(!cfg.ipuFfmpegAbVerify);
    assert(!cfg.mpegZeroCopy);
    assert(!cfg.audioSwrResample);
    assert(!cfg.audioSwrAbVerify);
    assert(!cfg.recordEnabled);
    assert(cfg.recordThreads == 2); // 2C4T 上限钳制
    assert(cfg.screenshotDir == "test_captures_offline");

    // 2. 挂接点 ① MPEG 零拷贝池降级关闭
    ps2x::MpegZeroCopyPipeline pool;
    assert(!pool.enabled());
    assert(!pool.pushDecodedFrame(nullptr, 0, 0));

    // 3. 挂接点 ② Audio 回退手写线性参考，逐样本一致
    std::vector<int16_t> srcPcm(960 * 2);
    for (size_t i = 0; i < srcPcm.size(); ++i)
        srcPcm[i] = static_cast<int16_t>((i * 131) % 16000 - 8000);
    std::vector<int16_t> outPcm, refPcm;
    const size_t frames = ps2x::Ps2AudioOutputRemapper::remapMixedPcmS16(srcPcm, 48000, 2, 44100, 2, outPcm);
    ps2x::Ps2AudioResampler::resampleS16LinearReference(srcPcm, 48000, 2, 44100, 2, refPcm);
    assert(frames == refPcm.size() / 2u);
    assert(outPcm == refPcm);

    // 4. 挂接点 ③ Recorder 静默关闭 + 截图回退无依赖 24-bit BMP
    ps2x::Ps2Recorder rec;
    assert(!rec.startFromEnvIfEnabled(64, 64, 60));
    std::vector<uint8_t> rgba(64 * 64 * 4, 0x7Fu);
    rec.submitVideoFrameRgba(rgba.data(), 64, 64, 64 * 4);

    const std::string bmpPath = "test_captures_offline/degrade_check.bmp";
    std::filesystem::create_directories("test_captures_offline");
    assert(ps2x::Ps2Recorder::saveScreenshotRgba(bmpPath, rgba.data(), 64, 64, 64 * 4));
    std::ifstream ifs(bmpPath, std::ios::binary);
    char hdr[2] = {};
    ifs.read(hdr, 2);
    assert(hdr[0] == 'B' && hdr[1] == 'M');
    ifs.close();
    std::filesystem::remove_all("test_captures_offline");

    ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
    std::fprintf(stderr, "[test_ffmpeg_degrade_offline] PASS\n");
    return 0;
}
----- END FILE -----


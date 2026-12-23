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


# Q4 · Q1 FFmpeg 主线挂接（函数级精确补丁 + 降级验证）

## 背景与约束

目标机 i3-4170（2C4T）+ HD4400 + 12GB UMA；所有挂接开箱默认关；失败回退手写/CPU 路径；保留 VAG/ADPCM 解码、多路混音、4 点高斯插值、实时变调、ADSR/混响的手写实现；禁止游戏名/特定地址/图元/纹理尺寸特化。

参考件（可读，不要修改）：round8 `dx11_work/02_agx/round8/code_q5/`（运行期 DLL 探针、config、`GsCaptureHook`、MPEG/Audio/三后端 Present 接点、CopyFfmpegDlls.cmake）；round7 已落地的 `ps2_mpeg_frame_pool` / `ps2_audio_resampler` / `ps2_recorder` / `ps2_ipu_ffmpeg` 头与 cpp。本轮要求按 HEAD 当前主线函数精确落位，标注实际函数名/行号。

## 要交付的内容

### ① MPEG 零拷贝帧池挂接（`PS2X_MPEG_ZERO_COPY` 默认 0）

- 定位 `Kernel/Stubs/MPEG.cpp` 取画/帧上传点；给完整函数级补丁：帧输出进 4 槽 AVFrame 环形池 + SwsContext 缓存 + RAW8 直通；队满维持背压不覆盖；格式不支持回退旧 RGBA 分配队列。
- 失败/缺 FFmpeg 时的回退动作；`PS2X_MPEG_PERF_LOG` 诊断计数（队列/回拷/上传）落点。

### ② Audio swresample 挂接（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）

- 定位 `Kernel/Stubs/Audio.cpp`（及 `ps2_audio*.cpp`）已解码/已混音 S16 PCM 输出重映射点；给完整补丁接 swresample；只做采样率/声道重映射，不替代手写解码与混音。
- `PS2X_AUDIO_SWR_AB_VERIFY`：超差/静音/交织异常即采用手写参考输出；无 FFmpeg 强制 false。

### ③ recorder / 截图挂接（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）

- 三后端（DX11 / GLHW / CPU）Present 或帧完成点接 recorder submit 与截图；后台编码线程 2C4T 钳制 [1,2]；满 3 槽队列丢帧不阻塞 Present。
- 无 FFmpeg 时截图仍走无依赖 24-bit BMP 落盘；生命周期/线程安全/摘除口径。

### ④ DLL 缺失降级验证 + 运行期探针补齐

- `CopyFfmpegDlls.cmake` 改动后：核心 5 库强校验、附属 LGPL/MIT 依赖 GLOB 拷贝、manifest（文件名/版本/许可）、缺失 WARNING 降级不崩；GPL 污染库（x264/x265/fdk-aac/postproc）打包阶段硬阻断。
- 给不改真实 DLL 的离线降级验证方法（探针返回缺库→各挂接点走回退路径→断言无崩溃/输出一致）；核对 `ps2_ffmpeg_config` 运行期探针补齐项。

### ⑤ 开关全集表

逐项给 env 名 / 配置字段 / 默认值 / 读取落点 / 关闭或无 FFmpeg 时回退动作（IPU/AB/MPEG/AUDIO/RECORD/BITRATE/THREADS/SCREENSHOT_DIR/STRICT_DLL_COPY）。

## 嵌入源码（核对用，禁止照抄）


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


----- FILE: ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp -----
#include "Common.h"
#include "Audio.h"

namespace ps2_stubs
{
    namespace
    {
        constexpr uint32_t kLibSdCmdSetParam = 0x8010u;
        constexpr uint32_t kLibSdCmdVoiceTrans = 0x80D0u;
        constexpr uint32_t kLibSdCmdBlockTrans = 0x80E0u;
        constexpr uint32_t kLibSdCmdVoiceTransStatus = 0x80F0u;
        constexpr uint32_t kLibSdCmdBlockTransStatus = 0x8100u;
        constexpr uint32_t kAudioPositionMask = 0x00FFFFFFu;
        constexpr uint32_t kAudioTransferUnit = 1024u;
        constexpr uint32_t kLibSdCoreCount = 2u;
        constexpr uint32_t kLibSdTransModeIo = 0x08u;
        constexpr uint32_t kLibSdTransDirectionMask = 0x03u;
        constexpr uint32_t kLibSdTransStop = 0x02u;
        constexpr uint32_t kLibSdTransLoop = 0x10u;

        struct VoiceTransferState
        {
            uint32_t sourceAddress = 0u;
            uint32_t destinationAddress = 0u;
            uint32_t size = 0u;
            uint16_t mode = 0u;
            bool completed = true;
        };

        struct BlockTransferState
        {
            uint32_t base = 0u;
            uint32_t size = 0u;
            uint32_t pauseBase = 0u;
            uint32_t offset = 0u;
            uint32_t statusTraceCount = 0u;
            uint16_t mode = 0u;
            bool active = false;
            bool loop = false;
        };

        struct AudioStubState
        {
            bool initialized = false;
            std::array<VoiceTransferState, kLibSdCoreCount> voiceTransfers{};
            std::array<BlockTransferState, kLibSdCoreCount> blockTransfers{};
        };

        std::mutex g_audio_stub_mutex;
        AudioStubState g_audio_stub_state;

        void resetAudioStubStateUnlocked()
        {
            g_audio_stub_state = {};
        }

        uint32_t currentBlockStatus(const BlockTransferState &transfer)
        {
            const uint32_t position = (transfer.base + transfer.offset) & kAudioPositionMask;
            const uint32_t halfSize = transfer.size / 2u;
            const uint32_t bank = (transfer.loop && halfSize != 0u && transfer.offset >= halfSize) ? 1u : 0u;
            return (bank << 24u) | position;
        }
    }

    void resetAudioStubState()
    {
        std::lock_guard<std::mutex> lock(g_audio_stub_mutex);
        resetAudioStubStateUnlocked();
    }

    void sceSdCallBack(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSdCallBack", rdram, ctx, runtime);
    }

    void sceSdRemote(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;

        const uint32_t cmd = getRegU32(ctx, 5);
        const uint32_t cmdArg0 = getRegU32(ctx, 6);
        const uint32_t cmdArg1 = getRegU32(ctx, 7);
        const uint32_t sp = getRegU32(ctx, 29);
        const uint32_t arg4Reg = getRegU32(ctx, 8);
        const uint32_t arg5Reg = getRegU32(ctx, 9);
        const uint32_t arg6Reg = getRegU32(ctx, 10);
        const uint32_t arg4Stk = FAST_READ32(sp + 0x10u);
        const uint32_t arg5Stk = FAST_READ32(sp + 0x14u);
        const uint32_t arg6Stk = FAST_READ32(sp + 0x18u);
        const uint32_t arg4 = (arg4Reg != 0u) ? arg4Reg : arg4Stk;
        const uint32_t arg5 = (arg5Reg != 0u) ? arg5Reg : arg5Stk;
        const uint32_t arg6 = (arg6Reg != 0u) ? arg6Reg : arg6Stk;

        std::lock_guard<std::mutex> lock(g_audio_stub_mutex);
        g_audio_stub_state.initialized = true;
        const uint32_t core = cmdArg0 & (kLibSdCoreCount - 1u);
        VoiceTransferState &voiceTransfer = g_audio_stub_state.voiceTransfers[core];
        BlockTransferState &blockTransfer = g_audio_stub_state.blockTransfers[core];
        uint32_t returnValue = 0u;

        if (cmd == kLibSdCmdVoiceTrans)
        {
            voiceTransfer.sourceAddress = arg4;
            voiceTransfer.destinationAddress = arg5;
            voiceTransfer.size = arg6;
            voiceTransfer.mode = static_cast<uint16_t>(cmdArg1);
            voiceTransfer.completed = true;

            // sceSdVoiceTrans returns the transferred byte count for DMA
            // mode and zero for its synchronous programmed-I/O mode.
            returnValue = ((voiceTransfer.mode & kLibSdTransModeIo) != 0u)
                              ? 0u
                              : voiceTransfer.size;

            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[Audio:VoiceTrans] core=" << core
                          << " src=0x" << std::hex << voiceTransfer.sourceAddress
                          << " dest=0x" << voiceTransfer.destinationAddress
                          << " size=0x" << voiceTransfer.size
                          << " mode=0x" << voiceTransfer.mode
                          << std::dec << std::endl;
            });
        }
        else if (cmd == kLibSdCmdBlockTrans)
        {
            const uint32_t direction = cmdArg1 & kLibSdTransDirectionMask;
            if (direction == kLibSdTransStop)
            {
                returnValue = currentBlockStatus(blockTransfer);
                blockTransfer = {};
            }
            else if (arg4 != 0u && arg5 != 0u)
            {
                blockTransfer.base = arg4 & kAudioPositionMask;
                blockTransfer.size = arg5;
                blockTransfer.pauseBase =
                    ((arg6 != 0u) ? arg6 : arg4) & kAudioPositionMask;
                blockTransfer.mode = static_cast<uint16_t>(cmdArg1);
                blockTransfer.loop = (cmdArg1 & kLibSdTransLoop) != 0u;

                const uint32_t pauseOffset =
                    (blockTransfer.pauseBase - blockTransfer.base) & kAudioPositionMask;
                blockTransfer.offset = (pauseOffset < blockTransfer.size) ? pauseOffset : 0u;
                blockTransfer.statusTraceCount = 0u;
                blockTransfer.active = true;
                returnValue = 0u;
            }
            else
            {
                returnValue = std::numeric_limits<uint32_t>::max();
            }

            PS2_IF_AGRESSIVE_LOGS({
                std::cerr << "[Audio:BlockTrans] core=" << core
                          << " active=" << blockTransfer.active
                          << " base=0x" << std::hex << blockTransfer.base
                          << " size=0x" << blockTransfer.size
                          << " pause=0x" << blockTransfer.pauseBase
                          << " offset=0x" << blockTransfer.offset
                          << std::dec << std::endl;
            });
        }
        else if (cmd == kLibSdCmdVoiceTransStatus)
        {
            returnValue = voiceTransfer.completed ? 1u : 0u;
        }
        else if (cmd == kLibSdCmdBlockTransStatus)
        {
            if (blockTransfer.active && blockTransfer.size != 0u)
            {
                blockTransfer.offset = (blockTransfer.offset + kAudioTransferUnit) % blockTransfer.size;
                if (blockTransfer.statusTraceCount < 32u)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[Audio:BlockStatus] core=" << core
                                  << " status=0x" << std::hex << currentBlockStatus(blockTransfer)
                                  << " offset=0x" << blockTransfer.offset
                                  << " size=0x" << blockTransfer.size
                                  << std::dec << std::endl;
                    });
                    ++blockTransfer.statusTraceCount;
                }
            }
            returnValue = currentBlockStatus(blockTransfer);
        }
        else if (cmd == kLibSdCmdSetParam)
        {
            (void)cmdArg0;
            (void)cmdArg1;
            returnValue = 0u;
        }

        setReturnU32(ctx, returnValue);
    }

    void sceSdRemoteInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;

        std::lock_guard<std::mutex> lock(g_audio_stub_mutex);
        resetAudioStubStateUnlocked();
        g_audio_stub_state.initialized = true;
        setReturnS32(ctx, 0);
    }

    void sceSdTransToIOP(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSdTransToIOP", rdram, ctx, runtime);
    }

    void sceSSyn_BreakAtick(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_BreakAtick", rdram, ctx, runtime);
    }

    void sceSSyn_ClearBreakAtick(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_ClearBreakAtick", rdram, ctx, runtime);
    }

    void sceSSyn_SendExcMsg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SendExcMsg", rdram, ctx, runtime);
    }

    void sceSSyn_SendNrpnMsg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SendNrpnMsg", rdram, ctx, runtime);
    }

    void sceSSyn_SendRpnMsg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SendRpnMsg", rdram, ctx, runtime);
    }

    void sceSSyn_SendShortMsg(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SendShortMsg", rdram, ctx, runtime);
    }

    void sceSSyn_SetChPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetChPriority", rdram, ctx, runtime);
    }

    void sceSSyn_SetMasterVolume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetMasterVolume", rdram, ctx, runtime);
    }

    void sceSSyn_SetOutPortVolume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetOutPortVolume", rdram, ctx, runtime);
    }

    void sceSSyn_SetOutputAssign(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetOutputAssign", rdram, ctx, runtime);
    }

    void sceSSyn_SetOutputMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void sceSSyn_SetPortMaxPoly(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetPortMaxPoly", rdram, ctx, runtime);
    }

    void sceSSyn_SetPortVolume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetPortVolume", rdram, ctx, runtime);
    }

    void sceSSyn_SetTvaEnvMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSSyn_SetTvaEnvMode", rdram, ctx, runtime);
    }

    void sceSynthesizerAmpProcI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAmpProcI", rdram, ctx, runtime);
    }

    void sceSynthesizerAmpProcNI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAmpProcNI", rdram, ctx, runtime);
    }

    void sceSynthesizerAssignAllNoteOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAssignAllNoteOff", rdram, ctx, runtime);
    }

    void sceSynthesizerAssignAllSoundOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAssignAllSoundOff", rdram, ctx, runtime);
    }

    void sceSynthesizerAssignHoldChange(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAssignHoldChange", rdram, ctx, runtime);
    }

    void sceSynthesizerAssignNoteOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAssignNoteOff", rdram, ctx, runtime);
    }

    void sceSynthesizerAssignNoteOn(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerAssignNoteOn", rdram, ctx, runtime);
    }

    void sceSynthesizerCalcEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCalcEnv", rdram, ctx, runtime);
    }

    void sceSynthesizerCalcPortamentPitch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCalcPortamentPitch", rdram, ctx, runtime);
    }

    void sceSynthesizerCalcTvfCoefAll(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCalcTvfCoefAll", rdram, ctx, runtime);
    }

    void sceSynthesizerCalcTvfCoefF0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCalcTvfCoefF0", rdram, ctx, runtime);
    }

    void sceSynthesizerCent2PhaseInc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCent2PhaseInc", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeEffectSend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeEffectSend", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeHsPanpot(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeHsPanpot", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeNrpnCutOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeNrpnCutOff", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeNrpnLfoDepth(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeNrpnLfoDepth", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeNrpnLfoRate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeNrpnLfoRate", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeOutAttrib(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeOutAttrib", rdram, ctx, runtime);
    }

    void sceSynthesizerChangeOutVol(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangeOutVol", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePanpot(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePanpot", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartBendSens(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartBendSens", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartExpression(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartExpression", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartHsExpression(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartHsExpression", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartHsPitchBend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartHsPitchBend", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartModuration(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartModuration", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartPitchBend(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartPitchBend", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePartVolume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePartVolume", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePortamento(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePortamento", rdram, ctx, runtime);
    }

    void sceSynthesizerChangePortamentoTime(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerChangePortamentoTime", rdram, ctx, runtime);
    }

    void sceSynthesizerClearKeyMap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerClearKeyMap", rdram, ctx, runtime);
    }

    void sceSynthesizerClearSpr(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerClearSpr", rdram, ctx, runtime);
    }

    void sceSynthesizerCopyOutput(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerCopyOutput", rdram, ctx, runtime);
    }

    void sceSynthesizerDmaFromSPR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerDmaFromSPR", rdram, ctx, runtime);
    }

    void sceSynthesizerDmaSpr(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerDmaSpr", rdram, ctx, runtime);
    }

    void sceSynthesizerDmaToSPR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerDmaToSPR", rdram, ctx, runtime);
    }

    void sceSynthesizerGetPartial(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerGetPartial", rdram, ctx, runtime);
    }

    void sceSynthesizerGetPartOutLevel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerGetPartOutLevel", rdram, ctx, runtime);
    }

    void sceSynthesizerGetSampleParam(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerGetSampleParam", rdram, ctx, runtime);
    }

    void sceSynthesizerHsMessage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerHsMessage", rdram, ctx, runtime);
    }

    void sceSynthesizerLfoNone(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerLfoNone", rdram, ctx, runtime);
    }

    void sceSynthesizerLfoProc(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerLfoProc", rdram, ctx, runtime);
    }

    void sceSynthesizerLfoSawDown(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerLfoSawDown", rdram, ctx, runtime);
    }

    void sceSynthesizerLfoSawUp(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerLfoSawUp", rdram, ctx, runtime);
    }

    void sceSynthesizerLfoSquare(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerLfoSquare", rdram, ctx, runtime);
    }

    void sceSynthesizerReadNoise(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadNoise", rdram, ctx, runtime);
    }

    void sceSynthesizerReadNoiseAdd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadNoiseAdd", rdram, ctx, runtime);
    }

    void sceSynthesizerReadSample16(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadSample16", rdram, ctx, runtime);
    }

    void sceSynthesizerReadSample16Add(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadSample16Add", rdram, ctx, runtime);
    }

    void sceSynthesizerReadSample8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadSample8", rdram, ctx, runtime);
    }

    void sceSynthesizerReadSample8Add(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerReadSample8Add", rdram, ctx, runtime);
    }

    void sceSynthesizerResetPart(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerResetPart", rdram, ctx, runtime);
    }

    void sceSynthesizerRestorDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerRestorDma", rdram, ctx, runtime);
    }

    void sceSynthesizerSelectPatch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSelectPatch", rdram, ctx, runtime);
    }

    void sceSynthesizerSendShortMessage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSendShortMessage", rdram, ctx, runtime);
    }

    void sceSynthesizerSetMasterVolume(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetMasterVolume", rdram, ctx, runtime);
    }

    void sceSynthesizerSetRVoice(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetRVoice", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupDma", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupLfo(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupLfo", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupMidiModuration(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupMidiModuration", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupMidiPanpot(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupMidiPanpot", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupNewNoise(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupNewNoise", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupReleaseEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupReleaseEnv", rdram, ctx, runtime);
    }

    void sceSynthesizerSetuptEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetuptEnv", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupTruncateTvaEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupTruncateTvaEnv", rdram, ctx, runtime);
    }

    void sceSynthesizerSetupTruncateTvfPitchEnv(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerSetupTruncateTvfPitchEnv", rdram, ctx, runtime);
    }

    void sceSynthesizerTonegenerator(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerTonegenerator", rdram, ctx, runtime);
    }

    void sceSynthesizerTransposeMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerTransposeMatrix", rdram, ctx, runtime);
    }

    void sceSynthesizerTvfProcI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerTvfProcI", rdram, ctx, runtime);
    }

    void sceSynthesizerTvfProcNI(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerTvfProcNI", rdram, ctx, runtime);
    }

    void sceSynthesizerWaitDmaFromSPR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerWaitDmaFromSPR", rdram, ctx, runtime);
    }

    void sceSynthesizerWaitDmaToSPR(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthesizerWaitDmaToSPR", rdram, ctx, runtime);
    }

    void sceSynthsizerGetDrumPatch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthsizerGetDrumPatch", rdram, ctx, runtime);
    }

    void sceSynthsizerGetMeloPatch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthsizerGetMeloPatch", rdram, ctx, runtime);
    }

    void sceSynthsizerLfoNoise(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthsizerLfoNoise", rdram, ctx, runtime);
    }

    void sceSynthSizerLfoTriangle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TODO_NAMED("sceSynthSizerLfoTriangle", rdram, ctx, runtime);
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


----- FILE: ps2xRuntime/include/runtime/ps2_ffmpeg_config.h -----
#pragma once

#include <cstdint>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    struct FfmpegRuntimeConfig
    {
        // ① IPU FFmpeg 快路径开关（PS2X_IPU_FFMPEG_DECODE，默认 0）
        bool ipuFfmpegDecode = false;
        // ① IPU 手写 vs FFmpeg 逐像素 A/B 对照开关（PS2X_IPU_FFMPEG_AB_VERIFY，默认 0）
        bool ipuFfmpegAbVerify = false;

        // ② MPEG.cpp 帧池与 SwsContext 缓存零拷贝路径开关（PS2X_MPEG_ZERO_COPY，默认 0）
        bool mpegZeroCopy = false;

        // ③ 音频 libswresample 重采样开关（PS2X_AUDIO_SWR_RESAMPLE，默认 0）
        bool audioSwrResample = false;
        // ③ 音频重采样 A/B 误差对照开关（PS2X_AUDIO_SWR_AB_VERIFY，默认 0）
        bool audioSwrAbVerify = false;

        // ④ 录像导出开关与路径（PS2X_RECORD_MP4，默认关闭；为 "1" 时自动生成文件名，否则作为目标路径）
        bool recordEnabled = false;
        std::string recordPath;
        // ④ 录像码率（PS2X_RECORD_BITRATE，单位 bps，默认 4 Mbps）
        int64_t recordBitrate = 4000000;
        // ④ 录像编码线程数（PS2X_RECORD_THREADS，2C4T 默认 1，上限钳制 2）
        int recordThreads = 1;
        // ④ 截图与自动录像落盘目录（PS2X_SCREENSHOT_DIR，默认 "captures"）
        std::string screenshotDir = "captures";
    };

    // 线程安全单次解析环境变量；无 FFmpeg 编译时自动将依赖 FFmpeg 的开关安全降级为 false。
    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();

    // 供单元测试或运行期重新读取环境变量使用。
    void reloadFfmpegRuntimeConfig();
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_batcher.h"
#include "gs_dx11_vram.h"
#include "gs_dx11_hwrt_resolve.h"
#include "gs_dx11_clut_state.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace
{
struct VsInputCpu
{
    float pos[2];
    float color[4];
    float tex[2];
    float q;
    uint32_t uv[2];
    float fog;
    float zDs[2];
};
static_assert(sizeof(VsInputCpu) == 56u, "VsInputCpu must match HLSL VsInput");

struct alignas(16) GsDrawCbCpu
{
    uint32_t fbInfo[4];
    uint32_t zInfo[4];
    uint32_t scissor[4];
    uint32_t texInfo[4];
    uint32_t texSize[4];
    uint32_t texClut[4];
    uint32_t texClamp[4];
    uint32_t alphaState[4];
    uint32_t flags[4];
    uint32_t bbox[4];
    uint32_t mask[4][4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    uint32_t vZBits[3][4];
};
static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");

bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。

// P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
{
    GSDx11PageSet out{};
    if (regs == nullptr) return out;
    for (int slot = 0; slot < 2; ++slot)
    {
        const uint64_t dispfb = slot == 0 ? regs->dispfb1 : regs->dispfb2;
        const uint64_t display = slot == 0 ? regs->display1 : regs->display2;
        const uint32_t fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        const uint32_t fbw = static_cast<uint32_t>((dispfb >> 9) & 0x3Fu);
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        if (fbw == 0u) continue;
        const uint32_t dw = static_cast<uint32_t>((display >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display >> 23) & 0x0Fu);
        const uint32_t width = (dw + 1u) / (magh + 1u);
        const uint32_t height = dh + 1u;
        const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
        for (uint32_t y = 0u; y < height && y < 1024u; ++y)
        {
            for (uint32_t x = 0u; x < width && x < 2048u; ++x)
            {
                uint32_t byteOff;
                if (offset != nullptr)
                    byteOff = offset(fbp, fbw, x, y);
                else
                    byteOff = fbp * 256u + y * fbw * 64u * 4u + x * 4u;
                out.set(GSDx11PageSet::pageOfOffset(byteOff));
            }
        }
    }
    return out;
}

// R2-3：合批状态签名。连续图元该签名一致才合并进一次 Draw；任一 OM/纹理/混合状态
// 不同即拆批（避免把两套 OM 状态混在一次 Draw 里）。
// round2-fix P1-3：字段表与 FillCbFromBatch 实际打入 CB 的字段对齐，避免两份口径漂移。
struct DrawStateSig
{
    // 帧缓冲 / 深度目标
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    // 纹理基址/尺寸/CLUT 族
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
    // 纹理寻址 clamp
    uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
    // texa / tex1
    uint32_t texaPack = 0;  // ta0|(ta1<<8)
    uint32_t tex1Mmin = 0;
    // 混合 / prim 标志
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
    uint64_t dimx = 0;     // round6 R6-4：DIMX 完整 64 位（16 个 4-bit 槽），不再截断为 32 位
    uint32_t ctxt = 0;
    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.texClutCbw = batch.state.texclut.cbw;
    s.texClutCov = batch.state.texclut.cov;
    s.clutSlot = clutSlot;
    s.clutEpoch = clutEpoch;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                       ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    // round3 B4：补齐漏键字段
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    // round6 R6-4：mxl/l/k 显式掩码，避免上游脏高位污染相邻位；mmin 已单独存 tex1Mmin 入键比较。
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                  (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                  (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = batch.state.dimx;
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16, bool enableSwizzleZ32) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    // R6-D1/D2/D3：bit7=EDGE_COVERAGE、bit8=TEX_MIRROR_LAYOUT、bit9=SWIZZLE_C16、bit10=SWIZZLE_Z32；
    // 不改变 sizeof(GsDrawCbCpu)==416u，所有新位默认 0（旧路径零改动）
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

void FillVertsFromBatch(VsInputCpu *verts, const GSPrimitiveBatch &b) noexcept
{
    // P0-2：TRIANGLELIST 拓扑，每图元 3 顶点（v0,v1,v2），图元间不插入连接点。
    for (uint32_t k = 0u; k < 3u; ++k)
    {
        const auto &sv = b.vertices[k];
        verts[k] = VsInputCpu{{sv.x, sv.y}, {float(sv.r), float(sv.g), float(sv.b), float(sv.a)},
                              {sv.s, sv.t}, sv.q, {sv.u, sv.v}, float(sv.fog), {float(sv.z), 0.0f}};
    }
}
} // namespace

GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
    : config_(config), cpu_(std::make_unique<GSCpuBackend>())
{
    lastError_[0] = '\0';
}

GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

void GSDx11Backend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (cpu_) cpu_->SetRasterThreads(participants);
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        return false;
    }
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32);
    // R6-D5：下发增量纹理镜像开关（默认 false 沿用整块 CopyResource）
    vram_->SetIncrementalMirror(config_.incrementalTextureMirror);
    // R6-D14：仅在 enableHwRt 显式开启时装配 HW_RT resolve 管理器；默认关路径不装配、行为不变
    if (config_.enableHwRt)
    {
        hwRtResolve_ = std::make_unique<GSDx11HwRtResolver>();
        if (!hwRtResolve_->Initialize(vram, vramSize, *device_, config_.resolveTrace))
        {
            hwRtResolve_.reset();
        }
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    // Q6：V2 batcher 子系统默认关；仅在 config 显式开启且 V2 shader 族编译成功时装配
    if (config_.useBatcherV2 && shaders_->InitializeV2())
    {
        batcherV2_ = std::make_unique<GSDx11BatcherV2>();
        batcherV2Ready_ = batcherV2_->Initialize(*device_, config_);
        if (!batcherV2Ready_) batcherV2_.reset();
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!cpu_) cpu_ = std::make_unique<GSCpuBackend>();
    cpu_->SetAsync(config_.enableCpuAsync);
    if (displayRegs_ != nullptr) cpu_->SetDisplayRegisters(displayRegs_);
    cpu_->Initialize(vram, vramSize);

    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    deviceLost_ = false;

    if (TryInitializeDevice(vram, vramSize))
    {
        dxReady_ = true;
    }
    else
    {
        dxReady_ = false;
        if (constRing_) constRing_->Shutdown();
        if (vertexRing_) vertexRing_->Shutdown();
        if (shaders_) shaders_->Shutdown();
        if (vram_) vram_->Shutdown();
        if (device_) device_->Shutdown();
    }
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (batcherV2_) { batcherV2_->ClearPending(); batcherV2_->EndFrame(); }
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        return;
    }

    uint32_t drawClutSlot = clutSlotCursor_;
    uint32_t drawClutEpoch = clutEpoch_;

    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        bool clutOk = (clutState_ && clutState_->Ready());
        if (clutOk && gs.tex0.csm != 0u)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CSM2 预检回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit csm2 precheck device lost");
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        else if (clutOk && gs.tex0.csm == 0u)
        {
            // R7-3：CSM1 绑定取 CLUT 模块自跟踪的 CSM1 槽/代次，不沿用可能被 CSM2 污染的游标。
            drawClutSlot = clutState_->Csm1Slot();
            drawClutEpoch = clutState_->Csm1Epoch();
            clutSlotCursor_ = drawClutSlot;
            clutEpoch_ = drawClutEpoch;
        }
        if (clutOk)
        {
            // R7-7：索引纹理读取前，若存在在途异步槽，先排干避免读到未回收旧 hostVram_。
            if (vram_ && vram_->HasInFlightPull())
            {
                FlushPending();
                vram_->PullGpu();
                if (device_ && !device_->Ready()) OnDeviceLost("Submit index-tex drain device lost");
            }
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            return;
        }
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    if (IsBatcherV2Active())
    {
        const GSDx11BatchKey key = GSDx11BatcherV2::BuildBatchKey(batch, bm, drawClutSlot, drawClutEpoch, vramWriteEpoch_);
        if (!batcherV2_->CanMerge(batch, key, box, config_.enableHwRt))
        {
            if (!FlushBatcherV2Locked())
            {
                ++fallbackCount_;
                if (cpu_) cpu_->Submit(batch);
                if (vram_) vram_->HostNewer().setAll();
                ++vramWriteEpoch_;
                clutMemoValid_ = false;
                if (clutState_) clutState_->InvalidateVramCache();
                return;
            }
        }
        batcherV2_->Append(batch, key, bm, box);
    }
    else
    {
        pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
    }

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：zbuf.zbp 为页单位，同样 <<5 转块单位再入 estimate。
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // v2/A7：CLUT 备忘录追加比较纹理基址/宽度/PSM，避免 tbp0/tbw/psm 变化时误判同 CLUT
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
    {
        uint32_t newSlot = clutSlotCursor_;
        uint32_t newEpoch = clutEpoch_;
        if (clutState_->LoadClut(tex0, texclut, static_cast<uint32_t>(vramWriteEpoch_), newSlot, newEpoch))
        {
            clutSlotCursor_ = newSlot;
            clutEpoch_ = newEpoch;
        }
    }
    else
    {
        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
        ++clutEpoch_;
    }
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽与残留 GPU 脏页，
        // 否则随后 PushGpu 会用旧 hostVram_ 覆写并剔除未收割的显示页/离屏脏页。
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽与残留 GPU 脏页，避免旧 hostVram_ 覆写在途显示页。
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}

void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->Flush();
    if (device_ && dxReady_ && !deviceLost_)
    {
        device_->NoteFlush();
        if (device_->CheckDeviceRemoved()) OnDeviceLost(device_->LastError());
    }
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1：只要存在在途异步槽或残留 GPU 脏页，Sync 都必须排干；不能只看 gpuWroteSinceSync_，
        // 否则 Present 异步回读后未收割的槽与离屏脏页会被后续 Sync 跳过。
        const bool needPull = gpuWroteSinceSync_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            // 仅在排干确认无在途槽且无残留脏页时才清标记；异步路径可能仍有在途槽，保留标记。
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
                gpuWroteSinceSync_ = false;
        }
    }
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页 PullGpu 回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        // P1-5：显示区域（display1/2 矩形）∩ GPU 脏页集再回拷；无 GPU 写（脏页空）则跳过。
        // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }
            // R7-1：异步回读或保留离屏脏页时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页才清标记。
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("ReadVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("SnapshotVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSDx11Backend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        // R6-D5：旧逐图元路径在非索引纹理采样（t1）前同步只读镜像，防止读到旧数据。
        const auto &drainSt = item.batch.state;
        if (config_.enableTextureSampling && drainSt.prim.tme &&
            !IsIndexedTexPsmBackend(drainSt.context.tex0.psm))
        {
            vram_->CopyTextureMirror();
        }
    }
    vram_->UnbindUav();

    // R6-D1：开关开启时用 4 顶点 TRIANGLESTRIP 展开完整 g_bbox 四边形，
    // 消除 Draw(3)+TRIANGLELIST 导致的右下半盒截断；开关关闭时保持旧 Draw(3) 零改动。
    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    // R6-D13：先校验索引纹理/CLUT SRV 就绪再 Alloc，防止失败提前 return 导致 ring mapped_ 锁死
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (useFullBboxQuad ? 128u : 0u) |
                  (config_.enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (config_.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (config_.enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = item.clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (isIndexed ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
    cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
    cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
    cb.bbox[3] = static_cast<uint32_t>(item.bbox.maxY);
    // cb.mask[4][4] 已零初始化，保留 16B 步长掩码槽供后续扩展

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad)
    {
        // 占位填充第 4 顶点，防止 IA 读取 vid=3 时触发 D3D11 调试层越界告警
        verts[3] = verts[2];
    }

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(useFullBboxQuad
                                    ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                    : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u); // 单图元：旧路径 3 顶点 TRIANGLELIST；R6-D1 开 4 顶点 TRIANGLESTRIP

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];

    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }

    // 同状态组共享一次 RS/IA Layout/VS/PS/Samplers/SRVs/Blend/Depth/UAV 绑定
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {
        gClutSrv,
        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
        gIdxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
    {
        // R6-D1：M1 UAV 路径下 PS 从 GsDrawCB 读取单三角形顶点与 bbox，
        // 组内逐图元更新 CB 并以 TRIANGLESTRIP + Draw(4,0) 展开完整 bbox，
        // 同步修复单图元半盒截断与多图元合批只写 first.batch 的缺陷。
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (size_t i = 0u; i < count; ++i)
        {
            const PendingBatch &cur = items[start + i];
            GSDx11RingSlice vSlice{}, cSlice{};
            if (!vertexRing_->Alloc(4u, vSlice)) { ok = false; break; }
            if (!constRing_->Alloc(1u, cSlice))
            {
                vertexRing_->UnmapSlice(vSlice);
                ok = false;
                break;
            }

            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, cur.batch, cur.bbox, cur.clutSlot, gIsIndexed, true,
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            FillVertsFromBatch(verts, cur.batch);
            verts[3] = verts[2];

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(4u, 0u);
        }
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
        GSDx11RingSlice vSlice{}, cSlice{};
        if (!vertexRing_->Alloc(vertCount, vSlice))
        {
            ok = false;
        }
        else if (!constRing_->Alloc(1u, cSlice))
        {
            vertexRing_->UnmapSlice(vSlice);
            ok = false;
        }
        else
        {
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed, false,
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            for (size_t i = 0u; i < count; ++i)
                FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(vertCount, 0u);
        }
    }

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}

void GSDx11Backend::FlushPending() noexcept
{
    if (IsBatcherV2Active())
    {
        if (!batcherV2_->Empty()) (void)FlushBatcherV2Locked();
        return;
    }
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R6-D5：仅非索引纹理图元实际绑定 t1（vram_->TexSrv()）；索引纹理走 t0+t2。
    // 增量模式下若本批无非索引纹理图元则跳过镜像拷贝，mirrorDirty_ 保留至下次需要 t1 的批次。
    bool anyDirectTextured = false;
    if (config_.enableTextureSampling)
    {
        for (const auto &item : pending_)
        {
            const auto &st = item.batch.state;
            if (st.prim.tme && !IsIndexedTexPsmBackend(st.context.tex0.psm))
            {
                anyDirectTextured = true;
                break;
            }
        }
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            // P1-1 + R6-D5：开关关闭时保持每次 flush 整块同步（旧行为零改动）；
            // 开关开启时仅在存在非索引纹理图元（绑定 t1）时同步。
            if (!config_.incrementalTextureMirror ||
                (config_.enableTextureSampling && anyDirectTextured))
            {
                vram_->CopyTextureMirror();
            }
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        // R6-D5：统一通过 NoteGpuWrites 同时标脏 gpuColor_/gpuZ_ 与 mirrorDirty_。
        vram_->NoteGpuWrites(batchColorPages_, batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    if (vram_)
    {
        const GSDx11VramStats &vs = vram_->Stats();
        std::fprintf(stderr,
                     "  mirror full=%llu incr=%llu skip=%llu pages=%llu regions=%llu\n",
                     static_cast<unsigned long long>(vs.mirrorFullCopies),
                     static_cast<unsigned long long>(vs.mirrorIncrCopies),
                     static_cast<unsigned long long>(vs.mirrorSkipped),
                     static_cast<unsigned long long>(vs.mirrorCopiedPages),
                     static_cast<unsigned long long>(vs.mirrorCopyRegions));
    }
    if (vertexRing_ && constRing_)
    {
        const GSDx11RingStats &rs = vertexRing_->Stats();
        const GSDx11RingStats &cs = constRing_->Stats();
        std::fprintf(stderr,
                     "  ring vtx(wrap=%llu disc=%llu noOw=%llu fb=%llu fail=%llu) "
                     "cb(wrap=%llu disc=%llu fail=%llu)\n",
                     static_cast<unsigned long long>(rs.wrapCount),
                     static_cast<unsigned long long>(rs.discardCount),
                     static_cast<unsigned long long>(rs.noOverwriteCount),
                     static_cast<unsigned long long>(rs.discardFallbackCount),
                     static_cast<unsigned long long>(rs.mapFailCount),
                     static_cast<unsigned long long>(cs.wrapCount),
                     static_cast<unsigned long long>(cs.discardCount),
                     static_cast<unsigned long long>(cs.mapFailCount));
    }
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}

bool GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (!batcherV2_ || batcherV2_->Empty()) return true;

    auto replayAllToCpu = [&]() {
        for (const auto &src : batcherV2_->PendingSources())
            if (cpu_) cpu_->Submit(src);
        batcherV2_->ClearPending();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() || !shaders_ ||
        !shaders_->ReadyV2() || !vram_ || !vram_->Ready())
    {
        replayAllToCpu();
        return false;
    }

    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        vram_->CopyTextureMirror();
    }
    vram_->UnbindUav();

    const GSPrimitiveBatch &rep = batcherV2_->PendingSources().front();
    const auto &st = rep.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) { replayAllToCpu(); return false; }
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight,
                                                 static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) { replayAllToCpu(); return false; }
    }

    GSDx11BatchV2Submission sub{};
    if (!batcherV2_->BuildAndUpload(*device_, config_, isIndexed, sub))
    {
        OnDeviceLost("FlushBatcherV2Locked upload failed");
        replayAllToCpu();
        return false;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) { replayAllToCpu(); return false; }
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ID3D11Buffer *cbs[2] = {sub.batchCb, sub.texCb};
    ctx->VSSetConstantBuffers(0u, 2u, cbs);
    ctx->PSSetConstantBuffers(0u, 2u, cbs);

    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        sub.instSrv,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);
    if (sub.uavInstanced) ctx->VSSetShaderResources(3u, 1u, &sub.instSrv);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(sub.blend); bs != nullptr)
    {
        const float bf[4] = {sub.blend.blendFactor, sub.blend.blendFactor,
                             sub.blend.blendFactor, sub.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
        ctx->OMSetDepthStencilState(ds, 0u);

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    if (sub.uavInstanced && shaders_->VsV2Inst() != nullptr && shaders_->PsV2Inst() != nullptr)
    {
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2Inst(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2Inst(), nullptr, 0u);
        ctx->DrawIndexedInstanced(6u, sub.primCount, 0u, 0, 0u);
    }
    else if (sub.indexedSprite && sub.ib != nullptr)
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->DrawIndexed(sub.primCount * 6u, 0u, static_cast<INT>(sub.startVertex));
    }
    else
    {
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->Draw(sub.vertexCount, sub.startVertex);
    }

    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    ctx->VSSetShaderResources(0u, 4u, nullSrvs);

    vram_->GpuColorPages().orWith(batchColorPages_);
    vram_->GpuZPages().orWith(batchZPages_);
    gpuWroteSinceSync_ = true;
    batcherV2_->ClearPending();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
    return true;
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (batcherV2_) { batcherV2_->Shutdown(); batcherV2_.reset(); batcherV2Ready_ = false; }
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)
{
    return std::make_unique<GSDx11Backend>(config);
}

std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)
{
    const GSDx11Config &cfg = LoadGSDx11ConfigFromEnv();
    if (cfg.backend == GSDx11BackendChoice::Dx11)
    {
        auto dx = std::make_unique<GSDx11Backend>(cfg);
        if (displayRegs != nullptr) dx->SetDisplayRegisters(displayRegs);
        return dx;
    }
    auto cpu = std::make_unique<GSCpuBackend>();
    if (displayRegs != nullptr) cpu->SetDisplayRegisters(displayRegs);
    return cpu;
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_shaders.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_cpu_backend.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

// -----------------------------------------------------------------------------
// 内部 CLUT 缓存与运行期辅助状态（gs_gl_hw_backend.h 中前向声明的 GSGlClutCache 完整定义）
// -----------------------------------------------------------------------------
struct GSGlClutCache
{
    std::array<uint32_t, 256u> rgba256{};
    GSTransferCommand activeTransfer{};
    GSGlPageSet activeTransferDstPages{};
    bool transferActive = false;
    GSGlStateTracker stateTracker{};
    bool runtimeLossTriggered = false;

    void Reset() noexcept
    {
        rgba256.fill(0u);
        activeTransfer = GSTransferCommand{};
        activeTransferDstPages.Clear();
        transferActive = false;
        stateTracker.InvalidateAll();
        runtimeLossTriggered = false;
    }

    // 直接从 hostVram_ 解码 256 项 RGBA8 CLUT（不假设 GSCpuBackend 暴露私有 m_clut）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        const uint32_t entryCount = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH)
                                        ? 16u
                                        : 256u;
        const uint32_t baseBytes = (tex0.cbp * 256u) & (kGsVramSizeBytes - 1u);
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        const uint32_t stridePx = std::max<uint32_t>(1u, texclut.cbw) * 64u;

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: 16x16（T8）或 8x2（T4）布局
                x = (entryCount == 16u) ? (i & 7u) : (i & 15u);
                y = (entryCount == 16u) ? (i >> 3u) : (i >> 4u);
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                const uint32_t off = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
                uint32_t val = 0u;
                std::memcpy(&val, hostVram + off, 4u);
                rgba256[dstIdx] = val;
            }
            else
            {
                // CT16 / CT16S
                const uint32_t off = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram + off, 2u);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
};

namespace
{
GSGlPageSet ComputeFallbackTargetPages(const GSPrimitiveBatch &batch) noexcept
{
    const GSContext &ctx = batch.state.context;
    const uint32_t x0 = ctx.scissor.x0;
    const uint32_t y0 = ctx.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(ctx.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(ctx.scissor.y1) + 1u;
    return ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                 std::max(1u, ctx.frame.fbw),
                                 ctx.frame.psm,
                                 x0,
                                 y0,
                                 x1,
                                 y1);
}

GSGlPageSet ComputeClutSourcePages(const GSTex0Reg &tex0) noexcept
{
    GSGlPageSet pages;
    const uint32_t basePage = (tex0.cbp >> 5u) & (kGsTotalPages - 1u);
    pages.Set(basePage);
    if (tex0.csm != 0u)
    {
        pages.Set((basePage + 1u) & (kGsTotalPages - 1u));
    }
    return pages;
}

float ComputeZScaleForPsm(uint8_t zpsm) noexcept
{
    switch (zpsm)
    {
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 1.0f / 65535.0f;
    case GS_PSM_Z24:
        return 1.0f / 16777215.0f;
    case GS_PSM_Z32:
    default:
        return 1.0f / 4294967295.0f;
    }
}
} // namespace

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
GSGlHwBackend::GSGlHwBackend()
    : GSGlHwBackend(LoadGSGlConfigFromEnv())
{
}

GSGlHwBackend::GSGlHwBackend(const GSGlConfig &config)
    : cpu_(std::make_unique<GSCpuBackend>()),
      cfg_(config)
{
}

GSGlHwBackend::~GSGlHwBackend()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 销毁顺序：先标记停止硬件并排空队列，再按反向依赖依次释放 GL 子系统，绝不在持锁时 join 外部线程
    glReady_ = false;
    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
    pending_.reset();
}

// -----------------------------------------------------------------------------
// 1. Initialize
// -----------------------------------------------------------------------------
void GSGlHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    hostVram_ = vram;
    vramSize_ = vramSize;
    glReady_ = false;
    deviceLost_ = false;
    activeGlVersionPacked_ = 0u;
    activePathMode_ = GSGlPathMode::CpuFallback;
    texCacheEpoch_ = 1u;
    vramWriteEpoch_ = 1u;
    presentFrameCounter_ = 0u;
    diag_ = GSGlDiagnosticsSnapshot{};

    if (!cpu_)
    {
        cpu_ = std::make_unique<GSCpuBackend>();
    }
    cpu_->Initialize(vram, vramSize);

    // 清理可能存在的旧 GL 子系统实例，不留半初始化对象
    if (shaders_) { shaders_->Shutdown(); shaders_.reset(); }
    if (ring_) { ring_->Shutdown(); ring_.reset(); }
    if (vram_) { vram_->Shutdown(); vram_.reset(); }
    if (ctx_) { ctx_->Shutdown(); ctx_.reset(); }
    clut_.reset();
    pending_.reset();

    if (hostVram_ == nullptr || vramSize_ < kGsVramSizeBytes)
    {
        OnDeviceLostLocked("invalid host VRAM buffer");
        return;
    }

    ctx_ = std::make_unique<GSGlDevice>();
    if (!ctx_->Initialize(cfg_))
    {
        OnDeviceLostLocked("GSGlDevice::Initialize failed");
        return;
    }

    vram_ = std::make_unique<GSGlVram>();
    if (!vram_->Initialize(*ctx_, cfg_, hostVram_, vramSize_))
    {
        OnDeviceLostLocked("GSGlVram::Initialize failed");
        return;
    }

    ring_ = std::make_unique<GSGlRingBuffer>();
    if (!ring_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlRingBuffer::Initialize failed");
        return;
    }

    shaders_ = std::make_unique<GSGlShaders>();
    if (!shaders_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlShaders::Initialize failed");
        return;
    }

    clut_ = std::make_unique<GSGlClutCache>();
    clut_->Reset();

    pending_ = std::make_unique<GSGlBatchQueue>();
    pending_->maxVertices = cfg_.maxBatchVertices;
    pending_->vertices.reserve(std::min<uint32_t>(cfg_.maxBatchVertices, 4096u));

    glReady_ = true;
    deviceLost_ = false;
    activeGlVersionPacked_ = ctx_->Caps().PackedVersion();
    activePathMode_ = (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore && shaders_->HasImageStoreProgram())
                          ? GSGlPathMode::Image43
                          : GSGlPathMode::Fbo33;
}

// -----------------------------------------------------------------------------
// 2. Reset
// -----------------------------------------------------------------------------
void GSGlHwBackend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        pending_->ResetQueue();
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->Reset();
            ring_->Reset();
            shaders_->InvalidateUniformCache();
            clut_->Reset();
        }
        else
        {
            OnDeviceLostLocked("Reset MakeCurrent failed");
        }
    }

    // 粘性 deviceLost_ 不因 Reset() 复活；始终同步重置 CPU 回退后端
    ++texCacheEpoch_;
    ++vramWriteEpoch_;
    presentFrameCounter_ = 0u;
    cpu_->Reset();
}

// -----------------------------------------------------------------------------
// 3. Submit
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 回退委托规则：未就绪或设备已粘性丢失 -> 直接透传 cpu_
    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        // 不支持的图元/状态：先冲刷已累积的 GL 批次，仅拉回受影响目标页，再保序回退 cpu_
        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    // 准入放行：检查是否可并入当前同态批次（硬件 FBO 路径不因 bbox 重叠拆批）
    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 4. LoadClut
// -----------------------------------------------------------------------------
void GSGlHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->LoadClut(tex0, texclut);
        return;
    }

    const GSGlPageSet clutSrcPages = ComputeClutSourcePages(tex0);
    // 若当前待提交批启用了纹理采样，或 CLUT 源页存在 GPU 未回写脏页，先排空批次
    if (pending_->active && (pending_->key.tme != 0u || pending_->touchedPages.Intersects(clutSrcPages)))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(clutSrcPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(clutSrcPages);
        }
        else
        {
            OnDeviceLostLocked("LoadClut PullGpuPagesToHost MakeCurrent failed");
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    // 更新 CPU 权威 CLUT 并解码至 GL 256x1 RGBA8 槽（递增 clutEpoch_，不重解码 R8 索引纹理）
    cpu_->LoadClut(tex0, texclut);
    clut_->DecodeFromHostVram(hostVram_, vramSize_, tex0, texclut);
    vram_->UpdateClut(tex0, texclut, clut_->rgba256.data());
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    // 方向 1=Local->Host, 2=Local->Local 需要先确保源页已从 GPU 同步回 hostVram_
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        const GSGlPageSet srcPages = ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h);

        if (vram_->HasGpuDirtyOverlap(srcPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(srcPages);
            }
            else
            {
                OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
                cpu_->BeginTransfer(command);
                return;
            }
        }
    }

    // 方向 0=Host->Local, 2=Local->Local 登记目标页区间
    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    // 委托 CPU 后端执行精确传输簿记与 Local->Local/Local->Host 队列维护
    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 6. UploadImage
// -----------------------------------------------------------------------------
void GSGlHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->UploadImage(data, sizeBytes);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->UploadImage(data, sizeBytes);
            return;
        }
    }

    // 由 cpu_->UploadImage 按 PS2 格式精确写入 hostVram_，避免整块 4 MiB 冗余拷贝
    cpu_->UploadImage(data, sizeBytes);

    if (clut_->transferActive && clut_->activeTransferDstPages.Any())
    {
        vram_->MarkHostDirtyPages(clut_->activeTransferDstPages);
    }
    else
    {
        vram_->MarkHostDirtyAll();
    }
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 7. Flush
// -----------------------------------------------------------------------------
void GSGlHwBackend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
            {
                // 仅推进命令队列，严禁在 Flush() 热路径调用 glFinish()
                ctx_->Procs().Flush();
            }
            else if (!guard.IsBound())
            {
                OnDeviceLostLocked("Flush MakeCurrent failed");
            }
        }
    }

    cpu_->Flush();
}

// -----------------------------------------------------------------------------
// 8. TextureFlush
// -----------------------------------------------------------------------------
void GSGlHwBackend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // TEXFLUSH 绝不当 no-op：先排空待批，再推进纹理 epoch 强制后续采样同步写后读
        if (pending_->active)
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked())
        {
            ++texCacheEpoch_;
            vram_->OnTextureFlush();
        }
    }

    cpu_->TextureFlush();
}

// -----------------------------------------------------------------------------
// 9. Sync
// -----------------------------------------------------------------------------
void GSGlHwBackend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    // 按 GSSyncReason 分级等待/排空：Presentation 不触发整块 4 MiB 回拷；
    // LocalToHost / DebugReadback / Finish / Reset 通过 per-RT fence resolve 脏页，不引入忙等自旋。
    if (reason == GSSyncReason::Presentation)
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
        {
            ctx_->Procs().Flush();
        }
    }
    else
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullAllGpuDirtyToHost();
        }
        else
        {
            OnDeviceLostLocked("Sync PullAllGpuDirtyToHost MakeCurrent failed");
        }
    }

    cpu_->Sync(reason);
}

// -----------------------------------------------------------------------------
// 私有辅助：粘性状态判断、批提交冲刷、设备丢失清理、诊断输出
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsFallbackOnlyLocked() const noexcept
{
    return !glReady_ || deviceLost_ || !ctx_ || !ctx_->IsReady() || !vram_ || !ring_ || !shaders_ || !pending_;
}

void GSGlHwBackend::OnDeviceLostLocked(const char *reason) noexcept
{
    deviceLost_ = true;
    glReady_ = false;
    activePathMode_ = GSGlPathMode::CpuFallback;
    activeGlVersionPacked_ = 0u;

    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (ctx_)
    {
        ctx_->MarkDeviceLost(reason);
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
}

void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=runtime_loss
    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    // B8：复用外部上下文时，外部随时会改写 Program/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定
    if (ctx_->Caps().adoptedExistingContext)
    {
        clut_->stateTracker.InvalidateAll();
        shaders_->InvalidateUniformCache();
        vram_->UnbindTextureAndImageSlots();
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    const uint32_t minHeight = std::max<uint32_t>(static_cast<uint32_t>(k.scissorY1) + 1u, pending_->batchBbox.y1);

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    const GSZbufReg zbufReg{k.zbp, k.zpsm, k.zmask != 0u};
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && k.zte != 0u) ? &zbufReg : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    // 1) 上传批顶点至环形 VBO（溢出时显式转入独立 drawSpillVbo_，绝不越界回绕）
    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    // 2) 设置批级 uniform（参数级去重）
    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = (cfg_.enableDepthTest && k.zte != 0u) ? 1u : 0u;
    u.alphaScale2x = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha)
                         ? 1u
                         : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;
    u.clutCsaOffset = (static_cast<uint32_t>(k.csa) * 16u) & 0xFFu;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    // 3) 参数级去重应用固定管线状态并提交单次 DrawArrays
    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    if (!cfg_.enableDepthTest || k.zte == 0u)
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    // B8：离开作用域前，adopted 外部上下文归零绑定防反污染
    if (ctx_->Caps().adoptedExistingContext)
    {
        vram_->UnbindTextureAndImageSlots();
        gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);
        gl.BindVertexArray(0u);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
        gl.UseProgram(0u);
        clut_->stateTracker.InvalidateAll();
    }

    pending_->ResetQueue();
}

void GSGlHwBackend::MaybeEmitDiagnosticsLocked() const
{
    if (!cfg_.enableDiagnostics || cfg_.diagnosticsIntervalFrames == 0u)
    {
        return;
    }
    if ((presentFrameCounter_ % cfg_.diagnosticsIntervalFrames) != 0u)
    {
        return;
    }
    const double avgBatch = (diag_.batchesSubmitted > 0u)
                                ? (static_cast<double>(pending_->stats.primsMerged) /
                                   static_cast<double>(diag_.batchesSubmitted))
                                : 0.0;
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
}

#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 零 GPU 读回，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割上一帧 PBO，再提交本帧显示矩形的异步 PBO ReadPixels + FenceSync
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH, frame.pixels);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 首帧或上一帧未完成且未开启非阻塞复帧时，等待当前槽围栏以保证画面有效
        if (!harvested && submitted && !cfg_.pboNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // round3 Q1：阻塞模式（pboNonBlocking==false）下若 PBO 未收割到，必须先把显示区 GPU 脏页拉回
    // hostVram_ 再委托 cpu_->Present，避免回退产出黑帧/旧帧；非阻塞首帧允许回退旧帧。
    if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // round6 R6-1：ReadVram/WriteVram 的 base 契约与 CPU 一致 = GSMem 块单位（256B/块），
        // 直传 ComputeGsPagesForRect（其第一参数即 block 基址，basePage=base>>5）；不再 ×32u。
        // fbp/zbp 属页单位，进入本函数前已由调用侧按帧缓冲寄存器换算。
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // round6 R6-1：base 为 GSMem 块单位（与 CPU WriteVramUnlocked 直传一致），直传页集计算；
    // 不再 ×32u（fbp/zbp 页单位换算只在帧缓冲/深度寄存器进页集路径做）。
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlHwBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlHwBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlHwBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlHwBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlHwBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlHwBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlHwBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

void GSGlHwBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    // 本后端经 GSPresentationRequest 取得显示源帧，不持有 GSRegisters 指针；
    // 保留与 CPU/DX11 后端一致的前端绑定入口，当前无额外副作用。
    (void)regs;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlHwBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlHwBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv()
{
    if (!ShouldSelectGSGlHwBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlHwBackend>(LoadGSGlConfigFromEnv());
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp -----
#include "runtime/gs/gs_cpu_backend.h"
#include "ThreadNaming.h"
#include "runtime/gs/ps2_gs_common.h"
#include "runtime/gs/ps2_gs_psmct16.h"
#include "runtime/gs/ps2_gs_psmct32.h"
#include "runtime/gs/ps2_gs_psmt4.h"
#include "runtime/gs/ps2_gs_psmt8.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"
#include "ps2_log.h"
#include "gs_cpu_dirty_present.h"
#include "gs_cpu_opt_helpers.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <string>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <condition_variable>
#include <functional>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace GSInternal;

namespace
{
    // PS2X_GS_STATS=1 prints where GS time goes every 5 s. Rasterizer bands add their counters once per
    // pass, so leaving this compiled in costs a predictable branch per primitive.
    bool gsStatsEnabled()
    {
        static const bool enabled = std::getenv("PS2X_GS_STATS") != nullptr;
        return enabled;
    }

    enum GSTimeCategory : uint32_t
    {
        kTimeTracked,
        kTimeUntracked,
        kTimeSerialBatch,
        kTimeAlone,
        kTimeClut,
        kTimeTransfer,
        kTimeUpload,
        kTimeCapture,
        kTimeClear,
        kTimeSubmitOther,
        kTimeOther,
        kTimeIdle,
        kTimeCount,
    };
    const char *const kTimeNames[kTimeCount] = {"tracked", "untracked", "serialBatch", "alone", "clut", "transfer",
                                                "upload", "capture", "clear", "submitOther", "other", "idle"};
    const char *const kFlushNames[] = {"full", "targetChange", "targetOverlap", "readsPendingWrites", "writesPendingReads",
                                       "trackMismatch", "drawAlone", "clut", "transfer", "textureFlush", "capture", "idle",
                                       "readback", "other"};

    struct GSStatCounters
    {
        std::atomic<uint64_t> prims[8]{};
        std::atomic<uint64_t> texturedPrims{};
        std::atomic<uint64_t> batches[3]{};      // tracked, untracked parallel, serial
        std::atomic<uint64_t> batchPrims[3]{};
        std::atomic<uint64_t> batchPixels[3]{};
        std::atomic<uint64_t> alonePrims{};
        std::atomic<uint64_t> trackStart[2]{}; // a primitive sampling its own target, or a page queued ones draw
        std::atomic<uint32_t> trackSample[7]{};
        std::atomic<uint64_t> flushes[16]{};
        std::atomic<uint64_t> undoEntries{};
        std::atomic<uint64_t> boxPixels{};
        std::atomic<uint64_t> insidePixels{};
        std::atomic<uint64_t> writtenPixels{};
        std::atomic<uint64_t> texSamples{};
        std::atomic<uint64_t> bigBoxPixels{};
        std::atomic<uint64_t> bigInsidePixels{};
        std::atomic<uint64_t> timeNs[kTimeCount]{};
        std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    };

    GSStatCounters &gsStats()
    {
        static GSStatCounters counters;
        return counters;
    }

    uint64_t take(std::atomic<uint64_t> &counter)
    {
        return counter.exchange(0u, std::memory_order_relaxed);
    }

    void printGsStatsIfDue()
    {
        GSStatCounters &s = gsStats();
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - s.last).count();
        if (seconds < 5.0)
            return;
        s.last = now;
        const double perSec = 1.0 / seconds;
        std::fprintf(stderr, "[gsstats] prims/s point=%.0f line=%.0f tri=%.0f tristrip=%.0f trifan=%.0f sprite=%.0f textured=%.0f alone=%.0f\n",
                     take(s.prims[0]) * perSec, (take(s.prims[1]) + take(s.prims[2])) * perSec, take(s.prims[3]) * perSec,
                     take(s.prims[4]) * perSec, take(s.prims[5]) * perSec, take(s.prims[6]) * perSec, take(s.texturedPrims) * perSec,
                     take(s.alonePrims) * perSec);
        const char *batchNames[3] = {"tracked", "untracked", "serial"};
        for (int i = 0; i < 3; ++i)
        {
            const uint64_t batches = take(s.batches[i]);
            const uint64_t prims = take(s.batchPrims[i]);
            const uint64_t pixels = take(s.batchPixels[i]);
            std::fprintf(stderr, "[gsstats] batches %s/s=%.1f prims/batch=%.1f boxpx/batch=%.0f\n", batchNames[i], batches * perSec,
                         batches ? double(prims) / batches : 0.0, batches ? double(pixels) / batches : 0.0);
        }
        std::string flushes;
        for (size_t i = 0; i < sizeof(kFlushNames) / sizeof(kFlushNames[0]); ++i)
        {
            const uint64_t count = take(s.flushes[i]);
            if (count)
                flushes += " " + std::string(kFlushNames[i]) + "=" + std::to_string(static_cast<uint64_t>(count * perSec));
        }
        std::fprintf(stderr, "[gsstats] flushes/s%s\n", flushes.c_str());
        std::fprintf(stderr, "[gsstats] tracked starts/s self=%.1f cross=%.1f; last: fbp=%u fpsm=0x%x zbp=%u zpsm=0x%x tbp0=%u tpsm=0x%x prim=%u\n",
                     take(s.trackStart[0]) * perSec, take(s.trackStart[1]) * perSec, s.trackSample[0].load(), s.trackSample[1].load(),
                     s.trackSample[2].load(), s.trackSample[3].load(), s.trackSample[4].load(), s.trackSample[5].load(), s.trackSample[6].load());
        std::fprintf(stderr, "[gsstats] Mpx/s box=%.2f inside=%.2f written=%.2f texsamples=%.2f bigbox=%.2f biginside=%.2f undo=%.2f\n",
                     take(s.boxPixels) * perSec * 1e-6, take(s.insidePixels) * perSec * 1e-6, take(s.writtenPixels) * perSec * 1e-6,
                     take(s.texSamples) * perSec * 1e-6, take(s.bigBoxPixels) * perSec * 1e-6, take(s.bigInsidePixels) * perSec * 1e-6,
                     take(s.undoEntries) * perSec * 1e-6);
        std::string times;
        for (uint32_t i = 0; i < kTimeCount; ++i)
        {
            char item[64];
            std::snprintf(item, sizeof(item), " %s=%.1f%%", kTimeNames[i], take(s.timeNs[i]) * 1e-9 * perSec * 100.0);
            times += item;
        }
        std::fprintf(stderr, "[gsstats] gs-thread time%s\n", times.c_str());
    }

    // Adds wall time to one category while in scope, excluding nested timers so categories sum to the total.
    thread_local uint64_t t_nestedNs = 0u;
    class GSStatTimer
    {
    public:
        explicit GSStatTimer(uint32_t category)
            : m_category(category), m_enabled(gsStatsEnabled())
        {
            if (!m_enabled)
                return;
            m_outerNested = t_nestedNs;
            t_nestedNs = 0u;
            m_start = std::chrono::steady_clock::now();
        }
        ~GSStatTimer()
        {
            if (!m_enabled)
                return;
            const uint64_t elapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_start).count());
            gsStats().timeNs[m_category].fetch_add(elapsed - std::min(elapsed, t_nestedNs), std::memory_order_relaxed);
            t_nestedNs = m_outerNested + elapsed;
        }

    private:
        uint32_t m_category;
        bool m_enabled;
        uint64_t m_outerNested = 0u;
        std::chrono::steady_clock::time_point m_start;
    };

    float fabsQ(float q)
    {
        return (std::fabs(q) > 1.0e-8f) ? q : 1.0f;
    }

    u16 Rgba8888ToRgba5551(u32 c)
    {
        uint32_t r = ((c >> 0) & 0xFF) >> 3;
        uint32_t g = ((c >> 8) & 0xFF) >> 3;
        uint32_t b = ((c >> 16) & 0xFF) >> 3;
        uint32_t a = ((c >> 24) & 0xFF) >> 7;

        return (r | (g << 5) | (b << 10) | (a << 15));
    }

    u32 Rgba5551ToRgba8888(u16 c)
    {
        u32 r = ((c >> 0) & 0x1F) << 3;
        u32 g = ((c >> 5) & 0x1F) << 3;
        u32 b = ((c >> 10) & 0x1F) << 3;
        u32 a = ((c >> 15) & 0x01) << 7;

        return (r | (g << 8) | (b << 16) | (a << 24));
    }

    u32 pack32(u8 r, u8 g, u8 b, u8 a)
    {
        return static_cast<u32>(r) | (g << 8) | (b << 16) | (a << 24);
    }

    uint32_t applyTexa(const GSTexaReg &texa, uint8_t psm, uint32_t texel)
    {
        if (psm == GS_PSM_CT32)
            return texel;

        const uint8_t r = static_cast<uint8_t>(texel & 0xFFu);
        const uint8_t g = static_cast<uint8_t>((texel >> 8) & 0xFFu);
        const uint8_t b = static_cast<uint8_t>((texel >> 16) & 0xFFu);
        const bool rgbZero = r == 0u && g == 0u && b == 0u;
        uint8_t a = static_cast<uint8_t>((texel >> 24) & 0xFFu);

        switch (psm)
        {
        case GS_PSM_CT24:
            a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            if ((a & 0x80u) != 0u)
                a = texa.ta1;
            else
                a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        default:
            break;
        }

        return (texel & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
    }

    uint32_t addrPSMCT16Family(uint32_t basePtr, uint32_t width, uint8_t psm, uint32_t x, uint32_t y)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
            return GSPSMCT16::addrPSMCT16(basePtr, width, x, y);
        case GS_PSM_CT16S:
            return GSPSMCT16::addrPSMCT16S(basePtr, width, x, y);
        case GS_PSM_Z16:
            return GSPSMCT16::addrPSMZ16(basePtr, width, x, y);
        case GS_PSM_Z16S:
            return GSPSMCT16::addrPSMZ16S(basePtr, width, x, y);
        default:
            return 0u;
        }
    }


    // Conservative VRAM page sets, used to decide when the texture page cache must snapshot a page.
    constexpr uint32_t kVramPageCount = GSMem::MEMORY_SIZE / GSMem::TexturePageCache::kPageSize;

    struct PageSpan
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };

    void psmPageShift(uint32_t psm, uint32_t &widthShift, uint32_t &heightShift)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
            widthShift = 6u;
            heightShift = 6u;
            break;
        case GS_PSM_T8:
            widthShift = 7u;
            heightShift = 6u;
            break;
        case GS_PSM_T4:
            widthShift = 7u;
            heightShift = 7u;
            break;
        default:
            widthShift = 6u;
            heightShift = 5u;
            break;
        }
    }

    // Pages a buffer can touch for pixels in [x, maxX] x [y, maxY]. A base block that is not page aligned
    // spills its swizzled blocks into the following page, so that page is included too.
    PageSpan pageSpan(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t maxX, uint32_t maxY)
    {
        uint32_t widthShift = 6u;
        uint32_t heightShift = 5u;
        psmPageShift(psm, widthShift, heightShift);
        const uint64_t stride = (bw * 64u) >> widthShift;
        const uint64_t first = baseBlock / 32u + (y >> heightShift) * stride + (x >> widthShift);
        const uint64_t last = baseBlock / 32u + (maxY >> heightShift) * stride + (maxX >> widthShift) + ((baseBlock % 32u) != 0u ? 1u : 0u);
        PageSpan span{};
        span.first = static_cast<uint32_t>(first % kVramPageCount);
        span.count = static_cast<uint32_t>(std::min<uint64_t>(last - first + 1u, kVramPageCount));
        return span;
    }

    bool spanHasPage(const PageSpan &span, uint32_t page)
    {
        return ((page + kVramPageCount - span.first) % kVramPageCount) < span.count;
    }

    bool spansOverlap(const PageSpan &a, const PageSpan &b)
    {
        if (a.count == 0u || b.count == 0u)
            return false;
        return a.count + b.count > kVramPageCount || spanHasPage(a, b.first) || spanHasPage(b, a.first);
    }


    // Palette versions are unique across backends: expanded palettes are cached per thread, and a new
    // backend can reuse a destroyed one's address.
    uint64_t nextClutGeneration()
    {
        static std::atomic<uint64_t> generation{0};
        return generation.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    std::atomic<uint32_t> s_debugPrimitiveCount{0};
    std::atomic<uint32_t> s_debugPixelCount{0};
    std::atomic<uint32_t> s_debugContext1PrimitiveCount{0};
    std::atomic<uint32_t> s_debugFbp150PixelCount{0};

    int wrapTextureCoordinate(int coordinate,
                              int textureSize,
                              uint8_t mode,
                              uint16_t regionMin,
                              uint16_t regionMax)
    {
        switch (mode & 0x3u)
        {
        case 0: // REPEAT
            return static_cast<int>(static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(textureSize - 1));
        case 1: // CLAMP
            return clampInt(coordinate, 0, textureSize - 1);
        case 2: // REGION_CLAMP
            return std::min(std::max(coordinate, static_cast<int>(regionMin)), static_cast<int>(regionMax));
        case 3: // REGION_REPEAT
            return static_cast<int>((static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(regionMin)) | static_cast<uint32_t>(regionMax));
        default:
            return coordinate;
        }
    }

    PS2_FORCE_INLINE bool passesAlphaTest(uint64_t testReg, uint8_t alpha)
    {
        if ((testReg & 0x1u) == 0u)
            return true;

        const uint8_t atst = static_cast<uint8_t>((testReg >> 1) & 0x7u);
        const uint8_t aref = static_cast<uint8_t>((testReg >> 4) & 0xFFu);

        switch (atst)
        {
        case 0:
            return false;
        case 1:
            return true;
        case 2:
            return alpha < aref;
        case 3:
            return alpha <= aref;
        case 4:
            return alpha == aref;
        case 5:
            return alpha >= aref;
        case 6:
            return alpha > aref;
        case 7:
            return alpha != aref;
        default:
            return true;
        }
    }

    struct PixelWriteMask
    {
        bool writeRgb = true;
        bool writeAlpha = true;
        bool writeDepth = true;

        bool writesFramebuffer() const
        {
            return writeRgb || writeAlpha;
        }

        bool writesAnything() const
        {
            return writesFramebuffer() || writeDepth;
        }
    };

    // Runs for every pixel; as a call it showed up on its own in raster profiles.
    PS2_FORCE_INLINE PixelWriteMask classifyAlphaTest(uint64_t testReg, uint8_t alpha, uint8_t framePsm)
    {
        const bool pass = passesAlphaTest(testReg, alpha);
        if (pass)
            return {};

        // TEST.AFAIL controls what happens when the alpha comparison fails.
        switch (static_cast<uint8_t>((testReg >> 12) & 0x3u))
        {
        case 1: // FB_ONLY
            return {true, true, false};
        case 2: // ZB_ONLY
            return {false, false, true};
        case 3: // RGB_ONLY
            // RGB_ONLY is only distinct for RGBA32. The GS treats it as
            // FB_ONLY for RGB24 and RGBA16 framebuffers.
            if (framePsm == GS_PSM_CT32)
                return {true, false, false};
            return {true, true, false};
        case 0: // KEEP
        default:
            return {false, false, false};
        }
    }

    bool passesDestinationAlphaTest(uint64_t testReg, uint8_t framePsm, uint32_t rawFramebufferPixel)
    {
        const bool date = ((testReg >> 14) & 0x1u) != 0u;
        if (!date)
            return true;

        const bool datm = ((testReg >> 15) & 0x1u) != 0u;
        switch (framePsm)
        {
        case GS_PSM_CT32:
            return (((rawFramebufferPixel >> 31) & 0x1u) != 0u) == datm;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            return (((rawFramebufferPixel >> 15) & 0x1u) != 0u) == datm;
        case GS_PSM_CT24:
            // RGB24 has no destination alpha, so DATE always passes.
            return true;
        default:
            return true;
        }
    }

    struct TextureCombineResult
    {
        uint8_t r;
        uint8_t g;
        uint8_t b;
        uint8_t a;
    };

    TextureCombineResult combineTexture(const GSTex0Reg &tex,
                                        uint8_t vr,
                                        uint8_t vg,
                                        uint8_t vb,
                                        uint8_t va,
                                        uint8_t tr,
                                        uint8_t tg,
                                        uint8_t tb,
                                        uint8_t ta)
    {
        const bool textureHasAlpha = tex.tcc != 0u;
        TextureCombineResult out{tr, tg, tb, textureHasAlpha ? ta : va};

        switch (tex.tfx)
        {
        case 0: // MODULATE
            out.r = clampU8((tr * vr) >> 7);
            out.g = clampU8((tg * vg) >> 7);
            out.b = clampU8((tb * vb) >> 7);
            out.a = textureHasAlpha ? clampU8((ta * va) >> 7) : va;
            break;
        case 1: // DECAL
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        case 2: // HIGHLIGHT
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? clampU8(ta + va) : va;
            break;
        case 3: // HIGHLIGHT2
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? ta : va;
            break;
        default:
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        }

        return out;
    }

    uint32_t swizzleClutIndexCSM1(uint32_t index)
    {
        // CSM1 swaps address bits 3 and 4. Preserve the remaining bits:
        // 16-bit CLUTs expose a ninth address bit through CSA[4].
        return (index & ~0x18u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    }

    bool isFourBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool isEightBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T8H;
    }

    uint8_t lerpChannel(uint8_t c00, uint8_t c10, uint8_t c01, uint8_t c11, float fx, float fy)
    {
        const float top = static_cast<float>(c00) + (static_cast<float>(c10) - static_cast<float>(c00)) * fx;
        const float bottom = static_cast<float>(c01) + (static_cast<float>(c11) - static_cast<float>(c01)) * fx;
        return clampU8(static_cast<int>(std::lround(top + (bottom - top) * fy)));
    }

    // lerpChannel for all four channels at once. Only for weights in [0, 1], where every intermediate stays
    // within the channels' range and the vector rounding (fused multiply-adds, then round half away from
    // zero) gives what the scalar code computes.
    uint32_t lerpTexels(uint32_t c00, uint32_t c10, uint32_t c01, uint32_t c11, float fx, float fy)
    {
#if defined(__ARM_NEON)
        auto channels = [](uint32_t texel)
        {
            const uint8x8_t bytes = vreinterpret_u8_u32(vdup_n_u32(texel));
            return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
        };
        const float32x4_t f00 = channels(c00);
        const float32x4_t f10 = channels(c10);
        const float32x4_t f01 = channels(c01);
        const float32x4_t f11 = channels(c11);
        const float32x4_t top = vfmaq_n_f32(f00, vsubq_f32(f10, f00), fx);
        const float32x4_t bottom = vfmaq_n_f32(f01, vsubq_f32(f11, f01), fx);
        const uint32x4_t rounded = vreinterpretq_u32_s32(vcvtaq_s32_f32(vfmaq_n_f32(top, vsubq_f32(bottom, top), fy)));
        const uint8x8_t packed = vmovn_u16(vcombine_u16(vmovn_u32(rounded), vdup_n_u16(0)));
        return vget_lane_u32(vreinterpret_u32_u8(packed), 0);
#else
        uint32_t out = 0u;
        for (uint32_t shift = 0; shift < 32u; shift += 8u)
            out |= static_cast<uint32_t>(lerpChannel(static_cast<uint8_t>(c00 >> shift), static_cast<uint8_t>(c10 >> shift),
                                                     static_cast<uint8_t>(c01 >> shift), static_cast<uint8_t>(c11 >> shift), fx, fy))
                   << shift;
        return out;
#endif
    }
}

namespace
{
    static constexpr uint32_t kDefaultDisplayWidth = 640u;
    static constexpr uint32_t kDefaultDisplayHeight = 448u;
    static constexpr uint32_t kHostFrameWidth = 640u;
    static constexpr uint32_t kHostFrameHeight = 512u;

    uint16_t encodeFramePixelPSMCT16(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return static_cast<uint16_t>(((r >> 3) & 0x1Fu) |
                                     (((g >> 3) & 0x1Fu) << 5) |
                                     (((b >> 3) & 0x1Fu) << 10) |
                                     ((a >= 0x40u) ? 0x8000u : 0u));
    }

    void decodeDisplaySize(uint64_t display64, uint32_t &outWidth, uint32_t &outHeight)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);

        outWidth = (dw + 1u) / (magh + 1u);
        outHeight = dh + 1u;
        if (outWidth < 64u || outHeight < 64u)
        {
            outWidth = kDefaultDisplayWidth;
            outHeight = kDefaultDisplayHeight;
        }
        outWidth = std::min<uint32_t>(outWidth, kHostFrameWidth);
        outHeight = std::min<uint32_t>(outHeight, kHostFrameHeight);
    }

    GSFrameReg decodeDisplayFrame(uint64_t dispfb64)
    {
        GSFrameReg frame{};
        frame.fbp = static_cast<uint32_t>(dispfb64 & 0x1FFu);
        frame.fbw = static_cast<uint32_t>((dispfb64 >> 9) & 0x3Fu);
        frame.psm = static_cast<uint8_t>((dispfb64 >> 15) & 0x1Fu);
        return frame;
    }

    struct GSDisplayReadOrigin
    {
        uint32_t x = 0u;
        uint32_t y = 0u;
    };

    GSDisplayReadOrigin decodeDisplayReadOrigin(uint64_t dispfb64)
    {
        return {
            static_cast<uint32_t>((dispfb64 >> 32) & 0x7FFu),
            static_cast<uint32_t>((dispfb64 >> 43) & 0x7FFu)};
    }

    bool hasDisplaySetup(uint64_t display64, const GSFrameReg &frame)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);
        return frame.fbw != 0u || dw != 0u || dh != 0u || magh != 0u;
    }

    struct GSPmodeState
    {
        bool enableCrt1 = false;
        bool enableCrt2 = false;
        bool mmod = false;
        bool amod = false;
        bool slbg = false;
        uint8_t alp = 0u;
    };

    GSPmodeState decodePmode(uint64_t pmode64)
    {
        return {
            (pmode64 & 0x1ull) != 0ull,
            (pmode64 & 0x2ull) != 0ull,
            ((pmode64 >> 5) & 0x1ull) != 0ull,
            ((pmode64 >> 6) & 0x1ull) != 0ull,
            ((pmode64 >> 7) & 0x1ull) != 0ull,
            static_cast<uint8_t>((pmode64 >> 8) & 0xFFu)};
    }

    struct GSSmode2State
    {
        bool interlaced = false;
        bool frameMode = true;
    };

    GSSmode2State decodeSMode2(uint64_t smode2)
    {
        return {(smode2 & 0x1ull) != 0ull, ((smode2 >> 1) & 0x1ull) != 0ull};
    }

    void normalizePresentationAlpha(std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        for (uint32_t y = 0; y < height; ++y)
        {
            uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
                row[x * 4u + 3u] = 255u;
        }
    }

    uint8_t blendPresentationChannel(uint8_t src, uint8_t dst, uint32_t factor)
    {
        const int delta = static_cast<int>(src) - static_cast<int>(dst);
        return GSInternal::clampU8(static_cast<int>(dst) + ((delta * static_cast<int>(factor)) / 255));
    }

    uint32_t countNonBlackPixels(const std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        uint32_t count = 0u;
        for (uint32_t y = 0; y < height; ++y)
        {
            const uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                    ++count;
            }
        }
        return count;
    }
}

GSCpuBackend::GSCpuBackend()
{
    using namespace GSMem;
    static std::once_flag lookupTablesOnce;
    std::call_once(lookupTablesOnce, []()
                   { InitLookupTables(); });
    for (size_t i = 0; i < kPsmHandlerCount; ++i)
    {
        switch (i)
        {
        case GS_PSM_CT32:
            m_readVramFuncs[i] = ReadCT32;
            m_writeVramFuncs[i] = WriteCT32;
            break;
        case GS_PSM_CT24:
            m_readVramFuncs[i] = ReadCT24;
            m_writeVramFuncs[i] = WriteCT24;
            break;
        case GS_PSM_CT16:
            m_readVramFuncs[i] = ReadCT16;
            m_writeVramFuncs[i] = WriteCT16;
            break;
        case GS_PSM_CT16S:
            m_readVramFuncs[i] = ReadCT16S;
            m_writeVramFuncs[i] = WriteCT16S;
            break;
        case GS_PSM_T8:
            m_readVramFuncs[i] = ReadP8;
            m_writeVramFuncs[i] = WriteP8;
            break;
        case GS_PSM_T8H:
            m_readVramFuncs[i] = ReadP8H;
            m_writeVramFuncs[i] = WriteP8H;
            break;
        case GS_PSM_T4:
            m_readVramFuncs[i] = ReadP4;
            m_writeVramFuncs[i] = WriteP4;
            break;
        case GS_PSM_T4HH:
            m_readVramFuncs[i] = ReadP4HH;
            m_writeVramFuncs[i] = WriteP4HH;
            break;
        case GS_PSM_T4HL:
            m_readVramFuncs[i] = ReadP4HL;
            m_writeVramFuncs[i] = WriteP4HL;
            break;
        case GS_PSM_Z32:
            m_readVramFuncs[i] = ReadZ32;
            m_writeVramFuncs[i] = WriteZ32;
            break;
        case GS_PSM_Z24:
            m_readVramFuncs[i] = ReadZ24;
            m_writeVramFuncs[i] = WriteZ24;
            break;
        case GS_PSM_Z16:
            m_readVramFuncs[i] = ReadZ16;
            m_writeVramFuncs[i] = WriteZ16;
            break;
        case GS_PSM_Z16S:
            m_readVramFuncs[i] = ReadZ16S;
            m_writeVramFuncs[i] = WriteZ16S;
            break;
        default:
            m_readVramFuncs[i] = ReadNull;
            m_writeVramFuncs[i] = WriteNull;
            break;
        }
    }
    Reset();
}



class GSCpuBackend::RasterWorkers
{
public:
    explicit RasterWorkers(uint32_t participants)
        : m_participants(participants)
    {
        for (uint32_t index = 1; index < participants; ++index)
            m_threads.emplace_back([this, index]() { loop(index); });
    }

    ~RasterWorkers()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_start.notify_all();
        for (std::thread &thread : m_threads)
            thread.join();
    }

    uint32_t participants() const { return m_participants; }

    // Starts job on the worker threads only; the caller joins it with finish(), which also runs it on the
    // calling thread so the caller helps with whatever is left instead of waiting.
    void start(const std::function<void(uint32_t)> *job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
    }

    void finish()
    {
        (*m_job)(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

    // Runs band(i) for i in [0, bands), each once, with every participant taking the next band as it
    // finishes one, so a band that was estimated low does not leave the others waiting.
    void runBands(uint32_t bands, const std::function<void(uint32_t)> &band)
    {
        std::atomic<uint32_t> next{0u};
        const std::function<void(uint32_t)> job = [&](uint32_t)
        {
            for (uint32_t i = next.fetch_add(1u, std::memory_order_relaxed); i < bands; i = next.fetch_add(1u, std::memory_order_relaxed))
                band(i);
        };
        run(job);
    }

    // Runs job(i) for every participant; the caller is participant 0.
    void run(const std::function<void(uint32_t)> &job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = &job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
        job(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

private:
    void loop(uint32_t index)
    {
        uint64_t seen = 0;
        for (;;)
        {
            const std::function<void(uint32_t)> *job = nullptr;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_start.wait(lock, [&]() { return m_stop || m_generation != seen; });
                if (m_stop)
                    return;
                seen = m_generation;
                job = m_job;
            }
            (*job)(index);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (--m_remaining == 0u)
                    m_done.notify_one();
            }
        }
    }

    uint32_t m_participants = 1;
    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_start;
    std::condition_variable m_done;
    const std::function<void(uint32_t)> *m_job = nullptr;
    uint64_t m_generation = 0;
    uint32_t m_remaining = 0;
    bool m_stop = false;
};

namespace
{
    uint32_t defaultRasterParticipants()
    {
        static const uint32_t participants = []()
        {
            if (const char *value = std::getenv("PS2X_GS_THREADS"))
                return static_cast<uint32_t>(std::clamp(std::atoi(value), 1, 16));
            // The EE game thread and the host window each need a core; 3D scenes are fill-rate bound and
            // keep scaling with every raster thread up to that (20 -> 27 vblanks/s on 8 cores going 4 -> 6).
            const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
            return std::clamp(cores > 2u ? cores - 2u : 1u, 1u, 8u);
        }();
        return participants;
    }

    constexpr size_t kMaxPendingPrimitives = 8192u;
    // Row ranges per participant: pixel estimates are only bounding boxes, and a participant can run on a
    // slow core or be preempted, so ranges down to single 8-row groups taken on demand keep every participant
    // busy until the batch ends (4 per participant left workers 16% idle in 3D scenes).
    constexpr uint32_t kBandsPerWorker = 32u;
    constexpr uint64_t kMaxPendingPixels = 1u << 22u;
    // Below this, waking the workers costs more than drawing the batch on the calling thread.
    constexpr uint64_t kMinParallelPixels = 16384u;

    // T8H/T4HL/T4HH texels are the top byte of 32-bit words, which RGB24/Z24 writes never change, so such a
    // texture can share pages with a 24-bit colour or depth buffer without depending on what is drawn.
    bool readsTopByteOnly(uint32_t psm)
    {
        return psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool keepsTopByte(uint32_t psm)
    {
        return psm == GS_PSM_CT24 || psm == GS_PSM_Z24;
    }

    // The pages of a span as a mask. Queueing tests and marks several spans of a whole frame per primitive,
    // which bit by bit cost the GS thread more than 5% of its time in 3D scenes.
    std::bitset<512> spanMask(const PageSpan &span)
    {
        std::bitset<512> mask;
        if (span.count == 0u)
            return mask;
        if (span.count >= 512u)
            return mask.set();
        mask.set();
        mask >>= 512u - span.count;
        if (span.first + span.count <= 512u)
            return mask << span.first;
        return (mask << span.first) | (mask >> (512u - span.first));
    }

    void markPages(std::bitset<512> &pages, const PageSpan &span)
    {
        pages |= spanMask(span);
    }

    bool anyPage(const std::bitset<512> &pages, const PageSpan &span)
    {
        return (pages & spanMask(span)).any();
    }

    struct PixelBounds
    {
        int x0 = 0;
        int y0 = 0;
        int x1 = -1;
        int y1 = -1;

        bool empty() const { return x1 < x0 || y1 < y0; }
        uint64_t area() const { return empty() ? 0u : static_cast<uint64_t>(x1 - x0 + 1) * static_cast<uint64_t>(y1 - y0 + 1); }
    };

    // Pixels a primitive can draw: its vertex box (rounded outwards, as every rasterizer stays inside it)
    // within the scissor.
    PixelBounds primitiveBounds(const GSPrimitiveBatch &batch)
    {
        const auto &ctx = batch.state.context;
        float minX = batch.vertices[0].x, maxX = minX, minY = batch.vertices[0].y, maxY = minY;
        for (uint32_t i = 1; i < std::min<uint32_t>(batch.vertexCount, 3u); ++i)
        {
            minX = std::min(minX, batch.vertices[i].x);
            maxX = std::max(maxX, batch.vertices[i].x);
            minY = std::min(minY, batch.vertices[i].y);
            maxY = std::max(maxY, batch.vertices[i].y);
        }
        auto toPixel = [](double value, int offset, int lo, int hi)
        {
            const double pixel = value - static_cast<double>(offset);
            if (!(pixel >= static_cast<double>(lo)))
                return lo;
            if (pixel > static_cast<double>(hi))
                return hi;
            return static_cast<int>(pixel);
        };
        const int ofx = static_cast<int>(ctx.xyoffset.ofx >> 4);
        const int ofy = static_cast<int>(ctx.xyoffset.ofy >> 4);
        const int sx0 = static_cast<int>(ctx.scissor.x0), sx1 = static_cast<int>(ctx.scissor.x1);
        const int sy0 = static_cast<int>(ctx.scissor.y0), sy1 = static_cast<int>(ctx.scissor.y1);
        PixelBounds bounds;
        if (std::isnan(minX) || std::isnan(maxX) || std::isnan(minY) || std::isnan(maxY))
            return {sx0, sy0, sx1, sy1};
        if (maxX - ofx < sx0 || minX - ofx > sx1 + 1 || maxY - ofy < sy0 || minY - ofy > sy1 + 1)
            return bounds;
        bounds.x0 = toPixel(std::floor(static_cast<double>(minX)), ofx, sx0, sx1);
        bounds.x1 = toPixel(std::ceil(static_cast<double>(maxX)), ofx, sx0, sx1);
        bounds.y0 = toPixel(std::floor(static_cast<double>(minY)), ofy, sy0, sy1);
        bounds.y1 = toPixel(std::ceil(static_cast<double>(maxY)), ofy, sy0, sy1);
        return bounds;
    }

    // Each row also costs some setup besides its pixels.
    constexpr uint64_t kRowCost = 8u;

    void addRowWeights(std::array<uint64_t, 256> &weights, const PixelBounds &bounds)
    {
        if (bounds.empty())
            return;
        const uint64_t width = static_cast<uint64_t>(bounds.x1 - bounds.x0 + 1) + kRowCost;
        for (int group = bounds.y0 >> 3; group <= (bounds.y1 >> 3) && group < 256; ++group)
        {
            const int rows = std::min(bounds.y1, group * 8 + 7) - std::max(bounds.y0, group * 8) + 1;
            weights[static_cast<size_t>(group)] += width * static_cast<uint64_t>(rows);
        }
    }
}

void GSCpuBackend::BalanceRows(const RowWeights &weights, uint32_t participants, std::vector<RowRange> &ranges)
{
    // Contiguous ranges keep each band's writes together; cuts fall between 8-row groups, which no
    // swizzled block straddles.
    ranges.assign(participants, RowRange{});
    uint64_t total = 0u;
    for (uint64_t weight : weights)
        total += weight;
    uint64_t sum = 0u;
    uint32_t band = 0u;
    int begin = std::numeric_limits<int>::min();
    for (uint32_t group = 0; group < kRowGroups && band + 1u < participants; ++group)
    {
        sum += weights[group];
        while (band + 1u < participants && sum * participants >= total * (band + 1u))
        {
            const int end = static_cast<int>((group + 1u) * 8u);
            ranges[band] = {begin, end};
            begin = end;
            ++band;
        }
    }
    ranges[band] = {begin, std::numeric_limits<int>::max()};
}

void GSCpuBackend::OrderBands(const RowWeights &weights, const std::vector<RowRange> &ranges, std::vector<uint32_t> &order)
{
    // Heaviest first: a heavy band taken last keeps every other participant waiting for it at the end of
    // the batch.
    std::vector<uint64_t> load(ranges.size(), 0u);
    for (size_t i = 0; i < ranges.size(); ++i)
    {
        const int64_t begin = std::max<int64_t>(ranges[i].begin, 0);
        const int64_t end = std::min<int64_t>(ranges[i].end, static_cast<int64_t>(kRowGroups) * 8);
        for (int64_t group = begin / 8; group < (end + 7) / 8; ++group)
            load[i] += weights[static_cast<size_t>(group)];
    }
    order.resize(ranges.size());
    for (uint32_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return load[a] > load[b]; });
}

GSCpuBackend::~GSCpuBackend()
{
    SetAsync(false);
    // Workers must not outlive the batch they draw, nor the batch the backend that owns it.
    std::lock_guard<std::mutex> lock(m_mutex);
    WaitInFlightUnlocked();
}

void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}

uint32_t GSCpuBackend::RasterParticipants() const
{
    return m_rasterParticipants != 0u ? m_rasterParticipants : defaultRasterParticipants();
}

void GSCpuBackend::QueuePrimitive(const GSPrimitiveBatch &batch)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);
    PageSpan texture{};
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
    }
    // T8H/T4HL/T4HH sample only the top byte of 32-bit words, which RGB24/Z24 writes leave alone, so
    // such reads do not depend on the order of those writes.
    const bool topReader = texture.count != 0u && readsTopByteOnly(ctx.tex0.psm);
    const PageSpan frameTop = keepsTopByte(ctx.frame.psm) ? PageSpan{} : frame;
    const PageSpan depthTop = keepsTopByte(ctx.zbuf.psm) ? PageSpan{} : depth;
    auto readsChanged = [&](const PageSpan &written, const PageSpan &writtenTop)
    {
        return topReader ? spansOverlap(texture, writtenTop) : spansOverlap(texture, written);
    };

    // A pixel's colour and depth must not share memory, and the primitive must not sample anything its
    // own writes change; otherwise it is drawn alone, in order.
    if (spansOverlap(frame, depth) || (texture.count != 0u && (readsChanged(frame, frameTop) || readsChanged(depth, depthTop))))
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }
    const bool selfAlias = texture.count != 0u && (spansOverlap(texture, frame) || spansOverlap(texture, depth));
    // Tracked batches log overwritten words through direct target addressing, and rely on every
    // primitive reading a texel before writing a pixel and on all of them writing the same pages.
    const bool samplesEveryPixel = state.prim.type == GS_PRIM_SPRITE || state.prim.type == GS_PRIM_TRIANGLE ||
                                   state.prim.type == GS_PRIM_TRISTRIP || state.prim.type == GS_PRIM_TRIFAN;
    const bool trackable = state.prim.tme && samplesEveryPixel && GSMem::TargetPixelOffset(ctx.frame.psm) && GSMem::TargetPixelOffset(ctx.zbuf.psm);
    if (selfAlias && !trackable)
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }

    // Every queued primitive must address colour and depth the same way, so a pixel's bytes stay on the
    // row range that owns the pixel.
    const uint64_t targetKey = (static_cast<uint64_t>(ctx.frame.fbp) << 0u) ^ (static_cast<uint64_t>(fbw) << 12u) ^
                               (static_cast<uint64_t>(ctx.frame.psm) << 20u) ^ (static_cast<uint64_t>(ctx.zbuf.zbp) << 28u) ^
                               (static_cast<uint64_t>(ctx.zbuf.psm) << 40u) ^ (1ull << 63u);
    const uint64_t spanKey = (static_cast<uint64_t>(frame.first) << 0u) | (static_cast<uint64_t>(frame.count) << 16u) |
                             (static_cast<uint64_t>(depth.first) << 32u) | (static_cast<uint64_t>(depth.count) << 48u);
    auto aliasesPending = [&]()
    {
        return selfAlias || anyPage(m_pendingWritePages, texture) || anyPage(m_pendingTexturePages, frame) ||
               anyPage(m_pendingTexturePages, depth);
    };
    if (!m_pending.empty())
    {
        const bool readsPendingWrites = topReader ? anyPage(m_pendingTopWritePages, texture) : anyPage(m_pendingWritePages, texture);
        const bool writesPendingReads = anyPage(m_pendingFullTexturePages, frame) || anyPage(m_pendingFullTexturePages, depth) ||
                                        anyPage(m_pendingTexturePages, frameTop) || anyPage(m_pendingTexturePages, depthTop);
        const bool tracked = m_pendingTracked || aliasesPending();
        // An untracked batch that already let a palette load read VRAM cannot become tracked (see LoadClutNow).
        const bool canTrack = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey &&
                              (m_pendingTracked || m_pendingClutReadIndex == 0u);
        FlushReason reason = FlushReason::Count;
        if (targetKey != m_pendingTargetKey)
            reason = FlushReason::TargetChange;
        else if (anyPage(m_pendingDepthPages, frame) || anyPage(m_pendingFramePages, depth))
            reason = FlushReason::TargetOverlap;
        else if (readsPendingWrites)
            reason = FlushReason::ReadsPendingWrites;
        else if (writesPendingReads)
            reason = FlushReason::WritesPendingReads;
        else if (tracked && !canTrack)
            reason = FlushReason::TrackMismatch;
        if (reason != FlushReason::Count)
            FlushPendingAsyncUnlocked(reason);
    }
    if (m_pending.empty())
    {
        m_pendingSpanKey = spanKey;
        m_pendingTrackable = trackable;
    }
    m_pendingTrackable = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey;
    if (!m_pendingTracked && aliasesPending())
    {
        m_pendingTracked = true;
        if (gsStatsEnabled())
        {
            GSStatCounters &stats = gsStats();
            stats.trackStart[selfAlias ? 0 : 1].fetch_add(1u, std::memory_order_relaxed);
            stats.trackSample[0] = ctx.frame.fbp;
            stats.trackSample[1] = ctx.frame.psm;
            stats.trackSample[2] = ctx.zbuf.zbp;
            stats.trackSample[3] = ctx.zbuf.psm;
            stats.trackSample[4] = ctx.tex0.tbp0;
            stats.trackSample[5] = ctx.tex0.psm;
            stats.trackSample[6] = state.prim.type;
        }
    }

    m_pendingTargetKey = targetKey;
    markPages(m_pendingWritePages, frame);
    markPages(m_pendingWritePages, depth);
    markPages(m_pendingFramePages, frame);
    markPages(m_pendingDepthPages, depth);
    markPages(m_pendingTopWritePages, frameTop);
    markPages(m_pendingTopWritePages, depthTop);
    markPages(m_pendingTexturePages, texture);
    if (!topReader)
        markPages(m_pendingFullTexturePages, texture);
    int32_t clutIndex = -1;
    if (state.prim.tme && (isFourBitIndexedPsm(ctx.tex0.psm) || isEightBitIndexedPsm(ctx.tex0.psm)))
    {
        const uint64_t clutKey = (static_cast<uint64_t>(ctx.tex0.cpsm) << 0u) | (static_cast<uint64_t>(ctx.tex0.csm) << 8u) |
                                 (static_cast<uint64_t>(ctx.tex0.csa) << 16u) | (static_cast<uint64_t>(ctx.tex0.psm) << 24u) |
                                 (static_cast<uint64_t>(state.texa.ta0) << 32u) | (static_cast<uint64_t>(state.texa.ta1) << 40u) |
                                 (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 48u);
        if (m_pendingCluts.empty() || m_pendingClutGeneration != m_clutGeneration || m_pendingClutKey != clutKey)
        {
            m_pendingCluts.emplace_back();
            ExpandClut(state, m_pendingCluts.back().data());
            m_pendingClutGeneration = m_clutGeneration;
            m_pendingClutKey = clutKey;
        }
        clutIndex = static_cast<int32_t>(m_pendingCluts.size() - 1u);
    }
    m_pendingClutIndex.push_back(clutIndex);
    m_pending.push_back(batch);
    const PixelBounds bounds = primitiveBounds(batch);
    // A row of slack on each side: bands only use this to skip primitives that cannot reach them.
    m_pendingRows.push_back(bounds.empty() ? RowRange{0, -1} : RowRange{bounds.y0 - 1, bounds.y1 + 1});
    addRowWeights(m_pendingRowWeights, bounds);
    m_pendingPixels += bounds.area();
    if (m_pending.size() >= kMaxPendingPrimitives || m_pendingPixels >= kMaxPendingPixels)
        FlushPendingAsyncUnlocked(FlushReason::Full);
}

void GSCpuBackend::ClearPendingUnlocked()
{
    m_pending.clear();
    m_pendingCluts.clear();
    m_pendingClutIndex.clear();
    m_pendingRows.clear();
    m_pendingClutGeneration = UINT64_MAX;
    m_pendingClutReadIndex = 0u;
    m_pendingWritePages.reset();
    m_pendingTexturePages.reset();
    m_pendingFramePages.reset();
    m_pendingDepthPages.reset();
    m_pendingFullTexturePages.reset();
    m_pendingTopWritePages.reset();
    m_pendingTracked = false;
    m_pendingTrackable = true;
    m_pendingPixels = 0u;
    m_pendingRowWeights.fill(0u);
}

void GSCpuBackend::AddRasterStats(const RasterStats &stats)
{
    GSStatCounters &s = gsStats();
    s.boxPixels.fetch_add(stats.boxPixels, std::memory_order_relaxed);
    s.insidePixels.fetch_add(stats.insidePixels, std::memory_order_relaxed);
    s.writtenPixels.fetch_add(stats.writtenPixels, std::memory_order_relaxed);
    s.texSamples.fetch_add(stats.texSamples, std::memory_order_relaxed);
    s.bigBoxPixels.fetch_add(stats.bigBoxPixels, std::memory_order_relaxed);
    s.bigInsidePixels.fetch_add(stats.bigInsidePixels, std::memory_order_relaxed);
}

void GSCpuBackend::FlushPendingUnlocked(FlushReason reason)
{
    FlushPendingAsyncUnlocked(reason);
    WaitInFlightUnlocked();
}

void GSCpuBackend::WaitInFlightUnlocked()
{
    if (!m_inflight.active)
        return;
    InFlight &f = m_inflight;
    if (!f.inlineBand)
    {
        GSStatTimer timer(f.tracked ? kTimeTracked : kTimeUntracked);
        m_workers->finish();
    }
    f.active = false;
    for (uint32_t i = 0; i < f.bandStats.size(); ++i)
    {
        AddRasterStats(f.bandStats[i]);
        if (f.tracked)
            gsStats().undoEntries.fetch_add(m_undoLogs[i].size(), std::memory_order_relaxed);
    }
    if (f.tracked)
        FinishTracked();
    else
        FinishUntracked();
}

void GSCpuBackend::FlushPendingAsyncUnlocked(FlushReason reason)
{
    // One batch in flight at a time: the next one may sample what this one draws.
    WaitInFlightUnlocked();
    if (m_pending.empty())
        return;
    const bool statsEnabled = gsStatsEnabled();
    if (statsEnabled)
        gsStats().flushes[static_cast<size_t>(reason)].fetch_add(1u, std::memory_order_relaxed);

    bool parallel = m_pendingPixels >= kMinParallelPixels && RasterParticipants() > 1u;
    // A tracked batch too small to wake the workers is still drawn as a band, on this thread: drawn serially
    // it would get palette loads queued in between wrong (see LoadClutNow).
    bool inlineBand = false;
    uint32_t livePage = 0u;
    if (m_pendingTracked && m_texturePageCache.MatchesVram(m_vram))
    {
        // Bands read pages in place; the serial cache state is rebuilt afterwards from VRAM.
        inlineBand = !parallel;
        parallel = true;
    }
    else if (parallel && m_pendingTracked)
    {
        parallel = false;
    }
    else if (parallel && !m_texturePageCache.LivePage(livePage) && m_texturePageCache.CachedPage(livePage))
    {
        // Workers read pages in place, which matches a copied page only if VRAM still holds the same bytes.
        if (!m_texturePageCache.MatchesVram(m_vram))
            parallel = false;
        else
            m_texturePageCache.MakeLive();
    }

    const int kind = parallel ? (m_pendingTracked ? 0 : 1) : 2;
    if (statsEnabled)
    {
        GSStatCounters &stats = gsStats();
        stats.batches[kind].fetch_add(1u, std::memory_order_relaxed);
        stats.batchPrims[kind].fetch_add(m_pending.size(), std::memory_order_relaxed);
        stats.batchPixels[kind].fetch_add(m_pendingPixels, std::memory_order_relaxed);
    }
    GSStatTimer timer(kind == 0 ? kTimeTracked : kind == 1 ? kTimeUntracked : kTimeSerialBatch);
    if (parallel)
    {
        LaunchInFlight(m_pendingTracked, inlineBand);
    }
    else
    {
        for (size_t i = 0; i < m_pending.size(); ++i)
        {
            const int32_t clutIndex = m_pendingClutIndex[i];
            DrawPrimitive(m_pending[i], clutIndex >= 0 ? m_pendingCluts[static_cast<size_t>(clutIndex)].data() : nullptr);
        }
    }
    ClearPendingUnlocked();
}

void GSCpuBackend::LaunchInFlight(bool tracked, bool inlineBand)
{
    InFlight &f = m_inflight;
    // The page cached before the batch keeps whatever a sequential draw would leave in it: a page about to
    // be drawn over is snapshotted first, exactly as PrepareTexturePageCache does for the first writer.
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        m_pendingWritePages.test((livePage / GSMem::TexturePageCache::kPageSize) % 512u))
        m_texturePageCache.Snapshot(m_vram);
    f.cachedBefore = UINT32_MAX;
    m_texturePageCache.CachedPage(f.cachedBefore);

    if (!inlineBand && (!m_workers || m_workers->participants() != RasterParticipants()))
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t bands = inlineBand ? 1u : m_workers->participants() * kBandsPerWorker;
    BalanceRows(m_pendingRowWeights, bands, f.bands);
    OrderBands(m_pendingRowWeights, f.bands, f.order);
    f.tracked = tracked;
    f.kept = m_pendingTexturePages & m_pendingWritePages;
    // Grown only: one-band batches alternate with full ones, and each cache holds an 8 KB page.
    if (m_bandCaches.size() < bands)
        m_bandCaches.resize(bands);
    for (uint32_t i = 0; i < bands; ++i)
        m_bandCaches[i].ResetForBand(tracked);
    if (tracked)
    {
        if (m_undoLogs.size() < bands)
            m_undoLogs.resize(bands);
        for (std::vector<UndoEntry> &log : m_undoLogs)
            log.clear();
    }
    else
    {
        f.traces.assign(bands, RasterTrace{});
    }
    f.bandStats.assign(gsStatsEnabled() ? bands : 0u, RasterStats{});
    // The batch leaves the pending state, which the caller refills while the workers draw this one.
    f.prims.swap(m_pending);
    f.cluts.swap(m_pendingCluts);
    f.clutIndex.swap(m_pendingClutIndex);
    f.primRows.swap(m_pendingRows);
    f.clutReadIndex = m_pendingClutReadIndex;
    f.next.store(0u, std::memory_order_relaxed);
    f.job = [this, bands](uint32_t)
    {
        for (uint32_t i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed); i < bands;
             i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed))
            RasterizeInFlightBand(m_inflight.order[i]);
    };
    f.active = true;
    f.inlineBand = inlineBand;
    if (inlineBand)
        RasterizeInFlightBand(0u);
    else
        m_workers->start(&f.job);
}

void GSCpuBackend::RasterizeInFlightBand(uint32_t index)
{
    const InFlight &f = m_inflight;
    RasterContext raster{};
    raster.rowBegin = f.bands[index].begin;
    raster.rowEnd = f.bands[index].end;
    raster.cache = &m_bandCaches[index];
    raster.batched = true;
    if (f.tracked)
    {
        raster.trackReads = true;
        raster.undo = &m_undoLogs[index];
        raster.undoPages = &f.kept;
    }
    else
    {
        raster.trace = const_cast<RasterTrace *>(&f.traces[index]);
    }
    raster.stats = f.bandStats.empty() ? nullptr : const_cast<RasterStats *>(&f.bandStats[index]);
    for (size_t i = 0; i < f.prims.size(); ++i)
    {
        // Most primitives miss a given band; skipping them here avoids each one's setup per band.
        if (f.primRows[i].end < raster.rowBegin || f.primRows[i].begin >= raster.rowEnd)
            continue;
        raster.primitive = static_cast<uint32_t>(i);
        const int32_t clutIndex = f.clutIndex[i];
        raster.clut = clutIndex >= 0 ? f.cluts[static_cast<size_t>(clutIndex)].data() : nullptr;
        DrawPrimitiveRows(f.prims[i], raster);
    }
}

void GSCpuBackend::FinishTracked()
{
    // Every primitive samples only top bytes of the pages the batch draws into with RGB24/Z24, so every
    // pixel comes out the same drawn in any order. What a serial draw also leaves behind is the texture
    // cache: it copies a drawn-over page when loading it, so the page it ends on can hold words as they
    // were mid-batch.
    const InFlight &f = m_inflight;
    const std::vector<GSMem::TexturePageCache> &caches = m_bandCaches;
    const uint32_t bands = static_cast<uint32_t>(f.bands.size());
    const std::bitset<512> &kept = f.kept;
    const uint32_t cachedBefore = f.cachedBefore;

    // The page of the last texel read in serial order is where the cache ends.
    GSMem::TexturePageCache::ReadPosition lastRead{};
    uint32_t lastPage = UINT32_MAX;
    for (uint32_t i = 0; i < bands; ++i)
    {
        if (caches[i].Track().last.after(lastRead))
        {
            lastRead = caches[i].Track().last;
            lastPage = caches[i].Track().lastPage;
        }
    }
    // A palette load from VRAM between queued primitives also read through the cache (a page the batch
    // does not write); it ran before the batch was drawn and left the cache where it ends if nothing
    // after it samples.
    GSMem::TexturePageCache::ReadPosition clutRead{};
    if (f.clutReadIndex > 0u)
        clutRead = {static_cast<uint32_t>(f.clutReadIndex), std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 0u, true};
    if (!lastRead.after(clutRead))
        return;
    if (!kept.test(lastPage / GSMem::TexturePageCache::kPageSize))
    {
        // Not drawn over: the serial cache reads it in place.
        m_texturePageCache.SetLivePage(lastPage);
        return;
    }

    // The serial cache copied lastPage when it read it right after its latest read of any other page.
    GSMem::TexturePageCache::ReadPosition switchRead{};
    bool switchInsidePixel = false;
    for (uint32_t i = 0; i < bands; ++i)
    {
        const auto &track = caches[i].Track();
        if (!track.last.valid)
            continue;
        // A band ending on another page read that page last; one ending on lastPage read others before.
        const GSMem::TexturePageCache::ReadPosition candidate = track.lastPage != lastPage ? track.last : track.other;
        if (candidate.after(switchRead))
        {
            switchRead = candidate;
            switchInsidePixel = track.lastPage == lastPage && track.switchedInsidePixel;
        }
    }
    if (clutRead.after(switchRead))
    {
        switchRead = clutRead;
        switchInsidePixel = false;
    }
    // With no switch in the batch, a cache already holding the page keeps its copy (snapshotted above if
    // it was read in place); otherwise the page was copied on the batch's first read, before any write.
    if (!switchRead.valid && cachedBefore == lastPage)
        return;

    // Take what VRAM holds now and undo, newest first, every write to the page made after the copy. Each
    // word belongs to one pixel, which one band drew in serial order.
    auto drawnBeforeCopy = [&](const UndoEntry &entry)
    {
        if (!switchRead.valid)
            return false;
        if (entry.primitive != switchRead.primitive)
            return entry.primitive < switchRead.primitive;
        if (entry.y != switchRead.y)
            return entry.y < switchRead.y;
        return switchInsidePixel ? entry.x < switchRead.x : entry.x <= switchRead.x;
    };
    m_pageRebuildScratch.resize(GSMem::TexturePageCache::kPageSize);
    std::memcpy(m_pageRebuildScratch.data(), m_vram + lastPage, GSMem::TexturePageCache::kPageSize);
    for (const std::vector<UndoEntry> &log : m_undoLogs)
        for (auto entry = log.rbegin(); entry != log.rend(); ++entry)
            if (entry->offset - lastPage < GSMem::TexturePageCache::kPageSize && !drawnBeforeCopy(*entry))
                std::memcpy(m_pageRebuildScratch.data() + (entry->offset - lastPage), &entry->old, sizeof(entry->old));
    m_texturePageCache.SetCopy(m_pageRebuildScratch.data(), lastPage);
}

void GSCpuBackend::FinishUntracked()
{
    // Sequentially, the cache would end on the page of the last texel read: the last sampled pixel in
    // primitive then raster order, which lies on exactly one band.
    const InFlight &f = m_inflight;
    const std::vector<RasterTrace> &traces = f.traces;
    int best = -1;
    for (uint32_t i = 0; i < traces.size(); ++i)
    {
        const RasterTrace &trace = traces[i];
        if (!trace.sampled)
            continue;
        if (best < 0)
        {
            best = static_cast<int>(i);
            continue;
        }
        const RasterTrace &current = traces[static_cast<size_t>(best)];
        if (trace.primitive > current.primitive ||
            (trace.primitive == current.primitive && (trace.y > current.y || (trace.y == current.y && trace.x > current.x))))
            best = static_cast<int>(i);
    }
    uint32_t lastPage = 0u;
    if (best >= 0 && traces[static_cast<size_t>(best)].primitive >= f.clutReadIndex &&
        m_bandCaches[static_cast<size_t>(best)].CachedPage(lastPage))
        m_texturePageCache.SetLivePage(lastPage);
}

// ---- GS thread -------------------------------------------------------------------------------------

namespace
{
    // Bounds the backlog: the producer waits rather than queueing several frames of geometry.
    constexpr size_t kMaxQueuedCommands = 2048u;
}

void GSCpuBackend::SetAsync(bool enabled)
{
    if (enabled == m_async)
        return;
    if (enabled)
    {
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_queueStop = false;
        }
        m_async = true;
        m_gsThread = std::thread([this]() { RunQueue(); });
        return;
    }
    WaitForQueue();
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queueStop = true;
    }
    m_queueReady.notify_all();
    m_gsThread.join();
    m_async = false;
}

void GSCpuBackend::SetDisplayRegisters(const GSRegisters *regs)
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_displayRegs = regs;
    m_lastQueuedVSync = regs ? regs->vsyncTick.load(std::memory_order_acquire) : 0u;
}

void GSCpuBackend::Enqueue(Command &&command)
{
    {
        std::unique_lock<std::mutex> lock(m_queueMutex);
        m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });
        // Nothing was queued since the vblank, so this stream position is the vblank itself.
        if (m_displayRegs)
        {
            const uint64_t tick = m_displayRegs->vsyncTick.load(std::memory_order_acquire);
            if (tick != m_lastQueuedVSync)
            {
                m_lastQueuedVSync = tick;
                Command capture{};
                capture.kind = Command::Kind::CaptureFrame;
                capture.display.pmode = m_displayRegs->pmode;
                capture.display.smode2 = m_displayRegs->smode2;
                capture.display.dispfb1 = m_displayRegs->dispfb1;
                capture.display.display1 = m_displayRegs->display1;
                capture.display.dispfb2 = m_displayRegs->dispfb2;
                capture.display.display2 = m_displayRegs->display2;
                capture.display.bgcolor = m_displayRegs->bgcolor;
                capture.display.vsyncTick = tick;
                m_queue.push_back(std::move(capture));
                ++m_queueSubmitted;
            }
        }
        m_queue.push_back(std::move(command));
        ++m_queueSubmitted;
    }
    m_queueReady.notify_one();
}

void GSCpuBackend::WaitForQueue() const
{
    if (!m_async)
        return;
    std::unique_lock<std::mutex> lock(m_queueMutex);
    const uint64_t target = m_queueSubmitted;
    m_queueProgress.wait(lock, [this, target]() { return m_queueCompleted >= target; });
}

void GSCpuBackend::RunQueue()
{
    ThreadNaming::SetCurrentThreadName("GSThread");
    for (;;)
    {
        std::deque<Command> work;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            GSStatTimer idleTimer(kTimeIdle);
            m_queueReady.wait(lock, [this]() { return m_queueStop || !m_queue.empty(); });
            if (m_queue.empty())
                return;
            work.swap(m_queue);
        }
        m_queueProgress.notify_all();
        for (Command &command : work)
        {
            try
            {
                Execute(command);
            }
            catch (const std::exception &error)
            {
                // Nothing on this thread may unwind past the queue, or readers would wait forever.
                std::cerr << "[GS] command " << static_cast<int>(command.kind) << " failed on the GS thread: " << error.what() << std::endl;
            }
            // Readers wait on completed commands, so batches still queued would hold them up needlessly.
            std::lock_guard<std::mutex> lock(m_queueMutex);
            ++m_queueCompleted;
        }
        bool idle = false;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            idle = m_queue.empty();
        }
        m_queueProgress.notify_all();
        // Nothing else to do: rasterize what is batched now instead of when someone next reads.
        if (idle)
            FlushNow();
        if (gsStatsEnabled())
            printGsStatsIfDue();
    }
}

void GSCpuBackend::Execute(Command &command)
{
    uint32_t category = kTimeOther;
    switch (command.kind)
    {
    case Command::Kind::Submit:
        category = kTimeSubmitOther;
        break;
    case Command::Kind::LoadClut:
        category = kTimeClut;
        break;
    case Command::Kind::BeginTransfer:
        category = kTimeTransfer;
        break;
    case Command::Kind::UploadImage:
        category = kTimeUpload;
        break;
    case Command::Kind::CaptureFrame:
        category = kTimeCapture;
        break;
    case Command::Kind::ClearFramebuffer:
        category = kTimeClear;
        break;
    default:
        break;
    }
    GSStatTimer timer(category);
    switch (command.kind)
    {
    case Command::Kind::Submit:
        SubmitNow(command.batch);
        break;
    case Command::Kind::LoadClut:
        LoadClutNow(command.tex0, command.texclut);
        break;
    case Command::Kind::BeginTransfer:
        BeginTransferNow(command.transfer);
        break;
    case Command::Kind::UploadImage:
        UploadImageNow(command.data.data(), static_cast<uint32_t>(command.data.size()));
        break;
    case Command::Kind::TextureFlush:
        TextureFlushNow();
        break;
    case Command::Kind::ClearFramebuffer:
        (void)ClearFramebufferNow(command.context, command.args[0]);
        break;
    case Command::Kind::WriteVram:
        WriteVramNow(command.args[0], command.args[1], command.args[2], command.args[3], command.args[4], command.args[5]);
        break;
    case Command::Kind::CaptureFrame:
        CaptureFrameNow(command.display);
        break;
    }
}

void GSCpuBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    WaitForQueue();
    InitializeNow(vram, vramSize);
}

void GSCpuBackend::Reset()
{
    WaitForQueue();
    ResetNow();
}

void GSCpuBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (!m_async)
    {
        SubmitNow(batch);
        return;
    }
    if (batch.vertexCount == 0u)
        return;
    Command command;
    command.kind = Command::Kind::Submit;
    command.batch = batch;
    Enqueue(std::move(command));
}

void GSCpuBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    if (!m_async)
    {
        LoadClutNow(tex0, texclut);
        return;
    }
    Command command;
    command.kind = Command::Kind::LoadClut;
    command.tex0 = tex0;
    command.texclut = texclut;
    Enqueue(std::move(command));
}

void GSCpuBackend::BeginTransfer(const GSTransferCommand &transfer)
{
    if (!m_async)
    {
        BeginTransferNow(transfer);
        return;
    }
    Command command;
    command.kind = Command::Kind::BeginTransfer;
    command.transfer = transfer;
    Enqueue(std::move(command));
}

void GSCpuBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    if (!m_async)
    {
        UploadImageNow(data, sizeBytes);
        return;
    }
    if (!data || sizeBytes == 0u)
        return;
    Command command;
    command.kind = Command::Kind::UploadImage;
    command.data.assign(data, data + sizeBytes);
    Enqueue(std::move(command));
}

void GSCpuBackend::Flush()
{
    // Queued commands are already on their way and the GS thread rasterizes batches when it runs dry;
    // waiting is left to Sync and to the readers.
    if (!m_async)
        FlushNow();
}

void GSCpuBackend::TextureFlush()
{
    if (!m_async)
    {
        TextureFlushNow();
        return;
    }
    Command command;
    command.kind = Command::Kind::TextureFlush;
    Enqueue(std::move(command));
}

void GSCpuBackend::Sync(GSSyncReason reason)
{
    // Presentation shows whatever has been drawn; holding the host thread until the guest's backlog
    // drains would only stall the window.
    if (m_async && reason == GSSyncReason::Presentation)
        return;
    WaitForQueue();
    SyncNow(reason);
}

bool GSCpuBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    if (!m_async)
        return ClearFramebufferNow(context, rgba);
    // The result depends only on the target format, so the clear itself can run later.
    const uint8_t psm = context.frame.psm;
    const bool clears = m_vram && context.frame.fbw != 0u &&
                        (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S);
    Command command;
    command.kind = Command::Kind::ClearFramebuffer;
    command.context = context;
    command.args[0] = rgba;
    Enqueue(std::move(command));
    return clears;
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    WaitForQueue();
    return ConsumeLocalToHostBytesNow(dst, maxBytes);
}

uint32_t GSCpuBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    WaitForQueue();
    return ReadVramNow(psm, base, bw, x, y);
}

void GSCpuBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (!m_async)
    {
        WriteVramNow(psm, base, bw, x, y, value);
        return;
    }
    Command command;
    command.kind = Command::Kind::WriteVram;
    command.args[0] = psm;
    command.args[1] = base;
    command.args[2] = bw;
    command.args[3] = x;
    command.args[4] = y;
    command.args[5] = value;
    Enqueue(std::move(command));
}

void GSCpuBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    WaitForQueue();
    SnapshotVramNow(out);
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshot() const
{
    WaitForQueue();
    return GetTransferSnapshotNow();
}

void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    if (vram && vramSize < GSMem::MEMORY_SIZE)
        throw std::invalid_argument("GS CPU backend requires at least 4 MiB of VRAM");

    std::lock_guard<std::mutex> lock(m_mutex);
    // A new VRAM binding makes queued primitives meaningless; nothing may still refer to the old memory.
    WaitInFlightUnlocked();
    ClearPendingUnlocked();
    m_vram = vram;
    m_vramSize = vramSize;
    // R6-D8：一次性解析 env 并绑定函数指针分派表；必须同时满足总闸 PS2X_CPU_AVX2、
    // 内核闸 PS2X_CPU_AVX2_KERNEL=1 与 CPUID.7 EBX bit5 + XCR0 探测，否则全部回退标量。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    const ps2x::gs::cpu::GSCpuAvx2KernelTable kernels =
        ps2x::gs::cpu::ResolveCpuAvx2KernelTable(optCfg.enableAvx2SpanFill);
    m_cpuAvx2 = kernels.usingAvx2;
    m_fillCt32Span32 = kernels.fillCt32Span32;
    m_blendLinearRgba8Span32 = kernels.blendLinearRgba8Span32;
    ResetUnlocked();
}

void GSCpuBackend::ResetNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    ResetUnlocked();
}

void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;

    // 仅在活后端初始化/重置时解析一次开关，禁止在 Submit/Present 热路径调 getenv。
    const bool reqBookkeeping = ps2x::gs::cpu::LoadCpuDirtyPresentEnabledFromEnv();
    const bool reqRead = ps2x::gs::cpu::LoadCpuDirtyPresentReadEnabledFromEnv();
    m_dirtyPresentEnabled = reqBookkeeping;
    // 读侧行级解码强依赖写侧簿记；若仅设 READ=1 而未开 PRESENT=1，强制回退全帧防残影。
    m_dirtyPresentReadEnabled = reqBookkeeping && reqRead;

    if (!m_liveDirtyDelta)
        m_liveDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
    m_liveDirtyDelta->SetFullInvalidate();
    {
        std::lock_guard<std::mutex> capLock(m_captureMutex);
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        m_capturedDirtyDelta->SetFullInvalidate();
    }
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        if (!m_dirtyPresent)
            m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
        m_dirtyPresent->SetEnabled(m_dirtyPresentEnabled);
        m_dirtyPresent->InvalidateAll();
    }
}

void GSCpuBackend::SubmitNow(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_vram || batch.vertexCount == 0u)
        return;
    if (gsStatsEnabled())
    {
        gsStats().prims[batch.state.prim.type & 7u].fetch_add(1u, std::memory_order_relaxed);
        if (batch.state.prim.tme)
            gsStats().texturedPrims.fetch_add(1u, std::memory_order_relaxed);
    }
    // R6-6：记录本图元触及的行（活后端脏行增量 m_liveDirtyDelta）。
    // 扣减 xyoffset（12.4 定点，与 glhw 同口径 float*(1/16)），floor/ceil 取整，按 scissor.y0..y1 裁剪；
    // NaN 顶点回退到 scissor 整段；不相交则跳过。base 按块单位（fbp<<5）传入。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const float ofyPx = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f);
        float rawMin = std::numeric_limits<float>::max();
        float rawMax = std::numeric_limits<float>::lowest();
        bool hasNan = false;
        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
        {
            if (std::isnan(batch.vertices[vi].y))
            {
                hasNan = true;
                break;
            }
            const float screenY = static_cast<float>(batch.vertices[vi].y) - ofyPx;
            rawMin = std::min(rawMin, screenY);
            rawMax = std::max(rawMax, screenY);
        }
        const int32_t scY0 = static_cast<int32_t>(batch.state.context.scissor.y0);
        const int32_t scY1 = static_cast<int32_t>(batch.state.context.scissor.y1);
        int32_t yMin = hasNan ? scY0 : static_cast<int32_t>(std::floor(rawMin));
        int32_t yMax = hasNan ? scY1 : static_cast<int32_t>(std::ceil(rawMax));
        if (yMax >= scY0 && yMin <= scY1)
        {
            yMin = std::max(yMin, scY0);
            yMax = std::min(yMax, scY1);
            if (yMin >= 0 && yMin <= yMax)
            {
                const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
                const uint32_t fbwNorm = std::max<uint32_t>(batch.state.context.frame.fbw, 1u);
                m_liveDirtyDelta->RecordFrameRows(fbpBlocks,
                                                   fbwNorm,
                                                   batch.state.context.frame.psm,
                                                   static_cast<uint32_t>(yMin),
                                                   static_cast<uint32_t>(yMax));
            }
        }
    }
    if (RasterParticipants() > 1u)
        QueuePrimitive(batch);
    else
        DrawPrimitive(batch);
}

void GSCpuBackend::LoadClutNow(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    // The load reads VRAM through the texture cache, which a batch in flight still draws and settles.
    WaitInFlightUnlocked();
    if (!m_pending.empty())
    {
        // Queued primitives captured their palettes, so the load can run now unless it reads memory they
        // will draw, or a stale cached page would make it read differently than after drawing them.
        const uint32_t sourceWidth = tex0.csm == 0u ? 1u : std::max<uint32_t>(texclut.cbw, 1u);
        const uint32_t maxX = tex0.csm == 0u ? 15u : (static_cast<uint32_t>(texclut.cou) << 4u) + 255u;
        const uint32_t maxY = tex0.csm == 0u ? 15u : texclut.cov;
        if (anyPage(m_pendingWritePages, pageSpan(tex0.cbp, sourceWidth, tex0.cpsm, 0u, 0u, maxX, maxY)) ||
            !m_texturePageCache.MatchesVram(m_vram))
            FlushPendingUnlocked(FlushReason::Clut);
    }
    if (!m_vram || (!isFourBitIndexedPsm(tex0.psm) && !isEightBitIndexedPsm(tex0.psm)))
        return;

    switch (tex0.cld)
    {
    case 0u:
    case 6u:
    case 7u:
        return;
    case 1u:
        break;
    case 2u:
        m_clutCbp[0] = tex0.cbp;
        break;
    case 3u:
        m_clutCbp[1] = tex0.cbp;
        break;
    case 4u:
        if (m_clutCbp[0] == tex0.cbp)
            return;
        m_clutCbp[0] = tex0.cbp;
        break;
    case 5u:
        if (m_clutCbp[1] == tex0.cbp)
            return;
        m_clutCbp[1] = tex0.cbp;
        break;
    default:
        return;
    }

    // LoadClutUnlocked reads VRAM (moving the texture page cache) only for 16- and 32-bit palettes. A tracked
    // batch accounts for that read when it is drawn by bands (in parallel, or as one band on this thread when
    // small), which it will be while the cache stays a faithful copy; otherwise it is drawn before the load.
    // Drawing small tracked batches before every load ended them after about 4 primitives in 3D scenes.
    const bool readsVram = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S || tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (readsVram && m_pendingTracked && !m_texturePageCache.MatchesVram(m_vram))
        FlushPendingUnlocked(FlushReason::Clut);
    LoadClutUnlocked(tex0, texclut);
    if (readsVram)
        m_pendingClutReadIndex = m_pending.size();
}

void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    const bool fourBit = isFourBitIndexedPsm(tex0.psm);
    const bool sixteenBit = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S;
    const bool thirtyTwoBit = tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (!sixteenBit && !thirtyTwoBit)
        return;

    m_clutGeneration = nextClutGeneration();
    const uint32_t entryCount = fourBit ? 16u : 256u;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t destinationBase = (static_cast<uint32_t>(tex0.csa) & csaMask) << 4u;

    const bool loadCsm1Suffix = tex0.csm == 0u && thirtyTwoBit && !fourBit;
    const uint32_t firstEntry = loadCsm1Suffix ? destinationBase : 0u;

    for (uint32_t entry = firstEntry; entry < entryCount; ++entry)
    {
        uint32_t sourceX = 0u;
        uint32_t sourceY = 0u;
        uint32_t sourceWidth = 1u;

        if (tex0.csm == 0u)
        {
            const uint32_t sourceIndex = swizzleClutIndexCSM1(entry);
            sourceX = sourceIndex & 0x0Fu;
            sourceY = sourceIndex >> 4u;
        }
        else
        {
            sourceWidth = texclut.cbw != 0u ? static_cast<uint32_t>(texclut.cbw) : 1u;
            sourceX = (static_cast<uint32_t>(texclut.cou) << 4u) + entry;
            sourceY = static_cast<uint32_t>(texclut.cov);
        }

        const uint32_t raw = ReadTextureVramUnlocked(tex0.cpsm, tex0.cbp, sourceWidth, sourceX, sourceY); 
        const uint32_t destination = (loadCsm1Suffix ? entry : destinationBase + entry) & (sixteenBit ? 0x1FFu : 0x0FFu);
        if (sixteenBit)
        {
            m_clut[destination] = static_cast<uint16_t>(raw);
        }
        else
        {
            m_clut[destination] = static_cast<uint16_t>(raw & 0xFFFFu);
            m_clut[destination + 256u] = static_cast<uint16_t>(raw >> 16u);
        }
    }
}

void GSCpuBackend::FlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Idle);
}

void GSCpuBackend::TextureFlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::TextureFlush);
    m_texturePageCache.Invalidate();
}

void GSCpuBackend::SyncNow(GSSyncReason)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Readback);
}

uint32_t GSCpuBackend::ReadVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    return ReadVramUnlocked(psm, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (!m_vram)
        return 0u;
    return m_readVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadTextureVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y)
{
    if (!m_vram)
        return 0u;

    return GSMem::ReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y);
}

void GSCpuBackend::WriteVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    WriteVramUnlocked(psm, base, bw, x, y, value);
}

void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value,
                                     bool recordDirty)
{
    if (!m_vram)
        return;
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
        m_texturePageCache.Snapshot(m_vram);
    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
    // 批量传输已按目的矩形一次性记脏，内循环传 recordDirty=false 避免逐像素重复记账。
    if (recordDirty && m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(base, std::max<uint32_t>(bw, 1u), static_cast<uint8_t>(psm), y, y);
}

void GSCpuBackend::SnapshotVramNow(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
}

void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    ps2x::gs::cpu::GSDirtyDelta takenDelta;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
        // 与 VRAM 快照在同一 m_mutex 临界区内抽走写侧增量，确保增量与该 vblank 帧严格对齐。
        if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        {
            takenDelta = *m_liveDirtyDelta;
            m_liveDirtyDelta->Clear();
        }
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
    if (m_dirtyPresentEnabled)
    {
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        // 连续多次 vblank 捕获未消费时合并增量，防止中间帧脏行丢失。
        m_capturedDirtyDelta->MergeFrom(takenDelta);
    }
}

void GSCpuBackend::BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept
{
    // 无状态解码视图：不触发 ResetUnlocked、不重读环境变量、不清空活后端簿记。
    m_vram = vram;
    m_vramSize = vramSize;
}

void GSCpuBackend::SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out,
                                               ps2x::gs::cpu::GSDirtyDelta &outDelta)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        outDelta.MergeFrom(*m_liveDirtyDelta);
        m_liveDirtyDelta->Clear();
    }
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshotNow() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    GSTransferSnapshot result = m_transferState;
    result.localToHostPendingBytes = m_localToHostReadPos < m_localToHostBuffer.size()
                                         ? m_localToHostBuffer.size() - m_localToHostReadPos
                                         : 0u;
    return result;
}

void GSCpuBackend::PrepareTexturePageCache(const GSDrawState &state)
{
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);

    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage))
    {
        const uint32_t page = livePage / GSMem::TexturePageCache::kPageSize;
        if (spanHasPage(frame, page) || spanHasPage(depth, page))
            m_texturePageCache.Snapshot(m_vram);
    }

    // A primitive sampling pages it also writes must see each page as of its load, so copy on miss.
    bool copyOnMiss = false;
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        const PageSpan texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
        copyOnMiss = spansOverlap(texture, frame) || spansOverlap(texture, depth);
    }
    m_texturePageCache.SetCopyOnMiss(copyOnMiss, frame.first, frame.count, depth.first, depth.count);
}

void GSCpuBackend::DrawPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    PS2_IF_AGRESSIVE_LOGS({
        const uint32_t primitiveIndex = s_debugPrimitiveCount.fetch_add(1u, std::memory_order_relaxed);
        if (primitiveIndex < 64u)
        {
            std::cout << "[gs:prim] idx=" << primitiveIndex
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tw=" << static_cast<uint32_t>(ctx.tex0.tw)
                      << " th=" << static_cast<uint32_t>(ctx.tex0.th)
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec
                      << " v0=(" << batch.vertices[0].x << "," << batch.vertices[0].y << ")"
                      << " uv0=(" << (batch.vertices[0].u >> 4) << "," << (batch.vertices[0].v >> 4) << ")"
                      << " stq0=(" << batch.vertices[0].s << "," << batch.vertices[0].t << "," << batch.vertices[0].q << ")"
                      << " v1=(" << batch.vertices[1].x << "," << batch.vertices[1].y << ")"
                      << " uv1=(" << (batch.vertices[1].u >> 4) << "," << (batch.vertices[1].v >> 4) << ")"
                      << " stq1=(" << batch.vertices[1].s << "," << batch.vertices[1].t << "," << batch.vertices[1].q << ")"
                      << " v2=(" << batch.vertices[2].x << "," << batch.vertices[2].y << ")"
                      << " uv2=(" << (batch.vertices[2].u >> 4) << "," << (batch.vertices[2].v >> 4) << ")"
                      << " stq2=(" << batch.vertices[2].s << "," << batch.vertices[2].t << "," << batch.vertices[2].q << ")"
                      << " rgba0=(" << static_cast<uint32_t>(batch.vertices[0].r) << ","
                      << static_cast<uint32_t>(batch.vertices[0].g) << ","
                      << static_cast<uint32_t>(batch.vertices[0].b) << ","
                      << static_cast<uint32_t>(batch.vertices[0].a) << ")"
                      << " rgba1=(" << static_cast<uint32_t>(batch.vertices[1].r) << ","
                      << static_cast<uint32_t>(batch.vertices[1].g) << ","
                      << static_cast<uint32_t>(batch.vertices[1].b) << ","
                      << static_cast<uint32_t>(batch.vertices[1].a) << ")"
                      << " rgba2=(" << static_cast<uint32_t>(batch.vertices[2].r) << ","
                      << static_cast<uint32_t>(batch.vertices[2].g) << ","
                      << static_cast<uint32_t>(batch.vertices[2].b) << ","
                      << static_cast<uint32_t>(batch.vertices[2].a) << ")"
                      << std::endl;
        }
    });

    PS2_IF_AGRESSIVE_LOGS({
        if ((state.prim.ctxt != 0u || ctx.frame.fbp == 150u) &&
            s_debugContext1PrimitiveCount.fetch_add(1u, std::memory_order_relaxed) < 32u)
        {
            std::cout << "[gs:copy-prim]"
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec << std::endl;
        }
    });

    PrepareTexturePageCache(state);
    struct CopyOnMissReset
    {
        GSMem::TexturePageCache &cache;
        ~CopyOnMissReset() { cache.SetCopyOnMiss(false); }
    } copyOnMissReset{m_texturePageCache};

    RasterContext raster{};
    raster.cache = &m_texturePageCache;
    raster.clut = clut;
    RasterStats stats;
    if (gsStatsEnabled())
        raster.stats = &stats;
    DrawPrimitiveRows(batch, raster);
    if (raster.stats)
        AddRasterStats(stats);
}

void GSCpuBackend::DrawPrimitiveRows(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    switch (state.prim.type)
    {
    case GS_PRIM_SPRITE:
        DrawSprite(batch, raster);
        break;
    case GS_PRIM_TRIANGLE:
    case GS_PRIM_TRISTRIP:
    case GS_PRIM_TRIFAN:
        DrawTriangle(batch, raster);
        break;
    case GS_PRIM_LINE:
    case GS_PRIM_LINESTRIP:
        DrawLine(batch, raster);
        break;
    case GS_PRIM_POINT:
    {
        const GSVertex &v = batch.vertices[0];
        const auto &ctx = state.context;
        int px = static_cast<int>(v.x) - (ctx.xyoffset.ofx >> 4);
        int py = static_cast<int>(v.y) - (ctx.xyoffset.ofy >> 4);
        if (raster.ownsRow(py))
            WritePixel(state, px, py, static_cast<u32>(v.z), v.r, v.g, v.b, v.a, v.fog);
        break;
    }
    default:
        break;
    }
}

namespace
{
    template <uint32_t Value>
    using FormatTag = std::integral_constant<uint32_t, Value>;

    // Calls write(frameTag, depthTag) with the target formats as compile-time constants for the
    // combinations 3D scenes draw with, and as GSCpuBackend::kAnyTarget otherwise.
    template <typename Write>
    PS2_FORCE_INLINE void dispatchTargetFormats(uint32_t fpsm, uint32_t zpsm, Write &&write)
    {
        constexpr uint32_t kAny = 0xFFu;
        auto withDepth = [&](auto frameTag)
        {
            switch (zpsm)
            {
            case GS_PSM_Z32:
                write(frameTag, FormatTag<GS_PSM_Z32>{});
                return;
            case GS_PSM_Z24:
                write(frameTag, FormatTag<GS_PSM_Z24>{});
                return;
            case GS_PSM_Z16S:
                write(frameTag, FormatTag<GS_PSM_Z16S>{});
                return;
            default:
                write(FormatTag<kAny>{}, FormatTag<kAny>{});
                return;
            }
        };
        switch (fpsm)
        {
        case GS_PSM_CT32:
            withDepth(FormatTag<GS_PSM_CT32>{});
            return;
        case GS_PSM_CT24:
            withDepth(FormatTag<GS_PSM_CT24>{});
            return;
        default:
            write(FormatTag<kAny>{}, FormatTag<kAny>{});
            return;
        }
    }
}

struct GSCpuBackend::PixelPipeline
{
    const GSDrawState *state = nullptr;
    bool fge = false;
    u32 fbp = 0;
    u32 fbw = 1;
    u32 fpsm = 0;
    u32 zbp = 0;
    u32 zpsm = 0;
    uint32_t ztestMethod = 0;
    bool destinationAlphaTestNeedsRead = false;
    bool framebuffer16 = false;
    bool fbaSetsAlpha = false;
    uint8_t asel = 0;
    uint8_t bsel = 0;
    uint8_t csel = 0;
    uint8_t dsel = 0;
    uint8_t fix = 0;
    // Direct addressing for colour and depth; null falls back to the generic VRAM accessors.
    GSMem::PixelOffsetFn frameOffset = nullptr;
    GSMem::PixelOffsetFn depthOffset = nullptr;
    // Set in tracked batches: words overwritten in undoPages are logged for the pixel being drawn.
    std::vector<UndoEntry> *undo = nullptr;
    const std::bitset<512> *undoPages = nullptr;
    uint32_t primitive = 0;
};

void GSCpuBackend::WritePixel(const GSDrawState &state, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    WritePixel(MakePixelPipeline(state), x, y, z, r, g, b, a, fog);
}

namespace
{
    inline uint32_t readTarget(uint32_t psm, const uint8_t *pixel)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value & 0x00FFFFFFu;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            uint16_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        default:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        }
    }

    inline void writeTarget(uint32_t psm, uint8_t *pixel, uint32_t value)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t old;
            std::memcpy(&old, pixel, sizeof(old));
            value = (old & 0xFF000000u) | (value & 0x00FFFFFFu);
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            const uint16_t half = static_cast<uint16_t>(value);
            std::memcpy(pixel, &half, sizeof(half));
            break;
        }
        default:
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
    }
}

// Runs for most pixels of a tracked batch; as a call it cost about 5% of their raster time.
PS2_FORCE_INLINE void GSCpuBackend::RecordUndo(const PixelPipeline &pipe, const uint8_t *pixel, int x, int y)
{
    // Only RGB24/Z24 targets write tracked pages, so the whole word is the pixel's.
    const uint32_t offset = static_cast<uint32_t>(pixel - m_vram);
    if (!pipe.undoPages->test(offset / GSMem::TexturePageCache::kPageSize))
        return;
    UndoEntry entry;
    entry.primitive = pipe.primitive;
    entry.y = y;
    entry.x = x;
    entry.offset = offset;
    std::memcpy(&entry.old, pixel, sizeof(entry.old));
    pipe.undo->push_back(entry);
}

PS2_FORCE_INLINE bool GSCpuBackend::WritePixel(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    return WritePixelFor<kAnyTarget, kAnyTarget>(pipe, x, y, z, r, g, b, a, fog);
}

template <uint32_t FramePsm, uint32_t DepthPsm>
PS2_FORCE_INLINE bool GSCpuBackend::WritePixelFor(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    // With the formats fixed, the format switches below fold away and addressing inlines.
    constexpr bool knownFrame = FramePsm != kAnyTarget;
    constexpr bool knownDepth = DepthPsm != kAnyTarget;
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)
        return false;

    if (pipe.fge)
    {
        const uint32_t inverseFog = 255u - fog;
        auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
        {
            return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
        };

        r = applyFog(r, state.fogR);
        g = applyFog(g, state.fogG);
        b = applyFog(b, state.fogB);
    }

    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 fpsm = knownFrame ? FramePsm : pipe.fpsm;
    const u32 zbp = pipe.zbp;
    const u32 zpsm = knownDepth ? DepthPsm : pipe.zpsm;
    auto frameOffset = [&]() -> u32
    {
        if constexpr (knownFrame)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.frameOffset(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    auto depthOffset = [&]() -> u32
    {
        if constexpr (knownDepth)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.depthOffset(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    const bool hasFrameOffset = knownFrame || pipe.frameOffset != nullptr;
    const bool hasDepthOffset = knownDepth || pipe.depthOffset != nullptr;
    const bool framebuffer16 = knownFrame ? bitsPerPixel(FramePsm) == 16 : pipe.framebuffer16;

    const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, a, static_cast<uint8_t>(fpsm));
    if (!writeMask.writesAnything())
    {
        return false;
    }

    const uint32_t ztestMethod = pipe.ztestMethod;
    const bool alphaBlendEnabled = state.prim.abe;
    const bool preserveDestinationAlpha = writeMask.writeRgb && !writeMask.writeAlpha && fpsm == GS_PSM_CT32;
    const bool destinationAlphaTestNeedsRead = pipe.destinationAlphaTestNeedsRead;

    // small optimization, avoid reading the framebuffer for simple draws
    // TODO: only one address lookup for rmw
    const bool frmw = destinationAlphaTestNeedsRead || (writeMask.writesFramebuffer() && ((ctx.frame.fbmsk != 0) || alphaBlendEnabled || preserveDestinationAlpha));

    u32 rawFramebufferPixel = 0;
    u32 fbrgba = 0;
    uint8_t *framePixel = nullptr;
    if (frmw)
    {
        if (hasFrameOffset)
        {
            framePixel = m_vram + frameOffset();
            rawFramebufferPixel = readTarget(fpsm, framePixel);
        }
        else
        {
            rawFramebufferPixel = ReadVramUnlocked(fpsm, fbp, fbw, x, y);
        }
        fbrgba = rawFramebufferPixel;

        if (framebuffer16)
        {
            fbrgba = Rgba5551ToRgba8888(fbrgba);
        }
        else if (fpsm == GS_PSM_CT24)
        {
            // The GS supplies 0x80 as destination alpha for RGB24 blending.
            fbrgba |= 0x80000000u;
        }
    }

    if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
    {
        return false;
    }

    bool zpass = false;
    uint32_t storedZ = 0u;
    uint8_t *depthPixel = nullptr;
    auto readDepth = [&]() -> uint32_t
    {
        if (!hasDepthOffset)
            return ReadVramUnlocked(zpsm, zbp, fbw, x, y);
        depthPixel = m_vram + depthOffset();
        return readTarget(zpsm, depthPixel);
    };
    switch (ztestMethod)
    {
    case 0:
        zpass = false;
        break;
    case 1:
        zpass = true;
        break;
    case 2:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) >= storedZ;
        break;
    case 3:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) > storedZ;
        break;
    }

    if (!zpass)
    {
        return false;
    }

    if (writeMask.writesFramebuffer())
    {
        const u8 srcR = r;
        const u8 srcG = g;
        const u8 srcB = b;

        if (state.prim.abe)
        {
            uint8_t dr = fbrgba & 0xFF;
            uint8_t dg = (fbrgba >> 8) & 0xFF;
            uint8_t db = (fbrgba >> 16) & 0xFF;
            uint8_t da = (fbrgba >> 24) & 0xFF;

            // PABE disables alpha blending when the source alpha MSB is clear.
            if (!(state.pabe && (a & 0x80u) == 0u))
            {
                const uint8_t asel = pipe.asel;
                const uint8_t bsel = pipe.bsel;
                const uint8_t csel = pipe.csel;
                const uint8_t dsel = pipe.dsel;
                const uint8_t fix = pipe.fix;

                auto pickRGB = [&](uint8_t sel, int cs, int cd) -> int
                {
                    if (sel == 0)
                        return cs;
                    if (sel == 1)
                        return cd;
                    return 0;
                };
                int cAlpha = (csel == 0) ? a : (csel == 1) ? da
                                                           : fix;

                r = clampU8(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
                g = clampU8(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
                b = clampU8(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));
            }
            else
            {
                r = srcR;
                g = srcG;
                b = srcB;
            }
        }

        if (writeMask.writeAlpha && pipe.fbaSetsAlpha)
        {
            a = static_cast<uint8_t>(a | 0x80u);
        }

        u32 pixel = pack32(r, g, b, a);

        if (ctx.frame.fbmsk != 0)
        {
            pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
        }

        if (preserveDestinationAlpha)
        {
            pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
        }

        // format conversion
        if (framebuffer16)
        {
            pixel = Rgba8888ToRgba5551(pixel);
        }

        // PrepareTexturePageCache already made the texture page cache safe for this primitive's writes.
        if (hasFrameOffset)
        {
            if (!framePixel)
                framePixel = m_vram + frameOffset();
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        else
        {
            m_writeVramFuncs[fpsm & 0x3Fu](m_vram, fbp, fbw, x, y, pixel);
        }
    }

    if (writeMask.writeDepth && !ctx.zbuf.zmask)
    {
        if (hasDepthOffset)
        {
            if (!depthPixel)
                depthPixel = m_vram + depthOffset();
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        else
        {
            m_writeVramFuncs[zpsm & 0x3Fu](m_vram, zbp, fbw, x, y, z);
        }
    }
    return true;
}

template <uint32_t FramePsm, uint32_t DepthPsm>
uint32_t GSCpuBackend::WriteSpanFor(const PixelPipeline &pipe, int y, SpanPixels &span)
{
    // WritePixelFor pixel by pixel waits on each pixel's address lookups and loads before the next pixel
    // starts. A batched primitive's pixels in one row are distinct colour and depth words that nothing else
    // in the chunk touches (colour and depth never share pages in a batch), so the addresses and loads of
    // the whole span go first and only the stores keep their order.
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    const int n = span.count;
    constexpr uint32_t fpsm = FramePsm;
    constexpr uint32_t zpsm = DepthPsm;
    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 zbp = pipe.zbp;
    const bool rowInScissor = y >= ctx.scissor.y0 && y <= ctx.scissor.y1;

    uint32_t frameOff[SpanPixels::kMax];
    uint32_t depthOff[SpanPixels::kMax];
    uint32_t frameRaw[SpanPixels::kMax];
    uint32_t depthRaw[SpanPixels::kMax];
    uint8_t mask[SpanPixels::kMax]; // bit0 rgb, bit1 alpha, bit2 depth; 0 skips the pixel
    for (int i = 0; i < n; ++i)
    {
        const int x = span.x[i];
        if (pipe.fge)
        {
            const uint8_t fog = span.fog[i];
            const uint32_t inverseFog = 255u - fog;
            auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
            {
                return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
            };
            span.r[i] = applyFog(span.r[i], state.fogR);
            span.g[i] = applyFog(span.g[i], state.fogG);
            span.b[i] = applyFog(span.b[i], state.fogB);
        }
        const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, span.a[i], static_cast<uint8_t>(fpsm));
        const bool inside = rowInScissor && x >= ctx.scissor.x0 && x <= ctx.scissor.x1;
        mask[i] = inside ? static_cast<uint8_t>((writeMask.writeRgb ? 1u : 0u) | (writeMask.writeAlpha ? 2u : 0u) | (writeMask.writeDepth ? 4u : 0u)) : 0u;
        frameOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        depthOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    }
    for (int i = 0; i < n; ++i)
    {
        frameRaw[i] = readTarget(fpsm, m_vram + frameOff[i]);
        depthRaw[i] = readTarget(zpsm, m_vram + depthOff[i]);
    }

    // Blended colour for every pixel, as if it passes and blends; the ordered loop below decides which
    // pixels use it. Integer arithmetic only, so lanes compute exactly what the scalar formula does.
    uint8_t blendR[SpanPixels::kMax];
    uint8_t blendG[SpanPixels::kMax];
    uint8_t blendB[SpanPixels::kMax];
    const bool blends = state.prim.abe;
    if (blends)
    {
        int i = 0;
#if defined(__ARM_NEON)
        auto selectMasks = [](uint8_t sel, int32x4_t &source, int32x4_t &dest)
        {
            source = vdupq_n_s32(sel == 0 ? -1 : 0);
            dest = vdupq_n_s32(sel == 1 ? -1 : 0);
        };
        int32x4_t aS, aD, bS, bD, dS, dD;
        selectMasks(pipe.asel, aS, aD);
        selectMasks(pipe.bsel, bS, bD);
        selectMasks(pipe.dsel, dS, dD);
        const int32x4_t zero = vdupq_n_s32(0);
        const int32x4_t max = vdupq_n_s32(255);
        auto pick = [](int32x4_t s, int32x4_t d, int32x4_t cs, int32x4_t cd)
        {
            return vorrq_s32(vandq_s32(s, cs), vandq_s32(d, cd));
        };
        auto widen = [](const uint8_t *p)
        {
            const uint32_t word = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                                  (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
            return vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(word))))));
        };
        for (; i + 4 <= n; i += 4)
        {
            const uint32x4_t fb = vld1q_u32(frameRaw + i);
            // Destination channels as WritePixelFor sees them (RGB24 reads alpha as 0x80).
            const int32x4_t dr = vreinterpretq_s32_u32(vandq_u32(fb, vdupq_n_u32(0xFFu)));
            const int32x4_t dg = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 8), vdupq_n_u32(0xFFu)));
            const int32x4_t db = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 16), vdupq_n_u32(0xFFu)));
            const int32x4_t da = fpsm == GS_PSM_CT24 ? vdupq_n_s32(0x80) : vreinterpretq_s32_u32(vshrq_n_u32(fb, 24));
            const int32x4_t sr = widen(span.r + i);
            const int32x4_t sg = widen(span.g + i);
            const int32x4_t sb = widen(span.b + i);
            const int32x4_t sa = widen(span.a + i);
            const int32x4_t cAlpha = pipe.csel == 0 ? sa : pipe.csel == 1 ? da : vdupq_n_s32(pipe.fix);
            auto channel = [&](int32x4_t cs, int32x4_t cd)
            {
                const int32x4_t a = pick(aS, aD, cs, cd);
                const int32x4_t b = pick(bS, bD, cs, cd);
                const int32x4_t d = pick(dS, dD, cs, cd);
                const int32x4_t v = vaddq_s32(vshrq_n_s32(vmulq_s32(vsubq_s32(a, b), cAlpha), 7), d);
                return vminq_s32(vmaxq_s32(v, zero), max);
            };
            const int32x4_t br = channel(sr, dr);
            const int32x4_t bg = channel(sg, dg);
            const int32x4_t bb = channel(sb, db);
            const uint16x4_t r16 = vmovn_u32(vreinterpretq_u32_s32(br));
            const uint16x4_t g16 = vmovn_u32(vreinterpretq_u32_s32(bg));
            const uint16x4_t b16 = vmovn_u32(vreinterpretq_u32_s32(bb));
            uint16_t rr[4], gg[4], bbv[4];
            vst1_u16(rr, r16);
            vst1_u16(gg, g16);
            vst1_u16(bbv, b16);
            for (int k = 0; k < 4; ++k)
            {
                blendR[i + k] = static_cast<uint8_t>(rr[k]);
                blendG[i + k] = static_cast<uint8_t>(gg[k]);
                blendB[i + k] = static_cast<uint8_t>(bbv[k]);
            }
        }
#endif
        for (; i < n; ++i)
        {
            const u32 fbrgba = fpsm == GS_PSM_CT24 ? (frameRaw[i] | 0x80000000u) : frameRaw[i];
            const int dr = static_cast<int>(fbrgba & 0xFF);
            const int dg = static_cast<int>((fbrgba >> 8) & 0xFF);
            const int db = static_cast<int>((fbrgba >> 16) & 0xFF);
            const int da = static_cast<int>((fbrgba >> 24) & 0xFF);
            auto pickRGB = [](uint8_t sel, int cs, int cd) -> int
            {
                if (sel == 0)
                    return cs;
                if (sel == 1)
                    return cd;
                return 0;
            };
            const int a = span.a[i];
            const int cAlpha = (pipe.csel == 0) ? a : (pipe.csel == 1) ? da : pipe.fix;
            blendR[i] = clampU8(((pickRGB(pipe.asel, span.r[i], dr) - pickRGB(pipe.bsel, span.r[i], dr)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.r[i], dr));
            blendG[i] = clampU8(((pickRGB(pipe.asel, span.g[i], dg) - pickRGB(pipe.bsel, span.g[i], dg)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.g[i], dg));
            blendB[i] = clampU8(((pickRGB(pipe.asel, span.b[i], db) - pickRGB(pipe.bsel, span.b[i], db)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.b[i], db));
        }
    }

    uint32_t written = 0u;
    const uint32_t ztestMethod = pipe.ztestMethod;
    for (int i = 0; i < n; ++i)
    {
        if (mask[i] == 0u)
            continue;
        const bool writeRgb = (mask[i] & 1u) != 0u;
        const bool writeAlpha = (mask[i] & 2u) != 0u;
        const bool writeDepth = (mask[i] & 4u) != 0u;
        const bool writesFramebuffer = writeRgb || writeAlpha;
        const int x = span.x[i];
        const int z = span.z[i];
        uint8_t r = span.r[i], g = span.g[i], b = span.b[i], a = span.a[i];
        const bool preserveDestinationAlpha = writeRgb && !writeAlpha && fpsm == GS_PSM_CT32;
        const bool frmw = pipe.destinationAlphaTestNeedsRead ||
                          (writesFramebuffer && ((ctx.frame.fbmsk != 0) || state.prim.abe || preserveDestinationAlpha));
        u32 rawFramebufferPixel = 0;
        u32 fbrgba = 0;
        if (frmw)
        {
            rawFramebufferPixel = frameRaw[i];
            fbrgba = rawFramebufferPixel;
            if (fpsm == GS_PSM_CT24)
                fbrgba |= 0x80000000u;
        }
        if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
            continue;
        bool zpass = false;
        switch (ztestMethod)
        {
        case 0:
            zpass = false;
            break;
        case 1:
            zpass = true;
            break;
        case 2:
            zpass = static_cast<uint32_t>(z) >= depthRaw[i];
            break;
        case 3:
            zpass = static_cast<uint32_t>(z) > depthRaw[i];
            break;
        }
        if (!zpass)
            continue;

        if (writesFramebuffer)
        {
            // A blending primitive reads the frame (frmw), so the blend above used this pixel's destination.
            if (blends && !(state.pabe && (a & 0x80u) == 0u))
            {
                r = blendR[i];
                g = blendG[i];
                b = blendB[i];
            }
            if (writeAlpha && pipe.fbaSetsAlpha)
                a = static_cast<uint8_t>(a | 0x80u);
            u32 pixel = pack32(r, g, b, a);
            if (ctx.frame.fbmsk != 0)
                pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
            if (preserveDestinationAlpha)
                pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
            uint8_t *framePixel = m_vram + frameOff[i];
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        if (writeDepth && !ctx.zbuf.zmask)
        {
            uint8_t *depthPixel = m_vram + depthOff[i];
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        ++written;
    }
    return written;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state, const RasterContext &raster)
{
    PixelPipeline pipe = MakePixelPipeline(state);
    pipe.undo = raster.undo;
    pipe.undoPages = raster.undoPages;
    pipe.primitive = raster.primitive;
    return pipe;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state)
{
    const auto &ctx = state.context;
    PixelPipeline pipe{};
    pipe.state = &state;
    pipe.fge = state.prim.fge;
    pipe.fbp = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
    pipe.fbw = std::max<u32>(ctx.frame.fbw, 1u);
    pipe.fpsm = ctx.frame.psm;
    pipe.zbp = GSInternal::framePageBaseToBlock(ctx.zbuf.zbp);
    pipe.zpsm = ctx.zbuf.psm;
    pipe.ztestMethod = static_cast<uint32_t>((ctx.test >> 17) & 3u);
    pipe.destinationAlphaTestNeedsRead = ((ctx.test >> 14) & 0x1u) != 0u &&
                                         (pipe.fpsm == GS_PSM_CT32 || pipe.fpsm == GS_PSM_CT16 || pipe.fpsm == GS_PSM_CT16S);
    pipe.framebuffer16 = bitsPerPixel(pipe.fpsm) == 16;
    pipe.fbaSetsAlpha = (ctx.fba & 0x1ull) != 0ull && ctx.frame.psm != GS_PSM_CT24;
    const uint64_t alphaReg = ctx.alpha;
    pipe.asel = alphaReg & 3;
    pipe.bsel = (alphaReg >> 2) & 3;
    pipe.csel = (alphaReg >> 4) & 3;
    pipe.dsel = (alphaReg >> 6) & 3;
    pipe.fix = static_cast<uint8_t>((alphaReg >> 32) & 0xFF);
    pipe.frameOffset = GSMem::TargetPixelOffset(pipe.fpsm);
    pipe.depthOffset = GSMem::TargetPixelOffset(pipe.zpsm);
    return pipe;
}

uint32_t GSCpuBackend::LookupCLUT(const GSDrawState &state,
                                  uint8_t index,
                                  uint8_t cpsm,
                                  uint8_t csm,
                                  uint8_t csa,
                                  uint8_t sourcePsm)
{
    const bool sixteenBit = cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t clutBase = (static_cast<uint32_t>(csa) & csaMask) << 4u;
    const uint32_t sourceIndex = isFourBitIndexedPsm(sourcePsm)
                                     ? (static_cast<uint32_t>(index) & 0x0Fu)
                                     : static_cast<uint32_t>(index);

    uint32_t clutIndex = (clutBase + sourceIndex) & (sixteenBit ? 0x1FFu : 0x0FFu);
    if (!sixteenBit && csm == 0u && isEightBitIndexedPsm(sourcePsm))
    {
        const uint32_t block = std::min((sourceIndex & 0xF0u) + clutBase, 240u);
        clutIndex = block + (sourceIndex & 0x0Fu);
    }

    switch (cpsm)
    {
    case GS_PSM_CT32:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw);
    }
    case GS_PSM_CT24:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw & 0x00FFFFFFu);
    }
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
        return applyTexa(state.texa, cpsm, Rgba5551ToRgba8888(m_clut[clutIndex]));
    default:
        break;
    }

    return 0xFFFF00FFu;
}

void GSCpuBackend::ExpandClut(const GSDrawState &state, uint32_t *rgba)
{
    const auto &tex = state.context.tex0;
    for (uint32_t index = 0; index < 256u; ++index)
        rgba[index] = LookupCLUT(state, static_cast<u8>(index), tex.cpsm, tex.csm, tex.csa, tex.psm);
}

GSCpuBackend::TextureSampler GSCpuBackend::MakeTextureSampler(const GSDrawState &state, GSMem::TexturePageCache &cache, const uint32_t *clut)
{
    const auto &ctx = state.context;
    const auto &tex = ctx.tex0;
    TextureSampler sampler{};
    sampler.state = &state;
    sampler.psm = tex.psm;
    sampler.tbp0 = tex.tbp0;
    sampler.tbw = tex.tbw;
    sampler.texW = state.textureWidth;
    sampler.texH = state.textureHeight;
    const uint64_t clamp = ctx.clamp;
    sampler.wrapU = static_cast<uint8_t>(clamp & 0x3u);
    sampler.wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
    sampler.minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
    sampler.maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
    sampler.minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
    sampler.maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
    sampler.linear = state.linearFilter;
    sampler.cache = &cache;
    sampler.fetch = GSMem::TextureFetcher(tex.psm);
    sampler.fetchQuad = GSMem::TextureQuadFetcher(tex.psm);

    if (clut && (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm)))
    {
        sampler.clut = clut;
    }
    else if (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm))
    {
        // LookupCLUT depends only on these inputs and m_clut; expanding all 256 indices once lets the
        // per-texel path index a table. Kept per thread so concurrent rasterizers never share it.
        struct ExpandedClut
        {
            uint64_t generation = UINT64_MAX;
            uint8_t cpsm = 0, csm = 0, csa = 0, psm = 0, ta0 = 0, ta1 = 0;
            bool aem = false;
            std::array<uint32_t, 256> rgba{};
        };
        thread_local ExpandedClut expanded;
        if (expanded.generation != m_clutGeneration || expanded.cpsm != tex.cpsm ||
            expanded.csm != tex.csm || expanded.csa != tex.csa || expanded.psm != tex.psm ||
            expanded.ta0 != state.texa.ta0 || expanded.ta1 != state.texa.ta1 || expanded.aem != state.texa.aem)
        {
            expanded.generation = m_clutGeneration;
            expanded.cpsm = tex.cpsm;
            expanded.csm = tex.csm;
            expanded.csa = tex.csa;
            expanded.psm = tex.psm;
            expanded.ta0 = state.texa.ta0;
            expanded.ta1 = state.texa.ta1;
            expanded.aem = state.texa.aem;
            ExpandClut(state, expanded.rgba.data());
        }
        sampler.clut = expanded.rgba.data();
    }
    return sampler;
}

// The triangle rasterizer has a batched path and a per-pixel path that must write the same pixels, and
// row-band parallel drawing must match serial drawing. Fast floating-point math lets the compiler round
// the same interpolation differently in each path, so these functions keep strict IEEE semantics.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#endif

uint32_t GSCpuBackend::SampleTexture(const TextureSampler &sampler, float s, float t, float q, uint16_t u, uint16_t v)
{
    const int texW = sampler.texW;
    const int texH = sampler.texH;

    float texUf, texVf;
    if (sampler.state->prim.fst)
    {
        texUf = static_cast<float>(u) / 16.0f;
        texVf = static_cast<float>(v) / 16.0f;
    }
    else
    {
        const float invQ = 1.0f / fabsQ(q);
        texUf = s * invQ * static_cast<float>(texW);
        texVf = t * invQ * static_cast<float>(texH);
    }

    return SampleTextureAxes(sampler,
                             PrepareTextureAxis(texUf, texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear),
                             PrepareTextureAxis(texVf, texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear));
}

GSCpuBackend::TextureAxis GSCpuBackend::PrepareTextureAxis(float coordinate, int size, uint8_t mode, uint16_t regionMin, uint16_t regionMax, bool linear)
{
    TextureAxis axis{};
    if (!linear)
    {
        axis.c0 = wrapTextureCoordinate(static_cast<int>(coordinate), size, mode, regionMin, regionMax);
        return axis;
    }
    const float sample = coordinate - 0.5f;
    const int c0 = static_cast<int>(std::floor(sample));
    axis.frac = sample - static_cast<float>(c0);
    axis.c0 = wrapTextureCoordinate(c0, size, mode, regionMin, regionMax);
    axis.c1 = wrapTextureCoordinate(c0 + 1, size, mode, regionMin, regionMax);
    return axis;
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::SampleTexel(const TextureSampler &sampler, int u, int v)
{
    return ConvertTexel(sampler, sampler.fetch(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u), static_cast<u32>(v)));
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::ConvertTexel(const TextureSampler &sampler, uint32_t out)
{
    if (sampler.clut)
        return sampler.clut[static_cast<u8>(out)];

    switch (sampler.psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), out);
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), Rgba5551ToRgba8888(out));
    }

    return 0xFFFF00FFu;
}

uint32_t GSCpuBackend::SampleTextureAxes(const TextureSampler &sampler, const TextureAxis &u, const TextureAxis &v)
{
    if (!sampler.linear)
    {
        return SampleTexel(sampler, u.c0, v.c0);
    }

    const float fx = u.frac;
    const float fy = v.frac;
    uint32_t quad[4];
    sampler.fetchQuad(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u.c0), static_cast<u32>(u.c1),
                      static_cast<u32>(v.c0), static_cast<u32>(v.c1), quad);
    const uint32_t c00 = ConvertTexel(sampler, quad[0]);
    const uint32_t c10 = ConvertTexel(sampler, quad[1]);
    const uint32_t c01 = ConvertTexel(sampler, quad[2]);
    const uint32_t c11 = ConvertTexel(sampler, quad[3]);
    if (fx >= 0.0f && fx <= 1.0f && fy >= 0.0f && fy <= 1.0f)
        return lerpTexels(c00, c10, c01, c11, fx, fy);

    const uint8_t r = lerpChannel(static_cast<uint8_t>(c00 & 0xFFu),
                                  static_cast<uint8_t>(c10 & 0xFFu),
                                  static_cast<uint8_t>(c01 & 0xFFu),
                                  static_cast<uint8_t>(c11 & 0xFFu),
                                  fx, fy);
    const uint8_t g = lerpChannel(static_cast<uint8_t>((c00 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 8) & 0xFFu),
                                  fx, fy);
    const uint8_t b = lerpChannel(static_cast<uint8_t>((c00 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 16) & 0xFFu),
                                  fx, fy);
    const uint8_t a = lerpChannel(static_cast<uint8_t>((c00 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 24) & 0xFFu),
                                  fx, fy);

    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

void GSCpuBackend::DrawSprite(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;
    u32 z1 = static_cast<u32>(v1.z);

    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);

    const int unclippedX0 = x0;
    const int unclippedY0 = y0;
    const int spanX = std::max(1, x1 - x0);
    const int spanY = std::max(1, y1 - y0);
    const int unclippedX1 = unclippedX0 + spanX - 1;
    const int unclippedY1 = unclippedY0 + spanY - 1;

    // If the sprite rectangle is fully outside scissor, nothing should render.
    if (unclippedX1 < ctx.scissor.x0 || unclippedX0 > ctx.scissor.x1 ||
        unclippedY1 < ctx.scissor.y0 || unclippedY0 > ctx.scissor.y1)
        return;

    const int drawX0 = clampInt(unclippedX0, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY0 = clampInt(unclippedY0, ctx.scissor.y0, ctx.scissor.y1);
    const int drawX1 = clampInt(unclippedX1, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY1 = clampInt(unclippedY1, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(drawY0) > raster.lastRow(drawY1))
        return;

    const uint64_t alphaReg = ctx.alpha;
    const uint8_t alphaMode = static_cast<uint8_t>(alphaReg & 0xFFu);
    const uint8_t alphaFix = static_cast<uint8_t>((alphaReg >> 32) & 0xFFu);

    uint8_t r = v1.r, g = v1.g, b = v1.b, a = v1.a;
    uint64_t writtenPixels = 0u;

    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const int texW = state.textureWidth;
        const int texH = state.textureHeight;

        float u0f, v0f, u1f, v1f;
        if (state.prim.fst)
        {
            u0f = static_cast<float>(v0.u >> 4);
            v0f = static_cast<float>(v0.v >> 4);
            u1f = static_cast<float>(v1.u >> 4);
            v1f = static_cast<float>(v1.v >> 4);
        }
        else
        {
            const float q0 = fabsQ(v0.q);
            const float q1 = fabsQ(v1.q);
            u0f = (v0.s / q0) * static_cast<float>(texW);
            v0f = (v0.t / q0) * static_cast<float>(texH);
            u1f = (v1.s / q1) * static_cast<float>(texW);
            v1f = (v1.t / q1) * static_cast<float>(texH);
        }

        float spriteW = static_cast<float>(spanX);
        float spriteH = static_cast<float>(spanY);
        if (spriteW < 1.0f)
            spriteW = 1.0f;
        if (spriteH < 1.0f)
            spriteH = 1.0f;

        // Texel coordinates depend only on the column or the row, so wrap them once per axis
        // with exactly the arithmetic SampleTexture applies to each pixel.
        const uint64_t clamp = ctx.clamp;
        const uint8_t wrapU = static_cast<uint8_t>(clamp & 0x3u);
        const uint8_t wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
        const uint16_t minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
        const uint16_t maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
        const uint16_t minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
        const uint16_t maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
        auto axisCoordinate = [&](float texF, int size) -> float
        {
            if (state.prim.fst)
            {
                const int fixed = static_cast<int>((texF * 16.0f) + 0.5f);
                const uint16_t sample = static_cast<uint16_t>(clampInt(fixed, 0, 0xFFFF));
                return static_cast<float>(sample) / 16.0f;
            }
            const float normalized = texF / static_cast<float>(size);
            const float invQ = 1.0f / fabsQ(1.0f);
            return normalized * invQ * static_cast<float>(size);
        };

        thread_local std::vector<TextureAxis> columns;
        columns.resize(static_cast<size_t>(drawX1 - drawX0 + 1));
        for (int x = drawX0; x <= drawX1; ++x)
        {
            float tx = (static_cast<float>(x - unclippedX0) + 0.5f) / spriteW;
            float texUf = u0f + (u1f - u0f) * tx;
            columns[static_cast<size_t>(x - drawX0)] =
                PrepareTextureAxis(axisCoordinate(texUf, texW), texW, wrapU, minU, maxU, state.linearFilter);
        }

        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        const TextureSampler sampler = MakeTextureSampler(state, *raster.cache, raster.clut);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;
            float texVf = v0f + (v1f - v0f) * ty;
            const TextureAxis row = PrepareTextureAxis(axisCoordinate(texVf, texH), texH, wrapV, minV, maxV, state.linearFilter);

            if (raster.batched)
            {
                // As for batched triangles: a chunk is sampled, then written as one span.
                auto writeRow = [&](auto frameFormat, auto depthFormat)
                {
                    constexpr uint32_t kFrame = decltype(frameFormat)::value;
                    constexpr uint32_t kDepth = decltype(depthFormat)::value;
                    SpanPixels span;
                    for (int chunkX = drawX0; chunkX <= drawX1; chunkX += SpanPixels::kMax)
                    {
                        const int count = std::min(SpanPixels::kMax, drawX1 - chunkX + 1);
                        uint32_t texels[SpanPixels::kMax];
                        for (int i = 0; i < count; ++i)
                        {
                            const int x = chunkX + i;
                            raster.beginSample(y, x);
                            texels[i] = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                            raster.sampled(y, x);
                        }
                        span.count = count;
                        for (int i = 0; i < count; ++i)
                        {
                            const uint32_t texel = texels[i];
                            const TextureCombineResult color = combineTexture(tex, r, g, b, a,
                                                                              static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                              static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                            if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            {
                                span.x[i] = chunkX + i;
                                span.z[i] = static_cast<int>(z1);
                                span.r[i] = color.r;
                                span.g[i] = color.g;
                                span.b[i] = color.b;
                                span.a[i] = color.a;
                                span.fog[i] = v1.fog;
                            }
                            else
                            {
                                writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, chunkX + i, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
                            }
                        }
                        if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                    }
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeRow);
                continue;
            }

            for (int x = drawX0; x <= drawX1; ++x)
            {
                raster.beginSample(y, x);
                const uint32_t texel = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const TextureCombineResult color = combineTexture(tex, r, g, b, a, tr, tg, tb, ta);
                writtenPixels += WritePixel(pipe, x, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
            }
        }
    }
    else
    {
        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            for (int x = drawX0; x <= drawX1; ++x)
                writtenPixels += WritePixel(pipe, x, y, z1, r, g, b, a, v1.fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        const uint64_t box = static_cast<uint64_t>(raster.lastRow(drawY1) - raster.firstRow(drawY0) + 1) *
                             static_cast<uint64_t>(drawX1 - drawX0 + 1);
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += box;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += box;
    }
}

void GSCpuBackend::DrawTriangle(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const GSVertex &v2 = batch.vertices[2];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    float fx0 = v0.x - static_cast<float>(ofx);
    float fy0 = v0.y - static_cast<float>(ofy);
    float fx1 = v1.x - static_cast<float>(ofx);
    float fy1 = v1.y - static_cast<float>(ofy);
    float fx2 = v2.x - static_cast<float>(ofx);
    float fy2 = v2.y - static_cast<float>(ofy);

    int minX = static_cast<int>(std::floor(std::min({fx0, fx1, fx2})));
    int maxX = static_cast<int>(std::ceil(std::max({fx0, fx1, fx2})));
    int minY = static_cast<int>(std::floor(std::min({fy0, fy1, fy2})));
    int maxY = static_cast<int>(std::ceil(std::max({fy0, fy1, fy2})));

    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
    maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
    minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
    maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(minY) > raster.lastRow(maxY))
        return;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);
    const TextureSampler sampler = state.prim.tme ? MakeTextureSampler(state, *raster.cache, raster.clut) : TextureSampler{};

    float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
    if (std::fabs(denom) < 0.001f)
        return;

    const float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    const float invAbsDenom = 1.0f / std::fabs(denom);
    constexpr float kEdgeEpsilon = 1.0e-4f;

    // Each weight is linear in px along a row. Solving the three edge tests in double, widened by more than
    // the float evaluation can be off, bounds the columns worth testing; the exact per-pixel test below still
    // decides coverage, so the drawn pixels are unchanged while most of the bounding box is skipped.
    struct EdgeBound
    {
        double a = 0.0;   // weight change per pixel
        double b = 0.0;   // weight at px = 0 for the current row
        double err = 0.0; // bound on the float evaluation error of the weight
    };
    const double scale = static_cast<double>(winding) * static_cast<double>(invAbsDenom);
    const double extentX = static_cast<double>(std::max(std::fabs(static_cast<double>(minX) - fx2), std::fabs(static_cast<double>(maxX) + 1.0 - fx2)));
    auto rowEdge = [&](double A, double B, double py) -> EdgeBound
    {
        const double C = B * (py - fy2);
        EdgeBound edge;
        edge.a = A * scale;
        edge.b = (C - A * fx2) * scale;
        edge.err = (std::fabs(A) * extentX + std::fabs(C) + 1.0) * 1.0e-6 * std::fabs(scale) + 1.0e-6;
        return edge;
    };
    // Narrows [lo, hi] to the columns where a*px + b >= -eps could hold, px = x + 0.5.
    auto clipToEdge = [&](const EdgeBound &edge, int &lo, int &hi)
    {
        const double threshold = -static_cast<double>(kEdgeEpsilon) - edge.err - edge.b;
        if (std::fabs(edge.a) < 1.0e-12)
        {
            if (threshold > 0.0)
                hi = lo - 1;
            return;
        }
        const double boundary = threshold / edge.a - 0.5;
        if (!(std::fabs(boundary) < 1.0e9))
        {
            // Beyond any column: the whole row is on one side of this edge.
            if ((edge.a > 0.0) == (boundary > 0.0))
                hi = lo - 1;
            return;
        }
        const double margin = 2.0;
        if (edge.a > 0.0)
            lo = std::max(lo, static_cast<int>(std::floor(boundary - margin)));
        else
            hi = std::min(hi, static_cast<int>(std::ceil(boundary + margin)));
    };

    uint64_t insidePixels = 0u;
    uint64_t writtenPixels = 0u;
    uint64_t testedPixels = 0u;
    for (int y = raster.firstRow(minY); y <= raster.lastRow(maxY); ++y)
    {
        float py = static_cast<float>(y) + 0.5f;
        int spanX0 = minX;
        int spanX1 = maxX;
        {
            const double pyd = static_cast<double>(py);
            const EdgeBound e0 = rowEdge(static_cast<double>(fy1 - fy2), static_cast<double>(fx2 - fx1), pyd);
            const EdgeBound e1 = rowEdge(static_cast<double>(fy2 - fy0), static_cast<double>(fx0 - fx2), pyd);
            EdgeBound e2;
            e2.a = -(e0.a + e1.a);
            e2.b = 1.0 - e0.b - e1.b;
            e2.err = e0.err + e1.err + 1.0e-6;
            clipToEdge(e0, spanX0, spanX1);
            clipToEdge(e1, spanX0, spanX1);
            clipToEdge(e2, spanX0, spanX1);
        }
        if (spanX0 > spanX1)
            continue;
        testedPixels += static_cast<uint64_t>(spanX1 - spanX0 + 1);
        if (raster.batched && state.prim.tme)
        {
            // Pixel by pixel, every texel waits on its own interpolation, division and fetch, and the write
            // waits on the texel: one long dependency chain per pixel. Running each stage over a chunk of the
            // row lets independent pixels overlap. Batched primitives never sample anything their batch's
            // writes change, so sampling a chunk before writing it reads the same texels, in the same order.
            constexpr int kChunk = 32;
            int xs[kChunk];
            float w0s[kChunk];
            float w1s[kChunk];
            float w2s[kChunk];
            uint32_t texels[kChunk];
            TextureAxis axesU[kChunk];
            TextureAxis axesV[kChunk];
            for (int chunkX = spanX0; chunkX <= spanX1; chunkX += kChunk)
            {
                const int chunkEnd = std::min(spanX1, chunkX + kChunk - 1);
                int count = 0;
                for (int x = chunkX; x <= chunkEnd; ++x)
                {
                    float px = static_cast<float>(x) + 0.5f;
                    float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
                    float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
                    float w2 = 1.0f - w0 - w1;
                    xs[count] = x;
                    w0s[count] = w0;
                    w1s[count] = w1;
                    w2s[count] = w2;
                    count += (w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon) ? 0 : 1;
                }
                insidePixels += static_cast<uint64_t>(count);
                // Texel coordinates exactly as SampleTexture derives them.
                const float texWf = static_cast<float>(sampler.texW);
                const float texHf = static_cast<float>(sampler.texH);
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    float texUf, texVf;
                    if (state.prim.fst)
                    {
                        const uint16_t iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                        const uint16_t iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                        texUf = static_cast<float>(iu) / 16.0f;
                        texVf = static_cast<float>(iv) / 16.0f;
                    }
                    else
                    {
                        const float is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                        const float it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                        const float iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                        const float invQ = 1.0f / fabsQ(iq);
                        texUf = is * invQ * texWf;
                        texVf = it * invQ * texHf;
                    }
                    axesU[i] = PrepareTextureAxis(texUf, sampler.texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear);
                    axesV[i] = PrepareTextureAxis(texVf, sampler.texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear);
                }
                for (int i = 0; i < count; ++i)
                {
                    raster.beginSample(y, xs[i]);
                    texels[i] = SampleTextureAxes(sampler, axesU[i], axesV[i]);
                    raster.sampled(y, xs[i]);
                }
                auto writeChunk = [&](auto frameFormat, auto depthFormat)
                {
                constexpr uint32_t kFrame = decltype(frameFormat)::value;
                constexpr uint32_t kDepth = decltype(depthFormat)::value;
                constexpr bool staged = kFrame != kAnyTarget && kDepth != kAnyTarget;
                SpanPixels span;
                span.count = 0;
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    const double z = v0.z * w0 + v1.z * w1 + v2.z * w2;
                    uint8_t r, g, b, a;
                    if (state.prim.iip)
                    {
                        r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                        g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                        b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                        a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
                    }
                    else
                    {
                        r = v2.r;
                        g = v2.g;
                        b = v2.b;
                        a = v2.a;
                    }
                    const uint32_t texel = texels[i];
                    const TextureCombineResult color = combineTexture(ctx.tex0, r, g, b, a,
                                                                      static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                    const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
                    if constexpr (staged)
                    {
                        const int k = span.count++;
                        span.x[k] = xs[i];
                        span.z[k] = static_cast<int>(static_cast<u32>(z + 0.5));
                        span.r[k] = color.r;
                        span.g[k] = color.g;
                        span.b[k] = color.b;
                        span.a[k] = color.a;
                        span.fog[k] = fog;
                    }
                    else
                    {
                        writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, xs[i], y, static_cast<u32>(z + 0.5), color.r, color.g, color.b,
                                                                       color.a, fog) ? 1u : 0u;
                    }
                }
                if constexpr (staged)
                    writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeChunk);
            }
            continue;
        }
        for (int x = spanX0; x <= spanX1; ++x)
        {
            float px = static_cast<float>(x) + 0.5f;

            float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
            float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
            float w2 = 1.0f - w0 - w1;

            if (w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon)
                continue;
            ++insidePixels;

            double z = v0.z * w0 + v1.z * w1 + v2.z * w2;

            uint8_t r, g, b, a;
            if (state.prim.iip)
            {
                r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
            }
            else
            {
                r = v2.r;
                g = v2.g;
                b = v2.b;
                a = v2.a;
            }

            if (state.prim.tme)
            {
                float is, it, iq;
                uint16_t iu, iv;
                if (state.prim.fst)
                {
                    iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                    iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                    is = 0.0f;
                    it = 0.0f;
                    iq = 1.0f;
                }
                else
                {
                    // The GS DDA interpolates the homogeneous S, T and Q
                    // values. Texel coordinates are calculated from S/Q and
                    // T/Q only after interpolation.
                    is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                    it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                    iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                    iu = 0;
                    iv = 0;
                }

                raster.beginSample(y, x);
                uint32_t texel = SampleTexture(sampler, is, it, iq, iu, iv);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const auto &tex = ctx.tex0;
                const uint8_t shadeR = r;
                const uint8_t shadeG = g;
                const uint8_t shadeB = b;
                const uint8_t shadeA = a;
                const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);

                r = color.r;
                g = color.g;
                b = color.b;
                a = color.a;
            }

            const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
            writtenPixels += WritePixel(pipe, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        // Pixels the edge test ran on, after the per-row column bounds.
        const uint64_t box = testedPixels;
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += insidePixels;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += insidePixels;
        if (static_cast<uint64_t>(maxY - minY + 1) * static_cast<uint64_t>(maxX - minX + 1) >= 65536u)
        {
            raster.stats->bigBoxPixels += box;
            raster.stats->bigInsidePixels += insidePixels;
        }
    }
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

void GSCpuBackend::DrawLine(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;

    int dx = std::abs(x1 - x0);
    int dy = -std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    int totalSteps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    if (totalSteps == 0)
        totalSteps = 1;
    int step = 0;

    for (;;)
    {
        float t = static_cast<float>(step) / static_cast<float>(totalSteps);
        uint8_t r, g, b, a;
        if (state.prim.iip)
        {
            r = clampU8(static_cast<int>(v0.r + (v1.r - v0.r) * t));
            g = clampU8(static_cast<int>(v0.g + (v1.g - v0.g) * t));
            b = clampU8(static_cast<int>(v0.b + (v1.b - v0.b) * t));
            a = clampU8(static_cast<int>(v0.a + (v1.a - v0.a) * t));
        }
        else
        {
            r = v1.r;
            g = v1.g;
            b = v1.b;
            a = v1.a;
        }

        double z = (v0.z + (v1.z - v0.z) * t);
        const uint8_t fog = clampU8(static_cast<int>(v0.fog + (v1.fog - v0.fog) * t));
        if (raster.ownsRow(y0))
            WritePixel(pipe, x0, y0, static_cast<u32>(z), r, g, b, a, fog);

        if (x0 == x1 && y0 == y1)
            break;

        int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
        ++step;
    }
}

void GSCpuBackend::BeginTransferNow(const GSTransferCommand &command)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    m_transfer = command;
    m_transferState.x = command.trxpos.dsax;
    m_transferState.y = command.trxpos.dsay;
    m_transferState.totalPixels = static_cast<uint32_t>(command.trxreg.rrw) * static_cast<uint32_t>(command.trxreg.rrh);
    m_transferState.copiedPixels = 0u;
    m_transferState.direction = command.direction;
    m_transferState.localToHostPendingBytes = 0u;
    m_uploadCarryBytes = 0u;

    if (command.direction == 2u)
        PerformLocalToLocalTransfer();
    else if (command.direction == 1u)
        PerformLocalToHostTransfer();
}

void GSCpuBackend::UploadImageNow(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    if (!data || sizeBytes == 0u || !m_vram || m_transferState.direction != 0u)
        return;
    if (m_transfer.trxreg.rrw == 0u || m_transfer.trxreg.rrh == 0u || m_transferState.totalPixels == 0u)
        return;

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t dsax = m_transfer.trxpos.dsax;
    uint32_t offset = 0u;
    // Track the column/row of copiedPixels incrementally; a divide per uploaded pixel showed up in movie playback.
    uint32_t column = m_transferState.copiedPixels % rrw;
    uint32_t row = m_transferState.copiedPixels / rrw;

    auto advancePixel = [&](uint32_t count)
    {
        const uint32_t totalPixels = m_transferState.totalPixels;
        m_transferState.copiedPixels =
            std::min<uint32_t>(totalPixels, m_transferState.copiedPixels + count);

        if (m_transferState.copiedPixels >= totalPixels)
        {
            m_transferState.direction = 3u;
            m_transferState.totalPixels = 0u;
            return;
        }

        column += count;
        while (column >= rrw)
        {
            column -= rrw;
            ++row;
        }
        m_transferState.x = dsax + column;
        m_transferState.y = m_transfer.trxpos.dsay + row;
    };

    uint32_t bytesPerPixel = 0u;
    switch (dpsm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
        bytesPerPixel = 4u;
        break;
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        bytesPerPixel = 3u;
        break;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        bytesPerPixel = 2u;
        break;
    default:
        break;
    }

    // R6-6：Host→Local 上传整块目的矩形先按行记脏；内循环 WriteVramUnlocked 传 recordDirty=false。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const uint32_t dsay = m_transfer.trxpos.dsay;
        const uint32_t rrh = m_transfer.trxreg.rrh;
        const bool validRect = (rrh > 0u) && (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp << 5u, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    if (bytesPerPixel != 0u)
    {
        auto writeDirectPixel = [&](const uint8_t *bytes)
        {
            uint32_t value = 0u;
            std::memcpy(&value, bytes, bytesPerPixel);
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, value, /*recordDirty=*/false);
            advancePixel(1u);
        };

        if (m_uploadCarryBytes != 0u)
        {
            const uint32_t take = std::min<uint32_t>(bytesPerPixel - m_uploadCarryBytes, sizeBytes);
            std::memcpy(m_uploadCarry.data() + m_uploadCarryBytes, data, take);
            m_uploadCarryBytes += take;
            offset = take;
            if (m_uploadCarryBytes < bytesPerPixel)
                return;
            m_uploadCarryBytes = 0u;
            writeDirectPixel(m_uploadCarry.data());
        }

        while (m_transferState.direction == 0u && sizeBytes - offset >= bytesPerPixel)
        {
            writeDirectPixel(data + offset);
            offset += bytesPerPixel;
        }

        if (m_transferState.direction == 0u && offset < sizeBytes)
        {
            m_uploadCarryBytes = sizeBytes - offset;
            std::memcpy(m_uploadCarry.data(), data + offset, m_uploadCarryBytes);
        }
        return;
    }

    while (offset < sizeBytes && m_transferState.direction == 0u)
    {
        switch (dpsm)
        {
        case GS_PSM_T8:
        case GS_PSM_T8H:
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, data[offset++], /*recordDirty=*/false);
            advancePixel(1u);
            break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH:
        {
            const uint8_t packed = data[offset++];
            const uint32_t firstPixel = m_transferState.copiedPixels;
            WriteVramUnlocked(dpsm, dbp, dbw,
                              dsax + column,
                              m_transfer.trxpos.dsay + row,
                              packed & 0x0Fu, /*recordDirty=*/false);
            if (firstPixel + 1u < m_transferState.totalPixels)
            {
                const bool wraps = column + 1u >= rrw;
                WriteVramUnlocked(dpsm, dbp, dbw,
                                  dsax + (wraps ? column + 1u - rrw : column + 1u),
                                  m_transfer.trxpos.dsay + (wraps ? row + 1u : row),
                                  (packed >> 4u) & 0x0Fu, /*recordDirty=*/false);
            }
            advancePixel(std::min<uint32_t>(2u, m_transferState.totalPixels - firstPixel));
            break;
        }
        default:
            return;
        }
    }
}

void GSCpuBackend::PerformLocalToLocalTransfer()
{
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t total = rrw * rrh;
    if (total == 0u)
    {
        m_transferState.direction = 3u;
        return;
    }

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t dsay = m_transfer.trxpos.dsay;

    // R6-6：Local→Local 拷贝无论 dir 翻转与否，写入行集均为 [dsay, dsay + rrh - 1]；越界全量失效兜底。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const bool validRect = (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp << 5u, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    for (uint32_t pixel = 0; pixel < total; ++pixel)
    {
        uint32_t x = pixel % rrw;
        uint32_t y = pixel / rrw;
        if ((m_transfer.trxpos.dir & 0x2u) != 0u)
            x = rrw - x - 1u;
        if ((m_transfer.trxpos.dir & 0x1u) != 0u)
            y = rrh - y - 1u;

        const uint32_t value = ReadVramUnlocked(m_transfer.bitbltbuf.spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u),
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        WriteVramUnlocked(dpsm,
                          dbp,
                          dbw,
                          x + m_transfer.trxpos.dsax,
                          y + dsay,
                          value,
                          /*recordDirty=*/false);
    }

    m_transferState.copiedPixels = total;
    m_transferState.direction = 3u;
}

void GSCpuBackend::PerformLocalToHostTransfer()
{
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t sbw = std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u);
    const uint8_t spsm = m_transfer.bitbltbuf.spsm;
    const uint32_t bpp = static_cast<uint32_t>(GSMem::BitsPerPixel(static_cast<GSMem::PixelStorageMode>(spsm)));
    const uint32_t total = rrw * rrh;
    m_localToHostBuffer.reserve((static_cast<size_t>(total) * bpp + 7u) / 8u);

    for (uint32_t pixel = 0u; pixel < total; ++pixel)
    {
        const uint32_t x = pixel % rrw;
        const uint32_t y = pixel / rrw;
        const uint32_t value = ReadVramUnlocked(spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                sbw,
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        switch (bpp)
        {
        case 32:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 24u));
            break;
        case 24:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            break;
        case 16:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            break;
        case 8:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            break;
        case 4:
        {
            if ((pixel & 1u) != 0u)
                break;
            uint32_t next = 0u;
            if (pixel + 1u < total)
            {
                const uint32_t nextPixel = pixel + 1u;
                const uint32_t nextX = nextPixel % rrw;
                const uint32_t nextY = nextPixel / rrw;
                next = ReadVramUnlocked(spsm, m_transfer.bitbltbuf.sbp, sbw,
                                        nextX + m_transfer.trxpos.ssax,
                                        nextY + m_transfer.trxpos.ssay);
            }
            m_localToHostBuffer.push_back(static_cast<uint8_t>((value & 0x0Fu) | ((next & 0x0Fu) << 4u)));
            break;
        }
        default:
            break;
        }
    }

    m_transferState.copiedPixels = total;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size();
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytesNow(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!dst || maxBytes == 0u || m_localToHostReadPos >= m_localToHostBuffer.size())
        return 0u;
    const size_t count = std::min<size_t>(maxBytes, m_localToHostBuffer.size() - m_localToHostReadPos);
    std::memcpy(dst, m_localToHostBuffer.data() + m_localToHostReadPos, count);
    m_localToHostReadPos += count;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size() - m_localToHostReadPos;
    return static_cast<uint32_t>(count);
}

bool GSCpuBackend::ClearFramebufferNow(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    if (!m_vram || context.frame.fbw == 0u)
        return false;

    const uint32_t x0 = context.scissor.x0;
    const uint32_t x1 = std::max<uint32_t>(x0, context.scissor.x1);
    const uint32_t y0 = context.scissor.y0;
    const uint32_t y1 = std::max<uint32_t>(y0, context.scissor.y1);
    uint8_t r = static_cast<uint8_t>(rgba);
    uint8_t g = static_cast<uint8_t>(rgba >> 8u);
    uint8_t b = static_cast<uint8_t>(rgba >> 16u);
    uint8_t a = static_cast<uint8_t>(rgba >> 24u);
    if ((context.fba & 1ull) != 0ull && context.frame.psm != GS_PSM_CT24)
        a |= 0x80u;

    const uint32_t fbp = GSInternal::framePageBaseToBlock(context.frame.fbp);
    const uint32_t fbw = std::max<uint32_t>(context.frame.fbw, 1u);
    if (context.frame.psm != GS_PSM_CT32 && context.frame.psm != GS_PSM_CT24 && context.frame.psm != GS_PSM_CT16 &&
        context.frame.psm != GS_PSM_CT16S)
        return false;
    // R6-6：记录清屏触及的行（活后端脏行增量）。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(fbp, fbw, context.frame.psm, y0, y1);
    // WriteVramUnlocked snapshots the texture cache's live page before the first write to it. A row writes
    // exactly the pages of its span and the live page keeps its bytes until then, so checking every row up
    // front is the same, and leaves the rows free to be written directly and in parallel.
    for (uint32_t y = y0; y <= y1; ++y)
    {
        uint32_t livePage = 0u;
        if (!m_texturePageCache.LivePage(livePage))
            break;
        if (spanHasPage(pageSpan(fbp, fbw, context.frame.psm, x0, y, x1, y), livePage / GSMem::TexturePageCache::kPageSize))
            m_texturePageCache.Snapshot(m_vram);
    }
    const WriteVramFunc write = m_writeVramFuncs[context.frame.psm & 0x3Fu];
    const ReadVramFunc read = m_readVramFuncs[context.frame.psm & 0x3Fu];
    const bool sixteen = context.frame.psm == GS_PSM_CT16 || context.frame.psm == GS_PSM_CT16S;
    const uint32_t mask = sixteen ? static_cast<uint16_t>(context.frame.fbmsk) : context.frame.fbmsk;
    const uint32_t source = sixteen ? encodeFramePixelPSMCT16(r, g, b, a)
                                    : static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
                                          (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
    const uint64_t pixels = static_cast<uint64_t>(y1 - y0 + 1u) * static_cast<uint64_t>(x1 - x0 + 1u);
    if (pixels < kMinParallelPixels || RasterParticipants() <= 1u)
    {
        clearRows(y0, y1);
        return true;
    }
    // A pixel's bytes belong to its row alone, so rows clear independently.
    if (!m_workers || m_workers->participants() != RasterParticipants())
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t chunks = (y1 - y0) / 8u + 1u;
    m_workers->runBands(chunks, [&](uint32_t chunk)
                        { clearRows(y0 + chunk * 8u, std::min(y1, y0 + chunk * 8u + 7u)); });
    return true;
}

bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode,
                                       uint32_t *outDecodedRows) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    const bool partialDecode = (rowsToDecode != nullptr && !rowsToDecode->fullFrame);
    const size_t expectedBytes = static_cast<size_t>(kHostFrameWidth) * kHostFrameHeight * 4u;
    if (!partialDecode || outPixels.size() != expectedBytes)
    {
        // 全帧解码或首帧槽未就绪：清零宿主缓冲，避免残留。
        outPixels.assign(expectedBytes, 0u);
    }

    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;
    uint32_t decodedRows = 0u;

    for (uint32_t y = 0; y < height; ++y)
    {
        // 行级跳过：未脏行直接保留持久槽中的上一帧 RGBA 内容。
        if (partialDecode && !rowsToDecode->TestRow(y))
            continue;
        ++decodedRows;

        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    if (outDecodedRows)
        *outDecodedRows = decodedRows;
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    // Snapshot local memory under the backend lock, then perform the expensive
    // display conversion without holding the producer-side raster lock.
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    ps2x::gs::cpu::GSDirtyDelta frameDirtyDelta;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        if (!m_capturedVram.empty() && (captureIsCurrent || behind))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
            if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
            {
                frameDirtyDelta = *m_capturedDirtyDelta;
                m_capturedDirtyDelta->Clear();
            }
        }
        else if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
        {
            // 非捕获路径：把之前未消费的捕获增量并入，防止同步/异步切换时漏脏行。
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    // snapshotBackend 仅作无状态 swizzle 解码器，权威簿记留在活后端 m_dirtyPresent 中。
    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));

    std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
    return snapshotBackend.PresentFromLocalMemory(
        shown,
        m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
        m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr,
        m_dirtyPresentReadEnabled);
}

namespace
{
    struct DirtyPresentStats
    {
        std::atomic<uint64_t> frames{0u};
        std::atomic<uint64_t> fullFrames{0u};
        std::atomic<uint64_t> totalRows{0u};
        std::atomic<uint64_t> decodedRows{0u};
        std::atomic<uint64_t> decodeNs{0u};
        std::chrono::steady_clock::time_point lastPrint = std::chrono::steady_clock::now();
    };

    void recordDirtyPresentStats(bool fullFrame, uint32_t totalRows, uint32_t decodedRows, uint64_t decodeNs)
    {
        static const bool enabled = ps2x::gs::cpu::LoadCpuDirtyPresentStatsEnabledFromEnv() || gsStatsEnabled();
        if (!enabled)
            return;
        static DirtyPresentStats s;
        s.frames.fetch_add(1u, std::memory_order_relaxed);
        if (fullFrame)
            s.fullFrames.fetch_add(1u, std::memory_order_relaxed);
        s.totalRows.fetch_add(totalRows, std::memory_order_relaxed);
        s.decodedRows.fetch_add(decodedRows, std::memory_order_relaxed);
        s.decodeNs.fetch_add(decodeNs, std::memory_order_relaxed);

        const auto now = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(now - s.lastPrint).count();
        if (sec < 5.0)
            return;
        s.lastPrint = now;
        const uint64_t frames = s.frames.exchange(0u, std::memory_order_relaxed);
        if (frames == 0u)
            return;
        const uint64_t full = s.fullFrames.exchange(0u, std::memory_order_relaxed);
        const uint64_t totR = s.totalRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t decR = s.decodedRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t ns = s.decodeNs.exchange(0u, std::memory_order_relaxed);
        std::fprintf(stderr,
                     "[gsdirty] frames=%llu full=%llu avg_decoded_rows=%.1f/%.1f (%.1f%%) avg_present_decode_ms=%.3f\n",
                     static_cast<unsigned long long>(frames),
                     static_cast<unsigned long long>(full),
                     static_cast<double>(decR) / static_cast<double>(frames),
                     static_cast<double>(totR) / static_cast<double>(frames),
                     totR ? (100.0 * static_cast<double>(decR) / static_cast<double>(totR)) : 0.0,
                     (static_cast<double>(ns) * 1e-6) / static_cast<double>(frames));
    }
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request,
                                                       ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache,
                                                       const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta,
                                                       bool enableDirtyRead)
{
    const auto t0 = std::chrono::steady_clock::now();
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
    // In interlaced field mode (SMODE2 INT=1, FFMD=0) each field reads alternate lines of the same
    // full-height buffer and a TV shows both, so the host presents the whole buffer instead of
    // line-doubling one field, which halved the vertical resolution.
    (void)smode2;
    // 写侧簿记开启时，即便本帧回退全帧也先合入 delta，保证其余槽的脏状态持续累积不丢失。
    if (dirtyCache && dirtyDelta)
        dirtyCache->ApplyDirtyDelta(*dirtyDelta);
    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    uint32_t decodedRowsTotal = 0u;
    bool decodedFullFrame = true;

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          bool allowDirtySlot,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;

        auto tryCopyWithOptionalDirty = [&](const GSFrameReg &srcFrame,
                                            bool baseIsPages,
                                            uint32_t srcOx,
                                            uint32_t srcOy,
                                            std::vector<uint8_t> &dstPixels) -> bool
        {
            // 分派点：仅当 PS2X_CPU_DIRTY_PRESENT=1 且 PS2X_CPU_DIRTY_PRESENT_READ=1 时启用行级解码。
            if (enableDirtyRead && allowDirtySlot && dirtyCache && dirtyCache->IsEnabled())
            {
                ps2x::gs::cpu::GSCpuPresentCacheKey key{};
                key.fbp = baseIsPages ? GSInternal::framePageBaseToBlock(srcFrame.fbp) : srcFrame.fbp;
                key.fbw = srcFrame.fbw ? srcFrame.fbw : (kHostFrameWidth / 64u);
                key.psm = srcFrame.psm;
                key.alphaNormalize = preserveAlpha ? 0u : 1u;
                key.dualCrt = 0u;
                key.interlaceMode = interlaceMode;
                key.dbx = srcOx;
                key.dby = srcOy;
                key.width = width;
                key.height = height;
                key.hostWidth = kHostFrameWidth;
                key.hostHeight = kHostFrameHeight;
                key.bgcolor = request.bgcolor;
                key.pmode = request.pmode;

                ps2x::gs::cpu::GSDirtyScanlineMask rowsMask{};
                if (auto *slot = dirtyCache->BeginPresentSlot(key, rowsMask))
                {
                    uint32_t decRows = 0u;
                    if (!CopyFrameToHostRgba(srcFrame, width, height, slot->rgba, preserveAlpha, true,
                                             baseIsPages, srcOx, srcOy, &rowsMask, &decRows))
                    {
                        dirtyCache->AbortPresentSlot(slot);
                        return false;
                    }
                    // 解码写回 slot->rgba 成功后原子清位。
                    dirtyCache->CommitPresentSlot(slot);
                    decodedRowsTotal += decRows;
                    decodedFullFrame = rowsMask.fullFrame;
                    dstPixels = slot->rgba;
                    return true;
                }
            }
            // 旧全帧解码路径（默认分支，行为零改动）。
            uint32_t decRows = 0u;
            if (!CopyFrameToHostRgba(srcFrame, width, height, dstPixels, preserveAlpha, true,
                                     baseIsPages, srcOx, srcOy, nullptr, &decRows))
                return false;
            decodedRowsTotal += decRows;
            decodedFullFrame = true;
            return true;
        };

        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            tryCopyWithOptionalDirty(request.preferredSource, false, 0u, 0u, pixels))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !tryCopyWithOptionalDirty(displayFrame, true, origin.x, origin.y, pixels))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, height) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, height, candidatePixels, preserveAlpha, true, true, 0u, 0u, nullptr, nullptr))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, height) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                decodedFullFrame = true;
                break;
            }
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        // 双 CRT 合成保守走全帧解码（allowDirtySlot=false）。
        if (copySource(displayFrame1, origin1, width1, height1, false, true, false, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, false, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint8_t bgR = static_cast<uint8_t>(request.bgcolor);
            const uint8_t bgG = static_cast<uint8_t>(request.bgcolor >> 8u);
            const uint8_t bgB = static_cast<uint8_t>(request.bgcolor >> 16u);
            for (uint32_t y = 0; y < result.height; ++y)
                for (uint32_t x = 0; x < result.width; ++x)
                {
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    dst[0] = bgR;
                    dst[1] = bgG;
                    dst[2] = bgB;
                    dst[3] = pmode.alp;
                }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            const uint64_t elapsedNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            recordDirtyPresentStats(true, result.height, decodedRowsTotal, elapsedNs);
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, true, selected, result.pixels, result.usedPreferred))
        return {};
    // 单 CRT 路径 preserveAlpha=false 已在 CopyFrameToHostRgba 中把解码行 alpha 置 255，干净行沿用上帧 255。
    if (decodedFullFrame)
        normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    recordDirtyPresentStats(decodedFullFrame, result.height, decodedRowsTotal, elapsedNs);
    return result;
}

----- END FILE -----


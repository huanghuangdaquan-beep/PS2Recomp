// === 补丁落点：ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp ===
// [落点 1：文件顶部 include 区追加]
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"
#include "runtime/gs/gs_capture_hook.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

// [落点 2：Audio 输出重采样复用状态与统计（文件内匿名命名空间）]
namespace
{
    struct AudioSwrBridgeState
    {
        // 复用缓冲区，避免音频回调热路径每块堆分配
        std::vector<int16_t> swrScratch;
        std::vector<int16_t> refScratch;
        std::atomic<uint64_t> swrCalls{0};
        std::atomic<uint64_t> fallbackCalls{0};
        std::atomic<uint64_t> abChecks{0};
        std::atomic<uint64_t> abMismatchFallbacks{0};
    };

    AudioSwrBridgeState &getAudioSwrBridgeState()
    {
        static AudioSwrBridgeState s_state;
        return s_state;
    }

    // 在已解码、已混音的交织 S16 PCM 上执行可选 libswresample 重采样。
    // 严格约束：
    //   1. 绝不触碰 VAG/ADPCM 解码、循环点、ADSR、4 点高斯变调插值、混响；
    //   2. 默认 PS2X_AUDIO_SWR_RESAMPLE=0 时完全走手写线性重采样，行为零变更；
    //   3. 开启 PS2X_AUDIO_SWR_AB_VERIFY=1 时对比手写参考，超差立即回退手写结果；
    //   4. 若全局录像处于激活状态，顺带将最终输出 PCM 喂给录像音频轨（非阻塞）。
    void remapMixedS16PcmForHostOutput(
        const std::vector<int16_t> &mixedSrcPcm,
        uint32_t srcRate,
        uint32_t srcChannels,
        uint32_t dstRate,
        uint32_t dstChannels,
        std::vector<int16_t> &outHostPcm)
    {
        if (mixedSrcPcm.empty() || srcRate == 0 || dstRate == 0 || srcChannels == 0 || dstChannels == 0)
        {
            outHostPcm.clear();
            return;
        }

        // 采样率与声道数完全一致时直接透传，零额外开销
        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            outHostPcm = mixedSrcPcm;
            if (dstChannels > 0)
            {
                ps2x::GsCaptureHook::globalInstance().onAudioMixedS16(
                    outHostPcm.data(), outHostPcm.size() / dstChannels, dstRate, dstChannels);
            }
            return;
        }

        auto &state = getAudioSwrBridgeState();
        const auto &cfg = ps2x::getFfmpegRuntimeConfig();

        bool usedSwr = false;
        if (cfg.audioSwrResample && ps2x::isFfmpegRuntimeAvailable())
        {
            state.swrScratch.clear();
            if (ps2x::Ps2AudioResampler::resampleS16(
                    mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, state.swrScratch) &&
                !state.swrScratch.empty())
            {
                state.swrCalls.fetch_add(1, std::memory_order_relaxed);

                if (cfg.audioSwrAbVerify)
                {
                    // A/B 误差对照：与手写线性参考比对，防止声道交织错误或静音异常
                    state.refScratch.clear();
                    ps2x::Ps2AudioResampler::resampleS16LinearReference(
                        mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, state.refScratch);
                    const ps2x::AudioResampleAbMetrics ab =
                        ps2x::Ps2AudioResampler::verifyAb(state.refScratch, state.swrScratch);
                    state.abChecks.fetch_add(1, std::memory_order_relaxed);

                    if (!ab.passed)
                    {
                        // 超差立即回退手写参考结果，保证听感零爆音
                        const uint64_t mismatches =
                            state.abMismatchFallbacks.fetch_add(1, std::memory_order_relaxed) + 1;
                        if (mismatches <= 8 || (mismatches % 128) == 0)
                        {
                            std::cerr << "[Audio-SWR][A/B] 误差超限回退手写参考: rmsDiff="
                                      << ab.rmsDiff << " maxAbsDiff=" << ab.maxAbsDiff
                                      << " count=" << mismatches << std::endl;
                        }
                        outHostPcm = state.refScratch;
                        usedSwr = false;
                    }
                    else
                    {
                        outHostPcm = state.swrScratch;
                        usedSwr = true;
                    }
                }
                else
                {
                    outHostPcm = state.swrScratch;
                    usedSwr = true;
                }
            }
            else
            {
                // libswresample 失败，记录并回退手写
                state.fallbackCalls.fetch_add(1, std::memory_order_relaxed);
            }
        }

        if (!usedSwr && outHostPcm.empty())
        {
            // 默认路径与失败回退路径：手写线性重采样
            ps2x::Ps2AudioResampler::resampleS16LinearReference(
                mixedSrcPcm, srcRate, srcChannels, dstRate, dstChannels, outHostPcm);
        }

        // 若录像开启，将最终宿主格式 S16 PCM 送往录像音频轨
        if (!outHostPcm.empty() && dstChannels > 0)
        {
            ps2x::GsCaptureHook::globalInstance().onAudioMixedS16(
                outHostPcm.data(), outHostPcm.size() / dstChannels, dstRate, dstChannels);
        }
    }
}
// [落点 3：在现有 Audio.cpp 送往 raylib UpdateAudioStream 前的混音输出函数内调用]
//   // mixedPcm 为手写 VAG/SPU2 混音产出（保留循环点/ADPCM/插值/变调/混响）
//   remapMixedS16PcmForHostOutput(mixedPcm, srcSampleRate, srcChannels,
//                                 hostSampleRate, hostChannels, hostOutPcm);
//   // 随后按原有逻辑将 hostOutPcm 写入宿主音频流。
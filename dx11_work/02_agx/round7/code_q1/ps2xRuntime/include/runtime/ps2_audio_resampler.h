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
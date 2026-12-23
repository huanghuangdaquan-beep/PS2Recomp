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
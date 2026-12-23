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
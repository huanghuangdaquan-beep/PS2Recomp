#include "runtime/gs/gs_capture_hook.h"

#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_ffmpeg_runtime_probe.h"

#include <iostream>

namespace ps2x
{
    GsCaptureHook::~GsCaptureHook()
    {
        onBackendShutdown();
    }

    GsCaptureHook &GsCaptureHook::globalInstance()
    {
        static GsCaptureHook s_instance;
        return s_instance;
    }

    void GsCaptureHook::onBackendInitialize()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::onBackendReset()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
        // Reset 后允许下一次有效 Present 按配置重新开启录像
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::onBackendShutdown()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
    }

    void GsCaptureHook::onBackendDeviceLost()
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        stopRecorderLocked();
        // 设备丢失后后续帧可能切回 CPU 后端继续 Present，允许 CPU 后端平滑续录新分段
        m_startAttemptFailed = false;
    }

    void GsCaptureHook::requestScreenshot() noexcept
    {
        m_screenshotRequested.store(true, std::memory_order_release);
    }

    void GsCaptureHook::ensureRecorderStartedLocked(int width, int height, int fps)
    {
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return;

        // 无 FFmpeg 编译或运行期缺 DLL 时静默跳过，不报错、不崩溃
        if (!isFfmpegRuntimeAvailable())
            return;

        if (m_startAttemptFailed)
            return;

        // 若正在录像但呈现分辨率发生变化，安全停录冲刷旧文件并按新分辨率重开，避免编码器尺寸失配
        if (m_recorder.isRecording())
        {
            if (m_activeWidth == width && m_activeHeight == height)
                return;
            stopRecorderLocked();
        }

        const int clampedFps = (fps > 0 && fps <= 120) ? fps : 60;
        const bool ok = m_recorder.startFromEnvIfEnabled(
            width, height, clampedFps, m_audioSampleRate, m_audioChannels);
        if (ok)
        {
            m_activeWidth = width;
            m_activeHeight = height;
            m_activeFps = clampedFps;
        }
        else
        {
            // 避免每帧重复尝试初始化失败的编码器，直到下次 Initialize/Reset
            m_startAttemptFailed = true;
        }
    }

    void GsCaptureHook::stopRecorderLocked()
    {
        if (m_recorder.isRecording())
        {
            m_recorder.stop();
        }
        m_activeWidth = 0;
        m_activeHeight = 0;
    }

    void GsCaptureHook::onFramePresented(const uint8_t *rgba, int width, int height, int strideBytes, int fps)
    {
        if (rgba == nullptr || width <= 0 || height <= 0)
            return;

        const int effectiveStride = (strideBytes > 0) ? strideBytes : (width * 4);

        // 1. 单帧截图钩子：原子消费请求标志（即使无 FFmpeg 也可回退 24-bit BMP）
        if (m_screenshotRequested.exchange(false, std::memory_order_acq_rel))
        {
            std::string savedPath;
            if (saveScreenshotNow(rgba, width, height, effectiveStride, &savedPath))
            {
                std::cerr << "[Capture] 截图已保存: " << savedPath << std::endl;
            }
        }

        // 2. 录像快速路径：未开启配置时零锁直接返回
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.recordEnabled)
            return;

        {
            std::lock_guard<std::mutex> lock(m_lifecycleMutex);
            ensureRecorderStartedLocked(width, height, fps);
        }

        // 3. 非阻塞提交：Ps2Recorder 内部使用 3 槽队列，满队列直接丢帧，绝不阻塞 Present
        if (m_recorder.isRecording())
        {
            m_recorder.submitVideoFrameRgba(rgba, width, height, effectiveStride);
        }
    }

    void GsCaptureHook::onAudioMixedS16(const int16_t *pcm, size_t frameCount,
                                        uint32_t sampleRate, uint32_t channels)
    {
        if (pcm == nullptr || frameCount == 0 || sampleRate == 0 || channels == 0)
            return;

        // 记录最新音频格式供录像启动时使用
        if (m_audioSampleRate == 0 || m_audioChannels == 0)
        {
            std::lock_guard<std::mutex> lock(m_lifecycleMutex);
            if (m_audioSampleRate == 0)
                m_audioSampleRate = sampleRate;
            if (m_audioChannels == 0)
                m_audioChannels = channels;
        }

        // 仅在录像激活且音频参数一致时投递
        if (m_recorder.isRecording() &&
            sampleRate == m_audioSampleRate &&
            channels == m_audioChannels)
        {
            m_recorder.submitAudioPcmS16(pcm, frameCount);
        }
    }

    bool GsCaptureHook::saveScreenshotNow(const uint8_t *rgba, int width, int height, int strideBytes,
                                          std::string *outSavedPath)
    {
        if (rgba == nullptr || width <= 0 || height <= 0)
            return false;

        const auto &cfg = getFfmpegRuntimeConfig();
        // 有 FFmpeg 时优先 .png，无 FFmpeg 或缺 DLL 时直接用 .bmp 匹配无依赖回退实现
        const std::string ext = isFfmpegRuntimeAvailable() ? ".png" : ".bmp";
        const std::string path = Ps2Recorder::makeTimestampedPath(cfg.screenshotDir, ext);
        const bool ok = Ps2Recorder::saveScreenshotRgba(
            path, rgba, width, height, (strideBytes > 0) ? strideBytes : (width * 4));
        if (ok && outSavedPath != nullptr)
            *outSavedPath = path;
        return ok;
    }

    RecorderStats GsCaptureHook::recorderStats() const
    {
        return m_recorder.stats();
    }
}
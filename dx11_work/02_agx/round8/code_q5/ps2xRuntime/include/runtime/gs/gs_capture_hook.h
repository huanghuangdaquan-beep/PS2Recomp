#pragma once

#include "runtime/ps2_recorder.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace ps2x
{
    // 统一管理 DX11 / GLHW / CPU 三条 GS 后端 Present 路径的录像提交与单帧截图钩子。
    // 关键约束：
    //   1. 不持有任何 GS 后端互斥锁（如 GSDx11Backend::mtx_）执行编码/磁盘 I/O 或 thread::join；
    //   2. 录像在后台线程运行，满 3 槽队列丢帧，绝不阻塞 Present；
    //   3. 无 FFmpeg 或缺 DLL 时不启动录像、不报错；截图自动回退无依赖 24-bit BMP；
    //   4. 任何设备丢失/Reset 均能安全冲刷容器尾（moov/Cue）落盘。
    class GsCaptureHook
    {
    public:
        GsCaptureHook() = default;
        ~GsCaptureHook();

        GsCaptureHook(const GsCaptureHook &) = delete;
        GsCaptureHook &operator=(const GsCaptureHook &) = delete;

        // 进程级共享实例，便于 Audio.cpp 将已混音 PCM 投递到当前活跃录像轨，
        // 也支持外部前端（如 raylib 热键）调用 requestScreenshot()。
        static GsCaptureHook &globalInstance();

        // 后端 Initialize 时调用：重置失败抑制标志，等待首个有效分辨率的 Present 延迟启动录像。
        void onBackendInitialize();

        // 后端 Reset 时调用：若当前正在录像则安全冲刷停止，下帧按需重新启动。
        void onBackendReset();

        // 后端 Shutdown / 析构时调用：确保后台编码线程 join 且 MP4/MKV 容器尾完整落盘。
        void onBackendShutdown();

        // 设备丢失（OnDeviceLost）解锁后调用：安全停录，绝不在持有后端 mtx_ 时调用！
        void onBackendDeviceLost();

        // 请求在下一帧 Present 时抓拍一张截图到 PS2X_SCREENSHOT_DIR（时间戳命名）。
        void requestScreenshot() noexcept;

        // Present 完成点钩子（建议在释放后端 mtx_ 后，直接传入已有 PresentationFrame 的 RGBA 缓冲，零额外整帧拷贝）：
        //   rgba        - 指向 RGBA8 像素起始地址
        //   width/height- 帧宽高（像素）
        //   strideBytes - 行字节跨度（<=0 时按 width * 4 处理）
        //   fps         - 目标帧率（默认 60）
        void onFramePresented(const uint8_t *rgba, int width, int height, int strideBytes, int fps = 60);

        // 可选音频轨钩子（由 Audio.cpp 混音输出点调用）：仅当录像激活且采样参数匹配时投递。
        void onAudioMixedS16(const int16_t *pcm, size_t frameCount,
                             uint32_t sampleRate, uint32_t channels);

        // 立即使用指定路径保存截图（优先 PNG，无 FFmpeg 自动回退 24-bit BMP）。
        bool saveScreenshotNow(const uint8_t *rgba, int width, int height, int strideBytes,
                               std::string *outSavedPath = nullptr);

        RecorderStats recorderStats() const;

    private:
        void ensureRecorderStartedLocked(int width, int height, int fps);
        void stopRecorderLocked();

        mutable std::mutex m_lifecycleMutex;
        Ps2Recorder m_recorder;
        int m_activeWidth = 0;
        int m_activeHeight = 0;
        int m_activeFps = 60;
        uint32_t m_audioSampleRate = 0;
        uint32_t m_audioChannels = 0;
        bool m_startAttemptFailed = false;
        std::atomic<bool> m_screenshotRequested{false};
    };
}
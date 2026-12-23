// ============================================================================
// 补丁 3A：DX11 后端
// 落点文件：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.h & gs_dx11_backend.cpp
// ============================================================================

// [gs_dx11_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_dx11_backend.h GSDx11Backend 类私有成员追加]
// 不单独持有一份 Ps2Recorder，通过指针绑定进程共享 GsCaptureHook（便于与 Audio.cpp 同步音频轨），
// 同时保留单后端覆盖能力（单元测试可注入独立 hook）。
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureStopPendingOnDeviceLost_ = false;

// [gs_dx11_backend.cpp 析构函数]
GSDx11Backend::~GSDx11Backend()
{
    // 先释放/停止录像线程（不持 mtx_），避免与 Present 或后台线程死锁
    if (captureHook_ != nullptr)
    {
        captureHook_->onBackendShutdown();
    }
    Shutdown();
}

// [gs_dx11_backend.cpp Initialize(uint8_t *vram, uint32_t vramSize)]
// 在原 Initialize 持 mtx_ 完成设备与资源初始化、离开锁作用域后追加：
if (captureHook_ != nullptr)
{
    captureHook_->onBackendInitialize();
}

// [gs_dx11_backend.cpp Reset()]
// 在原 Reset 持 mtx_ 完成状态重置、离开锁作用域后追加：
if (captureHook_ != nullptr)
{
    captureHook_->onBackendReset();
}

// [gs_dx11_backend.cpp OnDeviceLostLocked() 末尾]
// 严禁在持有 mtx_ 时调用 stop()/join()！仅置位标记，在解锁边界统一冲刷停录。
captureStopPendingOnDeviceLost_ = true;

// [gs_dx11_backend.cpp Present(const GSPresentationRequest &request) 出口处]
// 说明：在原 Present 逻辑（无论是同步 PullGpu 还是异步 dual-slot harvest）组装完成
// PresentationFrame frame 后，先释放 mtx_，再直接复用 frame.rgba / frame.pixels 缓冲提交：
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame{};
    bool needNotifyDeviceLost = false;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        // ... 执行原有 DX11 Present 逻辑（同步/异步 readback、回退 cpuFallback_.Present）生成 frame ...
        frame = PresentLocked(request);
        if (captureStopPendingOnDeviceLost_)
        {
            needNotifyDeviceLost = true;
            captureStopPendingOnDeviceLost_ = false;
        }
    }

    // 锁外处理设备丢失停录与非阻塞录像/截图提交，不阻塞渲染锁
    if (captureHook_ != nullptr)
    {
        if (needNotifyDeviceLost)
        {
            captureHook_->onBackendDeviceLost();
        }
        if (!frame.pixels.empty() && frame.width > 0 && frame.height > 0)
        {
            const int strideBytes = (frame.strideBytes > 0)
                                        ? static_cast<int>(frame.strideBytes)
                                        : static_cast<int>(frame.width * 4u);
            captureHook_->onFramePresented(
                frame.pixels.data(),
                static_cast<int>(frame.width),
                static_cast<int>(frame.height),
                strideBytes,
                60);
        }
    }
    return frame;
}

// ============================================================================
// 补丁 3B：OpenGL HW 后端
// 落点文件：ps2xRuntime/src/lib/gs/glhw/gs_glhw_backend.h & gs_glhw_backend.cpp
// ============================================================================

// [gs_glhw_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_glhw_backend.h GSGlHwBackend 类私有成员追加]
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureStopPendingOnDeviceLost_ = false;

// [gs_glhw_backend.cpp 析构 / Initialize / Reset / OnDeviceLostLocked / Present]
// 1. 析构函数首行：if (captureHook_ != nullptr) captureHook_->onBackendShutdown();
// 2. Initialize 锁外末尾：if (captureHook_ != nullptr) captureHook_->onBackendInitialize();
// 3. Reset 锁外末尾：if (captureHook_ != nullptr) captureHook_->onBackendReset();
// 4. OnDeviceLostLocked 末尾（含 MakeCurrent 失败路由）：captureStopPendingOnDeviceLost_ = true;
// 5. Present 完整包装（复用 PBO TryHarvestPresentReadback 或 blocking fallback 产出的 frame.pixels）：
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame{};
    bool needNotifyDeviceLost = false;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        frame = PresentLocked(request);
        if (captureStopPendingOnDeviceLost_)
        {
            needNotifyDeviceLost = true;
            captureStopPendingOnDeviceLost_ = false;
        }
    }

    if (captureHook_ != nullptr)
    {
        if (needNotifyDeviceLost)
        {
            captureHook_->onBackendDeviceLost();
        }
        if (!frame.pixels.empty() && frame.width > 0 && frame.height > 0)
        {
            const int strideBytes = (frame.strideBytes > 0)
                                        ? static_cast<int>(frame.strideBytes)
                                        : static_cast<int>(frame.width * 4u);
            captureHook_->onFramePresented(
                frame.pixels.data(),
                static_cast<int>(frame.width),
                static_cast<int>(frame.height),
                strideBytes,
                60);
        }
    }
    return frame;
}

// ============================================================================
// 补丁 3C：CPU 后端（当 PS2X_GS_BACKEND=cpu 作为主后端运行时生效；作为 DX11/GLHW 内部 fallback 时禁用防重复提交）
// 落点文件：ps2xRuntime/src/lib/gs/cpu/gs_cpu_backend.h & gs_cpu_backend.cpp
// ============================================================================

// [gs_cpu_backend.h 顶部 include 追加]
#include "runtime/gs/gs_capture_hook.h"

// [gs_cpu_backend.h GSCpuBackend 类公有方法与私有成员追加]
// 当 GSCpuBackend 作为 DX11/GLHW 的内嵌 cpuFallback_ 成员时，由外层后端调用 setCaptureHookEnabled(false)，
// 防止同一帧在 fallback 路径中被重复提交两次。
void SetCaptureHookEnabled(bool enabled) noexcept { captureHookEnabled_ = enabled; }

// 私有成员：
ps2x::GsCaptureHook *captureHook_ = &ps2x::GsCaptureHook::globalInstance();
bool captureHookEnabled_ = true;

// [gs_cpu_backend.cpp 析构 / Initialize / Reset / Present]
// 1. 析构函数：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendShutdown();
// 2. Initialize 锁外末尾：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendInitialize();
// 3. Reset 锁外末尾：if (captureHookEnabled_ && captureHook_ != nullptr) captureHook_->onBackendReset();
// 4. Present 返回前（复用 CPU 后端已组装好的 PresentationFrame 缓冲，零额外整帧拷贝）：
PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    PresentationFrame frame = PresentInternal(request);
    if (captureHookEnabled_ && captureHook_ != nullptr &&
        !frame.pixels.empty() && frame.width > 0 && frame.height > 0)
    {
        const int strideBytes = (frame.strideBytes > 0)
                                    ? static_cast<int>(frame.strideBytes)
                                    : static_cast<int>(frame.width * 4u);
        captureHook_->onFramePresented(
            frame.pixels.data(),
            static_cast<int>(frame.width),
            static_cast<int>(frame.height),
            strideBytes,
            60);
    }
    return frame;
}
// 同时在 GSDx11Backend 构造函数与 GSGlHwBackend 构造函数中加一行：
//     cpuFallback_.SetCaptureHookEnabled(false);
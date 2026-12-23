// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSCpuBackend::Present 完整函数体：
PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;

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
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));

    PresentationFrame result{};
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        result = snapshotBackend.PresentFromLocalMemory(
            shown,
            m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
            m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr,
            m_dirtyPresentReadEnabled);
    } // 释放 m_presentCacheMutex 后再触发录像/截图

    // 仅当 CPU 后端为顶层后端时提交（被 DX11/GLHW 委托时由外层提交）
    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
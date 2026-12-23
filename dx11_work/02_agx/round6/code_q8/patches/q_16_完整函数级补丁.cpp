GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device),
      lock_(device.contextMtx_)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
    // 旧路径(enableHiddenRcReuse_==false)或调用线程原有其他上下文(如 raylib 主线程)时，退出必恢复；
    // 开启 PS2X_GL_HIDDEN_RC=1 且调用线程原本无上下文(后台 GS/Vif1 线程)时，保留绑定以消除抖动
    shouldRestore_ = changed_ && (!device_->enableHiddenRcReuse_ || prevRc_ != nullptr);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && shouldRestore_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, true);
    }
    // lock_ 在 RestoreCurrentInternal 之后释放，确保上下文恢复完成后才解锁
}

void GSGlDevice::ReleaseCurrentOnThisThread() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_ && hglrc_ != nullptr && wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
    {
        wglMakeCurrent(nullptr, nullptr);
        boundThreadId_ = std::thread::id{};
    }
#endif
}

// 在 GSGlDevice::Initialize 中 debugEnabled_ 之后追加：
    enableHiddenRcReuse_ = config.enableHiddenRcReuse || ReadEnvBool("PS2X_GL_HIDDEN_RC", false);
    strictOwnerThread_ = config.strictOwnerThread || ReadEnvBool("PS2X_GL_STRICT_OWNER_THREAD", false);
    forceGl33Context_ = config.forceGl33Context || ReadEnvBool("PS2X_GL_FORCE_GL33", false);

bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

#ifndef _WIN32
    return false;
#else
    if (hdc_ == nullptr || hglrc_ == nullptr || deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    const std::thread::id thisTid = std::this_thread::get_id();
    // 复用外部上下文或显式严格单线程模式：禁止跨线程窃取
    if ((!ownsContext_ || strictOwnerThread_) && thisTid != ownerThreadId_)
    {
        MarkDeviceLost(ownsContext_ ? "owned GL context accessed from non-owner thread (strict mode)"
                                    : "adopted external GL context accessed from non-owner thread");
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        boundThreadId_ = thisTid;
        return true;
    }

    // 开启隐藏 RC 复用时，若另一线程仍持久持有该 HGLRC，WGL 跨线程强绑会失败 -> 粘性降级防未定义行为
    if (enableHiddenRcReuse_ && boundThreadId_ != std::thread::id{} && boundThreadId_ != thisTid)
    {
        MarkDeviceLost("hidden GL context still bound on another thread");
        return false;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    boundThreadId_ = thisTid;
    outChanged = true;
    return true;
#endif
}

void GSGlDevice::RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept
{
#ifndef _WIN32
    (void)prevDc;
    (void)prevRc;
    (void)changed;
#else
    if (!changed)
    {
        return;
    }
    if (prevDc != nullptr && prevRc != nullptr)
    {
        wglMakeCurrent(static_cast<HDC>(prevDc), static_cast<HGLRC>(prevRc));
    }
    else
    {
        wglMakeCurrent(nullptr, nullptr);
    }
    boundThreadId_ = std::thread::id{};
#endif
}

// 在 GSGlDevice::CreateOffscreenCoreContext 版本尝试循环中追加 forceGl33Context_ 判断：
    for (const VersionAttempt &attempt : kAttempts)
    {
        if (forceGl33Context_ && (attempt.major > 3 || attempt.minor > 3))
        {
            continue;
        }
        const int contextFlags =
            kWglContextForwardCompatibleBitArb | (debugEnabled_ ? kWglContextDebugBitArb : 0);
        const int ctxAttribs[] = {
            kWglContextMajorVersionArb,
            attempt.major,
            kWglContextMinorVersionArb,
            attempt.minor,
            kWglContextProfileMaskArb,
            kWglContextCoreProfileBitArb,
            kWglContextFlagsArb,
            contextFlags,
            0,
        };
        realRc = pWglCreateCtxAttribs(realDc, nullptr, ctxAttribs);
        if (realRc != nullptr)
        {
            if (debugEnabled_)
            {
                std::fprintf(stderr, "[GS-GL] Created offscreen WGL Core context %d.%d.\n",
                             attempt.major, attempt.minor);
            }
            break;
        }
    }
    // 句柄赋值段追加：
    windowCreatorOsTid_ = static_cast<uint32_t>(GetCurrentThreadId());

void GSGlDevice::CleanupPlatformHandles() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_)
    {
        // DC / RC 释放去重：先置空并按 RC -> DC -> HWND 逆序单次释放
        HGLRC rc = static_cast<HGLRC>(hglrc_);
        HDC dc = static_cast<HDC>(hdc_);
        HWND wnd = static_cast<HWND>(hwnd_);
        hglrc_ = nullptr;
        hdc_ = nullptr;
        hwnd_ = nullptr;
        ownsContext_ = false;
        boundThreadId_ = std::thread::id{};

        if (rc != nullptr)
        {
            if (wglGetCurrentContext() == rc)
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(rc);
        }
        if (dc != nullptr && wnd != nullptr)
        {
            ReleaseDC(wnd, dc);
        }
        if (wnd != nullptr)
        {
            if (windowCreatorOsTid_ == static_cast<uint32_t>(GetCurrentThreadId()))
            {
                DestroyWindow(wnd);
            }
            else
            {
                // 跨线程 DestroyWindow 会静默失败，改发 WM_CLOSE 避免句柄泄漏
                PostMessageW(wnd, WM_CLOSE, 0, 0);
            }
        }
        windowCreatorOsTid_ = 0u;
    }
    else
    {
        hglrc_ = nullptr;
        hdc_ = nullptr;
        hwnd_ = nullptr;
        windowCreatorOsTid_ = 0u;
        boundThreadId_ = std::thread::id{};
    }

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    windowCreatorOsTid_ = 0u;
    boundThreadId_ = std::thread::id{};
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
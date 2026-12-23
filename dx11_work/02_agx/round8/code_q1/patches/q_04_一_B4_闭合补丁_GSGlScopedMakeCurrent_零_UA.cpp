GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
{
    bound_ = device.MakeCurrentInternal(prevDc_, prevRc_, changed_);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    Release();
}

void GSGlScopedMakeCurrent::Release() noexcept
{
    if (changed_)
    {
        GSGlDevice::RestoreCurrentStatic(prevDc_, prevRc_, changed_);
        changed_ = false;
    }
    prevDc_ = nullptr;
    prevRc_ = nullptr;
    bound_ = false;
}

void GSGlDevice::RestoreCurrentStatic(void *prevDc, void *prevRc, bool changed) noexcept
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
#endif
}

void GSGlDevice::CleanupPlatformHandles() noexcept
{
#ifdef _WIN32
    if (ownsContext_)
    {
        if (hglrc_ != nullptr)
        {
            if (wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(static_cast<HGLRC>(hglrc_));
        }
        if (hdc_ != nullptr && hwnd_ != nullptr)
        {
            ReleaseDC(static_cast<HWND>(hwnd_), static_cast<HDC>(hdc_));
        }
        if (hwnd_ != nullptr)
        {
            // Win32 DestroyWindow 具有线程亲和性：非创建线程改投递 WM_CLOSE 避免静默失败泄漏 HWND
            if (std::this_thread::get_id() == ownerThreadId_)
            {
                DestroyWindow(static_cast<HWND>(hwnd_));
            }
            else
            {
                PostMessageW(static_cast<HWND>(hwnd_), WM_CLOSE, 0, 0);
            }
        }
    }

    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
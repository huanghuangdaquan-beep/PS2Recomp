// 落点：gs_gl_shaders.cpp GSGlShaders::Initialize 中编译链接 FBO 程序段完整替换
    dualSourceActive_ = false;
    const bool wantDualSrc =
        config.enableGpuAbe && config.enableDualSourceBlend && device.Caps().hasDualSourceBlend;

    if (wantDualSrc)
    {
        const std::string fsDualSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboDualSrcMain;
        fboProgram_ = CompileAndLinkProgram(gl, vsSrc, fsDualSrc, "FBO-DualSrc", config.enableDiagnostics);
        if (fboProgram_ != 0u)
        {
            dualSourceActive_ = true;
        }
        else if (config.enableDiagnostics)
        {
            std::fprintf(stderr,
                         "[GS-GL] Dual-source blend shader failed to link; falling back to single-source FBO shader.\n");
        }
    }

    if (fboProgram_ == 0u)
    {
        const std::string fsSingleSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        fboProgram_ = CompileAndLinkProgram(gl, vsSrc, fsSingleSrc, "FBO-SingleSrc", config.enableDiagnostics);
        if (fboProgram_ == 0u)
        {
            Shutdown();
            return false;
        }
    }
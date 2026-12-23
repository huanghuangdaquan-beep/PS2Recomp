// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp (完整替换 Initialize 与 Shutdown) ===
bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用或后续编译失败时保持 dualSourceActive_=false，由 EvaluateGlBatch 回退 CPU）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);
    dualSourceActive_ = false;
    std::fprintf(stderr, "[GS-GL] probe MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=%d dualSource=%d\n",
                 maxDualSrc, supportsDualSourceBlend_ ? 1 : 0);

    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    {
        const char *force330 = std::getenv("PS2X_GL_FORCE_GLSL330");
        if (force330 != nullptr &&
            (std::strcmp(force330, "1") == 0 || std::strcmp(force330, "true") == 0 ||
             std::strcmp(force330, "TRUE") == 0 || std::strcmp(force330, "on") == 0))
        {
            usesGlsl430_ = false;
        }
    }
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    bool usingOverride = false;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        usingOverride = true;
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    if (vs == 0u)
    {
        Shutdown();
        return false;
    }

    auto tryBuildFboProgram = [&](const std::string &fragSource, const char *fsLabel, const char *progLabel) -> GSGlUint
    {
        const GSGlUint fs = CompileShader(gs_gl_const::kFragmentShader, fragSource, fsLabel);
        if (fs == 0u)
        {
            return 0u;
        }
        const GSGlUint prog = LinkProgram(vs, fs, progLabel);
        gl.DeleteShader(fs);
        return prog;
    };

    if (usingOverride)
    {
        fboProgram_ = tryBuildFboProgram(fsFboSrc, "GSGlFboFS(Override)", "GSGlFboProgram(Override)");
        dualSourceActive_ = (fboProgram_ != 0u) && config.enableDualSourceBlend && supportsDualSourceBlend_;
    }
    else
    {
        const bool wantDualSrc = config.enableDualSourceBlend && supportsDualSourceBlend_;
        if (wantDualSrc)
        {
            const std::string dualFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboDualSrcMain;
            fboProgram_ = tryBuildFboProgram(dualFsSrc, "GSGlFboDualSrcFS", "GSGlFboDualSrcProgram");
            if (fboProgram_ != 0u)
            {
                dualSourceActive_ = true;
            }
            else if (device_->IsDebugEnabled())
            {
                std::fprintf(stderr,
                             "[GS-GL] Dual-source FS compile/link failed; falling back to single-source FBO shader.\n");
            }
        }
        // 双源未开启、不支持或编译失败：安全降级单源 FBO 着色器，不触发整后端 DeviceLost
        if (fboProgram_ == 0u)
        {
            const std::string singleFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
            fboProgram_ = tryBuildFboProgram(singleFsSrc, "GSGlFboFS", "GSGlFboProgram");
            dualSourceActive_ = false;
        }
    }

    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
    {
        std::string fsImgSrc;
        if (config.shaderOverrideDir.empty() ||
            !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
        {
            fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
        }

        const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
        if (fsImg != 0u)
        {
            imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
            gl.DeleteShader(fsImg);
            if (imageProgram_ != 0u)
            {
                QueryUniformLocs(imageProgram_, imageLocs_);
                gl.UseProgram(imageProgram_);
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    dualSourceActive_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}
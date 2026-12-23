// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 中 GSGlShaders::Initialize
// 从 "std::string vsSrc;" 到 "QueryUniformLocs(fboProgram_, fboLocs_);" 的完整段落：
    dualSourceActive_ = false;
    std::string vsSrc;
    std::string fsFboSrc;
    bool usingOverride = false;
    bool wantDualSrcFs = false;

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
        wantDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
        fsFboSrc = versionHeader + kFragmentCommonHelpers +
                   (wantDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    if (vs == 0u)
    {
        Shutdown();
        return false;
    }

    GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc,
                                   wantDualSrcFs ? "GSGlFboDualSrcFS" : "GSGlFboFS");
    if (fsFbo != 0u)
    {
        fboProgram_ = LinkProgram(vs, fsFbo, wantDualSrcFs ? "GSGlFboDualSrcProgram" : "GSGlFboProgram");
        gl.DeleteShader(fsFbo);
        fsFbo = 0u;
    }

    if (fboProgram_ != 0u)
    {
        dualSourceActive_ = wantDualSrcFs;
    }
    else if (wantDualSrcFs && !usingOverride)
    {
        // 双源 FS 编译或链接失败：安全降级至单源 FBO 着色器，不触发设备丢失；
        // 上层 EvaluateGlBatch 见 dualSourceActive_==false 自动把 CT32 写 Alpha 的 SrcAlpha* 回退 CPU。
        std::fprintf(stderr, "[GS-GL] Dual-source FS failed; falling back to single-source FBO shader.\n");
        const std::string fallbackFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        fsFbo = CompileShader(gs_gl_const::kFragmentShader, fallbackFsSrc, "GSGlFboFS_Fallback");
        if (fsFbo != 0u)
        {
            fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram_Fallback");
            gl.DeleteShader(fsFbo);
            fsFbo = 0u;
        }
        dualSourceActive_ = false;
    }

    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);
// 落点：GSGlShaders::Initialize() 替换编译/链接段（支持 forceGlsl330 与 430 失败自动降级 330）
    const bool tryGlsl430 = !config.forceGlsl330 && device_->Caps().SupportsGlsl430();

    auto compileAndLink = [&](bool use430) -> bool {
        const std::string versionHeader = use430 ? "#version 430 core\n" : "#version 330 core\n";
        std::string vsSrc;
        std::string fsFboSrc;
        if (!config.shaderOverrideDir.empty() &&
            LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
            LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
        {
            if (device_->IsDebugEnabled())
            {
                std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                             config.shaderOverrideDir.c_str());
            }
        }
        else
        {
            vsSrc = versionHeader + kVertexShaderBody;
            fsFboSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        }

        const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, use430 ? "GSGlVS430" : "GSGlVS330");
        const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, use430 ? "GSGlFboFS430" : "GSGlFboFS330");
        if (vs == 0u || fsFbo == 0u)
        {
            if (vs != 0u) gl.DeleteShader(vs);
            if (fsFbo != 0u) gl.DeleteShader(fsFbo);
            return false;
        }

        fboProgram_ = LinkProgram(vs, fsFbo, use430 ? "GSGlFboProgram430" : "GSGlFboProgram330");
        gl.DeleteShader(fsFbo);
        if (fboProgram_ == 0u)
        {
            gl.DeleteShader(vs);
            return false;
        }

        usesGlsl430_ = use430;
        QueryUniformLocs(fboProgram_, fboLocs_);
        gl.UseProgram(fboProgram_);
        if (fboLocs_.uTex0 >= 0) gl.Uniform1i(fboLocs_.uTex0, 0);
        if (fboLocs_.uClutTex >= 0) gl.Uniform1i(fboLocs_.uClutTex, 1);

        // 仅显式请求 Image43 且 430 成功且完整探测到 imageLoadStore 时才编译 Image43 程序
        if (use430 && config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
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
                    if (imageLocs_.uTex0 >= 0) gl.Uniform1i(imageLocs_.uTex0, 0);
                    if (imageLocs_.uClutTex >= 0) gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }

        gl.UseProgram(0u);
        gl.DeleteShader(vs);
        return true;
    };

    bool ok = false;
    if (tryGlsl430)
    {
        ok = compileAndLink(true);
        if (!ok && device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] GLSL 430 failed; downgrading to GLSL 330 core.\n");
        }
    }
    if (!ok)
    {
        ok = compileAndLink(false);
    }
    if (!ok)
    {
        Shutdown();
        return false;
    }
```

---

### d) FBO 深度附件与 host Z 同步时机

**裁决：需修正（RT/ZBP 4 槽框架与 `enableDepthTest=false` 默认值已正确；缺深度脏页追踪、槽复用前回写及 `enableDepthTest=false` 显式解绑）。**

- **已正确**：RT 按 `(fbp, fbw, psm)` 缓存；每 RT 最多保留 4 个 `GSGlDepthSlot`；`enableDepthTest` 默认 `false`；ZMSK 极性对齐 DX11 eval（`zmask == true` 为禁止写）。
- **同步时机**：`PullGpuPagesToHost`（CPU 回退绘制命中深度页 / `ReadVram` / `BeginTransfer(LocalToHost)` / 纹理重解释采样 Z 页）和 `PullAllGpuDirtyToHost`（`Sync` / `SnapshotVram` / 回放比对）必须先拉回脏深度槽；`Present()` 只读颜色附件，不拉回深度。`enableDepthTest == false` 时传 `optionalZbuf = nullptr`，解绑 `GL_DEPTH_ATTACHMENT` 并强制 `glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE);`。
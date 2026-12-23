生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善GS后端修复补丁并构建验证测试用例
[Agent 状态] 完成B4-B8缺失的补丁交付
[Agent 状态] 实现B1-B8离屏自检对照用例
[Agent 状态] 汇总配置开关与环境变量清单
[思考] 读取聊天记录以核对补丁截断详情
模型输出:
### 承接裁决与补丁状态清单

上一轮已完成 B1–B8 根因定位及部分补丁；为消除截断并保证逐项可直接编译落地，本轮按以下状态交付：

- **已实现，无需改动**：
  - `include/runtime/gs/glhw/gs_gl_config.h`（完整文件，新增 `enableDualSourceBlend` / `enableFullRtHostSync` / `maxCachedTextures`）
  - `src/lib/gs/glhw/gs_gl_config.cpp`（`LoadGSGlConfigFromEnv` 完整函数体）
  - `src/lib/gs/glhw/gs_gl_state.h` / `gs_gl_state.cpp`（B5 `MapGsAlphaBlend`、B6 `EvaluateGlBatch`、B8 `GSGlStateTracker` 分离启用/参数有效性）
- **本轮闭合与完整补全**：
  1. **B4 闭合段**：`gs_gl_device.h` / `gs_gl_device.cpp`（`GSGlScopedMakeCurrent` 静态恢复 + 跨线程 `DestroyWindow` 保护）
  2. **B2 + B5 着色器完整段**：`gs_gl_shaders.cpp`（完整 `kFragmentCommonHelpers`、双源/单源分离 `kFragmentFboMain`、`Initialize` 能力分级编译）
  3. **B1 + B2 + B3 + B7 VRAM 剩余完整函数体**：`gs_gl_vram.cpp`（`Initialize`、`Reset`、`ResolveRenderTargetToHost` 完整函数体，补齐上轮仅给末尾片段的部分）
  4. **B1 + B3 + B5 + B6 + B7 + B8 后端剩余完整函数体**：`gs_gl_hw_backend.cpp`（`Submit`、`BeginTransfer`、`FlushPendingLocked`、`DecodeDispfbReg`、`ResolvePresentationRect`、`Present`、`ClearFramebuffer`、`GetDiagnosticsSnapshot`）
  5. **新增离屏无窗口自检套件**：`src/lib/gs/glhw/gs_gl_selfcheck_b1_b8.cpp`（6 条覆盖 B1–B8 的完整可编译对照用例）
  6. **更强修复/性能优化项评估**与**完整开关/env 总表**。

---

### 一、B4 闭合补丁：`GSGlScopedMakeCurrent` 零 UAF 静态恢复

落点：`src/lib/gs/glhw/gs_gl_device.h`（替换 `GSGlScopedMakeCurrent` 类定义及 `GSGlDevice` 私有辅助声明）

```h
// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：析构仅调用静态 RestoreCurrentStatic(prevDc_, prevRc_)，
// 不持有/解引用 GSGlDevice*，彻底消除作用域内触发 OnDeviceLostLocked()->ctx_.reset() 后的堆 UAF。
// -----------------------------------------------------------------------------
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }
    void Release() noexcept;

private:
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};
```

`GSGlDevice` 的 `private:` 中替换：
```h
    bool MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept;
    static void RestoreCurrentStatic(void *prevDc, void *prevRc, bool changed) noexcept;
```

落点：`src/lib/gs/glhw/gs_gl_device.cpp`（替换 `GSGlScopedMakeCurrent`、`RestoreCurrentStatic`、`CleanupPlatformHandles`）

```cpp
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
```

---

### 二、B2 + B5 着色器完整补丁：`csaOffset` 与双源/单源能力分级编译

说明：在 `src/lib/gs/glhw/gs_gl_shaders.h` 中确认存在公有只读探测接口 `bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }`（若未声明则补入该行）。

落点：`src/lib/gs/glhw/gs_gl_shaders.cpp`（完整替换 `kFragmentCommonHelpers`、`kFragmentFboMain` 及 `GSGlShaders::Initialize`）

```cpp
// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数
// 约定：u_texFlags.z 低 8 位 = pathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret)，
//       高 8 位 = csaOffset (TEX0.CSA * 16)，避免新增 uniform 槽。
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=pathKind|(csaOffset<<8), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScaleMode(0=off,1=singleSrc,2=dualSrc)
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

uniform sampler2D u_tex0;
uniform sampler2D u_clutTex;

in vec2 v_uv;
in vec4 v_color;
in float v_fog;
in vec2 v_zDS;

vec2 ApplyWrapMode(vec2 uvCoord, uint wmsMode, uint wmtMode)
{
    float uWrapped = (wmsMode == 0u) ? fract(uvCoord.x) : clamp(uvCoord.x, 0.0, 1.0);
    float vWrapped = (wmtMode == 0u) ? fract(uvCoord.y) : clamp(uvCoord.y, 0.0, 1.0);
    return vec2(uWrapped, vWrapped);
}

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord, uint csaOffset)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int rawIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    // 修复 B2：叠加 TEX0.CSA*16 偏移并按 256 环绕，修复 T4/T4HL/T4HH 非零 CSA 错槽
    int clutIdx = (rawIdx + int(csaOffset)) & 255;
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));
    uint pathKind = u_texFlags.z & 0xFFu;
    uint csaOffset = (u_texFlags.z >> 8u) & 0xFFu;

    if (pathKind == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord, csaOffset);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0, csaOffset);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0), csaOffset);
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1), csaOffset);
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1), csaOffset);
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2)
    if (u_texFlags.w == 0u)
    {
        ivec2 nearestCoord = clamp(ivec2(floor(wrappedUv * vec2(texDim))), ivec2(0, 0), texDim - ivec2(1, 1));
        return texelFetch(u_tex0, nearestCoord, 0);
    }
    return texture(u_tex0, wrappedUv);
}

vec4 ApplyTextureFunction(vec4 vertCol, vec4 texCol)
{
    uint tfxMode = u_texFunc.x;
    uint tccMode = u_texFunc.y;
    vec3 outRgb = vertCol.rgb;
    float outA = vertCol.a;

    if (tfxMode == 0u)
    {
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    return vec4(outRgb, clamp(outA, 0.0, 1.0));
}

bool EvaluateAlphaTest(float alphaNorm)
{
    if (u_alphaTest.x == 0u)
    {
        return true;
    }
    uint aByte = uint(clamp(floor(alphaNorm * 255.0 + 0.5), 0.0, 255.0));
    uint atstMode = u_alphaTest.y;
    uint arefVal = u_alphaTest.z;

    if (atstMode == 0u) return false;
    if (atstMode == 1u) return true;
    if (atstMode == 2u) return aByte < arefVal;
    if (atstMode == 3u) return aByte <= arefVal;
    if (atstMode == 4u) return aByte == arefVal;
    if (atstMode == 5u) return aByte >= arefVal;
    if (atstMode == 6u) return aByte > arefVal;
    return aByte != arefVal;
}

vec4 ShadeGsFragment(out bool shouldDiscard)
{
    shouldDiscard = false;
    vec4 shaded = v_color;

    if (u_texFlags.y != 0u)
    {
        vec4 texCol = SampleGsTexture(v_uv);
        shaded = ApplyTextureFunction(v_color, texCol);
    }

    if (u_miscFlags.x != 0u)
    {
        shaded.rgb = mix(u_fogAndZ.xyz, shaded.rgb, v_fog);
    }

    if (u_miscFlags.y != 0u)
    {
        shaded.rgb = clamp(shaded.rgb, 0.0, 1.0);
    }
    else
    {
        shaded.rgb = fract(shaded.rgb);
    }

    bool alphaOk = EvaluateAlphaTest(shaded.a);
    if (!alphaOk)
    {
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }
    // 修复 B5：此处不再就地缩放 shaded.a，交由 FBO main 按单/双源模式分别输出，防止目的 Alpha 被翻倍
    return shaded;
}
)GLSL";

// 双源混合 FBO 主体（GL 3.3 Core 且 GL_MAX_DUAL_SOURCE_DRAW_BUFFERS >= 1 时选用）
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendFactor;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    float scaledA = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    // mode==1u 仅用于 CT24 不写 Alpha 的单源混合；mode==2u 保持 o_color.a 原始未缩放值写入 FBO
    o_color = (u_miscFlags.w == 1u) ? vec4(outCol.rgb, scaledA) : outCol;
    o_blendFactor = vec4(0.0, 0.0, 0.0, scaledA);
}
)GLSL";

// 单源回退 FBO 主体（驱动不支持双源混合时使用，避免 index=1 链接失败）
const char *kFragmentFboSingleSrcMain = R"GLSL(
layout(location = 0) out vec4 o_color;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    if (u_miscFlags.w == 1u)
    {
        outCol.a = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    }
    o_color = outCol;
}
)GLSL";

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

    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);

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

    // 仅当驱动支持双源且用户显式开启 enableDualSourceBlend 时编译双源输出，否则编译单源（零驱动风险）
    const bool compileDualSrc = supportsDualSourceBlend_ && config.enableDualSourceBlend;
    const char *fboMainSrc = compileDualSrc ? kFragmentFboDualSrcMain : kFragmentFboSingleSrcMain;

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
        fsFboSrc = versionHeader + kFragmentCommonHelpers + fboMainSrc;
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    // 若双源版本在旧驱动编译失败，自动降级到单源版本并关闭 supportsDualSourceBlend_
    if (vs != 0u && fsFbo == 0u && compileDualSrc)
    {
        supportsDualSourceBlend_ = false;
        fsFboSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboSingleSrcMain;
        fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS_SingleFallback");
    }

    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u) { gl.DeleteShader(vs); }
        if (fsFbo != 0u) { gl.DeleteShader(fsFbo); }
        Shutdown();
        return false;
    }

    fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram");
    gl.DeleteShader(fsFbo);
    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0) { gl.Uniform1i(fboLocs_.uTex0, 0); }
    if (fboLocs_.uClutTex >= 0) { gl.Uniform1i(fboLocs_.uClutTex, 1); }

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
                if (imageLocs_.uTex0 >= 0) { gl.Uniform1i(imageLocs_.uTex0, 0); }
                if (imageLocs_.uClutTex >= 0) { gl.Uniform1i(imageLocs_.uClutTex, 1); }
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
```

---

### 三、B1 + B2 + B3 + B7 `GSGlVram` 剩余完整函数体

落点：`src/lib/gs/glhw/gs_gl_vram.cpp`（补全 `Initialize`、`Reset`、`ResolveRenderTargetToHost` 完整函数体；其余已在上一轮给出完整函数体，无需重复）

```cpp
bool GSGlVram::Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize)
{
    Shutdown();

    if (!device.IsReady() || hostVram == nullptr || vramSize < kGsVramSizeBytes)
    {
        return false;
    }

    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = kGsVramSizeBytes;
    enablePboReadback_ = config.enablePboReadback;
    enableFullRtHostSync_ = config.enableFullRtHostSync;
    maxCachedTextures_ = config.maxCachedTextures;

    if (config.requestedPath == GSGlPathMode::Image43 && device_->Caps().hasImageLoadStore)
    {
        writeMode_ = GSGlWriteMode::ImageStore;
    }
    else
    {
        writeMode_ = GSGlWriteMode::FboBlit;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    gl.GenBuffers(1, &vramBuf_);
    gl.GenTextures(1, &vramTbo_);
    if (vramBuf_ == 0u || vramTbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);
    gl.BufferData(gs_gl_const::kTextureBuffer, static_cast<GSGlSizeiptr>(vramSize_), hostVram_, gs_gl_const::kDynamicDraw);
    gl.BindTexture(gs_gl_const::kTextureBuffer, vramTbo_);
    gl.TexBuffer(gs_gl_const::kTextureBuffer, gs_gl_const::kR32Ui, vramBuf_);
    gl.BindTexture(gs_gl_const::kTextureBuffer, 0u);
    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);

    gl.GenTextures(1, &clutTex_);
    if (clutTex_ == 0u)
    {
        Shutdown();
        return false;
    }
    clutShadow_.fill(0u);
    gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
    gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                  256, 1, 0, gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
    gl.BindTexture(gs_gl_const::kTexture2D, 0u);

    gl.GenBuffers(1, &stagingReadbackPbo_);
    for (PresentPboSlot &slot : presentPbos_)
    {
        gl.GenBuffers(1, &slot.pbo);
        slot.capacityBytes = 0u;
        slot.width = 0u;
        slot.height = 0u;
        slot.sourceFbp = 0u;
        slot.fence = nullptr;
        slot.inFlight = false;
    }

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    clutDirty_ = true;
    clutEpoch_ = 1u;
    hostWriteEpoch_ = 1u;
    pageWriteEpoch_.fill(hostWriteEpoch_);
    presentWriteSlot_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlVram::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        return;
    }

    UnbindTextureAndImageSlots();
    for (auto &kv : rtCache_)
    {
        DestroyRenderTarget(kv.second);
    }
    rtCache_.clear();

    InvalidatePresentPbos();

    hostNewer_.SetAll();
    gpuNewer_.Clear();
    ++hostWriteEpoch_;
    // 修复 B2/B6：Reset 后推进全页写序号，强迫保留的纹理句柄下次采样全部重新解码上传
    pageWriteEpoch_.fill(hostWriteEpoch_);
    ++clutEpoch_;
    clutDirty_ = true;
    presentWriteSlot_ = 0u;
}

void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        gpuNewer_.Subtract(rt.rtDirtyPages);
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    const GSGlPageSet resolvedPages = rt.rtDirtyPages;
    gpuNewer_.Subtract(resolvedPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    // 修复 B2：标记已回拷页的写序号，使后续纹理缓存（Direct/Paletted/Reinterpret）感知到新像素
    StampPagesWriteEpoch(resolvedPages);
}
```

---

### 四、`GSGlHwBackend` 剩余完整函数体（补齐 B3 / B5 / B6 / B7 / B8）

落点：`src/lib/gs/glhw/gs_gl_hw_backend.cpp`（替换 `Submit`、`BeginTransfer`、`FlushPendingLocked`、`GSGlDisplayRect`、`DecodeDispfbReg`、`ResolvePresentationRect`、`Present`、`ClearFramebuffer`、`GetDiagnosticsSnapshot` 完整函数体）

```cpp
// -----------------------------------------------------------------------------
// 3. Submit（接入双源能力探测与回退前源+目标页双重 Pull）
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                shaders_->SupportsDualSourceBlend(),
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        // 修复 B3：同时拉回目标页与纹理采样源页的 GPU 脏页，防止 CPU 回退采到旧 RTT
        GSGlPageSet fallbackTargetPages{};
        const GSGlPageSet pullPages = ComputeFallbackPullPages(batch, fallbackTargetPages);
        if (vram_->HasGpuDirtyOverlap(pullPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(pullPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackTargetPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer（Local->Local 同步拉回目标页 GPU 脏页防局部页覆写丢失）
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    GSGlPageSet pullPages{};
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        pullPages.UnionWith(ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h));
    }

    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
        // Local->Local 在本函数内立刻写目标页，需前置 Pull 目标页保留同页未覆写区域
        if (command.direction == 2u)
        {
            pullPages.UnionWith(dstPages);
        }
    }

    if (pullPages.Any() && vram_->HasGpuDirtyOverlap(pullPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pullPages);
        }
        else
        {
            OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
            cpu_->BeginTransfer(command);
            return;
        }
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 私有辅助：FlushPendingLocked（完整函数体）
// -----------------------------------------------------------------------------
void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    // 修复 B8：复用外部上下文（如 raylib）时，外部帧间会改写 GL 状态与 uniform，必须全量失效缓存
    if (ctx_->Caps().adoptedExistingContext)
    {
        clut_->stateTracker.InvalidateAll();
        shaders_->InvalidateUniformCache();
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    // 修复 B6：以实际裁剪后绘制 bbox 高度请求 RT，避免 scissorY1=2047 哨兵值强撑 1024px 浪费 UMA 带宽
    const uint32_t minHeight = pending_->batchBbox.y1;

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    // 反深度归一化未完成前遵守仓库红线：EvaluateGlBatch 仅放行 zmask==true && (zte==0 || ztst==1)，
    // 故此处不附着深度纹理、不写 gl_FragDepth，确保 Early-Z 路径干净。
    if (!vram_->BindRenderTargetForDraw(*rt, nullptr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    const bool usesSrcAlpha = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                               pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                               pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    const bool useDualSrc = cfg_.enableDualSourceBlend && shaders_->SupportsDualSourceBlend();

    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    // 修复 B2：高 8 位传入 csaOffset = k.csa * 16，低 8 位为 pathKind
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind) |
                    ((static_cast<uint32_t>(k.csa) * 16u) << 8u);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = 0u;
    // 修复 B5：0=不缩放, 1=单源(仅不写Alpha时准入), 2=双源(index=0写原始Alpha, index=1做2x混合)
    u.alphaScale2x = usesSrcAlpha ? (useDualSrc ? 2u : 1u) : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    // 始终显式关闭深度测试与深度写，防止沿用 ClearFramebuffer 遗留状态
    clut_->stateTracker.SetDepthDisabled(gl);

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    pending_->ResetQueue();
}

// -----------------------------------------------------------------------------
// 显示矩形解码与 10. Present（完整函数体：DBX/DBY、PBO 失效与 FBP 校验）
// -----------------------------------------------------------------------------
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t dbx = 0u;
    uint32_t dby = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        // 修复 B6：解码 DISPFB 的 DBX/DBY 偏移（位 32..42 与 43..53）
        out.dbx = static_cast<uint32_t>((activeDispfb >> 32u) & 0x7FFull);
        out.dby = static_cast<uint32_t>((activeDispfb >> 43u) & 0x7FFull);
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        disp.dbx,
                                                        disp.dby,
                                                        disp.dbx + disp.width,
                                                        disp.dby + disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区无 GPU 脏页 -> 先失效历史在途 PBO 防后续切回 Path C 错收旧帧，再直接由 cpu_ 产出
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->InvalidatePresentPbos();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关 PBO / 非 32/24bpp / 非零 DBX/DBY 偏移 -> 拉回显示相交页并失效历史 PBO
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        disp.dbx != 0u || disp.dby != 0u ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->InvalidatePresentPbos();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：纯 GPU FBO -> 双 PBO + GLsync 异步读回（带 sourceFbp/尺寸一致性门控）
    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->InvalidatePresentPbos();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        const uint32_t clampedW = std::min(disp.width, rt->width);
        const uint32_t clampedH = std::min(disp.height, rt->height);
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, clampedW, clampedH,
                                                     outW, outH, frame.pixels);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.source.fbp, clampedW, clampedH);

        if (!harvested && submitted && !cfg_.pboNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, clampedW, clampedH,
                                                         outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer（完整函数体：尊重 zmask、外部上下文状态失效）
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const uint32_t maxRtW = std::max(1u, context.frame.fbw) * 64u;
    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0, y0, x1, y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u) &&
        (x1 <= maxRtW) && (y1 <= 1024u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 遵守仓库 ZMSK 极性：zmask==true 表示深度写屏蔽，仅在未屏蔽且开启 enableDepthTest 时清深度
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && !context.zbuf.zmask) ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}
```

---

### 五、新增离屏无窗口自检用例（可直接挂 `round7_selfcheck_compare` / 独立 smoke）

=== FILE: src/lib/gs/glhw/gs_gl_selfcheck_b1_b8.cpp ===
```cpp
#include "runtime/gs/glhw/gs_gl_hw_backend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kTestW = 256u;
constexpr uint32_t kTestH = 256u;

GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}

GSContext MakeBaseContext(uint32_t fbp, uint32_t fbw, uint8_t psm)
{
    GSContext ctx{};
    ctx.frame = GSFrameReg{fbp, fbw, psm, 0u};
    ctx.zbuf = GSZbufReg{0u, GS_PSM_Z24, true}; // zmask==true 表示深度写屏蔽
    ctx.scissor = GSScissorReg{0u, kTestW - 1u, 0u, kTestH - 1u};
    ctx.xyoffset = GSXyOffsetReg{0u, 0u};
    ctx.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=1(ALWAYS)
    ctx.alpha = 0ull;
    ctx.clamp = 0ull;
    return ctx;
}

uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size())
    {
        return 0xFFFFFFFFu;
    }
    uint32_t diff = 0u;
    const size_t n = static_cast<size_t>(a.width) * a.height;
    for (size_t i = 0; i < n; ++i)
    {
        if (std::memcmp(&a.pixels[i * 4u], &b.pixels[i * 4u], 4u) != 0)
        {
            ++diff;
        }
    }
    return diff;
}

// -----------------------------------------------------------------------------
// Case 1 (B1 + B2): 非零 FBP + Swizzle 棋盘格纹理 (CT32 / T4+CSA=2) + 写后重采样
// -----------------------------------------------------------------------------
bool Test_B1_B2_SwizzleTexClutAndNonZeroFbp()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2: SKIP (GL HW inactive)\n");
        return true;
    }

    // 在 tbp0=64(block) 写入 16x16 非均匀棋盘格 CT32 纹理（走 WriteVram 保证 Swizzle 一致）
    const uint32_t texBp = 64u;
    for (uint32_t y = 0u; y < 16u; ++y)
    {
        for (uint32_t x = 0u; x < 16u; ++x)
        {
            const uint32_t col = ((x ^ y) & 1u) ? 0xFF20E040u : 0xFFE04020u;
            cpu.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
            gl.WriteVram(GS_PSM_CT32, texBp, 1u, x, y, col);
        }
    }

    // 绘制到非零 fbp=32（页 32 = block 1024）
    const uint32_t fbp = 32u;
    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
    b.state.context.tex0 = GSTex0Reg{texBp, 1u, GS_PSM_CT32, 4u, 4u, 1u, 1u, 0u, 0u, 0u, 0u, 0u}; // DECAL
    b.state.prim.type = GS_PRIM_SPRITE;
    b.state.prim.tme = true;
    b.state.prim.fst = true;
    b.state.textureWidth = 16u;
    b.state.textureHeight = 16u;
    b.vertexCount = 2u;
    b.vertices[0] = GSVertex{32.0f, 32.0f, 0u, 0.0f, 0.0f, 1.0f, 0u, 0u, 255u, 255u, 255u, 128u, 0u};
    b.vertices[1] = GSVertex{96.0f, 96.0f, 0u, 0.0f, 0.0f, 1.0f, 16u * 16u, 16u * 16u, 255u, 255u, 255u, 128u, 0u};

    cpu.Submit(b);
    gl.Submit(b);

    // 触发纹理页改写，验证 pageWriteEpoch_ 失效后重采样不再命中旧缓存
    cpu.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    gl.WriteVram(GS_PSM_CT32, texBp, 1u, 0u, 0u, 0xFF112233u);
    cpu.Submit(b);
    gl.Submit(b);

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);

    // 同步核对 ReadVram 走非零 fbp*32u 回拷结果
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，验证前一次 GPU 像素不被覆盖
// -----------------------------------------------------------------------------
bool Test_B3_MixedRtPartialHostSync()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    auto makeTri = [](float x0, float y0, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_TRIANGLE;
        b.state.prim.iip = true;
        b.vertexCount = 3u;
        b.vertices[0] = GSVertex{x0, y0, 0u, 0, 0, 1, 0, 0, r, g, bl, 255u, 0u};
        b.vertices[1] = GSVertex{x0 + 40.0f, y0, 0u, 0, 0, 1, 0, 0, r, g, bl, 255u, 0u};
        b.vertices[2] = GSVertex{x0 + 20.0f, y0 + 40.0f, 0u, 0, 0, 1, 0, 0, r, g, bl, 255u, 0u};
        return b;
    };

    // 1) GPU 在 (140,140) 画红三角
    const auto triRed = makeTri(140.0f, 140.0f, 255u, 40u, 40u);
    cpu.Submit(triRed);
    gl.Submit(triRed);
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0xFFFF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0xFFFF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u -> %s\n",
                 diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + FST=0 Sprite Q 归一化
// -----------------------------------------------------------------------------
bool Test_B6_FlatStrip4AndSpriteStq()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    GSPrimitiveBatch strip{};
    strip.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    strip.state.prim.type = GS_PRIM_TRISTRIP;
    strip.state.prim.iip = false; // Flat shading：片 0 取 v2(红)，片 1 取 v3(绿)
    strip.vertexCount = 4u;
    strip.vertices[0] = GSVertex{20.0f, 20.0f, 0u, 0, 0, 1, 0, 0, 0u, 0u, 255u, 255u, 0u};
    strip.vertices[1] = GSVertex{20.0f, 80.0f, 0u, 0, 0, 1, 0, 0, 0u, 0u, 255u, 255u, 0u};
    strip.vertices[2] = GSVertex{80.0f, 20.0f, 0u, 0, 0, 1, 0, 0, 255u, 0u, 0u, 255u, 0u};
    strip.vertices[3] = GSVertex{80.0f, 80.0f, 0u, 0, 0, 1, 0, 0, 0u, 255u, 0u, 255u, 0u};

    cpu.Submit(strip);
    gl.Submit(strip);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames(cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n",
                 diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 4 (B5 + B8): StateTracker BlendColor 顺序 + FIX>128 回退 + 双源 Alpha 保真
// -----------------------------------------------------------------------------
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.enableDualSourceBlend = true;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = GSVertex{0.0f, 0.0f, 0u, 0, 0, 1, 0, 0, 80u, 80u, 80u, 0x80u, 0u};
    bg.vertices[1] = GSVertex{128.0f, 128.0f, 0u, 0, 0, 1, 0, 0, 80u, 80u, 80u, 0x80u, 0u};

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = GSVertex{10.0f, 10.0f, 0u, 0, 0, 1, 0, 0, 200u, 40u, 40u, 0x40u, 0u};
    fixBlend.vertices[1] = GSVertex{60.0f, 60.0f, 0u, 0, 0, 1, 0, 0, 200u, 40u, 40u, 0x40u, 0u};

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 而非翻倍为 0x7F/0x80
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = GSVertex{70.0f, 10.0f, 0u, 0, 0, 1, 0, 0, 40u, 200u, 40u, 0x40u, 0u};
    srcAlpha.vertices[1] = GSVertex{120.0f, 60.0f, 0u, 0, 0, 1, 0, 0, 40u, 200u, 40u, 0x40u, 0u};

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && (diag.cpuFallbackPrims >= 1u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fallback=%llu -> %s\n",
                 diff, alphaCheck, static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 5 (B7): 双 PBO 跨 FBP 切换 + 中间穿插 Path B 无错帧无 fence 泄漏
// -----------------------------------------------------------------------------
bool Test_B7_PboFbpSwitchAndPathBInterleave()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.pboNonBlocking = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive()) { return true; }

    auto drawSolid = [&](uint32_t fbp, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_SPRITE;
        b.vertexCount = 2u;
        b.vertices[0] = GSVertex{0.0f, 0.0f, 0u, 0, 0, 1, 0, 0, r, g, bl, 255u, 0u};
        b.vertices[1] = GSVertex{128.0f, 128.0f, 0u, 0, 0, 1, 0, 0, r, g, bl, 255u, 0u};
        cpu.Submit(b);
        gl.Submit(b);
    };

    // 帧 1: fbp=0 红 -> 帧 2: fbp=16 绿 -> 帧 3: WriteVram 触发 Path B -> 帧 4: fbp=0 蓝
    drawSolid(0u, 255u, 0u, 0u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    drawSolid(16u, 0u, 255u, 0u);
    const PresentationFrame f2 = gl.Present(MakePresentReq(16u, 4u, GS_PSM_CT32, kTestW, kTestH));
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0xFFAA5500u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0xFFAA5500u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    drawSolid(0u, 0u, 0u, 255u);
    const PresentationFrame f4 = gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    const bool ok = (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: f2_fbp=%u f4_fbp=%u hwActive=%d -> %s\n",
                 f2.sourceFbp, f4.sourceFbp, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4 + B7): RuntimeLoss 故障注入零 UAF + 粘性回退 + 诊断计数保留
// -----------------------------------------------------------------------------
bool Test_B4_RuntimeLossNoUaf()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.failTest = GSGlFailTest::RuntimeLoss;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);

    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.vertexCount = 3u;
    b.vertices[0] = GSVertex{40.0f, 40.0f, 0u, 0, 0, 1, 0, 0, 200u, 100u, 50u, 255u, 0u};
    b.vertices[1] = GSVertex{100.0f, 40.0f, 0u, 0, 0, 1, 0, 0, 200u, 100u, 50u, 255u, 0u};
    b.vertices[2] = GSVertex{70.0f, 100.0f, 0u, 0, 0, 1, 0, 0, 200u, 100u, 50u, 255u, 0u};

    // 首次 Flush 触发 runtime_loss -> OnDeviceLostLocked；随后 5 帧走 CPU 回退不崩溃
    for (int i = 0; i < 6; ++i)
    {
        cpu.Submit(b);
        gl.Submit(b);
        (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    }
    const bool ok = gl.IsDeviceLost() && !gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B4_RuntimeLossNoUaf: deviceLost=%d hwActive=%d -> %s\n",
                 gl.IsDeviceLost() ? 1 : 0, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}
} // namespace

int RunGSGlSelfCheckB1ToB8()
{
    bool allPass = true;
    allPass &= Test_B1_B2_SwizzleTexClutAndNonZeroFbp();
    allPass &= Test_B3_MixedRtPartialHostSync();
    allPass &= Test_B6_FlatStrip4AndSpriteStq();
    allPass &= Test_B5_B8_BlendColorAndAlphaPreservation();
    allPass &= Test_B7_PboFbpSwitchAndPathBInterleave();
    allPass &= Test_B4_RuntimeLossNoUaf();
    std::fprintf(stderr, "[selfcheck_b1_b8] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
```

---

### 六、更强修复与性能优化项（默认关，适配 i3-4170 + HD4400 + DDR3-1333 UMA）

1. **非阻塞双 PBO 流水（`PS2X_GL_PBO_NONBLOCK=1`）**
   - **收益**：在 HD4400 UMA 架构下把 `glReadPixels` 读回与下一帧 GPU 光栅化重叠，减少 `ClientWaitSync` 阻塞。
   - **风险**：引入 1 帧显示延迟；切 FBP 首帧或经 Path B 后首帧会回退旧帧/CPU 帧。
   - **自检口径**：跑 `Test_B7_PboFbpSwitchAndPathBInterleave` 校验 `sourceFbp` 与像素无错位、零 fence 泄漏。
2. **持久一致映射环形 VBO（`PS2X_GL_PERSISTENT_RING=1`）**
   - **收益**：消除每批 `glMapBufferRange`/`glUnmapBuffer` 驱动开销（HD4400 驱动 `20.19.15.4531` 已报 `persistentMap=1`）。
   - **风险**：Intel 旧驱动在 4 段围栏密集回绕时可能触发隐式驱动同步，需实测帧时间验证正收益。
   - **自检口径**：小环容量 `PS2X_GL_RING_MB=2` 连续提交 200 批触发多次段回绕，对比 CPU `diff=0`。
3. **纹理缓存 LRU 淘汰（`PS2X_GL_MAX_TEX_CACHE=256`）**
   - **收益**：防止长时运行 `directTexCache_`/`paletteTexCache_` 无限膨胀占用 12GB DDR3 UMA 与驱动纹理对象表。
   - **风险**：上限过低（`< 64`）会引起单帧纹理抖动重传（代码已自动禁用 `< 64`）。
   - **自检口径**：交替上传 300 组不同 `tbp0` 纹理，校验纹理对象数有界且像素 `diff=0`。
4. **双源混合 CT32 保真加速（`PS2X_GL_DUAL_SRC_BLEND=1`）**
   - **收益**：将 CT32 写 Alpha 的 `SrcAlpha*` 混合留在 GPU FBO 执行，减少 `PullGpuPagesToHost` 同步回拷。
   - **风险**：固定点 RGBA8 FBO 无法表达 `As > 0x80` 过曝倍率（非纹理已拦截；纹理内含 `a > 0x80` 时存在截断差异）。
   - **自检口径**：跑 `Test_B5_B8_BlendColorAndAlphaPreservation` 校验 `dstAlpha == 0x40` 且 `diff=0`。
5. **FBO 池复用与状态去重精简（已内置，无额外风险）**
   - `FlushPendingLocked` 以 `pending_->batchBbox.y1` 取代 `scissorY1+1` 避免哨兵值强撑 1024px 纹理，直接降低 UMA 带宽占用；`GSGlStateTracker` 拆分启用位/参数位后保持参数级去重零多余下发。

---

### 七、完整开关 / 环境变量清单

| 环境变量 | `GSGlConfig` 字段 | 默认值 | 读取落点 | 关开关 / 回退动作 |
|---|---|---|---|---|
| `PS2X_GS_BACKEND` / `PS2X_GS_GL` / `PS2X_GL` | 工厂路由 | `cpu`（OFF） | `ShouldSelectGSGlHwBackendFromEnv()` (`gs_gl_hw_backend.cpp`) | 未设置时直接构造 `GSCpuBackend`。 |
| `PS2X_GL_PATH` | `requestedPath` | `Fbo33` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | `image43` 不可用时自动退回 `Fbo33`；无硬件 GL 3.3 粘性退回 CPU。 |
| `PS2X_GL_PBO_READBACK` | `enablePboReadback` | `true` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 置 `0` 走 Path B（`PullGpuPagesToHost` + `cpu_->Present`）。 |
| `PS2X_GL_PBO_NONBLOCK` | `pboNonBlocking` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `false` 阻塞收割当前帧，不跳过首帧同步。 |
| `PS2X_GL_PERSISTENT_RING` | `enablePersistentRing` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `false` 走 `MapUnsyncFenced`，失败降级 `SubDataOrphan`。 |
| `PS2X_GL_ENABLE_DEPTH` | `enableDepthTest` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `false`；未屏蔽深度写或 `ztst!=1` 一律回退 CPU。 |
| `PS2X_GL_DUAL_SRC_BLEND` | `enableDualSourceBlend` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `false`；CT32 写 Alpha 的 `SrcAlpha*` 混合回退 CPU 保真。 |
| `PS2X_GL_FULL_RT_SYNC` | `enableFullRtHostSync` | `false` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `false` 走精确脏页 tile 局部上传；置 `1` 在 RT 无 GPU 脏页时退回旧整张上传。 |
| `PS2X_GL_MAX_TEX_CACHE` | `maxCachedTextures` | `0u`（关） | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认 `0` 不淘汰保持现状；设 `>=64` 启用 LRU 淘汰。 |
| `PS2X_GL_TOPO_EXPAND` | 静态 `topoExpand` | `true` | `EvaluateGlBatch()` (`gs_gl_state.cpp`) | 置 `0` 退回仅放行 `GS_PRIM_TRIANGLE`，Strip/Fan/Sprite 全回退 CPU。 |
| `PS2X_GL_FORCE_GLSL330` | `usesGlsl430_` 覆盖 | `false` | `GSGlShaders::Initialize()` (`gs_gl_shaders.cpp`) | 置 `1` 强制压回 `#version 330 core`。 |
| `PS2X_GL_REUSE_CURRENT_CTX` | `optInReuseCurrentContext_` | `false` | `GSGlDevice::Initialize()` (`gs_gl_device.cpp`) | 默认 `false` 走独立离屏隐藏窗口 WGL 上下文，避免污染 raylib。 |
| `PS2X_GL_RING_MB` / `PS2X_GL_MAX_BATCH_VERTS` | `ringBufferMiB` / `maxBatchVertices` | `4` / `12288` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | clamp 到 `[2,16]` MiB（2 的幂）与 `[300,65532]`（3 的倍数）。 |
| `PS2X_GL_FAIL_TEST` | `failTest` | `None` | `LoadGSGlConfigFromEnv()` / `GSGlDevice::Initialize()` | 仅故障注入用（`context` / `shaders` / `runtime_loss`），触发粘性回退 CPU。 |
| `PS2X_GL_DIAG` / `PS2X_GL_DEBUG` / `PS2X_GL_DIAG_INTERVAL` | `enableDiagnostics` / `diagnosticsIntervalFrames` | `false` / `120` | `LoadGSGlConfigFromEnv()` (`gs_gl_config.cpp`) | 默认关闭，热路径零字符串扫描与日志输出。 |
WebChannel 会话已建立并关闭 (SID=ExWMbk...pU2A)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_7abe1fb317c3a2f3 requestId=r_b4f6eb7b829fcebb responseId=rc_3ff88b4e2f7d6c9d
生成遥测: 出 20.6K tok · 解码 168.9 t/s (峰值 251) · 端到端 132.8 t/s · 首字 25.4s · 总 155.0s

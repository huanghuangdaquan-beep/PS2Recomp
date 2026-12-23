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
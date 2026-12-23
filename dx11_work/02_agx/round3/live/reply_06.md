生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写着图形着色器文件源码以实现渲染逻辑
模型输出:
=== FILE: src/lib/gs/gl/gs_gl_shaders.h ===
```cpp
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gl/gs_gl_config.h"

#include <cstdint>
#include <string>

struct GSGlBatchUniformParams
{
    float rtWidth = 640.0f;
    float rtHeight = 448.0f;
    float xyOffsetX = 0.0f;
    float xyOffsetY = 0.0f;

    uint32_t fst = 0u;
    uint32_t tme = 0u;
    uint32_t texPathKind = 0u;    // 0=Direct, 1=Paletted, 2=RtSample, 3=Reinterpret
    uint32_t filterLinear = 0u;   // 避免 GLSL 保留字 linear

    uint32_t tfx = 0u;            // 0=MODULATE, 1=DECAL, 2=HIGHLIGHT, 3=HIGHLIGHT2
    uint32_t tcc = 1u;            // 0=RGB, 1=RGBA
    uint32_t wms = 0u;            // 0=REPEAT, 1=CLAMP
    uint32_t wmt = 0u;            // 0=REPEAT, 1=CLAMP

    uint32_t ate = 0u;
    uint32_t atst = 1u;
    uint32_t aref = 0u;
    uint32_t afail = 0u;

    uint32_t fge = 0u;
    uint32_t colclamp = 1u;
    uint32_t enableDepth = 0u;
    uint32_t alphaScale2x = 0u;

    float fogR = 0.0f;
    float fogG = 0.0f;
    float fogB = 0.0f;
    float zScale = 1.0f;

    // ImageStore 路径专用参数（FBO 路径不使用）
    uint32_t fbpBlocks = 0u;
    uint32_t fbwUnits = 1u;
    uint32_t fpsm = 0u;
    uint32_t pad0 = 0u;
};

struct GSGlUniformLocs
{
    GSGlInt uRtSize = -1;
    GSGlInt uXyOffset = -1;
    GSGlInt uTexFlags = -1;       // uvec4(fst, tme, texPathKind, filterLinear)
    GSGlInt uTexFunc = -1;        // uvec4(tfx, tcc, wms, wmt)
    GSGlInt uAlphaTest = -1;      // uvec4(ate, atst, aref, afail)
    GSGlInt uMiscFlags = -1;      // uvec4(fge, colclamp, enableDepth, alphaScale2x)
    GSGlInt uFogAndZ = -1;        // vec4(fogR, fogG, fogB, zScale)
    GSGlInt uFrameInfo = -1;      // uvec4(fbpBlocks, fbwUnits, fpsm, 0)
    GSGlInt uTex0 = -1;
    GSGlInt uClutTex = -1;
};

// -----------------------------------------------------------------------------
// GL 着色器编译、程序缓存与参数级 uniform 去重管理
// 注意：遵守第 E.9，不使用 std140 UBO 替代 glUniform，也不跨 CLUT 合批。
// -----------------------------------------------------------------------------
class GSGlShaders
{
public:
    GSGlShaders() = default;
    ~GSGlShaders();

    GSGlShaders(const GSGlShaders &) = delete;
    GSGlShaders &operator=(const GSGlShaders &) = delete;

    // 编译并链接 FBO+blit 路径着色器（GLSL 430 优先，GL 3.3 驱动降级 GLSL 330）；
    // 仅在显式请求 Image43 且驱动支持 GL 4.3 + imageStore 时额外编译 ImageStore 路径。
    // 任一必需着色器编译/链接失败立即清理并返回 false，触发粘性回退 GSCpuBackend。
    bool Initialize(GSGlDevice &device, const GSGlConfig &config);
    void Shutdown() noexcept;

    bool IsReady() const noexcept { return fboProgram_ != 0u; }
    bool HasImageStoreProgram() const noexcept { return imageProgram_ != 0u; }
    bool UsesGlsl430() const noexcept { return usesGlsl430_; }
    bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }

    GSGlUint ProgramForMode(GSGlWriteMode mode) const noexcept;

    // 绑定目标路径程序并按参数级去重提交 uniform（绝不跳过变更字段）
    bool BindAndApplyUniforms(GSGlStateTracker &tracker,
                              GSGlWriteMode mode,
                              const GSGlBatchUniformParams &params) noexcept;

    void InvalidateUniformCache() noexcept;

private:
    GSGlUint CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept;
    GSGlUint LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept;
    void QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept;
    bool LoadOptionalOverrideFile(const std::string &dir, const char *filename, std::string &outText) const;

    GSGlDevice *device_ = nullptr;
    GSGlUint fboProgram_ = 0u;
    GSGlUint imageProgram_ = 0u;
    GSGlUniformLocs fboLocs_{};
    GSGlUniformLocs imageLocs_{};

    bool usesGlsl430_ = false;
    bool supportsDualSourceBlend_ = false;

    // 参数级 uniform 影子缓存（按 program 分别失效）
    GSGlUint lastUniformProgram_ = 0u;
    bool uniformShadowValid_ = false;
    GSGlBatchUniformParams uniformShadow_{};
};
```

=== FILE: src/lib/gs/gl/gs_gl_shaders.cpp ===
```cpp
#include "gs_gl_shaders.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace
{
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

// -----------------------------------------------------------------------------
// 内嵌顶点着色器（GLSL 430 / 330 共用主体，由前缀决定 #version）
// 约定：
// 1) FBO 坐标系不翻转 Y，行 0 直接对应 PS2 顶行，避免 ReadPixels 逐行翻转开销。
// 2) 透视校正（FST=0）：令 wClip = 1 / q，gl_Position = vec4(ndc * wClip, wClip)，
//    平滑插值 v_uv = s/q, t/q 时由硬件自动还原 (sum(lambda*s) / sum(lambda*q))，
//    彻底避免丢弃 invW(Q) 导致的透视畸变。
// 3) 深度插值采用 double-single 拆分为 (zHi, zLo) 适配无 fp64 的 Gen7.5 管线（对照 R2-75），
//    禁止在 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
// -----------------------------------------------------------------------------
const char *kVertexShaderBody = R"GLSL(
layout(location = 0) in vec4 a_pos;      // x, y, z, q
layout(location = 1) in vec2 a_st;       // s, t (FST=0) 或 pixel u, v (FST=1)
layout(location = 2) in uvec2 a_colFog;  // x=packed RGBA8, y=fog(0..255)
layout(location = 3) in vec2 a_uvScale;  // textureWidth, textureHeight

uniform vec2 u_rtSize;
uniform vec2 u_xyOffset;
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind, w=filterLinear
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

out vec2 v_uv;
out vec4 v_color;
out float v_fog;
out vec2 v_zDS; // double-single: x=high, y=low

void main()
{
    vec2 pxPos = a_pos.xy - u_xyOffset;
    vec2 safeRt = max(u_rtSize, vec2(1.0, 1.0));
    vec2 ndcXY = (pxPos / safeRt) * 2.0 - 1.0;

    // Double-single 拆分深度，保留高位与低位残差
    float zHi = floor(a_pos.z * (1.0 / 256.0)) * 256.0;
    float zLo = a_pos.z - zHi;
    v_zDS = vec2(zHi, zLo);

    float zNorm = clamp((zHi + zLo) * u_fogAndZ.w, 0.0, 1.0);
    float ndcZ = zNorm * 2.0 - 1.0;

    float wClip = 1.0;
    if (u_texFlags.x == 0u)
    {
        // FST=0: STQ 透视校正
        float qVal = a_pos.w;
        if (abs(qVal) > 1.0e-6)
        {
            wClip = 1.0 / qVal;
            v_uv = a_st / qVal;
        }
        else
        {
            wClip = 1.0;
            v_uv = a_st;
        }
    }
    else
    {
        // FST=1: 像素 UV 坐标归一化到 [0, 1]
        vec2 safeTex = max(a_uvScale, vec2(1.0, 1.0));
        v_uv = a_st / safeTex;
    }

    gl_Position = vec4(ndcXY * wClip, ndcZ * wClip, wClip);

    uint cPacked = a_colFog.x;
    v_color = vec4(
        float(cPacked & 0xFFu),
        float((cPacked >> 8u) & 0xFFu),
        float((cPacked >> 16u) & 0xFFu),
        float((cPacked >> 24u) & 0xFFu)
    ) * (1.0 / 255.0);

    v_fog = float(a_colFog.y & 0xFFu) * (1.0 / 255.0);
}
)GLSL";

// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数（避免使用 linear/pass/sample/filter 等保留字）
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScale2x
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

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int clutIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));

    if (u_texFlags.z == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0));
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1));
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1));
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2) / Reinterpret(3)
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
        // MODULATE (PS2 2x 调制: 0x80 == 1.0)
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        // DECAL
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        // HIGHLIGHT
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        // HIGHLIGHT2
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
        // FOG: mix(fogColor, rgb, fogFactor)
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
        // AFAIL=0 (KEEP): 丢弃片元；ATE=1, ATST=0, AFAIL=1 (FB_ONLY) 由宿主设深度写掩码 ZERO 并放行颜色
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }

    if (u_miscFlags.w != 0u)
    {
        // 对齐 PS2 0x80==1.0 混合倍率到 GL GL_SRC_ALPHA (0xFF==1.0)
        shaded.a = clamp(shaded.a * (255.0 / 128.0), 0.0, 1.0);
    }
    return shaded;
}
)GLSL";

// -----------------------------------------------------------------------------
// FBO+blit 路径片元着色器主体（GLSL 430 / 330 均有效）
// -----------------------------------------------------------------------------
const char *kFragmentFboMain = R"GLSL(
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
    o_color = outCol;
}
)GLSL";

// -----------------------------------------------------------------------------
// ImageStore 路径片元着色器主体（仅 GLSL 430 + imageLoadStore 启用，默认 OFF）
// -----------------------------------------------------------------------------
const char *kFragmentImage43Main = R"GLSL(
layout(binding = 0, r32ui) uniform writeonly uimageBuffer u_vramImg;
uniform uvec4 u_frameInfo; // x=fbpBlocks, y=fbwUnits, z=fpsm, w=0

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }

    uint px = uint(max(floor(gl_FragCoord.x), 0.0));
    uint py = uint(max(floor(gl_FragCoord.y), 0.0));
    uint stridePx = max(u_frameInfo.y, 1u) * 64u;
    uint baseWords = (u_frameInfo.x * 64u) & 0xFFFFFu;
    uint wordIdx = (baseWords + py * stridePx + px) & 0xFFFFFu;

    uint r8 = uint(clamp(floor(outCol.r * 255.0 + 0.5), 0.0, 255.0));
    uint g8 = uint(clamp(floor(outCol.g * 255.0 + 0.5), 0.0, 255.0));
    uint b8 = uint(clamp(floor(outCol.b * 255.0 + 0.5), 0.0, 255.0));
    uint a8 = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    uint packed = r8 | (g8 << 8u) | (b8 << 16u) | (a8 << 24u);

    imageStore(u_vramImg, int(wordIdx), uvec4(packed, 0u, 0u, 0u));
}
)GLSL";
} // namespace

GSGlShaders::~GSGlShaders()
{
    Shutdown();
}

bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=shaders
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

    // 探测双源混合能力（不可用时由上层回退安全路径）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);

    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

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

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u)
        {
            gl.DeleteShader(vs);
        }
        if (fsFbo != 0u)
        {
            gl.DeleteShader(fsFbo);
        }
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

    // 绑定固定采样器单元：u_tex0 -> t0, u_clutTex -> t1
    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    // 可选 ImageStore 路径（仅 GLSL 430 + imageLoadStore 且显式请求 Image43 时编译）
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
    InvalidateUniformCache();
    device_ = nullptr;
}

GSGlUint GSGlShaders::ProgramForMode(GSGlWriteMode mode) const noexcept
{
    if (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u)
    {
        return imageProgram_;
    }
    return fboProgram_;
}

bool GSGlShaders::BindAndApplyUniforms(GSGlStateTracker &tracker,
                                       GSGlWriteMode mode,
                                       const GSGlBatchUniformParams &p) noexcept
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const bool useImage = (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u);
    const GSGlUint prog = useImage ? imageProgram_ : fboProgram_;
    const GSGlUniformLocs &loc = useImage ? imageLocs_ : fboLocs_;
    if (prog == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    tracker.UseProgram(gl, prog);

    const bool forceAll = (!uniformShadowValid_ || lastUniformProgram_ != prog);
    const GSGlBatchUniformParams &s = uniformShadow_;

    if (loc.uRtSize >= 0 && (forceAll || s.rtWidth != p.rtWidth || s.rtHeight != p.rtHeight))
    {
        gl.Uniform2f(loc.uRtSize, p.rtWidth, p.rtHeight);
    }
    if (loc.uXyOffset >= 0 && (forceAll || s.xyOffsetX != p.xyOffsetX || s.xyOffsetY != p.xyOffsetY))
    {
        gl.Uniform2f(loc.uXyOffset, p.xyOffsetX, p.xyOffsetY);
    }
    if (loc.uTexFlags >= 0 &&
        (forceAll || s.fst != p.fst || s.tme != p.tme || s.texPathKind != p.texPathKind || s.filterLinear != p.filterLinear))
    {
        gl.Uniform4ui(loc.uTexFlags, p.fst, p.tme, p.texPathKind, p.filterLinear);
    }
    if (loc.uTexFunc >= 0 &&
        (forceAll || s.tfx != p.tfx || s.tcc != p.tcc || s.wms != p.wms || s.wmt != p.wmt))
    {
        gl.Uniform4ui(loc.uTexFunc, p.tfx, p.tcc, p.wms, p.wmt);
    }
    if (loc.uAlphaTest >= 0 &&
        (forceAll || s.ate != p.ate || s.atst != p.atst || s.aref != p.aref || s.afail != p.afail))
    {
        gl.Uniform4ui(loc.uAlphaTest, p.ate, p.atst, p.aref, p.afail);
    }
    if (loc.uMiscFlags >= 0 &&
        (forceAll || s.fge != p.fge || s.colclamp != p.colclamp ||
         s.enableDepth != p.enableDepth || s.alphaScale2x != p.alphaScale2x))
    {
        gl.Uniform4ui(loc.uMiscFlags, p.fge, p.colclamp, p.enableDepth, p.alphaScale2x);
    }
    if (loc.uFogAndZ >= 0 &&
        (forceAll || s.fogR != p.fogR || s.fogG != p.fogG || s.fogB != p.fogB || s.zScale != p.zScale))
    {
        gl.Uniform4f(loc.uFogAndZ, p.fogR, p.fogG, p.fogB, p.zScale);
    }
    if (useImage && loc.uFrameInfo >= 0 &&
        (forceAll || s.fbpBlocks != p.fbpBlocks || s.fbwUnits != p.fbwUnits || s.fpsm != p.fpsm))
    {
        gl.Uniform4ui(loc.uFrameInfo, p.fbpBlocks, p.fbwUnits, p.fpsm, 0u);
    }

    lastUniformProgram_ = prog;
    uniformShadow_ = p;
    uniformShadowValid_ = true;
    return true;
}

void GSGlShaders::InvalidateUniformCache() noexcept
{
    lastUniformProgram_ = 0u;
    uniformShadowValid_ = false;
    uniformShadow_ = GSGlBatchUniformParams{};
}

GSGlUint GSGlShaders::CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint shader = gl.CreateShader(stage);
    if (shader == 0u)
    {
        return 0u;
    }

    const GSGlChar *srcPtr = source.c_str();
    const GSGlInt srcLen = static_cast<GSGlInt>(source.size());
    gl.ShaderSource(shader, 1, &srcPtr, &srcLen);
    gl.CompileShader(shader);

    GSGlInt compiled = 0;
    gl.GetShaderiv(shader, gs_gl_const::kCompileStatus, &compiled);
    if (compiled == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetShaderiv(shader, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetShaderInfoLog(shader, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Shader compile failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteShader(shader);
        return 0u;
    }
    return shader;
}

GSGlUint GSGlShaders::LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint prog = gl.CreateProgram();
    if (prog == 0u)
    {
        return 0u;
    }

    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);

    GSGlInt linked = 0;
    gl.GetProgramiv(prog, gs_gl_const::kLinkStatus, &linked);
    if (linked == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetProgramiv(prog, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetProgramInfoLog(prog, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Program link failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void GSGlShaders::QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    outLocs.uRtSize = gl.GetUniformLocation(program, "u_rtSize");
    outLocs.uXyOffset = gl.GetUniformLocation(program, "u_xyOffset");
    outLocs.uTexFlags = gl.GetUniformLocation(program, "u_texFlags");
    outLocs.uTexFunc = gl.GetUniformLocation(program, "u_texFunc");
    outLocs.uAlphaTest = gl.GetUniformLocation(program, "u_alphaTest");
    outLocs.uMiscFlags = gl.GetUniformLocation(program, "u_miscFlags");
    outLocs.uFogAndZ = gl.GetUniformLocation(program, "u_fogAndZ");
    outLocs.uFrameInfo = gl.GetUniformLocation(program, "u_frameInfo");
    outLocs.uTex0 = gl.GetUniformLocation(program, "u_tex0");
    outLocs.uClutTex = gl.GetUniformLocation(program, "u_clutTex");
}

bool GSGlShaders::LoadOptionalOverrideFile(const std::string &dir,
                                           const char *filename,
                                           std::string &outText) const
{
    const std::string fullPath = dir + "/" + filename;
    std::ifstream ifs(fullPath, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return !outText.empty();
}
```

### 未验证 / 风险（待实测）

1. **HD4400（驱动 20.19.15.4531，GL 4.3）GLSL 430 编译器兼容性未实测**：
   - 虽已规避 `linear`/`pass`/`sample`/`filter` 等保留字并仅使用标准 `uvec4`/`vec4`/`texelFetch`/`textureSize`，但未在该版本 Intel 驱动上执行实机 `glCompileShader`/`glLinkProgram` 验证；特别是 `kFragmentImage43Main` 中的 `layout(binding = 0, r32ui) uniform writeonly uimageBuffer`（默认 OFF）需实测确认驱动接受度。
2. **`gl_FragDepth` 与 Early-Z 性能权衡**：
   - `kFragmentFboMain` 在开启 `u_miscFlags.z != 0u` 时写入 `gl_FragDepth`（double-single 还原），写 `gl_FragDepth` 会禁用硬件 Early-Z；在低带宽 UMA 的 HD4400 上，若二期开启深度测试（`PS2X_GL_ENABLE_DEPTH=1`），需实测是否应将不写 `gl_FragDepth` 的默认着色器与深度着色器拆成两个编译变体以保留 Early-Z。
3. **`ImageStore` 路径的 PS2 VRAM 地址 swizzle 与并发写**：
   - `kFragmentImage43Main` 当前按线性 word 地址写入 `u_vramImg`，尚未合入与 `GSCpuBackend` 逐位一致的 PS2 块/列/像素 swizzle 编码函数，且 `ImageStore` 路径默认 OFF；启用前需先核对仓库 swizzle LUT 并验证批内冲突拆批逻辑。
4. **双源混合（Dual-Source Blend）**：
   - 本轮仅完成 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS` 能力探测并暴露 `SupportsDualSourceBlend()`；一期着色器未启用 `layout(location = 0, index = 1)` 双源输出，需双源混合的 PS2 ALPHA 组合继续保序回退 `GSCpuBackend`。
WebChannel 会话已建立并关闭 (SID=y0CXbb...rlxw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_890f38936ae63eb8 responseId=rc_e1de3db678268490
生成遥测: 出 8.1K tok · 解码 150.1 t/s (峰值 241) · 端到端 84.0 t/s · 首字 37.6s · 总 96.4s

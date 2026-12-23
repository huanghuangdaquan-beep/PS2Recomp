// 落点 3：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
// (a) 从 ShadeGsFragment 中删除「if (u_miscFlags.w != 0u) { shaded.a = ...; }」就地翻倍块，直接 return shaded;
// (b) 保留单源 kFragmentFboMain（用于未开双源/驱动不支持时，仅在 Alpha 被掩码的 CT24 等路径使用），
//     并新增双源片元主体 kFragmentFboDualSrcMain：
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
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 单独提供 2x 缩放 Alpha 给 GL_SRC1_ALPHA
    o_color = outCol;
    float blendA = (u_miscFlags.w != 0u) ? clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";

// (c) 在 GSGlShaders::Initialize 拼接 fsFboSrc 处改为：
const bool useDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
fsFboSrc = versionHeader + kFragmentCommonHelpers +
           (useDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
// 注：单源 kFragmentFboMain 中仅在 u_miscFlags.w != 0u 且上层确认 alpha 已屏蔽（!writesAlpha）时才对 o_color.a 乘 255/128；
// 若 !supportsDualSourceBlend_，gs_gl_hw_backend.cpp 在 Initialize 完成后将 cfg_.enableDualSourceBlend 置 false 退回安全 CPU 路径。
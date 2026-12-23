// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 中的 kFragmentFboDualSrcMain：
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
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 先还原精确 8-bit 整数再按 1/128 缩放供 GL_SRC1_ALPHA
    o_color = outCol;
    uint aByte = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    float blendA = (u_miscFlags.w != 0u) ? clamp(float(aByte) * (1.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";
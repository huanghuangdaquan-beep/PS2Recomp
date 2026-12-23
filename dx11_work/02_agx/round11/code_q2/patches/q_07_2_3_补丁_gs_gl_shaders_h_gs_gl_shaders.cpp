// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp (完整替换 kFragmentFboDualSrcMain) ===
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
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲（配合 GL_ONE / GL_ZERO 保留目的 Alpha）；
    // index=1 先还原 8 位整数 As 再乘 1/128，确保 As=0x40->0.5、As=0x80->1.0 精确无浮点漂移，
    // 四通道统一写入 blendA 供 GL_SRC1_ALPHA(0x8589) / GL_ONE_MINUS_SRC1_ALPHA(0x88FB) 消费。
    o_color = outCol;
    float aByte = clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0);
    float blendA = (u_miscFlags.w != 0u) ? clamp(aByte * (1.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(blendA, blendA, blendA, blendA);
}
)GLSL";
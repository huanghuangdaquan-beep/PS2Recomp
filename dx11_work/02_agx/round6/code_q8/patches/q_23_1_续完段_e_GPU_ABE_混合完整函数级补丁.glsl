// 落点：gs_gl_shaders.cpp 匿名命名空间内新增 kFragmentFboDualSrcMain
// 说明：ShadeGsFragment 内部对 tcc 的处理口径：
//   - tme == 0 或 tcc == 0：Alpha 取顶点色 v_color.a（0x80 == 1.0）
//   - tme == 1 && tcc == 1：按 TFX 合成纹理 Alpha（CT32/TEXA/CLUT）与顶点 Alpha：
//       TFX_MODULATE(0): clamp(tex.a * v.a * (255.0/128.0), 0.0, 1.0)
//       TFX_DECAL(1):    tex.a
//       TFX_HIGHLIGHT(2):  clamp(v.a + tex.a, 0.0, 1.0)
//       TFX_HIGHLIGHT2(3): tex.a
//   双源模式下 u_miscFlags.w (alphaScale2x) 为 0，ShadeGsFragment 输出未放大原始 Alpha；
//   由本入口将 2x 混合系数单独写入 o_blendAlpha.a（location=0, index=1），不污染 FBO Alpha。
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendAlpha;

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
    // PS2 0x80 对应混合系数 1.0；截断保护仅用于 <=0x80 合法区间
    float scaledA = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    o_color = outCol;
    o_blendAlpha = vec4(0.0, 0.0, 0.0, scaledA);
}
)GLSL";
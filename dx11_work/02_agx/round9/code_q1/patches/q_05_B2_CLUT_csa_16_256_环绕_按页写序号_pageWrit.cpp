// 落点 4：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp
// (a) kFragmentCommonHelpers 中新增 uniform 并修改 FetchPalettedTexel：
// uniform uint u_clutOffset;
//
// vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
// {
//     ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
//     float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
//     int rawIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
//     // B2：按 (rawIdx + csa * 16) & 0xFF 环绕，兼容 T4/T8 多段 CLUT 与 CLD=0 仅切 CSA
//     int clutIdx = (rawIdx + int(u_clutOffset)) & 255;
//     return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
// }
//
// (b) QueryUniformLocs 中补充：
outLocs.uClutOffset = gl.GetUniformLocation(program, "u_clutOffset");
// (c) BindAndApplyUniforms 中补充参数级去重提交：
if (loc.uClutOffset >= 0 && (forceAll || s.clutCsaOffset != p.clutCsaOffset))
{
    gl.Uniform1ui(loc.uClutOffset, p.clutCsaOffset);
}
// (d) gs_gl_hw_backend.cpp 填 GSGlBatchUniformParams 时设置：
// params.clutCsaOffset = (static_cast<uint32_t>(key.csa) * 16u) & 0xFFu;
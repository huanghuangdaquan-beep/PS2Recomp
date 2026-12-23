// === 完整替换：原 192-193 行 `if (st.prim.tme) return Reject(GSDx11RejectReason::TextureEnabled);` ===
// 需要将 texEvalOut (GSDx11TexEvalResult*) 随 GSDx11EvalResult 返回给后端用于合批键与采样镜像同步。

if (st.prim.tme)
{
    ps2x::gs::dx11::GSDx11TexEvalInput texIn{};
    texIn.enableTextures = evalCtx.enableTextures; // 来自 GSDx11Config::enableTextures（默认 false）
    texIn.state = st;
    texIn.targetPages = evalCtx.targetPagesMask;
    texIn.zPages = evalCtx.zPagesMask;
    texIn.hwOwnedPages = evalCtx.hwOwnedPagesMask;
    texIn.batchColorPages = evalCtx.batchColorPagesMask;
    texIn.batchZPages = evalCtx.batchZPagesMask;
    texIn.clutGen = evalCtx.currentClutGen;

    const ps2x::gs::dx11::GSDx11TexEvalResult texRes =
        ps2x::gs::dx11::EvaluateDx11TextureSupport(texIn);
    if (!texRes.accepted)
    {
        return Reject(GSDx11RejectReason::TextureEnabled);
    }

    result.textureAccepted = true;
    result.texEval = texRes;
}
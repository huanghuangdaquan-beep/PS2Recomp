// === 完整替换块 1：替换原第 207 行深度门 `if (!gs.zbuf.zmask || test.ztst != 1u)` ===
{
    ps2x::gs::dx11::GSDx11DepthEvalInput depthIn{};
    depthIn.enableHwDepth = evalCtx.enableHwDepth;
    depthIn.usingHwRtPath = evalCtx.usingHwRtPath;
    depthIn.hasValidDsv = evalCtx.hasValidDsv;
    depthIn.zOverlapsColorTarget = evalCtx.zOverlapsColorTarget;
    depthIn.depthConvention = evalCtx.depthConvention;
    depthIn.state = st;

    const ps2x::gs::dx11::GSDx11DepthMapping depthMap =
        ps2x::gs::dx11::MapPs2DepthToD3D11(depthIn);
    if (evalCtx.diagCounters)
    {
        evalCtx.diagCounters->Record(evalCtx.diagEnabled, depthMap.rejectReason);
    }
    if (!depthMap.supported)
    {
        return Reject(GSDx11RejectReason::ZWriteOrTest);
    }
    result.depthMapping = depthMap;
}

// === 完整替换块 2：替换原第 227-238 行混合准入 ===
{
    ps2x::gs::dx11::GSDx11BlendEvalInput blendIn{};
    blendIn.enableHwBlend = evalCtx.enableHwBlend;
    blendIn.usingHwRtPath = evalCtx.usingHwRtPath;
    blendIn.supportsDualSourceBlend = evalCtx.supportsDualSourceBlend;
    // 无纹理时直接检查批次内顶点的 a <= 0x80；带纹理时在未证明纹素 Alpha <= 0x80 前保守置 false。
    blendIn.sourceAlphaProvenLe128 =
        (!st.prim.tme) && ps2x::gs::dx11::AreBatchVertexAlphasLe128(batch);
    blendIn.state = st;

    const ps2x::gs::dx11::GSDx11BlendMapping blendMap =
        ps2x::gs::dx11::MapPs2BlendToD3D11(blendIn);
    if (evalCtx.diagCounters)
    {
        evalCtx.diagCounters->Record(evalCtx.diagEnabled, blendMap.rejectReason);
    }
    if (!blendMap.supported)
    {
        return Reject(GSDx11RejectReason::AbeUnsupported);
    }
    result.blendMapping = blendMap;
}
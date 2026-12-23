const bool gUseDirectDecodedTex = config_.enableTexMirrorLayout && config_.enableTextureSampling &&
                                      gSt.prim.tme && !gIsIndexed;
    ID3D11ShaderResourceView *gDirectTexSrv = nullptr;
    if (gUseDirectDecodedTex)
    {
        if (!nonIndexedTex_ || !nonIndexedTex_->Ready()) return false;
        gDirectTexSrv = nonIndexedTex_->EnsureTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight,
                                                     static_cast<uint32_t>(vramWriteEpoch_));
        if (gDirectTexSrv == nullptr) return false;
    }
    else if (config_.enableTextureSampling && !gIsIndexed)
    {
        gDirectTexSrv = vram_->TexSrv();
    }
    // ...
    ID3D11ShaderResourceView *srvs[4] = {gClutSrv, gDirectTexSrv, gIdxSrv, nullptr};
    // ... 两处 FillCbFromBatch 调用末位参数均改为：
    // FillCbFromBatch(cb, ..., gIsIndexed, <edgeCov>, gUseDirectDecodedTex,
    //                 config_.enableSwizzleC16, config_.enableSwizzleZ32, config_.enableZ32Depth);
// === 函数级补丁建议：processVIF1Data 顶部误吞块移除 + DIRECT/DIRECTHL 内严格兑现 ===
// 1. 删除 processVIF1Data 主循环顶部「m_vif1PendingPath2ImageQwc != 0 且下一条非 DIRECT 时吞掉后续 qword」的代码块。
//    主循环直接正常解码当前 32-bit VIFcode（NOP / UNPACK / MSCAL / FLUSH / DIRECT / DIRECTHL 等）。
// 2. 仅在 DIRECT (0x50) / DIRECTHL (0x51) 分支内执行以下续传兑现与剩余欠账更新：

void ProcessVif1DirectPayloadSafe(const uint8_t *payloadBytes,
                                  uint32_t qwCount,
                                  ps2x::vif1::Vif1Path2ImageDebt &imageDebt,
                                  ps2x::vif1::Vif1IsolatedTraceRing &traceRing,
                                  uint32_t streamPos,
                                  uint32_t opcode,
                                  void (*submitSyntheticImageFn)(void *ctx, const uint8_t *data, uint32_t qwc),
                                  uint32_t (*submitGifPacketsAndReturnRemainingImageQwcFn)(void *ctx,
                                                                                           const uint8_t *data,
                                                                                           uint32_t qwc),
                                  void *callbackCtx)
{
    traceRing.Record(streamPos, opcode, qwCount, imageDebt.pendingQwc);

    if (!payloadBytes || qwCount == 0u)
        return;

    uint32_t offsetQw = 0u;
    if (imageDebt.pendingQwc > 0u)
    {
        const uint32_t chunkQw = imageDebt.ConsumeContinuationInDirect(qwCount);
        if (chunkQw > 0u && submitSyntheticImageFn)
        {
            submitSyntheticImageFn(callbackCtx, payloadBytes, chunkQw);
        }
        offsetQw += chunkQw;
    }

    if (offsetQw < qwCount && submitGifPacketsAndReturnRemainingImageQwcFn)
    {
        const uint32_t remainPacketQw = qwCount - offsetQw;
        const uint32_t newPendingImgQw = submitGifPacketsAndReturnRemainingImageQwcFn(
            callbackCtx,
            payloadBytes + static_cast<size_t>(offsetQw) * 16u,
            remainPacketQw);
        imageDebt.RecordRemainingImageQwc(newPendingImgQw);
    }
}

// === 函数级补丁建议：FLUSH / FLUSHE / FLUSHA 严格分流（禁止解释循环内自旋忙等） ===
void ExecuteVif1FlushCommandSafe(ps2x::vif1::Vif1FlushKind kind,
                                 void (*waitVu1ViaWorkerQueueFn)(void *ctx),
                                 void (*waitGifPath12ViaWorkerQueueFn)(void *ctx),
                                 void (*waitGifPath3ViaWorkerQueueFn)(void *ctx),
                                 void *callbackCtx)
{
    const ps2x::vif1::Vif1FlushWaitSpec spec = ps2x::vif1::ResolveVif1FlushWaitSpec(kind);
    if (spec.waitVu1 && waitVu1ViaWorkerQueueFn)
        waitVu1ViaWorkerQueueFn(callbackCtx);
    if (spec.waitPath1And2 && waitGifPath12ViaWorkerQueueFn)
        waitGifPath12ViaWorkerQueueFn(callbackCtx);
    if (spec.waitPath3 && waitGifPath3ViaWorkerQueueFn)
        waitGifPath3ViaWorkerQueueFn(callbackCtx);
}
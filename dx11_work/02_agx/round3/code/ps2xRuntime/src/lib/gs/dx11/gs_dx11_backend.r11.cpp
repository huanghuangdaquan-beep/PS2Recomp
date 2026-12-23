// =============================================================================
// 补丁块：Submit() 合批累积与 FlushMergedBatchLocked() 发射（替换原单图元 Draw(4u, 0u)）
// 前提：GSDx11Backend 持有成员：
//   GSDx11BatchAccumulator batcher_;
//   GSDx11BatchVertexRing batchRing_;
//   GSDx11ParamDedup paramDedup_;
//   GSDx11RasterPath activeRasterPath_ = GSDx11RasterPath::HwRt; // 或 UavSoft
// =============================================================================
void GSDx11Backend::EnqueueAcceptedPrimitiveLocked(const GSPrimitiveBatch &batch,
                                                   uint8_t alphaKind,
                                                   uint64_t clutEpoch,
                                                   uint64_t texCacheEpoch)
{
    const GSDx11ClippedBox clipped = GSDx11BatchAccumulator::ComputeClippedBbox(batch);
    if (!clipped.valid)
    {
        batcher_.RecordCulledPrimitive(cfg_.enableDiagnostics);
        return;
    }

    const GSDx11BatchKey key = GSDx11BatchAccumulator::BuildBatchKey(batch, alphaKind, clutEpoch, texCacheEpoch);
    const uint32_t neededVerts = (batch.state.prim.type == GS_PRIM_SPRITE) ? 6u : 3u;

    if (!batcher_.CanMerge(key, clipped, neededVerts, activeRasterPath_))
    {
        const bool stateChanged = (!batcher_.Empty() && batcher_.Key() != key);
        const bool uavOverlap = (!stateChanged && activeRasterPath_ == GSDx11RasterPath::UavSoft);
        batcher_.RecordSplitReason(stateChanged, uavOverlap, cfg_.enableDiagnostics);
        FlushMergedBatchLocked();
        if (deviceLost_)
        {
            cpu_->Submit(batch);
            return;
        }
    }

    batcher_.AppendPrimitive(batch, key, clipped, activeRasterPath_, cfg_.enableDiagnostics);
}

void GSDx11Backend::FlushMergedBatchLocked()
{
    if (batcher_.Empty() || deviceLost_ || !device_ || !device_->Device() || !device_->Context())
    {
        batcher_.Reset();
        return;
    }

    ID3D11Device *dev = device_->Device();
    ID3D11DeviceContext *ctx = device_->Context();
    const GSDx11BatchKey &k = batcher_.Key();
    const GSDx11ClippedBox &box = batcher_.BatchBox();

    // 1) 按本批精确 bbox 标脏与排空（复用第 10 轮 SyncAndPushBatchPagesLocked，不在每图元做 Flush/Sync）
    const GSDx11Bbox legacyBox{box.valid, box.minX, box.minY, box.maxX, box.maxY};
    const GSDx11PageSet batchColorPages = EstimateTargetPages(k.fbp * 32u, k.fbw, k.fpsm, legacyBox);
    const GSDx11PageSet batchZPages =
        (k.zte != 0u) ? EstimateTargetPages(k.zbp * 32u, k.fbw, k.zpsm, legacyBox) : GSDx11PageSet{};
    const GSDx11PageSet batchTexPages{};
    SyncAndPushBatchPagesLocked(batchColorPages, batchZPages, batchTexPages);

    // 2) 上传整批共享常量槽（1 次 Map(DISCARD) 供整批所有图元复用）
    GSDx11BatchConstants cb{};
    cb.rtWidth = static_cast<float>(k.fbw * 64u);
    cb.rtHeight = static_cast<float>(std::max<uint32_t>(256u, static_cast<uint32_t>(k.scissorY1) + 1u));
    cb.fst = k.fst;
    cb.tme = k.tme;
    cb.tfx = k.tfx;
    cb.tcc = k.tcc;
    cb.ate = k.ate;
    cb.atst = k.atst;
    cb.aref = k.aref;
    cb.afail = k.afail;
    cb.fge = k.fge;
    cb.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    cb.alphaKind = k.alphaKind;
    cb.alphaFix = k.alphaFix;
    cb.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    cb.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    cb.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    cb.zScale = 1.0f / 16777215.0f;

    if (!batchRing_.UploadBatchConstants(ctx, cb))
    {
        OnDeviceLost("UploadBatchConstants failed");
        batcher_.Reset();
        return;
    }

    // 3) 上传整批顶点流（16B 对齐；显式溢出走 drawSpillVb_，绝不越界回绕）
    const auto &verts = batcher_.Vertices();
    const uint32_t totalBytes = static_cast<uint32_t>(verts.size() * sizeof(GSDx11BatchVertex));
    ID3D11Buffer *vbPtr = nullptr;
    uint32_t vbOffset = 0u;
    bool hadOverflow = false;

    GSDx11RingStatus st = batchRing_.Upload(
        dev, ctx, verts.data(), totalBytes, GSDx11BatchVertexRing::kMinAlignment, vbPtr, vbOffset);
    if (st == GSDx11RingStatus::Overflow)
    {
        hadOverflow = true;
        st = batchRing_.UploadSpill(dev, ctx, verts.data(), totalBytes, vbPtr, vbOffset);
    }
    if (st != GSDx11RingStatus::Ok)
    {
        OnDeviceLost("GSDx11BatchVertexRing upload failed");
        batcher_.Reset();
        return;
    }

    // 4) 参数级绑定去重并执行单次批量 Draw（取代原每图元 Draw(4u, 0u)）
    paramDedup_.SetConstantBuffer0(ctx, batchRing_.ConstantBuffer());
    paramDedup_.SetVertexBuffer0(ctx, vbPtr, static_cast<uint32_t>(sizeof(GSDx11BatchVertex)), vbOffset);
    paramDedup_.SetViewport(ctx, cb.rtWidth, cb.rtHeight);
    paramDedup_.SetScissorRect(ctx,
                               static_cast<int32_t>(k.scissorX0),
                               static_cast<int32_t>(k.scissorY0),
                               static_cast<int32_t>(k.scissorX1) + 1,
                               static_cast<int32_t>(k.scissorY1) + 1);

    if (activeRasterPath_ == GSDx11RasterPath::HwRt)
    {
        paramDedup_.SetInputLayoutAndTopology(ctx, hwBatchInputLayout_.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->Draw(static_cast<UINT>(verts.size()), 0u);
    }
    else
    {
        const uint32_t instCount = static_cast<uint32_t>(batcher_.UavBoxes().size());
        paramDedup_.SetInputLayoutAndTopology(ctx, uavInputLayout_.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->DrawInstanced(4u, instCount, 0u, 0u);
    }

    gpuColor_.merge(batchColorPages);
    if (batchZPages.any())
    {
        gpuZ_.merge(batchZPages);
    }
    vram_->UnbindUav();

    batcher_.RecordFlushedBatch(hadOverflow, cfg_.enableDiagnostics);
    batcher_.Reset();
}
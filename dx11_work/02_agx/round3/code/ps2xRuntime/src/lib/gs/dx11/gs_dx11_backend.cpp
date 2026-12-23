// =============================================================================
// 补丁块 A：替换匿名命名空间内的 EstimateTargetPages，并新增 EstimateFallbackBox
// =============================================================================
namespace
{
// 线性字节布局下按图元真实 bbox [minX..maxX] x [minY..maxY] 逐扫描行精确求交 8KB 页。
// 颜色页（baseBlocks = fbp * 32, psm = frame.psm）与深度页（baseBlocks = zbp * 32, psm = zbuf.psm）
// 由调用方分别传入，确保小三角形不再按整帧宽 fbw*64*bpp 污染大片页集。
GSDx11PageSet EstimateTargetPages(uint32_t baseBlocks,
                                  uint32_t fbw,
                                  uint8_t psm,
                                  const GSDx11Bbox &box) noexcept
{
    if (!box.valid || fbw == 0u || box.maxX < box.minX || box.maxY < box.minY)
    {
        return {};
    }

    const uint32_t bpp =
        (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
    const uint32_t stridePx = fbw * 64u;
    const uint32_t strideBytes = stridePx * bpp;
    const uint32_t baseByte = baseBlocks * 256u;

    const uint32_t minX = (box.minX > 0) ? static_cast<uint32_t>(box.minX) : 0u;
    const uint32_t maxX = std::min<uint32_t>(static_cast<uint32_t>(box.maxX), stridePx - 1u);
    const uint32_t minY = (box.minY > 0) ? static_cast<uint32_t>(box.minY) : 0u;
    const uint32_t maxY = static_cast<uint32_t>(box.maxY);
    if (maxX < minX)
    {
        return {};
    }

    const uint32_t spanBytes = (maxX - minX + 1u) * bpp;
    const uint32_t rows = maxY - minY + 1u;

    // 快速路径：当图元横向已覆盖整行宽度（或距整行不足 1 页跨度且跨多行），直接单次计算连续区间
    if (spanBytes >= strideBytes)
    {
        const uint32_t startByte = baseByte + minY * strideBytes;
        return GSDx11PageSet::pagesForRect(startByte, rows * strideBytes);
    }

    // 精确扫描行求交：仅标记每行 [minX..maxX] 实际落入的 8KB 页
    GSDx11PageSet result{};
    const uint32_t rowBaseX = minX * bpp;
    for (uint32_t y = minY; y <= maxY; ++y)
    {
        const uint32_t rowStart = baseByte + y * strideBytes + rowBaseX;
        const GSDx11PageSet rowPages = GSDx11PageSet::pagesForRect(rowStart, spanBytes);
        result.merge(rowPages);
    }
    return result;
}

// 为 CPU 回退图元构造保守但不越过 scissor 的 bbox：
// 1) 若顶点数有效且坐标有限，取顶点包络并与 GSScissorReg 求交；
// 2) 若图元类型/坐标异常无法可靠估界，退回整个 GSScissorReg 矩形（仍显著窄于 4 MiB 全量标脏），
//    确保绝不漏传任何 CPU 回退像素。
GSDx11Bbox EstimateFallbackBox(const GSPrimitiveBatch &batch) noexcept
{
    const GSScissorReg &sc = batch.state.context.scissor;
    const int32_t scX0 = static_cast<int32_t>(sc.x0);
    const int32_t scY0 = static_cast<int32_t>(sc.y0);
    const int32_t scX1 = static_cast<int32_t>(sc.x1);
    const int32_t scY1 = static_cast<int32_t>(sc.y1);

    GSDx11Bbox box{};
    if (scX1 < scX0 || scY1 < scY0)
    {
        box.valid = false;
        return box;
    }

    const uint8_t count = std::min<uint8_t>(batch.vertexCount, 3u);
    if (count == 0u)
    {
        box.valid = true;
        box.minX = scX0;
        box.minY = scY0;
        box.maxX = scX1;
        box.maxY = scY1;
        return box;
    }

    float minXf = batch.vertices[0].x;
    float maxXf = batch.vertices[0].x;
    float minYf = batch.vertices[0].y;
    float maxYf = batch.vertices[0].y;
    bool allFinite = std::isfinite(minXf) && std::isfinite(minYf);

    for (uint8_t i = 1u; i < count; ++i)
    {
        const float vx = batch.vertices[i].x;
        const float vy = batch.vertices[i].y;
        if (!std::isfinite(vx) || !std::isfinite(vy))
        {
            allFinite = false;
            break;
        }
        minXf = std::min(minXf, vx);
        maxXf = std::max(maxXf, vx);
        minYf = std::min(minYf, vy);
        maxYf = std::max(maxYf, vy);
    }

    if (!allFinite)
    {
        box.valid = true;
        box.minX = scX0;
        box.minY = scY0;
        box.maxX = scX1;
        box.maxY = scY1;
        return box;
    }

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minXf)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minYf)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxXf)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxYf)));

    if (bx1 < bx0 || by1 < by0)
    {
        box.valid = false;
        return box;
    }

    box.valid = true;
    box.minX = bx0;
    box.minY = by0;
    box.maxX = bx1;
    box.maxY = by1;
    return box;
}
} // namespace

// =============================================================================
// 补丁块 B：GSDx11Backend 私有状态补充（合入 gs_dx11_backend.h 的私有成员区）
// -----------------------------------------------------------------------------
// bool cpuSubmittedSinceSync_ = false;
// 在以下会经 cpu_ 修改 hostVram_ 的路径置 true：
//   Submit (CPU 回退分支) / UploadImage / BeginTransfer(Local->Local) /
//   ClearFramebuffer(CPU 路径) / WriteVram / LoadClut
// 在 BindAndDrawBatch / Sync / Reset 完成排空后清 false。
// =============================================================================

// =============================================================================
// 补丁块 C：CPU 回退图元标脏逻辑（合入 GSDx11Backend::Submit 的回退分支）
// =============================================================================
void GSDx11Backend::MarkCpuFallbackDirtyPagesLocked(const GSPrimitiveBatch &batch) noexcept
{
    cpuSubmittedSinceSync_ = true;

    const GSContext &ctx = batch.state.context;
    const GSDx11Bbox fbBox = EstimateFallbackBox(batch);
    if (!fbBox.valid)
    {
        return;
    }

    // 颜色目标页（精确 bbox 交集）
    const GSDx11PageSet colorPages =
        EstimateTargetPages(ctx.frame.fbp * 32u, ctx.frame.fbw, ctx.frame.psm, fbBox);
    if (colorPages.any())
    {
        vram_->HostNewer().merge(colorPages);
        gpuColor_.clearSet(colorPages);
    }

    // 深度目标页：保守检查（只要存在有效 zbuf 宽度且未确定屏蔽深度写，即同步标脏深度页，绝不漏传）
    const GSDx11PageSet zPages =
        EstimateTargetPages(ctx.zbuf.zbp * 32u, ctx.frame.fbw, ctx.zbuf.psm, fbBox);
    if (zPages.any())
    {
        vram_->HostNewer().merge(zPages);
        gpuZ_.clearSet(zPages);
    }

    ++vramWriteEpoch_;
}

// =============================================================================
// 补丁块 D：替换 GSDx11Backend::BindAndDrawBatch() 中的 422-423 行无条件同步/上传
// -----------------------------------------------------------------------------
// 旧代码（每图元/每批无条件触发异步 CPU 线程排空 + 全量脏页上传）：
//   if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
//   vram_->PushGpu();
//   vram_->UnbindUav();
//
// 新代码：仅在批次边界且确实存在待排空 CPU 写操作时排空一次 cpu_；
//        仅上传与本批颜色/深度/纹理真正相交的活跃脏页，零无谓往返。
// =============================================================================
void GSDx11Backend::SyncAndPushBatchPagesLocked(const GSDx11PageSet &batchColorPages,
                                                const GSDx11PageSet &batchZPages,
                                                const GSDx11PageSet &batchTexPages)
{
    GSDx11PageSet neededPages = batchColorPages;
    neededPages.merge(batchZPages);
    neededPages.merge(batchTexPages);

    const bool hasHostOverlap = vram_->HostNewer().intersects(neededPages);
    if (cpuSubmittedSinceSync_ && hasHostOverlap)
    {
        // 仅在存在真实 CPU 写后 GPU 读/写交集时排空异步 CPU 后端，保留异步 GS 线程语义
        if (cpu_)
        {
            cpu_->Flush();
            cpu_->Sync(GSSyncReason::Finish);
        }
        cpuSubmittedSinceSync_ = false;
    }

    if (hasHostOverlap)
    {
        vram_->PushGpuPages(neededPages);
    }
}
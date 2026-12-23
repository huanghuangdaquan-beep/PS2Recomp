// === 1. 成员变量与初始化（加入 GSCpuBackend） ===
// #include "gs_cpu_opt_helpers.h"
// 成员：
//   ps2x::gs::cpu::GSCpuOptConfig m_optConfig{};
//   ps2x::gs::cpu::GSCpuPageMask512 m_pendingWritePages{};
//   ps2x::gs::cpu::GSCpuPageMask512 m_pendingReadPages{};
//   uint32_t m_pendingMinY = 0xFFFFFFFFu;
//   uint32_t m_pendingMaxY = 0u;
//   std::vector<GSPrimitiveBatch> m_pendingBatchPool; // 复用容量，不在每图元堆分配
//
// 在 Initialize(...) 中调用一次：
//   m_optConfig = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
//   if (m_optConfig.envRasterParticipants > 0u)
//       m_rasterParticipants = m_optConfig.envRasterParticipants;
//   m_pendingBatchPool.reserve(ps2x::gs::cpu::kCpuMaxPendingBatchPrims);
//   m_pendingWritePages.Clear();
//   m_pendingReadPages.Clear();

// === 2. 函数级替换：SetRasterThreads / RasterParticipants（原 1044-1050 行） ===
void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}

uint32_t GSCpuBackend::RasterParticipants() const noexcept
{
    const uint32_t effective =
        (m_rasterParticipants > 0u) ? m_rasterParticipants : m_optConfig.envRasterParticipants;
    return ps2x::gs::cpu::ResolveRasterParticipantsCount(effective);
}

// === 3. 函数级优化：QueuePrimitive 热路径（原 1057 行起） ===
// 当 m_optConfig.enableFastPageBitsetQueue == false 时走既有 PageSpan 逻辑（100% 可回滚）；
// 开启后用 O(1) 512-bit 位图做读写/写写冲突判定并复用 m_pendingBatchPool 容量。
void GSCpuBackend::QueuePrimitiveFastUnlocked(const GSPrimitiveBatch &batch,
                                              const ps2x::gs::cpu::GSCpuPageMask512 &writePages,
                                              const ps2x::gs::cpu::GSCpuPageMask512 &readPages,
                                              uint32_t primMinY,
                                              uint32_t primMaxY)
{
    const bool hazard =
        m_pendingWritePages.Intersects(writePages) ||
        m_pendingWritePages.Intersects(readPages) ||
        m_pendingReadPages.Intersects(writePages);

    if (hazard || m_pendingBatchPool.size() >= ps2x::gs::cpu::kCpuMaxPendingBatchPrims)
    {
        FlushPendingUnlocked(FlushReason::Other);
    }

    m_pendingBatchPool.push_back(batch);
    m_pendingWritePages.UnionWith(writePages);
    m_pendingReadPages.UnionWith(readPages);
    if (primMinY < m_pendingMinY)
        m_pendingMinY = primMinY;
    if (primMaxY > m_pendingMaxY)
        m_pendingMaxY = primMaxY;
}

// === 4. 函数级优化：FlushPendingUnlocked 粒度门槛与分片分发 ===
// 小批 / 低高度图元直接内联光栅，避免 2C/4T 上无效的线程唤醒与屏障开销；
// 大批按参与者数水平条带分片并复用池容量（clear 不缩容）。
void GSCpuBackend::FlushPendingPoolUnlocked(FlushReason reason)
{
    (void)reason;
    if (m_pendingBatchPool.empty())
        return;

    const uint32_t primCount = static_cast<uint32_t>(m_pendingBatchPool.size());
    const uint32_t spanHeight =
        (m_pendingMaxY >= m_pendingMinY) ? (m_pendingMaxY - m_pendingMinY + 1u) : 0u;
    const uint32_t participants = RasterParticipants();

    const bool useParallelSlices =
        (participants > 1u) &&
        (primCount >= ps2x::gs::cpu::kCpuParallelMinPrims) &&
        (spanHeight >= ps2x::gs::cpu::kCpuParallelMinHeight);

    if (!useParallelSlices)
    {
        for (const GSPrimitiveBatch &prim : m_pendingBatchPool)
        {
            RasterizePrimitiveUnlocked(prim);
        }
    }
    else
    {
        // Horizontal stripe sharding: slice k owns scanlines y where (y % participants) == k.
        // Delegates to existing worker pool without allocating per-primitive vectors.
        DispatchParallelScanlineStripesUnlocked(
            m_pendingBatchPool.data(),
            primCount,
            m_pendingMinY,
            m_pendingMaxY,
            participants);
    }

    // Preserve vector capacity across frames (zero per-batch heap reallocations).
    m_pendingBatchPool.clear();
    m_pendingWritePages.Clear();
    m_pendingReadPages.Clear();
    m_pendingMinY = 0xFFFFFFFFu;
    m_pendingMaxY = 0u;
}
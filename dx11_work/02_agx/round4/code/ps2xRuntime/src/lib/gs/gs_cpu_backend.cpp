// === 补丁落点 1：文件顶部 include 区新增 ===
#include "gs_cpu_dirty_present.h"
#include "gs_cpu_opt_helpers.h"

namespace
{
    // 将 FRAME/DISPFB 的 page 基址统一转换为 GSCpuDirtyPresentCache 约定的 block 基址（1 page = 32 blocks）
    inline uint32_t FramePageToBlocks(uint32_t fbpPages) noexcept
    {
        return fbpPages << 5u;
    }

    // 计算图元批次在 framebuffer 坐标系下受 scissor 约束的保守脏行范围 [outY0, outY1]
    bool ComputeBatchDirtyRowRange(const GSPrimitiveBatch &batch,
                                   uint32_t &outY0,
                                   uint32_t &outY1) noexcept
    {
        const uint32_t scay0 = static_cast<uint32_t>(batch.state.scissor.scay0);
        const uint32_t scay1 = static_cast<uint32_t>(batch.state.scissor.scay1);
        if (scay0 > scay1)
            return false;

        // 若批内无顶点列表可直接裁剪，或为全屏图元，保守使用 scissor 垂直范围
        if (batch.vertices.empty())
        {
            outY0 = scay0;
            outY1 = scay1;
            return true;
        }

        int32_t minY = static_cast<int32_t>(scay1);
        int32_t maxY = static_cast<int32_t>(scay0);
        const int32_t ofy = static_cast<int32_t>(batch.state.xyoffset.ofy);
        for (const auto &v : batch.vertices)
        {
            // XYZ 坐标为 12.4 定点数，减去 XYOFFSET 后右移 4 位得到整数像素行
            const int32_t py = (static_cast<int32_t>(v.y) - ofy) >> 4;
            if (py < minY)
                minY = py;
            if (py > maxY)
                maxY = py;
        }

        const int32_t clampedY0 = std::max<int32_t>(minY, static_cast<int32_t>(scay0));
        const int32_t clampedY1 = std::min<int32_t>(maxY, static_cast<int32_t>(scay1));
        if (clampedY0 > clampedY1)
            return false;

        outY0 = static_cast<uint32_t>(clampedY0);
        outY1 = static_cast<uint32_t>(clampedY1);
        return true;
    }
} // namespace

// === 补丁落点 2：GSCpuBackend::InitializeNow（在 m_vram/m_vramSize 赋值后、ResetUnlocked 前插入） ===
void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_vram = vram;
    m_vramSize = vramSize;

    // 一次解析所有 CPU 优化开关与运行期 AVX2 探针（避免热路径 getenv 与重复 CPUID）
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    m_cpuFastQueue = optCfg.enableFastPageBitsetQueue;
    m_cpuAvx2 = optCfg.enableAvx2SpanFill; // 仅当编译期开 AVX2 + PS2X_CPU_AVX2=1 + CPUID/XCR0 通过时为 true
    m_cpuOptRasterParticipants = optCfg.envRasterParticipants;
    m_cpuUmaThreadCap = ps2x::gs::cpu::ParseCpuOptBoolEnvOnce("PS2X_CPU_UMA_THREAD_CAP", false);

    // 初始化脏行 Present 缓存（PS2X_CPU_DIRTY_PRESENT 默认 OFF）
    if (!m_dirtyPresent)
        m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
    m_dirtyPresent->ConfigureFromEnv();

    ResetUnlocked();
}

// === 补丁落点 3：GSCpuBackend::ResetUnlocked（函数末尾插入） ===
    // 复位时清空所有脏行槽位，防止旧帧像素跨 Reset 泄漏
    if (m_dirtyPresent)
        m_dirtyPresent->InvalidateAll();

// === 补丁落点 4：GSCpuBackend::RasterParticipants（完整替换函数体） ===
uint32_t GSCpuBackend::RasterParticipants() const
{
    // 新路径（opt-in）：仅当用户设置了 PS2X_GS_RASTER_THREADS 或显式开启 PS2X_CPU_UMA_THREAD_CAP=1 时，
    // 才走 2C4T/UMA 友好的 ResolveRasterParticipantsCount（i3-4170 上默认 2 参与者，避免挤占 EE/VIF1）。
    if (m_cpuOptRasterParticipants > 0u || m_cpuUmaThreadCap)
    {
        const uint32_t req = (m_rasterParticipants > 0u) ? m_rasterParticipants : m_cpuOptRasterParticipants;
        return ps2x::gs::cpu::ResolveRasterParticipantsCount(req);
    }

    // 旧路径默认行为：完全保持现有 m_rasterParticipants / PS2X_GS_THREADS / (hw - 2) 口径不变
    if (m_rasterParticipants > 0u)
        return m_rasterParticipants;

    static const uint32_t legacyDefault = []() -> uint32_t
    {
        if (const char *env = std::getenv("PS2X_GS_THREADS"); env && env[0] != '\0')
        {
            const unsigned long parsed = std::strtoul(env, nullptr, 10);
            if (parsed >= 1ul)
                return static_cast<uint32_t>(std::min<unsigned long>(parsed, 16ul));
        }
        const uint32_t hw = std::thread::hardware_concurrency();
        return hw > 2u ? (hw - 2u) : 1u;
    }();
    return legacyDefault;
}

// === 补丁落点 5：全写口标脏（分别插入对应函数内，m_dirtyPresent->IsEnabled() 为 false 时 O(1) 返回） ===

// 5a. SubmitNow 末尾（提交图元后标脏对应 framebuffer 行带）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        uint32_t y0 = 0u;
        uint32_t y1 = 0u;
        if (ComputeBatchDirtyRowRange(batch, y0, y1))
        {
            m_dirtyPresent->MarkFrameRowsDirty(
                FramePageToBlocks(static_cast<uint32_t>(batch.state.frame.fbp)),
                static_cast<uint32_t>(batch.state.frame.fbw),
                static_cast<uint8_t>(batch.state.frame.psm),
                y0,
                y1);
        }
    }

// 5b. ClearFramebufferNow（清屏完成返回 true 前；同时展示全通道整页 CT32 的安全 AVX2 落点）
    // 说明：仅当 PSMCT32、fbmsk == 0 且清屏覆盖整块连续 page 区域时，由于所有 32-bit word 值相同，
    // swizzle 映射为双射，可直接对连续 VRAM 页调用 FillCt32Span32（非整页或有掩码仍走原逐像素写）。
    if (context.frame.psm == GS_PSM_CT32 && context.frame.fbmsk == 0u &&
        m_vram != nullptr && m_cpuAvx2)
    {
        const uint32_t fbwPages = std::max<uint32_t>(1u, static_cast<uint32_t>(context.frame.fbw));
        const uint32_t clearW = static_cast<uint32_t>(context.scissor.scax1) + 1u;
        const uint32_t clearH = static_cast<uint32_t>(context.scissor.scay1) + 1u;
        const bool isFullAlignedPages =
            context.scissor.scax0 == 0u && context.scissor.scay0 == 0u &&
            clearW == fbwPages * 64u && (clearH % 32u) == 0u;
        if (isFullAlignedPages)
        {
            const uint32_t startByte = static_cast<uint32_t>(context.frame.fbp) * 8192u;
            const uint32_t totalBytes = fbwPages * (clearH / 32u) * 8192u;
            if (startByte < m_vramSize && totalBytes <= m_vramSize - startByte)
            {
                ps2x::gs::cpu::FillCt32Span32(
                    reinterpret_cast<uint32_t *>(m_vram + startByte),
                    totalBytes / 4u,
                    rgba,
                    m_cpuAvx2);
            }
        }
    }
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        const uint32_t y0 = static_cast<uint32_t>(context.scissor.scay0);
        const uint32_t y1 = static_cast<uint32_t>(context.scissor.scay1);
        if (y0 <= y1)
        {
            m_dirtyPresent->MarkFrameRowsDirty(
                FramePageToBlocks(static_cast<uint32_t>(context.frame.fbp)),
                static_cast<uint32_t>(context.frame.fbw),
                static_cast<uint8_t>(context.frame.psm),
                y0,
                y1);
        }
    }

// 5c. UploadImageNow（Host->Local 传输写 VRAM 后）与 PerformLocalToLocalTransfer（Local->Local 写后）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled() && m_transfer.rrh > 0u)
    {
        // BITBLTBUF.DBP 本身以 block 为单位，直接传入 MarkFrameRowsDirty
        const uint32_t y0 = static_cast<uint32_t>(m_transfer.dsay);
        const uint32_t y1 = y0 + static_cast<uint32_t>(m_transfer.rrh) - 1u;
        m_dirtyPresent->MarkFrameRowsDirty(
            static_cast<uint32_t>(m_transfer.dbp),
            static_cast<uint32_t>(m_transfer.dbw),
            static_cast<uint8_t>(m_transfer.dpsm),
            y0,
            y1);
    }

// 5d. WriteVramUnlocked（单像素写 VRAM 后）
    if (m_dirtyPresent && m_dirtyPresent->IsEnabled())
    {
        m_dirtyPresent->MarkSinglePixelDirty(psm, base, bw, x, y);
    }

// === 补丁落点 6：PresentFromLocalMemory（脏行解码与线性背景 AVX2 填充闭环） ===
// 插入位置：PresentFromLocalMemory 内，解析完 request 的主显示缓冲 (frame, width, height, dbx, dby, smode2, bgcolor, pmode) 后，
// 在调用原有 CopyFrameToHostRgba 之前插入；命中脏行缓存时直接返回，未命中或关闭时无缝走原全帧路径。
    if (!m_async && m_dirtyPresent && m_dirtyPresent->IsEnabled() &&
        m_vram != nullptr && width > 0u && height > 0u)
    {
        ps2x::gs::cpu::GSCpuPresentCacheKey key{};
        key.fbp = FramePageToBlocks(static_cast<uint32_t>(frame.fbp));
        key.fbw = static_cast<uint32_t>(frame.fbw);
        key.psm = static_cast<uint8_t>(frame.psm);
        key.alphaNormalize = preserveAlpha ? 0u : 1u;
        key.dualCrt = isDualCrt ? 1u : 0u;
        key.interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
        key.dbx = sourceOriginX;
        key.dby = sourceOriginY;
        key.width = width;
        key.height = height;
        key.hostWidth = width;
        key.hostHeight = height;
        key.bgcolor = request.bgcolor;
        key.pmode = request.pmode;

        ps2x::gs::cpu::GSDirtyScanlineMask rowsToDecode{};
        auto *slot = m_dirtyPresent->BeginPresentSlot(key, rowsToDecode);
        if (slot != nullptr)
        {
            // 仅解码脏行；未脏行直接复用 slot->rgba 中缓存的上一帧解码结果
            const uint32_t strideBytes = width * 4u;
            const uint32_t baseBlocks = key.fbp;
            const uint32_t fbwUnits = std::max<uint32_t>(1u, key.fbw);
            const uint32_t psm = key.psm;

            for (uint32_t y = 0u; y < height; ++y)
            {
                if (!rowsToDecode.TestRow(y))
                    continue;

                uint32_t *dstRow = reinterpret_cast<uint32_t *>(slot->rgba.data() + static_cast<size_t>(y) * strideBytes);
                if (!hasDisplayBuffer)
                {
                    // 线性 host RGBA 缓冲：安全走 AVX2/标量 FillCt32Span32 填充背景色
                    ps2x::gs::cpu::FillCt32Span32(dstRow, width, bgRgba32, m_cpuAvx2);
                    continue;
                }

                const uint32_t srcY = sourceOriginY + y;
                for (uint32_t x = 0u; x < width; ++x)
                {
                    uint32_t rgba = ReadVramUnlocked(psm, baseBlocks, fbwUnits, sourceOriginX + x, srcY);
                    if (!preserveAlpha)
                        rgba |= 0xFF000000u;
                    dstRow[x] = rgba;
                }
            }

            PresentationFrame outFrame{};
            outFrame.width = width;
            outFrame.height = height;
            outFrame.pixels = slot->rgba; // 保持 slot 持久化，返回帧拷贝给前端（与原接口语义完全一致）
            return outFrame;
        }
    }
    // 开关关闭、隔行场模式（interlaceMode==1）或异步模式均直接落回原 CopyFrameToHostRgba 全帧路径
```

## 3) VIF1 `ProcessVif1DirectPayloadSafe` / FLUSH 分流与两枚守卫头裁决

### 3.1 现状核查与裁决
1. **`ProcessVif1DirectPayloadSafe`**：**不接线，现状解释循环内联处理即可，守卫头预留。**
   - 仓库 `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp` 已完整内联 R15 语义：
     -
WebChannel 会话已建立并关闭 (SID=FoNE2A...GM9g)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_0a0bcd3d0dd2e87a requestId=r_50667b99314c3e46 responseId=rc_928a953e48d05ad6
生成遥测: 出 7.1K tok · 解码 14.4 t/s (峰值 42) · 端到端 11.5 t/s · 首字 85.7s · 总 612.3s
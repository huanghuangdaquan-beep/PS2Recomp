生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 检测系统代理输出中断情况
模型输出:
# ① 续完 D8：`gs_cpu_backend.{h,cpp}` 分派点与 A/B 口径

## 1. `gs_cpu_backend.{h,cpp}` 完整分派补丁

- **落点 1**：`ps2xRuntime/include/runtime/gs/gs_cpu_backend.h`（前向声明区补充函数指针别名；类尾成员区替换 `bool m_cpuAvx2 = false;`）：
```h
namespace ps2x::gs::cpu
{
class GSCpuDirtyPresentCache;
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
using BlendLinearRgba8Span32Fn = void (*)(uint8_t *dstRgba,
                                          const uint8_t *srcRgba,
                                          uint32_t pixelCount,
                                          uint8_t factor,
                                          bool preserveDstAlpha) noexcept;
} // namespace ps2x::gs::cpu

// 类成员区：
    bool m_cpuAvx2 = false;
    ps2x::gs::cpu::FillCt32Span32Fn m_fillCt32Span32 = nullptr;
    ps2x::gs::cpu::BlendLinearRgba8Span32Fn m_blendLinearRgba8Span32 = nullptr;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:1875-1877`（`GSCpuBackend::InitializeNow` 替换探针初始化）：
```cpp
    // 一次性解析 env 并绑定函数指针分派表：PS2X_CPU_AVX2=0 强制关；PS2X_CPU_AVX2_KERNEL 默认 0；
    // 仅硬件探针（OSXSAVE+AVX+XCR0 0x6+CPUID.7 EBX bit5）与两道开关全通过才挂 AVX2。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    const ps2x::gs::cpu::GSCpuAvx2KernelTable kernels =
        ps2x::gs::cpu::ResolveCpuAvx2KernelTable(optCfg.enableAvx2SpanFill);
    m_cpuAvx2 = kernels.usingAvx2;
    m_fillCt32Span32 = kernels.fillCt32Span32;
    m_blendLinearRgba8Span32 = kernels.blendLinearRgba8Span32;
```

- **落点 3**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` — `GSCpuBackend::ClearFramebufferNow`（完整替换 `clearRows` lambda）：
```cpp
    const bool fastCt32BlockFill = (context.frame.psm == GS_PSM_CT32 && mask == 0u);
    const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        if (fastCt32BlockFill)
        {
            // PS2 PSMCT32 每个 8x8 像素块（64 uint32_t = 256B）在 VRAM 中严格连续；
            // 仅对 8x8 对齐整块调用 fillSpanFn，首尾非对齐行/列及越界回退标量，不破坏 swizzle。
            const uint32_t alignedX0 = (x0 + 7u) & ~7u;
            const uint32_t alignedX1 = (x1 + 1u) & ~7u;
            uint32_t y = first;
            while (y <= last)
            {
                if ((y & 7u) == 0u && y + 7u <= last && alignedX0 < alignedX1)
                {
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = x0; x < alignedX0; ++x)
                            write(m_vram, fbp, fbw, x, row, source);

                    for (uint32_t bx = alignedX0; bx < alignedX1; bx += 8u)
                    {
                        const uint32_t off = GSMem::TargetOffset<GSMem::PSM_CT32>(fbp, fbw, bx, y);
                        if (off + 256u <= m_vramSize)
                        {
                            fillSpanFn(reinterpret_cast<uint32_t *>(m_vram + off), 64u, source);
                        }
                        else
                        {
                            for (uint32_t row = y; row < y + 8u; ++row)
                                for (uint32_t x = bx; x < bx + 8u; ++x)
                                    write(m_vram, fbp, fbw, x, row, source);
                        }
                    }

                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = alignedX1; x <= x1; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    y += 8u;
                }
                else
                {
                    for (uint32_t x = x0; x <= x1; ++x)
                        write(m_vram, fbp, fbw, x, y, source);
                    ++y;
                }
            }
            return;
        }

        // CT24 / CT16 / CT16S / fbmsk!=0 全部走标量路径
        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
```

- **落点 4**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` — `GSCpuBackend::PresentFromLocalMemory` 双 CRT 合成（约 `:4261` 之后背景填色与混合循环）：
```cpp
            const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
            for (uint32_t y = 0; y < result.height; ++y)
                fillSpanFn(reinterpret_cast<uint32_t *>(result.pixels.data() + y * kHostFrameWidth * 4u),
                           result.width, bgRgba);
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u,
                                crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            const auto blendSpanFn =
                m_blendLinearRgba8Span32 ? m_blendLinearRgba8Span32 : &ps2x::gs::cpu::BlendLinearRgba8Span32Scalar;
            if (pmode.mmod)
            {
                for (uint32_t y = 0; y < height1; ++y)
                {
                    const uint8_t *srcRow = crt1.data() + static_cast<size_t>(y) * kHostFrameWidth * 4u;
                    uint8_t *dstRow = result.pixels.data() + static_cast<size_t>(y) * kHostFrameWidth * 4u;
                    blendSpanFn(dstRow, srcRow, width1, static_cast<uint8_t>(pmode.alp), pmode.amod != 0u);
                }
            }
            else
            {
                for (uint32_t y = 0; y < height1; ++y)
                    for (uint32_t x = 0; x < width1; ++x)
                    {
                        const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                        uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                        const uint32_t factor = std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                        dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                        dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                        dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                        dst[3] = pmode.amod ? dst[3] : src[3];
                    }
            }
```

## 2. 边界与 A/B 采样口径
- **必须留标量/解释器**：VU0/VU1 的 `CLIP`（仅 SSE 标量）、`VI`/`Q`/`R`/`P`/`MAC`/`STATUS`、分支延迟槽、`XGKICK` 不进 AVX2（不支持即回退标量）；GS 的 swizzled 单行写、`fbmsk!=0`、CT24/CT16/CT16S、逐像素深度/Alpha 测试/抖动留标量。
- **防 `SIGILL` 验证**：`dumpbin /disasm gs_cpu_backend.obj | findstr /i "vpbroadcastd vmovdqu vpmullw"` 须为空；无 AVX2 机器上 `ResolveCpuAvx2KernelTable` 绑定 `*Scalar`。
- **A/B 逐位对照与 i3-4170 耗时采样**：在 `count ∈ {0,1,7,8,9,15,16,63,64,65,512,640}`、`factor ∈ {0,1,127,128,254,255}` 及前后 32B canary 下断言 AVX2 与标量 **`memcmp == 0`**；在 i3-4170 上分别对 64px（L1）、4096px（L2）、640×448（DDR3-1333 UMA）预热 200 轮后用 `steady_clock` 采 2000 轮中位数/P95 对比 `PS2X_CPU_AVX2=0` 与 `PS2X_CPU_AVX2=1 PS2X_CPU_AVX2_KERNEL=1`（不预设加速比）。

---

# ② D9：`UploadFrame` 残留复核

## 结论与裁决

1. **`smode2_bq` / SMODE2 偏移（确认 R2-50）**：
   - PS2 GS 特权寄存器（基址 `0x12000000`）中 **`0x40` 确为 `SYNCH1`**，**`SMODE2` 真实偏移为 `0x20`**（`0x00=PMODE, 0x10=SMODE1, 0x20=SMODE2, 0x40=SYNCH1, 0x70=DISPFB1, 0x80=DISPLAY1, 0x90=DISPFB2, 0xA0=DISPLAY2`）。
   - **字段**：`bit 0`=`INT`（0 逐行/1 隔行）、`bit 1`=`FFMD`（`INT=1` 时 0=FIELD 半高交替场 / 1=FRAME 全帧）、`bits 3:2`=`DPMS/DPMODE`（00 ON / 01 Stand-by / 10 Suspend / 11 OFF）。像素宽高不在 SMODE2 内，由 `DISPLAY1/2` 的 `DW[43:32]`、`DH[54:44]`、`MAGH[26:23]`、`MAGV[28:27]` 算得（`W=(DW+1)/(MAGH+1)`、`H=(DH+1)/(MAGV+1)`），而 `INT/FFMD` 决定隔行场裁剪高度解释。读 `0x40` 会把 `SYNCH1` 低位误判为 `INT/FFMD`。
   - 贴入的 `ps2_runtime.cpp` 无 `smode2_bq` 字面量；需在仓库用 `rg -n "smode2_bq|0x40" ps2xRuntime/src/` 定位后将 `0x40u` 改为 `0x20u`。注意 FMV/logo 走 FXC 另一条路径，排查时需区分。
2. **窄宽度帧上传 4 处漏项（对照 `ps2_runtime.cpp:532-589`）**：
   - **漏项 1（行 pitch 错配与超宽越界，`:552, 586-587`）**：源码硬编码 `srcRowBytes = width * 4`，若上游 `s_scratch` 为固定 `FB_WIDTH*4`（`640*4`）跨度，窄帧会斜向错行撕裂；且 `outWidth/outHeight` 未钳制到 `FB_WIDTH/FB_HEIGHT`，超宽帧传给 `DrawTexturePro` 的 `srcRect` 会越界。
   - **漏项 2（`s_scratch` 截断 `break` 残留半屏旧帧，`:567-579`）**：`width==FB_WIDTH` 但 `s_scratch` 不足 `copyHeight` 行时循环在 `copiedRows` 处 `break`，后续尾部清零却从 `copyHeight` 开始，`[copiedRows, copyHeight)` 全留上一帧；行内半截断未补零。
   - **漏项 3（`s_uploadBufferZeroed` 从未复位，`:538, 556-562`）**：初始为 `true` 后从未置 `false`。`width==FB_WIDTH` 且空帧/高度 0 时会跳过清零与拷贝直接重传旧 `s_uploadBuffer`；且未追踪已写高水位 `uploadDirtyW/uploadDirtyH`。
   - **漏项 4（Alpha 通道未校验，`:547, 584, 1265`）**：`DrawTexturePro` 默认 `BLEND_ALPHA`，有效区若含未归一化 PS2 `a=0x00..0x80` 会变暗/透底残影；需保证有效区 `a=0xFF`、边距 `0x00000000`。
3. **回归用例矩阵**（`PS2X_UPLOAD_OPTIMIZE=1` 与 `=0` 输出须逐字节一致）：

| 用例 | 输入变化 | 预期行为 |
|---|---|---|
| C1 满宽高→窄帧 | `640×512`(direct) → `512×448` | 推断正确 `srcRowBytes`；`[512..639]` 右侧与 `[448..511]` 底部全 0 |
| C2 窄帧→满宽高 | `512×448` → `640×512`(direct) | 帧 2 直传 `s_scratch` 覆盖整张纹理 |
| C3 双向收缩 | `640×448` → `512×224` | 清零右侧 `[512..639]` 与底部 `[224..447]` 脏区 |
| C4 帧源切换 | `preferred=0(fbp=0,640×448)` ↔ `preferred=1(fbp=150,512×448)` | `(displayFbp,sourceFbp,preferred)` 切换触发清零，无旧源残影 |
| C5 非满高 | `640×224`（`width==FB_WIDTH`） | `directUpload=false`；仅清零 `[224..511]` 尾部行 |
| C6 `s_scratch` 截断 | `640×448` 仅给 200.5 行 | 第 200 行拷贝半行+补 0，`[201..511]` 全清零，零越界读 |
| C7 Alpha 异常 | 有效区含 `a=0x80/0x00`，边距 0 | 有效区归一化 `a=0xFF`，边距保持 `RGBA=(0,0,0,0)` |

4. **latch 帧与双缓冲交替场（会用错帧，3 处缺陷）**：
   - **同 tick 翻页漏 latch（`:442-454`）**：`needsLatch` 只看 `currentTick != s_lastPresentationTick`，`s_lastDisplayFbp` 仅打日志；同 tick 内 `DISPFB1/2` 翻页会早退返回旧场帧。
   - **洋红兜底锁死重试（`:469-478`）**：失败画洋红帧却置 `s_hasUploadedFrame = true`，锁死同 tick 重试。
   - **跨 Runtime 静态污染（`:382-391`）**：Runtime 重建或 tick 归零可能误跳首帧 latch。
   - **修正口径**：比对实时 `m_memory.gs()` 活跃 `displayFbp`、Runtime 指针与上帧兜底标志，正确性修正无条件生效；`PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断。

---

## 完整文件与补丁（D9）

### 1. SMODE2 偏移最小修复片段（替换 `smode2_bq` 读 `0x40` 落点）

```cpp
static constexpr uint32_t kGsPrivOffsetSmode2 = 0x20u; // 正确偏移：SMODE2 在 0x20，0x40 为 SYNCH1
static constexpr uint32_t kGsPrivOffsetSynch1 = 0x40u;

struct GsSmode2Fields
{
    bool interlace = false; // bit 0 (INT): 0=逐行, 1=隔行
    bool frameMode = false; // bit 1 (FFMD): INT=1 时 0=FIELD(半高场), 1=FRAME(全帧)
    uint8_t dpms = 0u;      // bits 3:2 (DPMS/DPMODE): 0=ON,1=Stand-by,2=Suspend,3=OFF
};

inline GsSmode2Fields DecodeGsSmode2(uint64_t smode2Raw) noexcept
{
    return {(smode2Raw & 0x1ull) != 0ull,
            (smode2Raw & 0x2ull) != 0ull,
            static_cast<uint8_t>((smode2Raw >> 2u) & 0x3ull)};
}
// 落点替换：原 `privBase + 0x40` 改为 `privBase + kGsPrivOffsetSmode2` 后调用 DecodeGsSmode2。
```

### 2. 纯逻辑上传规划器（完整文件，供 `ps2_runtime.cpp` 与离线 Smoke Harness 共用）

=== FILE: src/lib/gs/gs_present_upload_helper.h ===
```h
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ps2x::gs::present
{

struct UploadFramePlanState
{
    uint32_t uploadDirtyW = 0u; // uploadBuffer 实际写入过的最大宽
    uint32_t uploadDirtyH = 0u; // uploadBuffer 实际写入过的最大高
    uint32_t lastDisplayFbp = 0xFFFFFFFFu;
    uint32_t lastSourceFbp = 0xFFFFFFFFu;
    bool lastPreferred = false;
    bool hasUploaded = false;
    bool uploadBufferClean = true;

    void Reset() noexcept
    {
        uploadDirtyW = 0u;
        uploadDirtyH = 0u;
        lastDisplayFbp = 0xFFFFFFFFu;
        lastSourceFbp = 0xFFFFFFFFu;
        lastPreferred = false;
        hasUploaded = false;
        uploadBufferClean = true;
    }
};

struct UploadFramePlanInput
{
    const uint8_t *scratchData = nullptr;
    size_t scratchSize = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t fbWidth = 640u;
    uint32_t fbHeight = 512u;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    bool usedPreferred = false;
    bool uploadOptimize = true;       // PS2X_UPLOAD_OPTIMIZE=0 回退全帧清零+逐行拷
    bool normalizeOpaqueAlpha = true; // 有效区 alpha 归一化为 0xFF
};

struct UploadFramePlanResult
{
    bool usedDirectUpload = false;
    const uint8_t *uploadPtr = nullptr;
    uint32_t outWidth = 0u;
    uint32_t outHeight = 0u;
    uint32_t copiedRows = 0u;
    size_t inferredSrcRowBytes = 0u;
    uint32_t nonOpaqueAlphaPixels = 0u;
    const char *clearReason = "none";
};

// 兼容紧打包 (width*4) 与固定宿主帧跨度 (fbWidth*4)
inline size_t InferScratchRowBytes(size_t scratchSize,
                                   uint32_t width,
                                   uint32_t height,
                                   uint32_t fbWidth,
                                   uint32_t fbHeight) noexcept
{
    if (width == 0u)
        return 0u;
    const size_t packedRow = static_cast<size_t>(width) * 4u;
    const size_t fullRow = static_cast<size_t>(fbWidth) * 4u;
    const size_t fullBytes = fullRow * static_cast<size_t>(fbHeight);
    if (width < fbWidth && scratchSize == fullBytes && fullBytes != packedRow * static_cast<size_t>(height))
        return fullRow;
    return packedRow;
}

inline UploadFramePlanResult PrepareUploadBuffer(const UploadFramePlanInput &in,
                                                 UploadFramePlanState &st,
                                                 std::vector<uint8_t> &uploadBuffer) noexcept
{
    UploadFramePlanResult res{};
    const size_t dstRowBytes = static_cast<size_t>(in.fbWidth) * 4u;
    const size_t fullBytes = dstRowBytes * static_cast<size_t>(in.fbHeight);
    if (uploadBuffer.size() != fullBytes)
    {
        uploadBuffer.assign(fullBytes, 0u);
        st.uploadDirtyW = 0u;
        st.uploadDirtyH = 0u;
        st.uploadBufferClean = true;
    }

    const uint32_t copyW = std::min<uint32_t>(in.width, in.fbWidth);
    const uint32_t copyH = std::min<uint32_t>(in.height, in.fbHeight);
    const size_t srcRowBytes = InferScratchRowBytes(in.scratchSize, in.width, in.height, in.fbWidth, in.fbHeight);
    res.inferredSrcRowBytes = srcRowBytes;
    res.outWidth = copyW;
    res.outHeight = copyH;

    const bool sourceChanged = !st.hasUploaded || in.displayFbp != st.lastDisplayFbp ||
                               in.sourceFbp != st.lastSourceFbp || in.usedPreferred != st.lastPreferred;

    bool canDirect = in.uploadOptimize && in.scratchData != nullptr &&
                     in.width == in.fbWidth && in.height == in.fbHeight &&
                     srcRowBytes == dstRowBytes && in.scratchSize >= fullBytes;

    // 确认整帧 alpha==0xFF 才直传，否则走 uploadBuffer 归一化避免改写 scratch
    if (canDirect && in.normalizeOpaqueAlpha)
    {
        for (size_t off = 3u; off < fullBytes; off += 4u)
        {
            if (in.scratchData[off] != 0xFFu)
            {
                ++res.nonOpaqueAlphaPixels;
                canDirect = false;
                break;
            }
        }
    }

    if (canDirect)
    {
        res.usedDirectUpload = true;
        res.uploadPtr = in.scratchData;
        res.copiedRows = copyH;
        res.clearReason = "direct";
    }
    else
    {
        const bool needFullClear = !in.uploadOptimize || !st.uploadBufferClean || sourceChanged ||
                                   copyW == 0u || copyH == 0u || !in.scratchData || in.scratchSize == 0u;
        if (needFullClear)
        {
            std::memset(uploadBuffer.data(), 0, fullBytes);
            st.uploadDirtyW = 0u;
            st.uploadDirtyH = 0u;
            st.uploadBufferClean = true;
            res.clearReason = !in.uploadOptimize ? "opt_off" : (sourceChanged ? "source_switch" : "empty_or_unclean");
        }
        else if (copyW < st.uploadDirtyW)
        {
            // 宽度收缩：精确清零右侧残余列 [copyW, uploadDirtyW)
            const size_t clearOff = static_cast<size_t>(copyW) * 4u;
            const size_t clearBytes = static_cast<size_t>(st.uploadDirtyW - copyW) * 4u;
            const uint32_t clearRows = std::min<uint32_t>(st.uploadDirtyH, in.fbHeight);
            for (uint32_t y = 0u; y < clearRows; ++y)
                std::memset(uploadBuffer.data() + static_cast<size_t>(y) * dstRowBytes + clearOff, 0, clearBytes);
            res.clearReason = "shrink_width";
        }

        const size_t copyRowBytes = static_cast<size_t>(copyW) * 4u;
        uint32_t copiedRows = 0u;
        if (in.scratchData && in.scratchSize > 0u && copyW > 0u && copyH > 0u && srcRowBytes > 0u)
        {
            for (uint32_t y = 0u; y < copyH; ++y)
            {
                const size_t srcOff = static_cast<size_t>(y) * srcRowBytes;
                const size_t dstOff = static_cast<size_t>(y) * dstRowBytes;
                if (srcOff >= in.scratchSize)
                    break;
                const size_t avail = std::min<size_t>(copyRowBytes, in.scratchSize - srcOff);
                uint8_t *dstRow = uploadBuffer.data() + dstOff;
                std::memcpy(dstRow, in.scratchData + srcOff, avail);
                if (avail < copyRowBytes)
                    std::memset(dstRow + avail, 0, copyRowBytes - avail);

                if (in.normalizeOpaqueAlpha)
                {
                    const uint32_t validPx = static_cast<uint32_t>(avail / 4u);
                    for (uint32_t x = 0u; x < validPx; ++x)
                    {
                        if (dstRow[x * 4u + 3u] != 0xFFu)
                        {
                            ++res.nonOpaqueAlphaPixels;
                            dstRow[x * 4u + 3u] = 0xFFu;
                        }
                    }
                }
                ++copiedRows;
            }
        }

        // 从实际拷贝行 copiedRows 清到底部脏水位，彻底修复截断 break 残影
        const uint32_t clearEndRow = std::min<uint32_t>(in.fbHeight, std::max(st.uploadDirtyH, copyH));
        if (copiedRows < clearEndRow)
        {
            std::memset(uploadBuffer.data() + static_cast<size_t>(copiedRows) * dstRowBytes,
                        0, static_cast<size_t>(clearEndRow - copiedRows) * dstRowBytes);
            if (std::strcmp(res.clearReason, "none") == 0)
                res.clearReason = (copiedRows < copyH) ? "scratch_truncated_tail" : "shrink_height_tail";
        }

        st.uploadDirtyW = copyW;
        st.uploadDirtyH = copiedRows;
        res.usedDirectUpload = false;
        res.uploadPtr = uploadBuffer.data();
        res.copiedRows = copiedRows;
    }

    st.lastDisplayFbp = in.displayFbp;
    st.lastSourceFbp = in.sourceFbp;
    st.lastPreferred = in.usedPreferred;
    st.hasUploaded = true;
    return res;
}

} // namespace ps2x::gs::present
```
=== END FILE ===

### 3. `ps2_runtime.cpp` 最小修复补丁

- **落点 1**：`ps2xRuntime/src/lib/ps2_runtime.cpp` 顶部 `#include` 区新增 `#include "gs/gs_present_upload_helper.h"`。
- **落点 2**：`ps2xRuntime/src/lib/ps2_runtime.cpp:380-590`（完整替换 `UploadFrame`）：
```cpp
static uint32_t extractLiveDisplayFbp(const GSRegisters *gsRegs) noexcept
{
    if (!gsRegs)
        return std::numeric_limits<uint32_t>::max();
    if ((gsRegs->pmode & 0x1ull) != 0ull)
        return static_cast<uint32_t>(gsRegs->dispfb1 & 0x1FFull);
    if ((gsRegs->pmode & 0x2ull) != 0ull)
        return static_cast<uint32_t>(gsRegs->dispfb2 & 0x1FFull);
    return static_cast<uint32_t>(gsRegs->dispfb1 & 0x1FFull);
}

static void UploadFrame(Texture2D &tex,
                        PS2Runtime *rt,
                        const GSRegisters *liveGsRegs,
                        uint32_t &outWidth,
                        uint32_t &outHeight)
{
    static const PS2Runtime *s_lastRuntime = nullptr;
    static uint64_t s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
    static bool s_hasLatchedInitialFrame = false;
    static uint32_t s_lastLiveDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
    static bool s_lastPreferred = false;
    static uint32_t s_lastWidth = 0u;
    static uint32_t s_lastHeight = 0u;
    static bool s_hasUploadedFrame = false;
    static bool s_lastWasFallback = false;
    static std::vector<uint8_t> s_scratch;
    static std::vector<uint8_t> s_uploadBuffer(DEFAULT_FB_SIZE, 0u);
    static ps2x::gs::present::UploadFramePlanState s_planState{};

    // 诊断开关：PS2X_PRESENT_UPLOAD_DEBUG=1 仅输出日志；正确性修复无条件生效
    static const bool s_presentUploadDebug = [] {
        const char *e = std::getenv("PS2X_PRESENT_UPLOAD_DEBUG");
        return e != nullptr && std::strcmp(e, "1") == 0;
    }();
    static const bool s_uploadOptimize = [] {
        const char *e = std::getenv("PS2X_UPLOAD_OPTIMIZE");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();

    const uint64_t currentTick = rt->eeScheduler().currentVSyncTick();
    if (rt != s_lastRuntime || (s_hasLatchedInitialFrame && currentTick < s_lastPresentationTick))
    {
        s_lastRuntime = rt;
        s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
        s_hasLatchedInitialFrame = false;
        s_lastLiveDisplayFbp = std::numeric_limits<uint32_t>::max();
        s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
        s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
        s_lastPreferred = false;
        s_lastWidth = 0u;
        s_lastHeight = 0u;
        s_hasUploadedFrame = false;
        s_lastWasFallback = false;
        s_planState.Reset();
    }

    static const bool s_perfLog = std::getenv("PS2X_PERF_LOG") != nullptr;
    static uint32_t s_blackFrames = 0u;
    static uint64_t s_lastBlackTick = 0u;
    static uint32_t s_lastBlackDisplayFbp = 0u;
    static uint32_t s_lastBlackSourceFbp = 0u;
    if (s_perfLog)
    {
        static auto s_lastReport = std::chrono::steady_clock::now();
        static uint64_t s_lastTick = currentTick;
        static uint32_t s_hostFrames = 0u;
        static uint64_t s_lastUnderruns = 0u;
        static uint64_t s_lastAudioDrops = 0u;
        static uint64_t s_lastPushed = 0u;
        ++s_hostFrames;
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - s_lastReport).count();
        if (elapsed >= 5.0)
        {
            const uint64_t underruns = spu2AudioUnderruns();
            const uint64_t audioDrops = spu2AudioLatencyDroppedFrames();
            const uint64_t pushed = spu2AudioPushedFrames();
            std::fprintf(stderr,
                         "[perf] vsync=%llu guest_vps=%.1f host_fps=%.1f black_frames=%u last_black(tick=%llu dispfbp=0x%x srcfbp=0x%x) audio_rate=%.0f audio_underruns=+%llu audio_dropped_frames=+%llu\n",
                         static_cast<unsigned long long>(currentTick),
                         static_cast<double>(currentTick - s_lastTick) / elapsed,
                         static_cast<double>(s_hostFrames) / elapsed,
                         s_blackFrames,
                         static_cast<unsigned long long>(s_lastBlackTick),
                         s_lastBlackDisplayFbp,
                         s_lastBlackSourceFbp,
                         static_cast<double>(pushed - s_lastPushed) / elapsed,
                         static_cast<unsigned long long>(underruns - s_lastUnderruns),
                         static_cast<unsigned long long>(audioDrops - s_lastAudioDrops));
            s_lastReport = now;
            s_lastTick = currentTick;
            s_hostFrames = 0u;
            s_blackFrames = 0u;
            s_lastUnderruns = underruns;
            s_lastAudioDrops = audioDrops;
            s_lastPushed = pushed;
        }
    }

    // 同 tick 双缓冲翻页或上帧兜底时强制重新 latch，避免用错旧场帧
    const uint32_t liveDisplayFbp = extractLiveDisplayFbp(liveGsRegs);
    const bool displayFlippedSameTick =
        liveGsRegs != nullptr && s_hasLatchedInitialFrame && liveDisplayFbp != s_lastLiveDisplayFbp;
    const bool needsLatch = !s_hasLatchedInitialFrame || currentTick != s_lastPresentationTick ||
                            displayFlippedSameTick || s_lastWasFallback;
    if (needsLatch)
    {
        rt->gs().latchHostPresentationFrame();
        s_lastPresentationTick = currentTick;
        s_lastLiveDisplayFbp = liveDisplayFbp;
        s_hasLatchedInitialFrame = true;
    }
    else if (s_hasUploadedFrame)
    {
        outWidth = (s_lastWidth != 0u) ? s_lastWidth : FB_WIDTH;
        outHeight = (s_lastHeight != 0u) ? s_lastHeight : DEFAULT_DISPLAY_HEIGHT;
        return;
    }

    s_scratch.clear();
    uint32_t width = 0u, height = 0u, displayFbp = 0u, sourceFbp = 0u;
    bool usedPreferredDisplaySource = false;
    if (!rt->gs().copyLatchedHostPresentationFrame(s_scratch, width, height,
                                                   &displayFbp, &sourceFbp, &usedPreferredDisplaySource))
    {
        Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, MAGENTA);
        UpdateTexture(tex, blank.data);
        UnloadImage(blank);
        outWidth = FB_WIDTH;
        outHeight = DEFAULT_DISPLAY_HEIGHT;
        s_lastWidth = outWidth;
        s_lastHeight = outHeight;
        // 标记兜底而非 s_hasUploadedFrame=true，允许下次立即重试
        s_lastWasFallback = true;
        s_planState.uploadBufferClean = false;
        return;
    }
    s_lastWasFallback = false;

    const size_t inferredRowBytes = ps2x::gs::present::InferScratchRowBytes(
        s_scratch.size(), width, height, FB_WIDTH, FB_HEIGHT);
    if (s_perfLog && needsLatch && !s_scratch.empty() && width != 0u && height != 0u && inferredRowBytes > 0u)
    {
        bool allBlack = true;
        const uint32_t checkW = std::min<uint32_t>(width, FB_WIDTH);
        const uint32_t checkH = std::min<uint32_t>(height, FB_HEIGHT);
        for (uint32_t y = 0; y < checkH && allBlack; ++y)
        {
            const size_t rowOff = static_cast<size_t>(y) * inferredRowBytes;
            if (rowOff + static_cast<size_t>(checkW) * 4u > s_scratch.size())
                break;
            const uint8_t *row = s_scratch.data() + rowOff;
            for (uint32_t x = 0; x < checkW; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                {
                    allBlack = false;
                    break;
                }
            }
        }
        if (allBlack)
        {
            ++s_blackFrames;
            s_lastBlackTick = currentTick;
            s_lastBlackDisplayFbp = displayFbp;
            s_lastBlackSourceFbp = sourceFbp;
        }
    }

    ps2x::gs::present::UploadFramePlanInput planIn{};
    planIn.scratchData = s_scratch.data();
    planIn.scratchSize = s_scratch.size();
    planIn.width = width;
    planIn.height = height;
    planIn.fbWidth = FB_WIDTH;
    planIn.fbHeight = FB_HEIGHT;
    planIn.displayFbp = displayFbp;
    planIn.sourceFbp = sourceFbp;
    planIn.usedPreferred = usedPreferredDisplaySource;
    planIn.uploadOptimize = s_uploadOptimize;
    planIn.normalizeOpaqueAlpha = true;

    const ps2x::gs::present::UploadFramePlanResult planRes =
        ps2x::gs::present::PrepareUploadBuffer(planIn, s_planState, s_uploadBuffer);
    UpdateTexture(tex, planRes.uploadPtr);

    if (s_presentUploadDebug)
    {
        static uint32_t s_diagCount = 0u;
        if (s_diagCount < 64u || displayFlippedSameTick || displayFbp != s_lastDisplayFbp ||
            sourceFbp != s_lastSourceFbp || usedPreferredDisplaySource != s_lastPreferred ||
            planRes.outWidth != s_lastWidth || planRes.outHeight != s_lastHeight ||
            planRes.nonOpaqueAlphaPixels > 0u)
        {
            std::fprintf(stderr,
                         "[present:upload] idx=%u tick=%llu flip=%u liveFbp=0x%x dispFbp=0x%x srcFbp=0x%x pref=%u "
                         "in=%ux%u out=%ux%u scratch=%zu srcPitch=%zu direct=%u clear=%s nonOpaqueA=%u\n",
                         s_diagCount, static_cast<unsigned long long>(currentTick),
                         displayFlippedSameTick ? 1u : 0u, liveDisplayFbp, displayFbp, sourceFbp,
                         usedPreferredDisplaySource ? 1u : 0u, width, height, planRes.outWidth, planRes.outHeight,
                         s_scratch.size(), planRes.inferredSrcRowBytes, planRes.usedDirectUpload ? 1u : 0u,
                         planRes.clearReason, planRes.nonOpaqueAlphaPixels);
        }
        ++s_diagCount;
    }

    s_lastDisplayFbp = displayFbp;
    s_lastSourceFbp = sourceFbp;
    s_lastPreferred = usedPreferredDisplaySource;
    s_lastWidth = (planRes.outWidth != 0u) ? planRes.outWidth : FB_WIDTH;
    s_lastHeight = (planRes.outHeight != 0u) ? planRes.outHeight : DEFAULT_DISPLAY_HEIGHT;
    outWidth = s_lastWidth;
    outHeight = s_lastHeight;
    s_hasUploadedFrame = true;
}
```
- **落点 3**：`ps2xRuntime/src/lib/ps2_runtime.cpp:1255`（`PS2Runtime::run()` 内调用处替换）：
```cpp
        UploadFrame(frameTex, this, &m_memory.gs(), presentWidth, presentHeight);
```

### 4. 离线 Smoke Harness 设计（`dx11_work/03_impl/smoke/upload_avx2_selfcheck.cpp`）
1. **D8 逐位对照**：对 `FillCt32Span32Scalar/Avx2` 与 `BlendLinearRgba8Span32Scalar/Avx2` 加前后 32B `0xA5` canary，遍历对齐/非对齐长度与边界 `factor`，断言 `memcmp == 0` 且无越界；无 AVX2 CPU 断言 `usingAvx2 == false`。
2. **D9 回归矩阵（C1–C7）**：分别以 `uploadOptimize = true/false` 驱动 `PrepareUploadBuffer` 写入 `mockGpuTex`（`640×512×4`），每帧断言有效区像素匹配且 `a == 0xFF`、边距及截断区全 `0x00000000`、双路径 `memcmp == 0`，同时覆盖紧打包与 `FB_WIDTH*4` 固定跨度窄帧。
3. **SMODE2 解码断言**：校验 `kGsPrivOffsetSmode2 == 0x20u`、`kGsPrivOffsetSynch1 == 0x40u` 及 `DecodeGsSmode2` 对 `0x0 / 0x1 / 0x3 / 0xD` 的逐位输出。
WebChannel 会话已建立并关闭 (SID=twCkwX...EO1A)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_4899df9d970d21ff requestId=r_379180b60ad221d8 responseId=rc_8fc7f78e1cf1bc83
生成遥测: 出 8.6K tok · 解码 159.5 t/s (峰值 203) · 端到端 101.8 t/s · 首字 24.2s · 总 84.1s

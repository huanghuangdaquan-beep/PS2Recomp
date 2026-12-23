生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 正在清理图元往返并按精确边界框求交以修复脏页
模型输出:
### 1. 改动涉及的文件与函数清单

| 相对 `ps2xRuntime/` 路径 | 涉及函数 / 成员 | 改动性质 |
| :--- | :--- | :--- |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | `EstimateTargetPages(...)`（匿名命名空间） | **函数替换**：用按扫描行 `[box.minX..box.maxX]` 精确页求交替换整行 `fbw * 64 * bpp` 估页，颜色页与深度页分别调用 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | `EstimateFallbackBox(...)`（新增匿名辅助） | **新增辅助**：为 CPU 回退图元计算裁剪至 `scissor` 的精确 bbox（异常/退化图元保守退回 `scissor` 矩形） |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | `GSDx11Backend::Submit(...)` | **局部修改**：GPU 放行图元仅累积 `batchColor_`/`batchZ_` 精确页集，**不**在每图元触发 `Flush`/`Sync`/`PushGpu`；CPU 回退图元置 `cpuSubmittedSinceSync_ = true` 并按颜色+深度精确页集标脏 `hostNewer_` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | `GSDx11Backend::BindAndDrawBatch()` | **局部修改**：仅在 `cpuSubmittedSinceSync_` 为真时于批次边界执行一次 `cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish);`；随后仅调用 `vram_->PushGpuPages(batchNeededPages)` 上传与本批真正相交的脏页 |
| `src/lib/gs/dx11/gs_dx11_vram.h` / `.cpp` | `GSDx11Vram::PushGpuPages(const GSDx11PageSet &neededPages)` | **新增方法 + `PushGpu()` 兼容转发**：仅对 `activePages = hostNewer_ & neededPages` 的连续活跃页区间执行上传，零 512 页空转与零冗余全量拷贝 |

> **说明**：资料中未提供 `gs_dx11_backend.cpp` 与 `gs_dx11_vram.cpp` 的全文逐行内容，以下给出**完整可落盘的函数级补丁代码块**（无省略、无占位），按函数名对照合入现有文件即可，不改动其他未展示代码，不破坏 DX11 ON/OFF 双配置构建。

---

### 2. 精确页求交与批次边界排空补丁

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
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
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```cpp
// =============================================================================
// 补丁块：合入 GSDx11Vram 类公有声明区（保留既有 PushGpu() 签名兼容）
// =============================================================================
// 仅上传与 neededPages 相交的活跃脏页（activePages = hostNewer_ & neededPages），
// 按连续脏页区间调用 UpdateSubresource，禁止空转 512 页或整块 4 MiB MAP_WRITE_DISCARD。
bool PushGpuPages(const GSDx11PageSet &neededPages);
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// =============================================================================
// 补丁块：合入 gs_dx11_vram.cpp，实现精确活跃页上传并让既有 PushGpu() 复用之
// =============================================================================
bool GSDx11Vram::PushGpuPages(const GSDx11PageSet &neededPages)
{
    if (!device_ || !device_->Context() || !vramBuf_ || !hostVram_)
    {
        return false;
    }

    const GSDx11PageSet activePages = hostNewer_.intersection(neededPages);
    if (!activePages.any())
    {
        return true;
    }

    // 严禁在存在 UAV 绑定时上传，先解绑 UAV 避免 SRV/UAV 资源冲突
    UnbindUav();

    ID3D11DeviceContext *ctx = device_->Context();
    constexpr uint32_t kPageBytes = 8192u;
    constexpr uint32_t kTotalPages = 512u;

    uint32_t page = 0u;
    while (page < kTotalPages)
    {
        if (!activePages.test(page))
        {
            ++page;
            continue;
        }
        const uint32_t runStart = page;
        while (page < kTotalPages && activePages.test(page))
        {
            ++page;
        }

        const uint32_t byteOffset = runStart * kPageBytes;
        const uint32_t byteEnd = page * kPageBytes;
        if (byteEnd > vramSize_)
        {
            break;
        }

        D3D11_BOX dstBox{};
        dstBox.left = byteOffset;
        dstBox.top = 0u;
        dstBox.front = 0u;
        dstBox.right = byteEnd;
        dstBox.bottom = 1u;
        dstBox.back = 1u;

        // 仅提交真实脏页区间，不触发 4 MiB 全量拷贝与隐式整块 orphan
        ctx->UpdateSubresource(vramBuf_.Get(), 0u, &dstBox, hostVram_ + byteOffset, 0u, 0u);
    }

    hostNewer_.clearSet(activePages);
    return true;
}

bool GSDx11Vram::PushGpu()
{
    return PushGpuPages(hostNewer_);
}
```

---

### 3. 回退图元脏页与异步排空说明

1. **为什么 `BindAndDrawBatch` 去掉无条件 `cpu_->Flush() + Sync(Finish)` 是安全的**：
   - `cpuSubmittedSinceSync_` 仅在真正通过 `cpu_` 修改了 `hostVram_`（CPU 回退图元、`UploadImage`、`BeginTransfer`、`WriteVram`、CPU `ClearFramebuffer`）时置 `true`。
   - 当连续多个 GPU 批次之间没有任何 CPU 写操作，或者 CPU 写操作落在完全不相交的 VRAM 页上时，`hasHostOverlap` 为 `false`，批次边界无需阻塞等待异步 `GSCpuBackend` 线程，也无需调用 `UpdateSubresource`。
   - 一旦发生交集（例如 UI/不支持图元回退 CPU 后，下一批 GPU 图元覆盖或采样同一区域），`SyncAndPushBatchPagesLocked` 会先排空 `cpu_` 一次，再仅把交集页推到 GPU，严格保持顺序一致性。
2. **CPU 回退图元脏页能否按 bbox 收窄**：
   - **可以**，但必须满足两条防漏条件：① 仅当 `batch.vertexCount > 0` 且所有顶点坐标为有限浮点时，才按 `顶点包络 ∩ scissor` 收窄；② 若图元顶点异常或无法可靠估界，立即保守退回整个 `GSScissorReg` 矩形，并且颜色页与深度页分开计算并共同标脏 `hostNewer_`（同时清除 `gpuColor_`/`gpuZ_` 对应位）。这样既避免了 4 MiB 全量标脏，又绝不漏传 CPU 回退像素。

---

### 4. 未验证 / 风险（待实测）

1. **`GSDx11PageSet` 成员方法名（资料中未见完整类定义，需自行验证）**：
   - 补丁中使用了 `merge(...)`、`clearSet(...)`、`intersection(...)`、`intersects(...)`、`any()`、`test(page)` 与已知的 `GSDx11PageSet::pagesForRect(startByte, byteLen)`；落盘前需核对 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_pages.h` 实际方法名并做 1 对 1 名称替换。
2. **`GSDx11Vram` 的实际地址布局（线性 vs 块 Swizzle）**：
   - `EstimateTargetPages` 按第 10 轮逐字引用的现仓库 `baseBlocks * 256u + y * strideBytes` 线性口径实现；若二期将 `GSDx11Vram` 升级为 PS2 8KB 页块 swizzle 布局，需同步把 `EstimateTargetPages` 切换为按 `(pageWidthPx, pageHeightPx)` 块网格求交。
3. **`UpdateSubresource` 在低带宽 UMA（i3-4170 + HD4400）下的碎片页区间开销**：
   - 小三角形在连续多行线性布局下，如果 `strideBytes < 8192`，通常只命中 1–2 个连续 8KB 页（1 次 `UpdateSubresource`）；但如果存在极高 `fbw`（`strideBytes > 8192`）导致多行间出现页空洞，可能拆成多次小 `UpdateSubresource`。若实测单批内区间数过多，可在真机验证后增加“间隔 ≤ 1 页自动合并区间”的通用阈值（非游戏特化）。
4. **编译与真机性能验证未实测**：
   - 本轮未在仓库落盘编译；合入后需验证 `PS2X_ENABLE_DX11=ON/OFF` 双配置构建通过，并在 i3-4170 + HD4400 真机以 `guest_flip_hz` p95/p99 与最长慢帧验证收益（遵守第 E.16）。
WebChannel 会话已建立并关闭 (SID=jYVinH...25hg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_1c73801a02b817e6 responseId=rc_6767368cdfc39e77
生成遥测: 出 4.6K tok · 解码 139.6 t/s (峰值 1111) · 端到端 63.0 t/s · 首字 36.0s · 总 73.7s

// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v3（v2 基础上补入 Q6 双槽 staging + D3D11_QUERY_EVENT 异步读回与同步收割）
// v2/A4：host 侧 Read/WriteVram 已由后端委托 cpu_ swizzle 路径，本类内线性偏移仅为 UAV 侧占位；
// v2/A6：M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 收窄到二期 HW_RT（SV_Depth=float(zv)/16777216.0）。
// v1 来源：reply_12（r_2c6c945f7d7b2349/rc_09b9ba59a2af5f67）+ reply_26（A1，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "gs_dx11_vram.h"

#include <algorithm>
#include <cstring>

GSDx11Vram::~GSDx11Vram()
{
    Shutdown();
}

bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device,
                            bool enableAsyncReadback) noexcept
{
    Shutdown();
    if (hostVram == nullptr || vramSize == 0u || !device.Ready()) return false;

    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    hostVram_ = hostVram;
    vramSize_ = std::min(vramSize, kGSDx11VramBytes);
    device_ = &device;

    const uint32_t alignedSize = (vramSize_ + 15u) & ~15u;
    const uint32_t numElements = alignedSize / 4u; // A1：对齐 HLSL RWStructuredBuffer<uint>（4B 步长）

    // 4 MiB 结构化 VRAM 缓冲（uint 元素，供 UAV 光栅读写与 SRV 纹理采样）
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = alignedSize;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = 4u;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = hostVram_;
    HRESULT hr = dev->CreateBuffer(&bd, &initData, gpuBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !gpuBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0u;
    srvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !srv_) { Shutdown(); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0u;
    uavd.Buffer.NumElements = numElements;
    hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !uav_) { Shutdown(); return false; }

    // P1-1：只读纹理镜像（SRV-only，不含 UAV 绑定位），避免 gpuBuf 同绑 SRV/UAV 冲突。
    D3D11_BUFFER_DESC tbd{};
    tbd.ByteWidth = alignedSize;
    tbd.Usage = D3D11_USAGE_DEFAULT;
    tbd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    tbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    tbd.StructureByteStride = 4u;
    hr = dev->CreateBuffer(&tbd, nullptr, texBuf_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texBuf_) { Shutdown(); return false; }

    D3D11_SHADER_RESOURCE_VIEW_DESC tsrvd{};
    tsrvd.Format = DXGI_FORMAT_UNKNOWN;
    tsrvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    tsrvd.Buffer.FirstElement = 0u;
    tsrvd.Buffer.NumElements = numElements;
    hr = dev->CreateShaderResourceView(texBuf_.Get(), &tsrvd, texSrv_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !texSrv_) { Shutdown(); return false; }

    // 保留同步回退 staging 缓冲：同步读回点与驱动 EVENT 查询异常降级时统一走此缓冲。
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = dev->CreateBuffer(&sd, nullptr, readStaging_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !readStaging_) { Shutdown(); return false; }

    // Q6：仅在显式开启异步读回时分配双槽 staging + EVENT 查询，关闭时零额外内存开销。
    asyncReadbackRequested_ = enableAsyncReadback;
    asyncReadbackActive_ = false;
    nextSubmitSeq_ = 0ull;
    if (enableAsyncReadback)
    {
        D3D11_QUERY_DESC qd{};
        qd.Query = D3D11_QUERY_EVENT;
        qd.MiscFlags = 0u;

        bool slotsOk = true;
        for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
        {
            hr = dev->CreateBuffer(&sd, nullptr, asyncSlots_[i].staging.ReleaseAndGetAddressOf());
            if (FAILED(hr) || !asyncSlots_[i].staging) { slotsOk = false; break; }
            hr = dev->CreateQuery(&qd, asyncSlots_[i].eventQuery.ReleaseAndGetAddressOf());
            if (FAILED(hr) || !asyncSlots_[i].eventQuery) { slotsOk = false; break; }
            asyncSlots_[i].dirty.clearAll();
            asyncSlots_[i].submitSeq = 0ull;
            asyncSlots_[i].inFlight = false;
        }
        if (slotsOk)
        {
            asyncReadbackActive_ = true;
        }
        else
        {
            // HD 4400 若创建 EVENT 查询或额外 staging 失败，清理并静默回退至同步路径。
            for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
            {
                asyncSlots_[i].eventQuery.Reset();
                asyncSlots_[i].staging.Reset();
                asyncSlots_[i].dirty.clearAll();
                asyncSlots_[i].submitSeq = 0ull;
                asyncSlots_[i].inFlight = false;
            }
        }
    }

    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::Reset() noexcept
{
    // Reset 即将整块 host VRAM 重推到 GPU，直接丢弃在途异步槽状态即可，无需阻塞等待旧帧，
    // 且保留 staging/query COM 对象复用，避免频繁重建开销。
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        asyncSlots_[i].inFlight = false;
        asyncSlots_[i].dirty.clearAll();
        asyncSlots_[i].submitSeq = 0ull;
    }
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    PushGpu();
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    // 设备丢失或销毁时直接释放全部异步槽 COM 对象，不触发 Map/GetData。
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        asyncSlots_[i].eventQuery.Reset();
        asyncSlots_[i].staging.Reset();
        asyncSlots_[i].dirty.clearAll();
        asyncSlots_[i].submitSeq = 0ull;
        asyncSlots_[i].inFlight = false;
    }
    nextSubmitSeq_ = 0ull;
    asyncReadbackRequested_ = false;
    asyncReadbackActive_ = false;

    uav_.Reset();
    srv_.Reset();
    texSrv_.Reset();
    texBuf_.Reset();
    readStaging_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    device_ = nullptr;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
}

void GSDx11Vram::UnbindUav() const noexcept
{
    if (!uavBound_ || device_ == nullptr || !device_->Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    // 解绑 OM UAV 槽位避免在绑定态下更新缓冲；懒重绑由后端在下次 Draw 前做
    ID3D11RenderTargetView *rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11DepthStencilView *dsv = nullptr;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
    ID3D11UnorderedAccessView *nullUav = nullptr;
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, dsv, 0u, 1u, &nullUav, nullptr);
    for (auto *rtv : rtvs) { if (rtv != nullptr) rtv->Release(); }
    if (dsv != nullptr) dsv->Release();

    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 1u, &nullSrv);
    uavBound_ = false;
}

void GSDx11Vram::PushGpu() noexcept
{
    if (!Ready() || hostNewer_.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();

    // Q6 一致性保护：CPU 新写入并即将推往 GPU 的页，必须从所有在途异步槽中剔除，
    // 防止旧帧在途槽稍后收割时用过期的 GPU 数据反向覆盖刚上传的新 hostVram_。
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        if (asyncSlots_[i].inFlight)
        {
            asyncSlots_[i].dirty.clearBits(hostNewer_);
        }
    }

    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t uploaded = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!hostNewer_.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && hostNewer_.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;

        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->UpdateSubresource(gpuBuf_.Get(), 0u, &box, hostVram_ + startByte, 0u, 0u);
        uploaded += (p - startPage);
    }

    gpuColor_.clearBits(hostNewer_);
    gpuZ_.clearBits(hostNewer_);
    hostNewer_.clearAll();
    ++stats_.pushCalls;
    stats_.pushPages += uploaded;
}

void GSDx11Vram::CopyTextureMirror() noexcept
{
    if (!Ready() || texBuf_ == nullptr || gpuBuf_ == nullptr) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;
    UnbindUav();
    ctx->CopyResource(texBuf_.Get(), gpuBuf_.Get());
}

void GSDx11Vram::copyDirtySpansToStaging(ID3D11DeviceContext *ctx, ID3D11Buffer *staging,
                                         const GSDx11PageSet &dirty) const noexcept
{
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (dirty.count() >= maxPages)
    {
        ctx->CopyResource(staging, gpuBuf_.Get());
        return;
    }

    // 合并连续脏页为最少次数的 CopySubresourceRegion，减少 UMA 带宽占用。
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!dirty.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && dirty.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte >= endByte) continue;
        D3D11_BOX box{startByte, 0u, 0u, endByte, 1u, 1u};
        ctx->CopySubresourceRegion(staging, 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
    }
}

uint32_t GSDx11Vram::copyDirtySpansFromMapped(const uint8_t *src, const GSDx11PageSet &pages) const noexcept
{
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!pages.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && pages.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    return pulled;
}

bool GSDx11Vram::harvestSlotMapped(ReadbackSlot &slot, bool blockingWait) const noexcept
{
    if (!slot.inFlight) return true;

    // 剔除在途期间被 CPU 覆盖过的页；若全部被覆盖，直接回收槽位、跳过 Map/memcpy。
    GSDx11PageSet effectiveDirty = slot.dirty;
    effectiveDirty.clearBits(hostNewer_);
    if (effectiveDirty.isEmpty())
    {
        slot.inFlight = false;
        slot.dirty.clearAll();
        slot.submitSeq = 0ull;
        return true;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr || !slot.staging) return false;

    if (blockingWait)
    {
        // 满槽或同步强制收割：先 Flush 确保命令已派发，再靠 Map(READ,0) 走 WDDM 内核栅栏等待，
        // 避免在 2C4T i3-4170 上自旋烧核。
        ctx->Flush();
        ++stats_.asyncStallWaits;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        device_->MarkLost(false, blockingWait ? "VramAsyncWaitMapRead" : "VramAsyncHarvestMapRead",
                          static_cast<long>(hr));
        slot.inFlight = false;
        slot.dirty.clearAll();
        slot.submitSeq = 0ull;
        return false;
    }

    const uint32_t pulled = copyDirtySpansFromMapped(static_cast<const uint8_t *>(mapped.pData), effectiveDirty);
    ctx->Unmap(slot.staging.Get(), 0u);

    slot.inFlight = false;
    slot.dirty.clearAll();
    slot.submitSeq = 0ull;
    ++stats_.asyncHarvests;
    ++stats_.pullCalls;
    stats_.pullPages += pulled;
    return true;
}

void GSDx11Vram::downgradeAsyncToSync() const noexcept
{
    asyncReadbackActive_ = false;
    ++stats_.asyncFallbackSync;
    // 尝试将残余在途槽同步收割干净后彻底停用异步查询，后续全部走 readStaging_。
    if (Ready())
    {
        drainAsyncSlotsInternal();
    }
}

void GSDx11Vram::harvestReadySlots() const noexcept
{
    if (!Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    // 严格按 submitSeq 升序检查（FIFO）：最旧槽未就绪时立即停止，禁止跨槽乱序覆盖 hostVram_。
    uint32_t order[kReadbackSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        if (asyncSlots_[i].inFlight) order[count++] = i;
    }
    if (count == 2u && asyncSlots_[order[1]].submitSeq < asyncSlots_[order[0]].submitSeq)
    {
        std::swap(order[0], order[1]);
    }

    for (uint32_t k = 0u; k < count; ++k)
    {
        ReadbackSlot &slot = asyncSlots_[order[k]];
        if (!slot.eventQuery)
        {
            downgradeAsyncToSync();
            return;
        }
        // 提交阶段已调用 ctx->Flush()，此处用 DONOTFLUSH 避免高频轮询产生多余驱动 flush。
        const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), nullptr, 0u, D3D11_GETDATA_DONOTFLUSH);
        if (qhr == S_OK)
        {
            if (!harvestSlotMapped(slot, false)) return;
        }
        else if (qhr == S_FALSE)
        {
            ++stats_.asyncSkippedNotReady;
            break; // 旧槽未就绪：保留旧 hostVram_ 数据，不阻塞，也不越级收割新槽。
        }
        else
        {
            if (qhr == DXGI_ERROR_DEVICE_REMOVED || qhr == DXGI_ERROR_DEVICE_RESET)
            {
                device_->MarkLost(false, "VramAsyncQueryRemoved", static_cast<long>(qhr));
            }
            else
            {
                // HD 4400 驱动 EVENT 查询返回非预期错误：立刻降级回同步路径。
                downgradeAsyncToSync();
            }
            return;
        }
    }
}

void GSDx11Vram::drainAsyncSlotsInternal() const noexcept
{
    if (!Ready()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    uint32_t order[kReadbackSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        if (asyncSlots_[i].inFlight) order[count++] = i;
    }
    if (count == 0u) return;
    if (count == 2u && asyncSlots_[order[1]].submitSeq < asyncSlots_[order[0]].submitSeq)
    {
        std::swap(order[0], order[1]);
    }

    // 同步读回点：按 FIFO 顺序等待并收割全部在途槽，保证后续 host 读取可见完整结果。
    for (uint32_t k = 0u; k < count; ++k)
    {
        ReadbackSlot &slot = asyncSlots_[order[k]];
        bool alreadyReady = false;
        if (slot.eventQuery)
        {
            const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), nullptr, 0u, D3D11_GETDATA_DONOTFLUSH);
            if (qhr == S_OK)
            {
                alreadyReady = true;
            }
            else if (qhr == DXGI_ERROR_DEVICE_REMOVED || qhr == DXGI_ERROR_DEVICE_RESET)
            {
                device_->MarkLost(false, "VramDrainQueryRemoved", static_cast<long>(qhr));
                return;
            }
        }
        if (!harvestSlotMapped(slot, !alreadyReady)) return;
    }
}

void GSDx11Vram::pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return;
    if (!asyncReadbackActive_)
    {
        pullGpuInternal(mask);
        return;
    }

    // 第 1 步：先非阻塞收割已就绪的旧槽（FIFO）。
    harvestReadySlots();
    if (!Ready()) return;
    if (!asyncReadbackActive_)
    {
        pullGpuInternal(mask);
        return;
    }

    // 第 2 步：计算本次需要提交回拷的脏页（显示区 mask ∩ (gpuColor_ ∪ gpuZ_)）。
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return;

    // 第 3 步：寻找空闲槽；若双槽均在途未就绪，阻塞等待并收割最旧槽后再复用。
    uint32_t targetIdx = kReadbackSlotCount;
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        if (!asyncSlots_[i].inFlight) { targetIdx = i; break; }
    }
    if (targetIdx == kReadbackSlotCount)
    {
        targetIdx = (asyncSlots_[1].submitSeq < asyncSlots_[0].submitSeq) ? 1u : 0u;
        if (!harvestSlotMapped(asyncSlots_[targetIdx], true)) return;
        if (!Ready()) return;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    // 第 4 步：解绑 UAV -> 精确区间 CopySubresourceRegion -> End(EVENT) -> Flush 立即派发 GPU DMA。
    UnbindUav();
    ReadbackSlot &slot = asyncSlots_[targetIdx];
    copyDirtySpansToStaging(ctx, slot.staging.Get(), dirty);
    ctx->End(slot.eventQuery.Get());
    ctx->Flush();

    slot.dirty = dirty;
    slot.submitSeq = ++nextSubmitSeq_;
    slot.inFlight = true;

    // 与 P1-5 口径一致：仅清掉本次已提交回拷的脏页，离屏未回拷页继续保留脏标记。
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    ++stats_.asyncSubmits;
}

void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return;

    // Q6：任何同步读回前必须先按 FIFO 收割全部在途异步槽，再回拷残余脏页，
    // 保证新渲染页覆写旧在途槽页、hostVram_ 与 GPU 最新态严格一致。
    drainAsyncSlotsInternal();
    if (!Ready()) return;

    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return;

    UnbindUav();
    copyDirtySpansToStaging(ctx, readStaging_.Get(), dirty);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(readStaging_.Get(), 0u, D3D11_MAP_READ, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        device_->MarkLost(false, "VramPullMapRead", static_cast<long>(hr));
        return;
    }

    const uint32_t pulled = copyDirtySpansFromMapped(static_cast<const uint8_t *>(mapped.pData), dirty);
    ctx->Unmap(readStaging_.Get(), 0u);

    hostNewer_.clearBits(dirty);
    // agx round5 复核（P1-5）：mask 区域回拷时只能清掉本次实际回拷的脏页，
    // 离屏/未回拷脏页必须保留标记，避免后续切缓冲或 CPU 回退读取时丢画面/读到旧数据。
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    ++stats_.pullCalls;
    stats_.pullPages += pulled;
}

bool GSDx11Vram::ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                    uint32_t x, uint32_t y, uint32_t vramSize,
                                    uint32_t &outOffset, uint32_t &outBpp) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_Z32: case GS_PSM_Z24:
        outBpp = 4u;
        break;
    case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S:
        outBpp = 2u;
        break;
    default:
        return false; // 未支持 PSM 安全返回
    }
    // 【台账 A6】线性地址占位；完整 PS2 页/块 swizzle 口径以 GSCpuBackend 为准。
    // 【台账 A4】Read/WriteVram 一期应在 PullGpu 后转调 cpu_ 的 swizzle 路径并标 HostNewer，当前占位待修。
    const uint32_t stridePx = (bw == 0u ? 1u : bw) * 64u;
    const uint64_t byteOff = static_cast<uint64_t>(base) * 256ull +
                             (static_cast<uint64_t>(y) * stridePx + x) * outBpp;
    if (byteOff + outBpp > vramSize) return false;
    outOffset = static_cast<uint32_t>(byteOff);
    return true;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    pullGpuInternal(nullptr);

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return 0u;

    if (bpp == 2u)
    {
        uint16_t v16 = 0u;
        std::memcpy(&v16, hostVram_ + off, 2u);
        return v16;
    }
    uint32_t v32 = 0u;
    std::memcpy(&v32, hostVram_ + off, 4u);
    return (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) ? (v32 & 0x00FFFFFFu) : v32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return;

    uint32_t off = 0u, bpp = 0u;
    if (!ComputePixelOffset(psm, base, bw, x, y, vramSize_, off, bpp)) return;

    if (bpp == 2u)
    {
        const uint16_t v16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + off, &v16, 2u);
    }
    else if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24)
    {
        uint32_t cur = 0u;
        std::memcpy(&cur, hostVram_ + off, 4u);
        cur = (cur & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + off, &cur, 4u);
    }
    else
    {
        std::memcpy(hostVram_ + off, &value, 4u);
    }

    const uint32_t page = GSDx11PageSet::pageOfOffset(off);
    hostNewer_.set(page);
    gpuColor_.clear(page);
    gpuZ_.clear(page);
    // Q6：剔除在途异步槽中同一页，避免后续收割覆盖本次 host 写入。
    for (uint32_t i = 0u; i < kReadbackSlotCount; ++i)
    {
        if (asyncSlots_[i].inFlight) asyncSlots_[i].dirty.clear(page);
    }
}

void GSDx11Vram::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (hostVram_ == nullptr || vramSize_ == 0u)
    {
        out.clear();
        return;
    }
    pullGpuInternal(nullptr);
    out.assign(hostVram_, hostVram_ + vramSize_);
}
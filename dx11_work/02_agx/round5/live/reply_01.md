生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 引入双缓冲异步回读机制提升显示与同步性能
[Agent 状态] 实现双 Staging 与双 Query 槽位轮换
[Agent 状态] 配置 Present 与 Sync 路径的非阻塞回读
[Agent 状态] 添加设备丢失与 Map 失败的粘性处理
[Agent 状态] 完善显示区页集的异步回拷逻辑
[思考] 编写符合需求的代码结构
模型输出:
### 裁决要点

当前 `GSDx11Vram::pullGpuInternal` 使用单 `readStaging_` 并在拷贝后立即调用阻塞式 `Map(D3D11_MAP_READ, 0)`，在 i3-4170 + HD 4400（UMA 20.8 GB/s）上每帧 `Present` 都会强制排空整条 GPU 管线，CPU 与核显无法重叠。改造按路径严格分流如下：

1. **唯一允许非阻塞的路径：`Present()`（且 `config_.asyncPull == true && !config_.enableCompare`）**
   - 仅用于把已完成的 GPU 显示页搬回 `hostVram_` 交给 `cpu_->Present` 显示，容忍 1 帧显示延迟；上一帧收割结果留在 `hostVram_` 中，首帧或槽未就绪时直接走 `cpu_->Present`（旧回退行为），不会阻塞也不会清零造成黑帧。
   - 提交 `CopySubresourceRegion/CopyResource` + `End(eventQuery)` 后必须显式 `ctx->Flush()`：D3D11 中 `GetData(..., D3D11_ASYNC_GETDATA_DONOTWAIT)` **不会**隐式刷出命令缓冲，若不 `Flush()` 会导致查询长期返回 `S_FALSE`。
   - 探测到 `GetData == S_OK` 后，非阻塞 `Map` 带 `D3D11_MAP_FLAG_DO_NOT_WAIT`；若驱动返回 `DXGI_ERROR_WAS_STILL_DRAWING` 仅视为未就绪并保留槽位下帧再探，**不得**误判为设备丢失。
2. **必须强制同步的路径（全部走 `PullGpu()`：先同步排干所有 in-flight 异步槽，再同步拉取剩余脏页）**
   - `Sync(Finish / LocalToHost / Presentation / DebugReadback)`、`ReadVram`、`WriteVram`、`SnapshotVram`、`ConsumeLocalToHostBytes`、`BeginTransfer(dir=1|2)`、`LoadClut`、`ClearFramebuffer`、`Submit` 拒绝回退、`Present` 开启 `enableCompare`（回放比对）或关闭 `asyncPull` 时。
   - 原因：这些路径要求 `hostVram_` 立即与 GPU 最新写入严格一致，否则 CPU 回退光栅化、VRAM 读回、CLUT 装载或逐帧比对会读到落后 1 帧的旧数据。
3. **跨帧防旧槽覆写与脏页清位不变式**
   - 异步提交时即刻从 `gpuColor_/gpuZ_` 清除本次入队的 `dirty`（离屏未命中 `mask` 的脏页保持不清除），并给槽分配单调递增序号 `seq`。
   - 收割永远按 `seq` 升序执行（旧槽未就绪则停在原地，防止新槽先落盘后被旧槽覆盖）。
   - `PushGpu()` / `WriteVram()` 修改主机侧新页时，同步从所有 `inFlight` 槽的 `pages` 中清除对应页位；收割时再剔除当前 `hostNewer_`，彻底杜绝旧异步槽覆盖新 CPU 写入的竞态。
4. **设备丢失粘性传播**
   - `GetData` 失败（含 `DXGI_ERROR_DEVICE_REMOVED/RESET`）或 `Map` 非 `WAS_STILL_DRAWING` 失败时，立即释放双槽 COM 资源并调用 `device_->MarkLost(...)`；后端每次回拷后检查 `!device_->Ready()` 并触发 `OnDeviceLost(...)`，保证失活粘性且零泄漏。

---

### 配置项与环境变量定义（默认保守路径不变）

在 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` 的 `GSDx11Config` 中新增字段，并在 `gs_dx11_config.cpp` 的 `LoadGSDx11ConfigFromEnv()` 中解析：

```cpp
// 落点：include/runtime/gs/dx11/gs_dx11_config.h -> struct GSDx11Config
// 默认关闭，保持现有同步回拷保守行为；仅当 PS2X_DX11_ASYNC_PULL=1 且未启用 enableCompare 时生效。
bool asyncPull = false;

// 落点：src/lib/gs/dx11/gs_dx11_config.cpp -> LoadGSDx11ConfigFromEnv()
// env kill-switch：PS2X_DX11_ASYNC_PULL=0（或未设置）强制回退同步回拷。
cfg.asyncPull = ReadEnvBool("PS2X_DX11_ASYNC_PULL", cfg.asyncPull);
```

---

### 完整文件补丁：`gs_dx11_vram.h` 与 `gs_dx11_vram.cpp`

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）
// Q1 补丁：双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

struct GSDx11VramStats
{
    uint64_t pushCalls = 0ull;
    uint64_t pullCalls = 0ull;
    uint64_t pushPages = 0ull;
    uint64_t pullPages = 0ull;
    // Q1：异步回读诊断计数（供 smoke 自检与性能观测）
    uint64_t asyncSubmitCalls = 0ull;
    uint64_t asyncHarvestCalls = 0ull;
    uint64_t asyncPendingSkips = 0ull;
    uint64_t asyncBusySkips = 0ull;
};

class GSDx11Vram
{
public:
    static constexpr uint32_t kStagingSlotCount = 2u;

    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

    void PushGpu() noexcept;
    // 强制同步回拷：先同步收割全部 in-flight 异步槽，再同步回拷剩余脏页。
    void PullGpu() noexcept { pullGpuInternal(nullptr); }
    // P1-5：只回拷 dirty ∩ mask 的页集（同步）；mask 为空指针表示整块脏页。
    void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
    // Q1：非阻塞异步回拷（仅 Present 显示路径使用）；返回本次是否有已就绪槽落盘到 hostVram_。
    bool PullGpuAsync() noexcept { return pullGpuAsyncInternal(nullptr); }
    bool PullGpuMaskedAsync(const GSDx11PageSet &mask) noexcept { return pullGpuAsyncInternal(&mask); }
    // Q1：显式查询是否仍有未收割的异步回拷槽（锁内调用）。
    bool HasInFlightPull() const noexcept;

    // P1-1：flush 前把 gpuBuf 复制一份只读镜像供 PS 采样（t1）。
    void CopyTextureMirror() noexcept;
    ID3D11ShaderResourceView *TexSrv() const noexcept { return texSrv_.Get(); }

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) noexcept;
    void SnapshotVram(std::vector<uint8_t> &out) const;

    ID3D11Buffer *GpuBuffer() const noexcept { return gpuBuf_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    ID3D11UnorderedAccessView *Uav() const noexcept { return uav_.Get(); }
    void UnbindUav() const noexcept;
    void MarkUavBound(bool bound) noexcept { uavBound_ = bound; }

    bool Ready() const noexcept
    {
        if (hostVram_ == nullptr || vramSize_ == 0u || device_ == nullptr ||
            !device_->Ready() || !gpuBuf_ || !srv_ || !uav_)
        {
            return false;
        }
        for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
        {
            if (!slots_[i].staging || !slots_[i].eventQuery) return false;
        }
        return true;
    }
    const GSDx11VramStats &Stats() const noexcept { return stats_; }

private:
    struct StagingSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
        GSDx11PageSet pages{};
        bool inFlight = false;
        uint64_t seq = 0ull;
    };

    enum class HarvestResult : uint8_t
    {
        Ready = 0u,
        Pending = 1u,
        Error = 2u,
    };

    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    bool pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
    bool submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept;
    HarvestResult harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept;
    bool harvestInOrder(bool wait, bool &outCopiedAny) const noexcept;
    void releaseStagingSlots() const noexcept;
    void handleDeviceLost(const char *stage, HRESULT hr) const noexcept;

    static bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                   uint32_t x, uint32_t y, uint32_t vramSize,
                                   uint32_t &outOffset, uint32_t &outBpp) noexcept;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource 自 gpuBuf_。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q1：双 staging + 双 D3D11_QUERY_EVENT 轮换槽（const 读路径需收割故标 mutable）。
    mutable std::array<StagingSlot, kStagingSlotCount> slots_{};
    mutable uint32_t writeSlot_ = 0u;
    mutable uint64_t nextSeq_ = 1ull;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```
=== END FILE ===

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp
// 版本：v3（Q1 双 staging + 双 D3D11_QUERY_EVENT 异步回读与强制同步收割）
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

bool GSDx11Vram::Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept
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

    // Q1：创建双 staging 缓冲 + 双 D3D11_QUERY_EVENT 围栏，供跨帧非阻塞轮换回读。
    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth = alignedSize;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;

    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        hr = dev->CreateBuffer(&sd, nullptr, slots_[i].staging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].staging) { Shutdown(); return false; }

        hr = dev->CreateQuery(&qd, slots_[i].eventQuery.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].eventQuery) { Shutdown(); return false; }

        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }

    writeSlot_ = 0u;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
    stats_ = GSDx11VramStats{};
    return true;
}

void GSDx11Vram::Reset() noexcept
{
    // Reset 后 hostVram_ 即将整块推送覆盖 gpuBuf_，所有在途异步槽均已过时，必须作废以免回写污染。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    hostNewer_.setAll();
    PushGpu();
}

void GSDx11Vram::releaseStagingSlots() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        slots_[i].eventQuery.Reset();
        slots_[i].staging.Reset();
        slots_[i].pages.clearAll();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
    }
    writeSlot_ = 0u;
}

void GSDx11Vram::handleDeviceLost(const char *stage, HRESULT hr) const noexcept
{
    // 失败槽立即释放 COM 资源不留泄漏，并走既有 MarkLost 粘性失活路径阻止继续排队。
    releaseStagingSlots();
    uavBound_ = false;
    if (device_ != nullptr)
    {
        device_->MarkLost(false, stage, static_cast<long>(hr));
    }
}

void GSDx11Vram::Shutdown() noexcept
{
    if (device_ != nullptr && device_->Ready()) UnbindUav();
    releaseStagingSlots();
    uav_.Reset();
    srv_.Reset();
    texSrv_.Reset();
    texBuf_.Reset();
    gpuBuf_.Reset();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    device_ = nullptr;
    nextSeq_ = 1ull;
    hostNewer_.clearAll();
    gpuColor_.clearAll();
    gpuZ_.clearAll();
    uavBound_ = false;
}

bool GSDx11Vram::HasInFlightPull() const noexcept
{
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) return true;
    }
    return false;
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

    // Q1：主机新写入并推往 GPU 的页，必须从所有在途旧异步槽的页集中剔除，
    // 防止旧帧 staging 稍后收割时把过期 GPU 数据覆写回 hostVram_。
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(hostNewer_);
        }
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

bool GSDx11Vram::submitCopyToSlot(uint32_t slotIdx, const GSDx11PageSet &dirty, bool flushCtx) const noexcept
{
    if (!Ready() || dirty.isEmpty() || slotIdx >= kStagingSlotCount) return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    UnbindUav();

    StagingSlot &slot = slots_[slotIdx];
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    if (dirty.count() >= maxPages)
    {
        ctx->CopyResource(slot.staging.Get(), gpuBuf_.Get());
    }
    else
    {
        // 只回拷连续脏页段，避免非全脏时搬运整块 4 MiB（节省 HD 4400 UMA 带宽）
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
            ctx->CopySubresourceRegion(slot.staging.Get(), 0u, startByte, 0u, 0u, gpuBuf_.Get(), 0u, &box);
        }
    }

    // 在当前槽末尾插入 EVENT 围栏并翻转槽位；flushCtx 确保异步命令立即递交核显执行
    ctx->End(slot.eventQuery.Get());
    if (flushCtx) ctx->Flush();

    slot.pages = dirty;
    slot.inFlight = true;
    slot.seq = nextSeq_++;
    writeSlot_ = (slotIdx + 1u) % kStagingSlotCount;

    // agx round5 复核（P1-5）：入队时只清掉本次实际提交拷贝的脏页，
    // 离屏/未命中 mask 的脏页继续保留在 gpuColor_/gpuZ_ 中。
    gpuColor_.clearBits(dirty);
    gpuZ_.clearBits(dirty);
    return true;
}

GSDx11Vram::HarvestResult GSDx11Vram::harvestSlot(uint32_t slotIdx, bool wait, bool &outCopied) const noexcept
{
    outCopied = false;
    if (slotIdx >= kStagingSlotCount) return HarvestResult::Error;
    StagingSlot &slot = slots_[slotIdx];
    if (!slot.inFlight) return HarvestResult::Ready;
    if (!Ready()) return HarvestResult::Error;

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return HarvestResult::Error;

    BOOL done = FALSE;
    if (wait)
    {
        // 强制同步路径：不带 DONOTWAIT 等待 GPU 完成；不用 Sleep 避免违反低延迟红线
        while (true)
        {
            const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 0u);
            if (qhr == S_OK && done != FALSE) break;
            if (FAILED(qhr))
            {
                handleDeviceLost("VramPullQuerySync", qhr);
                return HarvestResult::Error;
            }
            YieldProcessor();
        }
    }
    else
    {
        // 非阻塞路径：DONOTWAIT 探测，未就绪立即返回并保留槽位
        const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), D3D11_ASYNC_GETDATA_DONOTWAIT);
        if (qhr == S_FALSE || (qhr == S_OK && done == FALSE))
        {
            ++stats_.asyncPendingSkips;
            return HarvestResult::Pending;
        }
        if (FAILED(qhr))
        {
            handleDeviceLost("VramPullQueryAsync", qhr);
            return HarvestResult::Error;
        }
    }

    // 排除已被 CPU 新写入但尚未 PushGpu 的页，避免旧 GPU 帧覆盖新主机数据
    GSDx11PageSet effective = slot.pages;
    effective.clearBits(hostNewer_);
    if (effective.isEmpty())
    {
        slot.pages.clearAll();
        slot.inFlight = false;
        slot.seq = 0ull;
        return HarvestResult::Ready;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const UINT mapFlags = wait ? 0u : D3D11_MAP_FLAG_DO_NOT_WAIT;
    const HRESULT hr = ctx->Map(slot.staging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
    if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
    {
        // 驱动事件已 signaled 但 staging 尚未解绑：非阻塞态保留槽位下帧再探，不判丢失
        ++stats_.asyncPendingSkips;
        return HarvestResult::Pending;
    }
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        handleDeviceLost(wait ? "VramPullMapReadSync" : "VramPullMapReadAsync", hr);
        return HarvestResult::Error;
    }

    const auto *src = static_cast<const uint8_t *>(mapped.pData);
    const uint32_t maxPages = (vramSize_ + kGSDx11PageBytes - 1u) / kGSDx11PageBytes;
    uint32_t pulled = 0u;
    uint32_t p = 0u;
    while (p < maxPages)
    {
        if (!effective.test(p)) { ++p; continue; }
        const uint32_t startPage = p;
        while (p < maxPages && effective.test(p)) ++p;
        const uint32_t startByte = startPage * kGSDx11PageBytes;
        const uint32_t endByte = std::min(p * kGSDx11PageBytes, vramSize_);
        if (startByte < endByte)
        {
            std::memcpy(hostVram_ + startByte, src + startByte, endByte - startByte);
            pulled += (p - startPage);
        }
    }
    ctx->Unmap(slot.staging.Get(), 0u);

    hostNewer_.clearBits(effective);
    slot.pages.clearAll();
    slot.inFlight = false;
    slot.seq = 0ull;

    ++stats_.pullCalls;
    stats_.pullPages += pulled;
    outCopied = (pulled > 0u);
    return HarvestResult::Ready;
}

bool GSDx11Vram::harvestInOrder(bool wait, bool &outCopiedAny) const noexcept
{
    outCopiedAny = false;
    // 收集所有在途槽并按提交序号 seq 升序排列，保证 hostVram_ 严格按时间顺序更新
    uint32_t order[kStagingSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) order[count++] = i;
    }
    if (count == 0u) return true;

    if (count == 2u && slots_[order[0]].seq > slots_[order[1]].seq)
    {
        std::swap(order[0], order[1]);
    }

    if (wait && device_ != nullptr && device_->Context() != nullptr)
    {
        // 同步收割前刷出命令缓冲，确保在途 EVENT 能被 GPU 执行
        device_->Context()->Flush();
    }

    for (uint32_t k = 0u; k < count; ++k)
    {
        bool copied = false;
        const HarvestResult r = harvestSlot(order[k], wait, copied);
        if (r == HarvestResult::Error) return false;
        if (r == HarvestResult::Pending)
        {
            // 旧槽未就绪时停止探测更新的槽，防止逆序落盘
            break;
        }
        if (copied) outCopiedAny = true;
    }
    return true;
}

void GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return;

    // 第一步：强制同步排干所有在途异步槽，确保此前已清脏页位的 GPU 写入全部落回 hostVram_
    bool drainedAny = false;
    if (!harvestInOrder(/*wait=*/true, drainedAny)) return;

    // 第二步：计算剩余脏页（可选与 mask 求交），若为空则直接返回
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return;

    const uint32_t slotIdx = writeSlot_;
    if (!submitCopyToSlot(slotIdx, dirty, /*flushCtx=*/true)) return;

    bool copied = false;
    (void)harvestSlot(slotIdx, /*wait=*/true, copied);
}

bool GSDx11Vram::pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept
{
    if (!Ready()) return false;

    // 第一步：非阻塞探测并收割已 signaled 的旧槽（可能把上一帧结果显示到 hostVram_）
    bool harvestedAny = false;
    if (!harvestInOrder(/*wait=*/false, harvestedAny)) return false;
    if (harvestedAny) ++stats_.asyncHarvestCalls;

    // 第二步：仅把当前 脏页 ∩ mask 提交到空闲槽；双槽全忙则跳过提交，保留脏页下帧再探（绝不回拷整帧 4MiB）
    GSDx11PageSet dirty = gpuColor_.unionWith(gpuZ_);
    if (mask != nullptr) dirty = dirty.intersect(*mask);
    if (dirty.isEmpty()) return harvestedAny;

    uint32_t freeSlot = kStagingSlotCount;
    for (uint32_t offset = 0u; offset < kStagingSlotCount; ++offset)
    {
        const uint32_t idx = (writeSlot_ + offset) % kStagingSlotCount;
        if (!slots_[idx].inFlight)
        {
            freeSlot = idx;
            break;
        }
    }
    if (freeSlot == kStagingSlotCount)
    {
        ++stats_.asyncBusySkips;
        return harvestedAny;
    }

    if (submitCopyToSlot(freeSlot, dirty, /*flushCtx=*/true))
    {
        ++stats_.asyncSubmitCalls;
    }
    return harvestedAny;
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
    // 剔除在途异步槽中同一页，防止旧 GPU 数据回写覆盖本次主机写入
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight) slots_[i].pages.clear(page);
    }
    hostNewer_.set(page);
    gpuColor_.clear(page);
    gpuZ_.clear(page);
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
```
=== END FILE ===

---

### 函数级补丁：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`

> 无需修改 `gs_dx11_backend.h`；所有 staging/query 状态封装在 `GSDx11Vram` 内，并继续在 `GSDx11Backend::mtx_` 递归锁内更新。

#### 落点 1：`GSDx11Backend::Submit`（替换原 `:415-425` 拒绝回退分支，确保回拷失败时粘性传播 `OnDeviceLost`）

```cpp
    if (!res.accepted)
    {
        FlushPending();
        if (vram_ && dxReady_ && !deviceLost_)
        {
            vram_->PullGpu();
            // Q1：同步回拷若触发 Map/Query 失败，立即走粘性 OnDeviceLost 停用损坏设备
            if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
        }
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_ && !deviceLost_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        return;
    }
```

#### 落点 2：`GSDx11Backend::LoadClut`（替换原 `:475-486`）

```cpp
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    // CLUT 槽环登记（config_.clutSlots 槽；GPU CLUT 纹理上传待后续纹理路径解锁【实现待定】）
    clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
```

#### 落点 3：`GSDx11Backend::BeginTransfer`（完整替换原 `:489-503`）

```cpp
void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    if (cpu_) cpu_->BeginTransfer(command);
    if (command.direction == 0u || command.direction == 2u)
    {
        if (vram_ && !deviceLost_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
}
```

#### 落点 4：`GSDx11Backend::Sync`、`Present`、`ClearFramebuffer`、`ConsumeLocalToHostBytes`、`ReadVram`、`WriteVram`、`SnapshotVram`（完整替换原 `:536-637`）

```cpp
void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    // 强制同步收割路径：Finish / LocalToHost / Presentation / DebugReadback 必须排干在途异步槽并同步拉取脏页
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_ && !deviceLost_)
        {
            // Q1：仅当开启 PS2X_DX11_ASYNC_PULL 且未开启回放比对（enableCompare）时走非阻塞双槽轮换；
            // 默认配置与 enableCompare 均维持同步回拷，保证保守口径与比对精度一致。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (useAsyncPull)
            {
                if (config_.regionPresentPull)
                {
                    const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                    (void)vram_->PullGpuMaskedAsync(dispPages);
                }
                else
                {
                    (void)vram_->PullGpuAsync();
                }
                if (device_ && !device_->Ready())
                {
                    OnDeviceLost(device_->LastError());
                }
                else
                {
                    // 仅当无在途异步槽且无残余 GPU 脏页时才清除 gpuWroteSinceSync_
                    gpuWroteSinceSync_ = vram_->HasInFlightPull() ||
                                         !vram_->GpuColorPages().isEmpty() ||
                                         !vram_->GpuZPages().isEmpty();
                }
            }
            else
            {
                if (config_.regionPresentPull)
                {
                    const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                    vram_->PullGpuMasked(dispPages);
                }
                else
                {
                    vram_->PullGpu();
                }
                if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
                gpuWroteSinceSync_ = false;
            }
        }
        if (!deviceLost_)
        {
            if (vertexRing_) vertexRing_->EndFrame();
            if (constRing_) constRing_->EndFrame();
        }
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_ && !deviceLost_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 强制同步收割（含在途异步槽）再走 cpu_ swizzle 读回；若触发丢失，vram_ 内部已 MarkLost 阻止后续排队
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
        gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_ && !deviceLost_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 强制同步收割（含在途异步槽）再快照 host VRAM，避免拿到滞后帧
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}
```

---

### 验证方式（`smoke/` 独立自检口径）

1. **Case 1：双模式同步收割一致（阻塞 vs 异步）**
   - 分别以 `PS2X_DX11_ASYNC_PULL=0` 与 `PS2X_DX11_ASYNC_PULL=1` 运行同一组图元序列（含 `Submit` → `Present` → `Submit` → `Sync(Finish)`），随后调用 `SnapshotVram` 与若干 `ReadVram`。
   - 断言：两份 4 MiB 快照逐字节一致（`memcmp == 0`），且 `ReadVram` 返回值一致；同时开启 `enableCompare=true` 时，即便 `PS2X_DX11_ASYNC_PULL=1`，`Present` 后立即 `SnapshotVram` 与同步模式逐字节一致。
2. **Case 2：非阻塞显示不黑帧**
   - 在 `PS2X_DX11_ASYNC_PULL=1` 下连续提交 4 帧带非零颜色图元的 `Submit` + `Present`（帧间不调 `Sync`）。
   - 断言：第 2–4 帧 `PresentationFrame` 中非黑像素数 > 0；即便人为插入密集绘制使某帧 `asyncPendingSkips > 0`，当帧 `Present` 仍输出上一已收割帧的非黑画面。
3. **Case 3：未就绪槽不回拷整帧 4 MiB**
   - 配置 `regionPresentPull=true`，`display1` 仅覆盖 640×224（CT32 约 70 页），在离屏区域与显示区域同时绘制并连续 `Present`。
   - 断言：`vram.Stats().pullPages` 每次收割增量 ≤ `dispPages.count()`（远小于 512 页 / 4 MiB），且双槽均未就绪时 `asyncBusySkips` 递增、不发生阻塞且不额外触发 512 页拷贝。
4. **Case 4：Host 写入防旧槽覆写**
   - 帧 0 GPU 写入页 P（颜色 A）并 `Present(async)`；紧接着 CPU 调用 `UploadImage` 或 `WriteVram` 将页 P 写为颜色 B，再执行一次 `FlushPending()`（触发 `PushGpu`）与数次 `Present(async)`。
   - 断言：最终 `ReadVram` 读回的页 P 仍为颜色 B，未被帧 0 延迟收割的 staging 覆写回 A。

### 未验证风险

- **Intel HD 4400 驱动 `20.19.15.4531` 实测待验**：该代 Haswell 驱动在 `End(D3D11_QUERY_EVENT)` + `Flush()` 后的实际完成延迟与 `Map(D3D11_MAP_FLAG_DO_NOT_WAIT)` 触发 `DXGI_ERROR_WAS_STILL_DRAWING` 的频率需在实机上观测 `asyncPendingSkips` / `asyncBusySkips` 确认是否值得扩展到 3 槽（双槽在 60Hz 下一般足够）。
- **首帧 1 帧显示延迟**：`PS2X_DX11_ASYNC_PULL=1` 下第 0 帧首次 `Present` 若 GPU 尚未完成拷贝，会直接显示 `hostVram_` 初始内容，第 1 帧才显现第 0 帧 GPU 画面；若某些过场/菜单在单帧绘制后完全停止提交新帧，需依赖下一轮 `Present` 轮询或 `Sync(Finish)` 才能把最后一帧翻出。
- **双缓冲切换瞬间撕裂/跨页**：若游戏在每帧 `Present` 间交替切换 `dispfb1/2` 基址（FBP0/FBP1），`regionPresentPull=true` 下第 N 帧入队的是 FBP0，第 N+1 帧 `Present` 收割 FBP0 后显示的是 FBP1（滞后 1 帧）；这在 `enableCompare=false` 实时游玩时通常表现为 1 帧延迟，但若游戏逐帧仅重绘单缓冲需实机确认视觉连贯性。
WebChannel 会话已建立并关闭 (SID=jWU9Xm...LvlA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_251b0d722198a7f9 requestId=r_05914dc72e260a20 responseId=rc_75ab89f080bccbcc
生成遥测: 出 11.1K tok · 解码 142.1 t/s (峰值 301) · 端到端 53.1 t/s · 首字 125.0s · 总 208.2s

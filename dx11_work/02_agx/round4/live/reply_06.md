生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写Direct3D11着色器代码处理图形渲染需求
模型输出:
### 结论与裁决

#### 失败点定位
当前瓶颈位于 `GSDx11Vram::pullGpuInternal`：每次 `Present()`（以及回退/同步点）向 `readStaging_` 提交 `CopySubresourceRegion` / `CopyResource` 后，紧接着调用 `ctx->Map(readStaging_, 0, D3D11_MAP_READ, 0, &mapped)` 阻塞等待 GPU 完成，导致 Intel HD 4400（Haswell UMA，共享 DDR3-1333 带宽）与 i3-4170（2C4T）在显示路径上逐帧串行排干管线。同时，一期无 `IDXGISwapChain1::Present()`，若异步提交后不显式 `ctx->Flush()`，驱动命令队列可能延迟派发导致 `EVENT` 查询长期返回 `S_FALSE`。

#### 5 项设计裁决
1. **双槽异步结构与满槽策略**：
   - `GSDx11Vram` 维护 `kReadbackSlotCount = 2` 个 `GSDx11ReadbackSlot`（独立 `staging` + `ID3D11Query(D3D11_QUERY_EVENT)` + `dirty` 页集 + 递增序号 `submitSeq` + `inFlight`），并保留原 `readStaging_` 作为同步/降级回退缓冲。
   - **提交**：`Present()` 路径在 `FlushPending()` 之后，先按 `submitSeq` 升序非阻塞轮询旧槽（`GetData(..., D3D11_GETDATA_DONOTFLUSH)`），仅当 `S_OK` 时 `Map` 拷贝至 `hostVram_`；若为 `S_FALSE` 则立即停止收割（严格保持 FIFO 写序，保留旧 `hostVram_` 不阻塞）。随后若仍有新的脏页，找空闲槽 `CopySubresourceRegion` + `End(query)` + `Flush()`（立即推给 HD 4400 执行，与 raylib 呈现和下一帧 CPU 模拟并行）。
   - **双槽满且均未就绪**：选中最旧槽（最小 `submitSeq`），先 `Flush()` 再直接 `Map(READ, 0)` 走 WDDM 内核栅栏阻塞等待并收割（避免在 2C4T i3-4170 上忙等自旋）；若 `Map` 失败则标记设备丢失；若 `GetData` 返回非设备丢失错误，则自动关闭 `asyncReadbackActive_` 降级回原同步 `readStaging_` 路径。
   - **Host 写覆盖防错**：`PushGpu()` 上传 `hostNewer_` 前、`WriteVram()` 写页时，主动从所有在途槽的 `dirty` 中剔除对应页；收割时也二次计算 `copyPages = slot.dirty \ hostNewer_`，彻底杜绝 `UploadImage` / `BeginTransfer(H->L)` 后被旧在途槽回写覆盖。
2. **必须同步收割的路径（落点与顺序）**：
   - 所有同步读回统一经 `GSDx11Vram::pullGpuInternal()`，其入口**强制先调用 `drainAsyncSlotsInternal()`**（按 `submitSeq` 升序阻塞收割全部在途槽），再同步回拷残余 `gpuColor_ ∪ gpuZ_`，保证 `hostVram_` 完整一致。
   - 覆盖的后端落点与顺序：
     - `Sync(Finish / LocalToHost / Presentation / DebugReadback)`：`FlushPending()` → `vram_->PullGpu()` → `cpu_->Sync(reason)`；
     - `ReadVram`：`vram_->PullGpu()` → `cpu_->Flush()` → `cpu_->ReadVram(...)`；
     - `WriteVram`：`FlushPending()` → `vram_->PullGpu()` → `cpu_->WriteVram(...)` → `HostNewer().setAll()`；
     - `SnapshotVram`：`vram_->PullGpu()` → `cpu_->SnapshotVram(out)`；
     - `BeginTransfer(dir==1/2)` / `ConsumeLocalToHostBytes` / `LoadClut` / `ClearFramebuffer` / `Submit`（CPU 回退）：均先 `FlushPending()` → `vram_->PullGpu()` 再交 `cpu_`；
     - **回放比对模式**（`config_.replayVerifyMode == true`）：`Present()` 跳过异步路径，直接走 `PullGpuMasked` / `PullGpu`，消除 1 帧异步延迟。
3. **精确回拷范围**：
   - 提交阶段仅对 `(gpuColor_ ∪ gpuZ_) ∩ mask`（`Present` 传入 `ComputeDisplayPages(displayRegs_)`）按连续页区间合并 `CopySubresourceRegion`；
   - 收割阶段仅对 `slot.dirty \ hostNewer_` 按连续页区间 `memcpy`，不做整 4 MiB 全量拷贝；
   - 提交成功后仅清除 `gpuColor_.clearBits(dirty)` 与 `gpuZ_.clearBits(dirty)`，未回拷的离屏脏页保持标记（与 P1-5 口径一致）。
4. **生命周期、UAV 解绑与线程安全**：
   - 拷贝 `gpuBuf_` 前必须先 `UnbindUav()`；`Map`/`Unmap` 与 `GetData` 不依赖 UAV 绑定态。
   - `Reset()` 仅丢弃在途槽标记（不阻塞、不释放 COM 对象），随后整页 `PushGpu()`；`Shutdown()` / `OnDeviceLost()` 释放全部 `staging` 与 `eventQuery` COM 对象，`TryInitializeDevice()` 统一重建。
   - 全部操作在 `GSDx11Backend::mtx_` 互斥锁内串行执行，符合 `ID3D11DeviceContext` 单线程契约。
5. **开关与回退口径**：
   - `GSDx11Config::asyncReadback` 默认 `false`（与现有保守同步口径一致），环境变量 `PS2X_DX11_ASYNC_READBACK=1` 开启、`=0` 一键回退；
   - `GSDx11Config::replayVerifyMode` 默认 `false`，环境变量 `PS2X_DX11_REPLAY_VERIFY=1` 强制 `Present()` 同步收割；
   - HD 4400 初始化创建 `EVENT` 查询失败或运行期 `GetData` 异常时，自动降级至旧同步路径（`readStaging_`），不崩溃、不丢帧。

---

### 配置项补丁（函数级 / 结构级）

**落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` — `struct GSDx11Config` 成员末尾插入：

```h
    // Q6：DX11 显示路径双槽异步读回开关（默认 false，保持与现状保守同步口径一致；
    // 通过 PS2X_DX11_ASYNC_READBACK=1 启用，=0 一键回退同步 Map）。
    bool asyncReadback = false;
    // Q6：回放/逐帧比对模式（默认 false；PS2X_DX11_REPLAY_VERIFY=1 时 Present 强制同步收割，
    // 消除异步双槽的 1 帧延迟以保证逐帧确定性比对）。
    bool replayVerifyMode = false;
```

**落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` — `LoadGSDx11ConfigFromEnv()` 内读取其他布尔 env 开关处追加：

```cpp
    // Q6：异步双槽读回与回放比对开关（默认均关，保持保守口径；支持 env 一键启停/回退）
    if (const char *v = std::getenv("PS2X_DX11_ASYNC_READBACK"); v != nullptr && v[0] != '\0')
    {
        cfg.asyncReadback = (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0 || std::strcmp(v, "TRUE") == 0);
    }
    if (const char *v = std::getenv("PS2X_DX11_REPLAY_VERIFY"); v != nullptr && v[0] != '\0')
    {
        cfg.replayVerifyMode = (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0 || std::strcmp(v, "TRUE") == 0);
    }
```

---

### 完整文件补丁

=== FILE: src/lib/gs/dx11/gs_dx11_vram.h ===
```h
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h
// 来源：reply_11（r_b4f595dbb8de7f0e/rc_8b3b44d29b7e8ff6，4 Neon）+ Q6 异步双槽读回补丁
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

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
    // Q6：双槽异步读回统计（用于观察 HD 4400 收割/跳过/满槽阻塞与降级频率）
    uint64_t asyncSubmits = 0ull;
    uint64_t asyncHarvests = 0ull;
    uint64_t asyncSkippedNotReady = 0ull;
    uint64_t asyncStallWaits = 0ull;
    uint64_t asyncFallbackSync = 0ull;
};

class GSDx11Vram
{
public:
    static constexpr uint32_t kReadbackSlotCount = 2u;

    GSDx11Vram() = default;
    ~GSDx11Vram();

    GSDx11Vram(const GSDx11Vram &) = delete;
    GSDx11Vram &operator=(const GSDx11Vram &) = delete;

    // enableAsyncReadback 默认 false，保持旧调用方与保守同步口径兼容。
    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device,
                    bool enableAsyncReadback = false) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    GSDx11PageSet &HostNewer() noexcept { return hostNewer_; }
    const GSDx11PageSet &HostNewer() const noexcept { return hostNewer_; }
    GSDx11PageSet &GpuColorPages() noexcept { return gpuColor_; }
    const GSDx11PageSet &GpuColorPages() const noexcept { return gpuColor_; }
    GSDx11PageSet &GpuZPages() noexcept { return gpuZ_; }
    const GSDx11PageSet &GpuZPages() const noexcept { return gpuZ_; }

    void PushGpu() noexcept;
    void PullGpu() noexcept { pullGpuInternal(nullptr); }
    // P1-5：只回拷 dirty ∩ mask 的页集；mask 为空指针表示整块脏页。
    void PullGpuMasked(const GSDx11PageSet &mask) noexcept { pullGpuInternal(&mask); }
    // Q6：显示路径专用双槽异步读回（先非阻塞收割旧槽，再提交本次脏页拷贝 + EVENT 查询）。
    void PullGpuAsync() noexcept { pullGpuAsyncInternal(nullptr); }
    void PullGpuAsyncMasked(const GSDx11PageSet &mask) noexcept { pullGpuAsyncInternal(&mask); }
    // Q6：强制按 FIFO 顺序等待并收割全部在途异步槽（同步读回/比对点前调用）。
    void DrainAsyncReadbacks() const noexcept { drainAsyncSlotsInternal(); }
    bool IsAsyncReadbackActive() const noexcept { return asyncReadbackActive_; }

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
        return hostVram_ != nullptr && vramSize_ > 0u && device_ != nullptr &&
               device_->Ready() && gpuBuf_ && readStaging_ && srv_ && uav_;
    }
    const GSDx11VramStats &Stats() const noexcept { return stats_; }

private:
    struct ReadbackSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> staging;
        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
        GSDx11PageSet dirty{};
        uint64_t submitSeq = 0ull;
        bool inFlight = false;
    };

    void pullGpuInternal(const GSDx11PageSet *mask) const noexcept;
    void pullGpuAsyncInternal(const GSDx11PageSet *mask) const noexcept;
    void copyDirtySpansToStaging(ID3D11DeviceContext *ctx, ID3D11Buffer *staging,
                                 const GSDx11PageSet &dirty) const noexcept;
    uint32_t copyDirtySpansFromMapped(const uint8_t *src, const GSDx11PageSet &pages) const noexcept;
    bool harvestSlotMapped(ReadbackSlot &slot, bool blockingWait) const noexcept;
    void harvestReadySlots() const noexcept;
    void drainAsyncSlotsInternal() const noexcept;
    void downgradeAsyncToSync() const noexcept;
    static bool ComputePixelOffset(uint32_t psm, uint32_t base, uint32_t bw,
                                   uint32_t x, uint32_t y, uint32_t vramSize,
                                   uint32_t &outOffset, uint32_t &outBpp) noexcept;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSDx11Device *device_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> gpuBuf_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> readStaging_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav_;
    // P1-1：只读纹理镜像（SRV 绑定，不做 UAV），CopyResource 自 gpuBuf_。
    Microsoft::WRL::ComPtr<ID3D11Buffer> texBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSrv_;

    // Q6：双槽异步读回资源（staging + EVENT 查询）；驱动不支持或异常时降级至 readStaging_。
    mutable ReadbackSlot asyncSlots_[kReadbackSlotCount]{};
    mutable uint64_t nextSubmitSeq_ = 0ull;
    bool asyncReadbackRequested_ = false;
    mutable bool asyncReadbackActive_ = false;

    mutable GSDx11PageSet hostNewer_{};
    mutable GSDx11PageSet gpuColor_{};
    mutable GSDx11PageSet gpuZ_{};
    mutable bool uavBound_ = false;
    mutable GSDx11VramStats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_vram.cpp ===
```cpp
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
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
//       + Q6 异步双槽读回接入补丁
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_vram.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace
{
struct VsInputCpu
{
    float pos[2];
    float color[4];
    float tex[2];
    float q;
    uint32_t uv[2];
    float fog;
    float zDs[2];
};
static_assert(sizeof(VsInputCpu) == 56u, "VsInputCpu must match HLSL VsInput");

struct alignas(16) GsDrawCbCpu
{
    uint32_t fbInfo[4];
    uint32_t zInfo[4];
    uint32_t scissor[4];
    uint32_t texInfo[4];
    uint32_t texSize[4];
    uint32_t texClut[4];
    uint32_t texClamp[4];
    uint32_t alphaState[4];
    uint32_t flags[4];
    uint32_t bbox[4];
    uint32_t mask[4][4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    uint32_t vZBits[3][4];
};
static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");

// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。

// P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
{
    GSDx11PageSet out{};
    if (regs == nullptr) return out;
    for (int slot = 0; slot < 2; ++slot)
    {
        const uint64_t dispfb = slot == 0 ? regs->dispfb1 : regs->dispfb2;
        const uint64_t display = slot == 0 ? regs->display1 : regs->display2;
        const uint32_t fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        const uint32_t fbw = static_cast<uint32_t>((dispfb >> 9) & 0x3Fu);
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        if (fbw == 0u) continue;
        const uint32_t dw = static_cast<uint32_t>((display >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display >> 23) & 0x0Fu);
        const uint32_t width = (dw + 1u) / (magh + 1u);
        const uint32_t height = dh + 1u;
        const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
        for (uint32_t y = 0u; y < height && y < 1024u; ++y)
        {
            for (uint32_t x = 0u; x < width && x < 2048u; ++x)
            {
                uint32_t byteOff;
                if (offset != nullptr)
                    byteOff = offset(fbp, fbw, x, y);
                else
                    byteOff = fbp * 256u + y * fbw * 64u * 4u + x * 4u;
                out.set(GSDx11PageSet::pageOfOffset(byteOff));
            }
        }
    }
    return out;
}

// R2-3：合批状态签名。连续图元该签名一致才合并进一次 Draw；任一 OM/纹理/混合状态
// 不同即拆批（避免把两套 OM 状态混在一次 Draw 里）。
// round2-fix P1-3：字段表与 FillCbFromBatch 实际打入 CB 的字段对齐，避免两份口径漂移。
struct DrawStateSig
{
    // 帧缓冲 / 深度目标
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    // 纹理基址/尺寸/CLUT 族
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // 纹理寻址 clamp
    uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
    // texa / tex1
    uint32_t texaPack = 0;  // ta0|(ta1<<8)
    uint32_t tex1Mmin = 0;
    // 混合 / prim 标志
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
    uint32_t dimx = 0, ctxt = 0;
    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                       ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    // round3 B4：补齐漏键字段
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                  (static_cast<uint32_t>(t1.mxl) << 1u) |
                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                  (static_cast<uint32_t>(t1.l) << 6u) |
                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = static_cast<uint32_t>(batch.state.dimx);
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlotCursor) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u);
    cb.flags[1] = clutSlotCursor;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

void FillVertsFromBatch(VsInputCpu *verts, const GSPrimitiveBatch &b) noexcept
{
    // P0-2：TRIANGLELIST 拓扑，每图元 3 顶点（v0,v1,v2），图元间不插入连接点。
    for (uint32_t k = 0u; k < 3u; ++k)
    {
        const auto &sv = b.vertices[k];
        verts[k] = VsInputCpu{{sv.x, sv.y}, {float(sv.r), float(sv.g), float(sv.b), float(sv.a)},
                              {sv.s, sv.t}, sv.q, {sv.u, sv.v}, float(sv.fog), {float(sv.z), 0.0f}};
    }
}
} // namespace

GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
    : config_(config), cpu_(std::make_unique<GSCpuBackend>())
{
    lastError_[0] = '\0';
}

GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

void GSDx11Backend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (cpu_) cpu_->SetRasterThreads(participants);
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    // Q6：仅在显式启用 asyncReadback 且非回放比对模式时申请双槽异步 staging + EVENT 查询。
    const bool wantAsync = config_.asyncReadback && !config_.replayVerifyMode;
    if (!vram_->Initialize(vram, vramSize, *device_, wantAsync))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!cpu_) cpu_ = std::make_unique<GSCpuBackend>();
    cpu_->SetAsync(config_.enableCpuAsync);
    if (displayRegs_ != nullptr) cpu_->SetDisplayRegisters(displayRegs_);
    cpu_->Initialize(vram, vramSize);

    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    deviceLost_ = false;

    if (TryInitializeDevice(vram, vramSize))
    {
        dxReady_ = true;
    }
    else
    {
        dxReady_ = false;
        if (constRing_) constRing_->Shutdown();
        if (vertexRing_) vertexRing_->Shutdown();
        if (shaders_) shaders_->Shutdown();
        if (vram_) vram_->Shutdown();
        if (device_) device_->Shutdown();
    }
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    ctx.enableClutSample = config_.enableClutSample;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        // Q6：CPU 回退前经 PullGpu() 同步收割全部在途异步槽 + 残余脏页，确保 host VRAM 完整。
        if (vram_) vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        return;
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    pending_.push_back(PendingBatch{batch, bm, box});

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // v2/A7：CLUT 备忘录追加比较纹理基址/宽度/PSM，避免 tbp0/tbw/psm 变化时误判同 CLUT
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu(); // 同步收割在途异步槽，防止 CLUT 源页仍在途
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    // CLUT 槽环登记（config_.clutSlots 槽；GPU CLUT 纹理上传待后续纹理路径解锁【实现待定】）
    clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        // Local-to-Host / Local-to-Local 必须同步收割全部在途异步槽与脏页。
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost(device_->LastError());
    }
    if (cpu_) cpu_->BeginTransfer(command);
    if (command.direction == 0u || command.direction == 2u)
    {
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
}

void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->Flush();
    if (device_ && dxReady_ && !deviceLost_)
    {
        device_->NoteFlush();
        if (device_->CheckDeviceRemoved()) OnDeviceLost(device_->LastError());
    }
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本（内部会同步剔除在途异步槽中的 hostNewer_ 页）
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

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
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // Q6：所有 host 可见同步点强制经 PullGpu() 等待并收割全部在途异步槽 + 残余脏页。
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
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_)
        {
            // Q6：仅在启用 asyncReadback、非回放比对模式且 EVENT 查询未降级时走双槽异步读回；
            // 其余情况（默认保守口径 / 回放比对 / HD4400 查询降级）走原同步回拷并排干残余槽。
            const bool useAsync = config_.asyncReadback && !config_.replayVerifyMode &&
                                  vram_->IsAsyncReadbackActive();
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsync)
                    vram_->PullGpuAsyncMasked(dispPages);
                else
                    vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsync)
                    vram_->PullGpuAsync();
                else
                    vram_->PullGpu();
            }
            if (device_ && !device_->Ready())
            {
                OnDeviceLost(device_->LastError());
            }
            else if (!useAsync)
            {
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
    if (ok && vram_)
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
    // v2/A4 + Q6：PullGpu() 会先同步收割全部在途异步槽再回拷残余脏页，确保 cpu_ swizzle 读到最新值。
    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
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
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期 host VRAM 为权威：PullGpu() 强制收割全部在途异步槽与残余脏页，再交给 CPU 侧快照。
    if (vram_ && dxReady_ && !deviceLost_) { vram_->PullGpu(); gpuWroteSinceSync_ = false; }
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSDx11Backend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
    }
    vram_->UnbindUav();

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(3u, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u);
    cb.flags[1] = clutSlotCursor_;
    cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
    cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
    cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
    cb.bbox[3] = static_cast<uint32_t>(item.bbox.maxY);
    // cb.mask[4][4] 已零初始化，保留 16B 步长掩码槽供后续扩展

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // P1-1：t1 绑只读纹理镜像（CopyResource 自 vram gpuBuf）；CLUT t0 仍空，
    // enableClutSample 默认关，T8/T4 索引纹理继续回退 CPU。
    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
    {
        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
        ctx->PSSetShaderResources(1u, 1u, &texSrv);
    }

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(3u, 0u); // 单图元 3 顶点三角（TRIANGLELIST）

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    return true;
}

bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];
    const uint32_t vertCount = 3u * static_cast<uint32_t>(count);

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(vertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, first.batch, first.bbox, clutSlotCursor_);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    for (size_t i = 0u; i < count; ++i)
        FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // P1-1：t1 绑只读纹理镜像；CLUT t0 仍空。
    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
    {
        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
        ctx->PSSetShaderResources(1u, 1u, &texSrv);
    }

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(vertCount, 0u);

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    return true;
}

void GSDx11Backend::FlushPending() noexcept
{
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            vram_->CopyTextureMirror(); // P1-1：flush 边界同步只读纹理镜像
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->GpuColorPages().orWith(batchColorPages_);
        vram_->GpuZPages().orWith(batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    if (vram_)
    {
        const GSDx11VramStats &vs = vram_->Stats();
        std::fprintf(stderr,
                     "  [vram-async] active=%d submits=%llu harvests=%llu skipped=%llu stalls=%llu fallbackSync=%llu\n",
                     vram_->IsAsyncReadbackActive() ? 1 : 0,
                     static_cast<unsigned long long>(vs.asyncSubmits),
                     static_cast<unsigned long long>(vs.asyncHarvests),
                     static_cast<unsigned long long>(vs.asyncSkippedNotReady),
                     static_cast<unsigned long long>(vs.asyncStallWaits),
                     static_cast<unsigned long long>(vs.asyncFallbackSync));
    }
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)
{
    return std::make_unique<GSDx11Backend>(config);
}

std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)
{
    const GSDx11Config &cfg = LoadGSDx11ConfigFromEnv();
    if (cfg.backend == GSDx11BackendChoice::Dx11)
    {
        auto dx = std::make_unique<GSDx11Backend>(cfg);
        if (displayRegs != nullptr) dx->SetDisplayRegisters(displayRegs);
        return dx;
    }
    auto cpu = std::make_unique<GSCpuBackend>();
    if (displayRegs != nullptr) cpu->SetDisplayRegisters(displayRegs);
    return cpu;
}
```
WebChannel 会话已建立并关闭 (SID=1rRh0u...4buw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_8d80e91c77139907 requestId=r_2154ac1c051da52b responseId=rc_7e711534fd224efc
生成遥测: 出 22.8K tok · 解码 138.0 t/s (峰值 664) · 端到端 87.5 t/s · 首字 91.0s · 总 260.4s

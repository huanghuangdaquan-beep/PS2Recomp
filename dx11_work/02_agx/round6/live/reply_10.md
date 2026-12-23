生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 强化环形上传机制与GPU同步纪律
[Agent 状态] 论证RING环形缓冲生命周期与安全机制
[Agent 状态] 核对HW_RT六处Resolve同步触发点
[Agent 状态] 部署GPU围栏与 staging 异步收割
[思考] 分析DX11源码修复图形环渲染问题
模型输出:
### 核心结论

1. **R6-D13 环形上传安全裁决**：**现状代码不可跨帧复用**，裁决维持保守口径——**默认 `enableRingReuse = false`，未接入基于 `ID3D11Query(D3D11_QUERY_EVENT)` 的分段租约围栏前，绝不跨帧持有切片、绝不取消回绕 `D3D11_MAP_WRITE_DISCARD`**。现状虽通过“帧首 `usedBytes_==0` 强制 `DISCARD` + 帧内单调递增 `NO_OVERWRITE` + 满容回绕 `DISCARD`”避免了帧内覆盖，但存在 5 处实际缺口：① 缺少 16–64 MiB 容量 clamp 与 `kPrimBytes=320B` 校验；② `StructuredBuffer` 模式下未强制校验 `allocOffset % elementStride_ == 0`（对 40B 等非 16B 倍数步长会错位）；③ `Map` 返回 `DXGI_ERROR_DEVICE_REMOVED/RESET` 时未主动调 `device_.MarkLost()`；④ `gs_dx11_backend.cpp` 的 `BindAndDrawBatch` 在 `Alloc` 之后才校验 `isIndexed`，失败会泄漏 `mapped_` 锁；⑤ `MaybeLogStats` 未打印 `wrapCount/discardCount/mapFailCount`。在 HD 4400 UMA 实测 `DYNAMIC_RING` 上传耗时放大约 7 倍（`upd 773ms/s`）的背景下，环形复用开关必须保持默认 `0`。
2. **R6-D14 HW_RT 读回六触发点核对结论**：HEAD 的 `gs_dx11_vram.cpp` 已通过 Q1 双 staging + 双 `D3D11_QUERY_EVENT` 闭环了 **UAV (`gpuBuf_`) → host** 的同步/异步回读，但 **HW_RT（RTV/DSV）→ staging → host 的 resolve 闭环在六处触发点全部缺失**（仅靠 `vram_->PullGpu()` 无法读回 RTV/DSV，且严禁从 `hostNewer_` 反推 RTV 脏页）：

| 触发点（R2-77） | UAV (`gpuBuf_`) 现状 | HW_RT (RTV/DSV) 现状 | 裁决与必需动作 |
| :--- | :--- | :--- | :--- |
| **1. `BeginTransfer`** | 已闭环（`FlushPending` + 同步 `PullGpu`） | **缺失** | `Host→Local` 标全脏前与 `Local→Host/Local` 前，均须先同步 resolve RTV/DSV → host，再失效活跃 HW_RT |
| **2. `UploadImage`** | 已闭环（判在途/脏页后同步 `PullGpu`） | **缺失** | `cpu_->UploadImage` 前强制同步 resolve（不看 `hostNewer_`），上传后失效活跃 HW_RT |
| **3. `PushGpu`（含 UAV 回退）** | 已闭环（`UpdateSubresource` + 剔除在途槽 + 标 `mirrorDirty_`） | **缺失** | UAV 回退分支必须严格按 `Resolve(sync)` → 显式 `PushGpu()` → `BindGpuUavState()` 执行；`PushGpu` 后若与活跃 FBP/ZBP 重叠则失效 RTV |
| **4. `PullGpu`（含 `ReadVram`/`SnapshotVram`/`Sync` 等）** | 已闭环（`harvestInOrder(true)` + `EVENT` 同步收割） | **缺失** | 先排干 UAV 在途异步槽（防旧槽倒灌），再同步 resolve RTV/DSV → host 并剔除重合异步槽页 |
| **5. `Present`** | 已闭环（支持 Q1 `PullGpuMaskedAsync` / 同步回退） | **缺失** | 唯一允许在 `asyncPull && !enableCompare` 走双槽异步 EVENT resolve 的点；比对模式强制同步 |
| **6. `FBP 切换`（`ActivateHwTarget`）** | 不适用（UAV 无独立 RTV） | **缺失**（原依赖 `texOverlap` 兜底，脆弱） | 切出脏 RTV 时先同步 resolve（清脏位防重复），**紧接着显式 `PushGpu()`**，再装载新 FBP |

---

## 一、R6-D13 环形上传安全论证清单与最小安全补丁

### 1.1 逐项安全核对清单

1. **Buffer 范围、容量与 clamp**
   - **现状已有**：`gs_dx11_ring.cpp:69-75` 使用 `uint64_t rawBytes = uint64_t(elementStride_) * capacityElements_`，校验 `0 < rawBytes <= 0x40000000ull`（1 GiB）防止 32 位乘溢出；`Alloc` 校验 `rawReq <= capacityBytes_` 与 `reqBytes <= capacityBytes_`。
   - **现状缺失**：未实现针对大环形实验缓冲的 16–64 MiB clamp（默认 32 MiB，`kPrimBytes = 320u = 80 × uint32`）；且对 `D3D11_BIND_CONSTANT_BUFFER` 未限制 `ByteWidth <= 65536u`（当前 `constRing_` 仅 64×416B=26,880B 未超限，但后端绑定用的是无偏移的 `VSSetConstantBuffers`/`PSSetConstantBuffers`，一旦开启 cbuffer reuse 会读错偏移——现状靠 `RingReuseEnabled()` 对 CB 硬返回 `false` 兜底，必须保持）。
2. **对齐（`elementStride_` / `alignment_` 与 16B 口径）**
   - **现状已有**：`alignment_` 对 CB 取 256B、其余取 16B（均为 2 的幂）；`AlignUpSafe` 对非 2 的幂自动回退 16B 并钳位至 `UINT32_MAX`。
   - **现状缺失**：当 `bind_ == D3D11_BIND_SHADER_RESOURCE`（`StructuredBuffer`）时，`CreateShaderResourceView` 用 `NumElements = capacityBytes_ / elementStride_`。若 `elementStride_` 不是 `alignment_` 的整数倍（如 40B），`AlignUpSafe(usedBytes_, 16u)` 会产生无法被 `elementStride_` 整除的 `allocOffset`，导致 HLSL `StructuredBuffer[firstElement + i]` 寻址错位。`kPrimBytes = 320u` 恰好是 `16u` 的 20 倍，但代码层应显式校验：StructuredBuffer 启用 `NO_OVERWRITE` 时要求 `(elementStride_ % alignment_) == 0u`，否则自动退回 `DISCARD`。
3. **`Alloc` 回绕判定与溢出**
   - **现状已有**：`usedBytes_ == 0u || allocOffset + reqBytes > capacityBytes_` 时重置 `allocOffset = 0u` 并使用 `WRITE_DISCARD`。
   - **现状隐患**：`allocOffset + reqBytes` 为 32 位无符号加法，虽受限于 `capacityBytes_ <= 1GiB` 暂不溢出，但应改为 `uint64_t` 比较（`static_cast<uint64_t>(allocOffset) + reqBytes > capacityBytes_`）。
4. **`UnmapSlice` / `EndFrame` 生命周期**
   - **现状已有**：`mapped_` 互斥状态禁止嵌套 `Map`；`UnmapSlice` 核对 `slice.buffer == buffer_.Get()` 后解映射；`EndFrame` 兜底解映射并归零 `usedBytes_`。
   - **现状缺陷（调用侧泄漏）**：`gs_dx11_backend.cpp` 的 `BindAndDrawBatch` 在第 805–811 行先调用 `vertexRing_->Alloc` 和 `constRing_->Alloc`，却在第 823–829 行才检查 `isIndexed` 与 `clutState_->EnsureIndexedTexSrv(...)`；若后者失败直接 `return false`，会导致 `vSlice` 和 `cSlice` 未调用 `UnmapSlice` 就退出（须把资源预检前移到 `Alloc` 之前）。
5. **`D3D11_MAP_WRITE_NO_OVERWRITE` 语义与驱动能力门**
   - **帧内语义正确**：当 `enableRingReuse == true` 时，帧首 `usedBytes_ == 0u` 强制 `WRITE_DISCARD`（驱动重命名底层物理页），帧内后续 `Alloc` 写入严格不重叠的 `[allocOffset, allocOffset + reqBytes)`，满容回绕时再次 `WRITE_DISCARD`，符合 D3D11 规范。
   - **能力门核对**：`RingReuseEnabled()` 当前检查 `caps.supportsNoOverwriteStructuredSrv && caps.supportsStructuredDynamicBuffer`。对 `D3D11_BIND_VERTEX_BUFFER`，D3D11 核心规范原生支持 `NO_OVERWRITE`；对 `D3D11_BIND_SHADER_RESOURCE`，必须校验 `supportsNoOverwriteStructuredSrv`（来自 `D3D11_FEATURE_D3D11_OPTIONS::MapNoOverwriteOnDynamicBufferSRV`）；对 `D3D11_BIND_CONSTANT_BUFFER` 继续硬禁用。
6. **GPU 未完成读取时回绕检测与拒绝覆盖（FL11_1 围栏模型与保守裁决）**
   - **缺失点**：现状无任何 GPU 读指针/围栏追踪。切片租约在 `UnmapSlice()` 后并未结束，而是持续到**所有引用该切片的 `Draw()` 之后发出的 `ID3D11Query(D3D11_QUERY_EVENT)` 返回 `S_OK && done == TRUE`**。
   - **FL11_1 最小可行围栏模型**：若未来要做无 `DISCARD` 跨帧环形复用，需维护定长租约环 `Lease{endOffset, eventQuery, inFlight}`：每帧 `EndFrame()` 发 `ctx->End(q)` 封存本帧 `writeOffset_`；`Alloc` 前用 `GetData(q, &done, sizeof(done), 1u)`（`DONOTWAIT`）非阻塞推进 `gpuReadOffset_`；若新写区间与 `[gpuReadOffset_, writeOffset_)` 重叠，必须**拒绝覆盖**并降级为 `WRITE_DISCARD`（让驱动重命名）或返回失败回退 CPU。
   - **最终裁决**：**不启用跨帧复用，维持现有“帧首与回绕强制 `WRITE_DISCARD`、绝不跨帧持有切片”的保守策略**。理由：在 FL11_1 驱动上 `WRITE_DISCARD` 已由内核态内存重命名天然隔离 GPU 在途读，零额外 `EVENT` 轮询开销；而跨帧环形在 HD 4400 UMA 实测反劣化 7 倍。
7. **设备丢失 / `Map` 失败路径与 staging 降级边界**
   - **关键约束**：D3D11 规范**禁止对 `D3D11_USAGE_DYNAMIC` 缓冲调用 `UpdateSubresource`**。因此当 `Map` 失败时：
     - 若 `hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET`：设备已丢失，任何 staging/DEFAULT 降级都必败，**必须立即调 `device_.MarkLost(false, "RingMapLost", hr)`** 走粘性 CPU 接管。
     - 若 `mapType == D3D11_MAP_WRITE_NO_OVERWRITE` 且非设备丢失（如驱动暂时拒绝无覆盖映射）：可**单次降级重试 `D3D11_MAP_WRITE_DISCARD`（重置 `allocOffset = 0`）**，并记录 `discardFallbackCount`；若仍失败则递增 `mapFailCount` 返回 `false`，由后端走 CPU 回退。
     - 若需不依赖 `USAGE_DYNAMIC` 的纯 `UpdateSubresource` 备选上传，必须使用独立创建的 `D3D11_USAGE_DEFAULT` 缓冲（不可复用动态 `buffer_`），这与环形 `Map` 语义互斥，仅作未来独立配置分支而非 `Alloc()` 内静默切换。
8. **与 R6-D6 Batcher V2 顶点布局（40B）的配套边界 & `DYNAMIC_RING` 默认关依据**
   - `sizeof(GsHwVertex) == 40u` 非 2 的幂，**严禁**作为 `alignment_`；传 `elementStride = 40u` 时 `alignment_` 保持 `16u`。单次 `Alloc(vertCount)` 内部顶点紧密排列（stride=40B），仅切片起始偏移 `vSlice.offset` 按 16B 向上对齐（切片间最多 8B padding）。**边界要求**：单次 `Draw` 的全部顶点必须来自同一次 `Alloc`，禁止跨两次 `Alloc` 拼接连续顶点流；若作为 `StructuredBuffer`（如 `kPrimBytes = 320B = 80×uint32`），`320 % 16 == 0`，可用 `firstElement = slice.offset / 320u` 无缝索引。
   - `DYNAMIC_RING` 保持默认 `0` 的依据：目标硬件 Intel HD 4400（DDR3-1333 UMA，20.8 GB/s 共享带宽）实测开启后上传耗时 `upd = 773ms/s`（放大约 7 倍），因 Haswell 核显驱动对大块动态环缓冲的 WC 内存冲刷与重命名代价过高，必须默认关并仅在独立 A/B 验证通过后再考虑组合。

### 1.2 最小安全加固补丁

#### 完整文件：`src/lib/gs/dx11/gs_dx11_ring.h`

=== FILE: src/lib/gs/dx11/gs_dx11_ring.h ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h
// R6-D13 加固：16–64MiB 容量 clamp 工具、StructuredBuffer 对齐校验、设备丢失粘性上报与诊断统计
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <cstdint>
#include <d3d11_1.h>
#include <wrl/client.h>

// 切片生命周期仅到 UnmapSlice() / 下一次 Alloc() / EndFrame() 前有效；
// 未接入分段 ID3D11Query(EVENT) 围栏前严禁跨帧持有切片。
struct GSDx11RingSlice
{
    ID3D11Buffer *buffer = nullptr;
    uint32_t offset = 0u;
    uint32_t size = 0u;
    void *mapped = nullptr;
};

struct GSDx11RingStats
{
    uint64_t wrapCount = 0ull;
    uint64_t discardCount = 0ull;
    uint64_t noOverwriteCount = 0ull;
    uint64_t discardFallbackCount = 0ull; // NO_OVERWRITE 失败退回 DISCARD 次数
    uint64_t mapFailCount = 0ull;
};

class GSDx11RingBuffer
{
public:
    // R6-D13：实验大环形缓冲默认 32MiB，合法范围 clamp [16MiB, 64MiB]，图元步长 320B (80×uint32)
    static constexpr uint32_t kDefaultBigRingBytes = 32u * 1024u * 1024u;
    static constexpr uint32_t kMinBigRingBytes = 16u * 1024u * 1024u;
    static constexpr uint32_t kMaxBigRingBytes = 64u * 1024u * 1024u;
    static constexpr uint32_t kPrimBytes = 320u;

    static uint32_t ClampBigRingBytes(uint32_t requestedBytes) noexcept;

    GSDx11RingBuffer(GSDx11Device &device,
                     const GSDx11Config &config,
                     D3D11_BIND_FLAG bind,
                     uint32_t elementStride,
                     uint32_t capacityElements,
                     const char *debugName = nullptr) noexcept;
    ~GSDx11RingBuffer();

    GSDx11RingBuffer(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer &operator=(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer(GSDx11RingBuffer &&) = delete;
    GSDx11RingBuffer &operator=(GSDx11RingBuffer &&) = delete;

    bool EnsureCreated() noexcept;
    void EndFrame() noexcept;
    void Shutdown() noexcept;

    bool Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept;
    void UnmapSlice(const GSDx11RingSlice &slice) noexcept;

    uint32_t UsedBytes() const noexcept { return usedBytes_; }
    uint32_t CapacityBytes() const noexcept { return capacityBytes_; }
    uint32_t ElementStride() const noexcept { return elementStride_; }
    uint32_t Alignment() const noexcept { return alignment_; }
    bool RingReuseEnabled() const noexcept;
    ID3D11Buffer *Buffer() const noexcept { return buffer_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    const GSDx11RingStats &Stats() const noexcept { return stats_; }
    const char *LastError() const noexcept { return lastError_; }

private:
    static uint32_t AlignUpSafe(uint32_t value, uint32_t alignment) noexcept;
    static bool IsDeviceRemovedHr(HRESULT hr) noexcept;
    void recordError(const char *stage, HRESULT hr) noexcept;

    GSDx11Device &device_;
    GSDx11Config config_{};
    D3D11_BIND_FLAG bind_ = D3D11_BIND_VERTEX_BUFFER;
    uint32_t elementStride_ = 16u;
    uint32_t capacityElements_ = 0u;
    uint32_t alignment_ = 16u;
    uint32_t capacityBytes_ = 0u;
    uint32_t usedBytes_ = 0u;
    bool mapped_ = false;
    const char *debugName_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    GSDx11RingStats stats_{};
    char lastError_[128]{};
};
```
=== END FILE ===

#### 完整文件：`src/lib/gs/dx11/gs_dx11_ring.cpp`

=== FILE: src/lib/gs/dx11/gs_dx11_ring.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp
// R6-D13 加固：保守 DISCARD 默认策略、64 位回绕防溢出、StructuredBuffer 步长整除门、设备丢失粘性上报
#include "gs_dx11_ring.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

uint32_t GSDx11RingBuffer::ClampBigRingBytes(uint32_t requestedBytes) noexcept
{
    if (requestedBytes == 0u) return kDefaultBigRingBytes;
    return std::clamp(requestedBytes, kMinBigRingBytes, kMaxBigRingBytes);
}

GSDx11RingBuffer::GSDx11RingBuffer(GSDx11Device &device,
                                   const GSDx11Config &config,
                                   D3D11_BIND_FLAG bind,
                                   uint32_t elementStride,
                                   uint32_t capacityElements,
                                   const char *debugName) noexcept
    : device_(device),
      config_(config),
      bind_(bind),
      elementStride_(elementStride == 0u ? 16u : elementStride),
      capacityElements_(capacityElements),
      // 仅使用 2 的幂对齐：CB 256B（FL11_1 常量块粒度），VB/SRV 16B（禁止用 40B 等非 2 次幂步长当 alignment）
      alignment_(bind == D3D11_BIND_CONSTANT_BUFFER ? 256u : 16u),
      debugName_(debugName)
{
    lastError_[0] = '\0';
}

GSDx11RingBuffer::~GSDx11RingBuffer()
{
    Shutdown();
}

uint32_t GSDx11RingBuffer::AlignUpSafe(uint32_t value, uint32_t alignment) noexcept
{
    // 非 2 的幂对齐强制回退 16B
    if (alignment == 0u || (alignment & (alignment - 1u)) != 0u)
    {
        alignment = 16u;
    }
    const uint64_t aligned = (static_cast<uint64_t>(value) + alignment - 1ull) &
                             ~static_cast<uint64_t>(alignment - 1u);
    return aligned > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(aligned);
}

bool GSDx11RingBuffer::IsDeviceRemovedHr(HRESULT hr) noexcept
{
    return hr == DXGI_ERROR_DEVICE_REMOVED ||
           hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG ||
           hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

void GSDx11RingBuffer::recordError(const char *stage, HRESULT hr) noexcept
{
    std::snprintf(lastError_, sizeof(lastError_), "%s[%s]: 0x%08lX",
                  debugName_ != nullptr ? debugName_ : "ring",
                  stage != nullptr ? stage : "err",
                  static_cast<unsigned long>(hr));
}

bool GSDx11RingBuffer::RingReuseEnabled() const noexcept
{
    // 保守默认：config_.enableRingReuse 默认为 false；
    // CB 绑定位使用无偏移 *SSetConstantBuffers，硬禁用复用以防偏移错读。
    if (!config_.enableRingReuse || bind_ == D3D11_BIND_CONSTANT_BUFFER)
    {
        return false;
    }
    if (!device_.IsDxReady()) return false;

    if (bind_ == D3D11_BIND_SHADER_RESOURCE)
    {
        const GSDx11DeviceCaps &caps = device_.Caps();
        // StructuredBuffer 帧内 NO_OVERWRITE 要求驱动支持 + 元素步长为 alignment_ 整数倍，
        // 保证任意对齐后 allocOffset 均对应整数个 StructuredBuffer 元素（如 kPrimBytes=320B）。
        return caps.supportsNoOverwriteStructuredSrv &&
               caps.supportsStructuredDynamicBuffer &&
               (elementStride_ % alignment_) == 0u;
    }

    // D3D11 核心规范对 VB/IB 原生支持帧内 WRITE_NO_OVERWRITE（帧首与回绕仍强制 DISCARD）
    return bind_ == D3D11_BIND_VERTEX_BUFFER || bind_ == D3D11_BIND_INDEX_BUFFER;
}

bool GSDx11RingBuffer::EnsureCreated() noexcept
{
    if (buffer_) return device_.Ready();
    if (!device_.Ready() || capacityElements_ == 0u) return false;

    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return false;

    const uint64_t rawBytes = static_cast<uint64_t>(elementStride_) * capacityElements_;
    // CB 遵循 D3D11 64KiB 上限；其余缓冲上限钳位 64MiB（与 R6-D13 clamp 口径对齐）
    const uint64_t maxAllowedBytes = (bind_ == D3D11_BIND_CONSTANT_BUFFER)
                                         ? 65536ull
                                         : static_cast<uint64_t>(kMaxBigRingBytes);
    if (rawBytes == 0ull || rawBytes > maxAllowedBytes)
    {
        recordError("CapacityOverflow", E_INVALIDARG);
        return false;
    }

    const uint32_t alignedBytes = AlignUpSafe(static_cast<uint32_t>(rawBytes), alignment_);
    if (alignedBytes == 0u || alignedBytes > maxAllowedBytes)
    {
        recordError("CapacityAlignedOverflow", E_INVALIDARG);
        return false;
    }
    capacityBytes_ = alignedBytes;

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = capacityBytes_;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = static_cast<UINT>(bind_);
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    const bool useStructured =
        (bind_ == D3D11_BIND_SHADER_RESOURCE) && device_.Caps().supportsStructuredDynamicBuffer;
    if (useStructured)
    {
        // StructuredBuffer 要求 ByteWidth 为 StructureByteStride 整数倍
        if ((capacityBytes_ % elementStride_) != 0u)
        {
            recordError("StructuredStrideMisaligned", E_INVALIDARG);
            return false;
        }
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = elementStride_;
    }

    HRESULT hr = dev->CreateBuffer(&bd, nullptr, buffer_.ReleaseAndGetAddressOf());
    if (FAILED(hr) || !buffer_)
    {
        recordError("CreateBuffer", FAILED(hr) ? hr : E_FAIL);
        if (IsDeviceRemovedHr(hr)) device_.MarkLost(false, "RingCreateBufferLost", static_cast<long>(hr));
        Shutdown();
        return false;
    }

    if (useStructured)
    {
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0u;
        srvd.Buffer.NumElements = capacityBytes_ / elementStride_;
        hr = dev->CreateShaderResourceView(buffer_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !srv_)
        {
            recordError("CreateSRV", FAILED(hr) ? hr : E_FAIL);
            if (IsDeviceRemovedHr(hr)) device_.MarkLost(false, "RingCreateSrvLost", static_cast<long>(hr));
            Shutdown();
            return false;
        }
    }

    if (debugName_ != nullptr)
    {
        buffer_->SetPrivateData(WKPDID_D3DDebugObjectName,
                                static_cast<UINT>(std::strlen(debugName_)), debugName_);
    }
    usedBytes_ = 0u;
    mapped_ = false;
    return true;
}

bool GSDx11RingBuffer::Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept
{
    out = GSDx11RingSlice{};
    if (!device_.Ready() || elements == 0u || !EnsureCreated()) return false;
    if (mapped_)
    {
        recordError("AlreadyMapped", E_FAIL);
        return false;
    }

    ID3D11DeviceContext *ctx = device_.Context();
    if (ctx == nullptr) return false;

    const uint64_t rawReq = static_cast<uint64_t>(elements) * elementStride_;
    if (rawReq == 0ull || rawReq > capacityBytes_)
    {
        recordError("AllocTooLarge", E_INVALIDARG);
        return false;
    }
    const uint32_t reqBytes = AlignUpSafe(static_cast<uint32_t>(rawReq), alignment_);
    if (reqBytes == 0u || reqBytes > capacityBytes_)
    {
        recordError("AllocAlignedTooLarge", E_INVALIDARG);
        return false;
    }

    const bool reuse = RingReuseEnabled();
    uint32_t allocOffset = AlignUpSafe(usedBytes_, alignment_);
    D3D11_MAP mapType = D3D11_MAP_WRITE_DISCARD;

    if (!reuse)
    {
        // 保守默认：未实现分段 EVENT 围栏前每次 DISCARD 重置，由驱动重命名隔离 GPU 读，绝不跨帧复用
        if (usedBytes_ > 0u) ++stats_.wrapCount;
        allocOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
        ++stats_.discardCount;
    }
    else if (usedBytes_ == 0u ||
             static_cast<uint64_t>(allocOffset) + static_cast<uint64_t>(reqBytes) > capacityBytes_)
    {
        // 帧首或满容回绕：强制 WRITE_DISCARD 触发驱动重命名，杜绝覆盖 GPU 仍在读取的前半段
        if (usedBytes_ > 0u) ++stats_.wrapCount;
        allocOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
        ++stats_.discardCount;
    }
    else
    {
        mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
        ++stats_.noOverwriteCount;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = ctx->Map(buffer_.Get(), 0u, mapType, 0u, &mapped);
    if ((FAILED(hr) || mapped.pData == nullptr) &&
        mapType == D3D11_MAP_WRITE_NO_OVERWRITE &&
        !IsDeviceRemovedHr(hr))
    {
        // 非设备丢失下的 NO_OVERWRITE 失败：单次安全降级为 WRITE_DISCARD 重试（USAGE_DYNAMIC 不可 UpdateSubresource）
        allocOffset = 0u;
        ++stats_.wrapCount;
        ++stats_.discardCount;
        ++stats_.discardFallbackCount;
        mapped = D3D11_MAPPED_SUBRESOURCE{};
        hr = ctx->Map(buffer_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    }

    if (FAILED(hr) || mapped.pData == nullptr)
    {
        ++stats_.mapFailCount;
        recordError("Map", FAILED(hr) ? hr : E_FAIL);
        // 设备丢失立即走粘性 MarkLost，阻断后续继续排队
        if (IsDeviceRemovedHr(hr))
        {
            device_.MarkLost(false, "RingMapDeviceLost", static_cast<long>(hr));
        }
        return false;
    }

    mapped_ = true;
    usedBytes_ = allocOffset + reqBytes;
    out.buffer = buffer_.Get();
    out.offset = allocOffset;
    out.size = reqBytes;
    out.mapped = static_cast<uint8_t *>(mapped.pData) + allocOffset;
    return true;
}

void GSDx11RingBuffer::UnmapSlice(const GSDx11RingSlice &slice) noexcept
{
    if (!mapped_ || !buffer_ || slice.buffer != buffer_.Get()) return;
    if (ID3D11DeviceContext *ctx = device_.Context(); ctx != nullptr)
    {
        ctx->Unmap(buffer_.Get(), 0u);
    }
    mapped_ = false;
}

void GSDx11RingBuffer::EndFrame() noexcept
{
    // 未实现分段 EVENT 围栏前绝不跨帧持有切片，帧末归零确保下帧首包走 DISCARD
    if (mapped_ && buffer_)
    {
        if (ID3D11DeviceContext *ctx = device_.Context(); ctx != nullptr)
        {
            ctx->Unmap(buffer_.Get(), 0u);
        }
        mapped_ = false;
    }
    usedBytes_ = 0u;
}

void GSDx11RingBuffer::Shutdown() noexcept
{
    EndFrame();
    srv_.Reset();
    buffer_.Reset();
    capacityBytes_ = 0u;
    usedBytes_ = 0u;
}
```
=== END FILE ===

#### 函数级补丁 1：`src/lib/gs/dx11/gs_dx11_backend.cpp` — `BindAndDrawBatch`（修复 `isIndexed` 失败泄漏 `mapped_`）
- **落点**：`GSDx11Backend::BindAndDrawBatch`，替换 `GSDx11RingSlice vSlice{}, cSlice{};` 至 `if (isIndexed) { ... }` 段（原约第 805–831 行）。

```cpp
    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    // R6-D13：先校验索引纹理/CLUT SRV 就绪再 Alloc，防止失败提前 return 导致 ring mapped_ 锁死
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }
```

#### 函数级补丁 2：`src/lib/gs/dx11/gs_dx11_backend.cpp` — `MaybeLogStats`（补齐环形诊断字段输出）
- **落点**：`GSDx11Backend::MaybeLogStats`，在 `if (vram_) { ... }` 打印块之后插入。

```cpp
    if (vertexRing_ && constRing_)
    {
        const GSDx11RingStats &vs = vertexRing_->Stats();
        const GSDx11RingStats &cs = constRing_->Stats();
        std::fprintf(stderr,
                     "  ring vtx(wrap=%llu disc=%llu noOw=%llu fb=%llu fail=%llu) "
                     "cb(wrap=%llu disc=%llu fail=%llu)\n",
                     static_cast<unsigned long long>(vs.wrapCount),
                     static_cast<unsigned long long>(vs.discardCount),
                     static_cast<unsigned long long>(vs.noOverwriteCount),
                     static_cast<unsigned long long>(vs.discardFallbackCount),
                     static_cast<unsigned long long>(vs.mapFailCount),
                     static_cast<unsigned long long>(cs.wrapCount),
                     static_cast<unsigned long long>(cs.discardCount),
                     static_cast<unsigned long long>(cs.mapFailCount));
    }
```

---

## 二、R6-D14 HW_RT 读回 fence/resolve 六触发点核对与落点补丁

### 2.1 六触发点现状核对与落点表

| 触发点 | 文件与函数（原行号区间） | 现状 | HW_RT 应有动作 |
| :--- | :--- | :--- | :--- |
| **1. `BeginTransfer`** | `gs_dx11_backend.cpp` `BeginTransfer`（~553–577） | 已对 `dir=1/2` 与 `dir=0/2` 调 `FlushPending` + `vram_->PullGpu()` | 在 `PullGpu()` 后（或统一由 `ResolveAndPullToHost("BeginTransfer")`）同步 resolve RTV/DSV → host；若 `dir=0/2` 写 VRAM 则失效活跃 HW_RT |
| **2. `UploadImage`** | `gs_dx11_backend.cpp` `UploadImage`（~579–596） | 仅判 UAV 在途/脏页再 `PullGpu()`，随后 `HostNewer().setAll()` | 增加 `hwRtResolve_->HasDirtyOrInFlight()` 判据，在 `cpu_->UploadImage` 前强制同步 resolve RTV/DSV → host，上传后失效活跃 HW_RT |
| **3. `PushGpu`（及 UAV 回退）** | `gs_dx11_backend.cpp` `TextureFlush`（~608–616）、`FlushPending`（~1048–1063）、`BindAndDrawBatch`（~791–801） | 仅 `vram_->PushGpu()` 推 `hostNewer_` 到 `gpuBuf_` | UAV 回退前调 `TransitionHwRtToUav("UavFallback")`：`Resolve(sync)` → 解绑 RTV/DSV → 显式 `vram_->PushGpu()` → `BindGpuUavState()`；`TextureFlush` 的 `PushGpu()` 前若 RTV 脏先 resolve，推完后失效重叠 RTV |
| **4. `PullGpu`（全部主机读回点）** | `gs_dx11_backend.cpp` `Sync`（~629–647）、`ReadVram`（~720–734）、`WriteVram`（~736–754）、`SnapshotVram`（~756–772）、`ConsumeLocalToHostBytes`（~707–718）、`LoadClut`（~525–534）、`ClearFramebuffer`（~687–705）、`Submit` 回退（~403–470） | 全部直调 `vram_->PullGpu()`，只收割 UAV `gpuBuf_` | 统一替换为 `PullAllGpuToHost(triggerName)`：① 先 `vram_->PullGpu()` 排干 UAV 在途槽与脏页；② 再同步 `hwRtResolve_->ResolveSync(...)` 将 RTV/DSV 落盘 `hostVram_` 并剔除 UAV 在途槽重叠页 |
| **5. `Present`** | `gs_dx11_backend.cpp` `Present`（~650–685） | 支持 Q1 异步/区域 `PullGpu`，无 RTV resolve | 若 HW_RT 脏或在途：`!enableCompare && asyncPull` 走双槽异步 `ResolveAsync`（收割就绪旧槽 + 提交新槽 `EVENT`），比对/同步模式走 `ResolveSync`，**绝不以 `hostNewer_` 跳过** |
| **6. `FBP 切换`** | `gs_dx11_backend.cpp` `ActivateHwTarget`（新增闭环落点） | HEAD 未实现显式切换闭环，原靠 `texOverlap` 兜底 | 目标 `(fbp,fbw,psm,zbp,zpsm)` 变化且旧目标脏时：先 `ResolveSync("FbpSwitch")`（写回 `hostVram_`、置位 `hostNewer_`、清 RTV 脏位防重复）→ **紧接显式 `vram_->PushGpu()`** → 装载新目标 |

### 2.2 关键机制设计裁决

1. **RTV→staging→host 拷贝路径与 Q1 双槽顺序关系**
   - **轻 staging 路径**：优先使用 `CopySubresourceRegion` 仅拷贝本次 HW_RT 累积的脏包围盒 `dirtyRect`（钳位至 `[0, fbWidth) × [0, fbHeight)`），当脏面积占比 `>= 75%` 或全屏清屏时回退整张 `CopyResource`。在 HD 4400 DDR3-1333 UMA（20.8 GB/s）上可减少 50%–90% 显存带宽与 CPU swizzle 回填循环。
   - **与 Q1 双 staging 槽的严格顺序**：必须**先收割/排干 UAV 在途异步槽（`vram_->PullGpu()` 或 `DiscardInFlightPages`），再落盘 RTV resolve 到 `hostVram_`**。若顺序颠倒，旧帧 UAV staging 槽稍后收割时会把过期像素倒灌覆盖刚 resolve 的 RTV 结果。
2. **必须同步点 vs 可异步点 & Fence 开销取舍**
   - **必须同步**：所有 CPU 立即读写 `hostVram_` 或交接渲染所有权的点（`ReadVram`/`SnapshotVram`/`ConsumeLocalToHostBytes`/`BeginTransfer`/`UploadImage`/`Sync`/`LoadClut`/`ClearFramebuffer`/`WriteVram`/`Submit` 回退/`FBP 切换`/`UAV 回退`/`Present` 比对模式）。
   - **可异步**：仅 `Present` 在 `config_.asyncPull && !config_.enableCompare` 时允许双 staging + 双 `D3D11_QUERY_EVENT` 异步轮换（1 帧延迟换取消除 Present 管线停顿）。
   - **防 fence 过载**：① 批内零 fence（只在六处外边界触发）；② 显式 `hwColorDirty_`/`hwDepthDirty_` 短路（无 HW_RT 写时 O(1) 返回，零 `Copy`/`End`/`Flush`）；③ 仅在提交 `EVENT` 后且即将等待或跨帧异步时 `Flush()` 一次。

### 2.3 新配置项定义与读取落点

- **落点文件**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（`struct GSDx11Config`）与 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（`LoadGSDx11ConfigFromEnv()`）。
- **纪律说明**：`PS2X_DX11_RESOLVE_TRACE` 仅为诊断日志开关（默认 `0`）；**同步/resolve 纪律本身不设开关，强制生效**。

```cpp
// === 落点：include/runtime/gs/dx11/gs_dx11_config.h（GSDx11Config 成员追加） ===
    // R6-D13：实验大环形缓冲字节数（默认 32MiB，运行时 clamp 16–64MiB；enableRingReuse 默认仍为 false）
    uint32_t ringBufferBytes = 32u * 1024u * 1024u;
    // R6-D14：HW_RT resolve 诊断跟踪开关（默认 false；同步 resolve 纪律本身不设关）
    bool resolveTrace = false;

// === 落点：src/lib/gs/dx11/gs_dx11_config.cpp（LoadGSDx11ConfigFromEnv 追加读取） ===
    // env: PS2X_DX11_RING_BYTES（单位字节，默认 33554432 = 32MiB，clamp 16–64MiB）
    if (const char *v = std::getenv("PS2X_DX11_RING_BYTES"); v != nullptr && v[0] != '\0')
    {
        const unsigned long parsed = std::strtoul(v, nullptr, 10);
        if (parsed > 0ul)
        {
            cfg.ringBufferBytes = static_cast<uint32_t>(
                std::clamp<unsigned long>(parsed, 16ul * 1024ul * 1024ul, 64ul * 1024ul * 1024ul));
        }
    }
    // env: PS2X_DX11_RESOLVE_TRACE（0/1，默认 0）
    if (const char *v = std::getenv("PS2X_DX11_RESOLVE_TRACE"); v != nullptr && v[0] != '\0')
    {
        cfg.resolveTrace = (std::atoi(v) != 0);
    }
```

### 2.4 新增独立 HW_RT Resolve 管理模块（完整文件）

=== FILE: src/lib/gs/dx11/gs_dx11_hwrt_resolve.h ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_hwrt_resolve.h
// R6-D14：HW_RT (RTV/DSV) → staging → hostVram 围栏同步/异步 resolve 管理器
// 严禁依靠 hostNewer_ 反推 RTV 脏页；显式维护 active 目标元数据、脏标志、脏矩形与双 EVENT 槽。
#pragma once

#include "gs_dx11_device.h"
#include "gs_dx11_vram.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"

#include <array>
#include <cstdint>
#include <d3d11_1.h>
#include <wrl/client.h>

struct GSDx11HwRtTargetKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint32_t psm = 0u;
    uint32_t zbp = 0u;
    uint32_t zpsm = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;

    bool operator==(const GSDx11HwRtTargetKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm &&
               zbp == o.zbp && zpsm == o.zpsm &&
               width == o.width && height == o.height;
    }
    bool operator!=(const GSDx11HwRtTargetKey &o) const noexcept { return !(*this == o); }
};

struct GSDx11HwRtRect
{
    uint32_t left = 0u;
    uint32_t top = 0u;
    uint32_t right = 0u;
    uint32_t bottom = 0u;

    bool empty() const noexcept { return left >= right || top >= bottom; }
};

struct GSDx11HwRtResolveStats
{
    uint64_t syncResolves = 0ull;
    uint64_t asyncSubmits = 0ull;
    uint64_t asyncHarvests = 0ull;
    uint64_t asyncPendingSkips = 0ull;
    uint64_t skippedClean = 0ull;
    uint64_t subRegionCopies = 0ull;
    uint64_t fullCopies = 0ull;
    uint64_t resolvedPages = 0ull;
};

class GSDx11HwRtResolver
{
public:
    static constexpr uint32_t kSlotCount = 2u;

    GSDx11HwRtResolver() = default;
    ~GSDx11HwRtResolver();

    GSDx11HwRtResolver(const GSDx11HwRtResolver &) = delete;
    GSDx11HwRtResolver &operator=(const GSDx11HwRtResolver &) = delete;

    bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device, bool traceEnabled) noexcept;
    void Shutdown() noexcept;
    void SetTraceEnabled(bool enabled) noexcept { traceEnabled_ = enabled; }

    // 绑定/记录当前活跃 HW_RT 表面（RTV 颜色纹理与可选 DSV 深度纹理）
    bool SetActiveTarget(const GSDx11HwRtTargetKey &key,
                         ID3D11Texture2D *colorTex,
                         ID3D11Texture2D *depthTex) noexcept;
    // 主机整块覆盖/上传后失效活跃 HW_RT 缓存，禁止沿用过时 RTV
    void InvalidateActiveTarget() noexcept;

    // 显式记录 HW_RT 绘制脏区（严禁从 hostNewer_ 推断）
    void NoteHwRtDraw(const GSDx11HwRtRect &dirtyRect,
                      bool wroteColor,
                      bool wroteDepth,
                      const GSDx11PageSet &colorPages,
                      const GSDx11PageSet &depthPages) noexcept;

    bool IsTargetActive() const noexcept { return targetActive_; }
    const GSDx11HwRtTargetKey &ActiveKey() const noexcept { return activeKey_; }
    bool HasDirtyWork() const noexcept { return colorDirty_ || depthDirty_; }
    bool HasInFlight() const noexcept;
    bool HasDirtyOrInFlight() const noexcept { return HasDirtyWork() || HasInFlight(); }

    // 强制同步 resolve：先按序排干在途异步槽，再提交剩余脏区并等待 EVENT 完成后写回 hostVram_。
    // markHostNewer=true 时将回写页并入 vram.HostNewer()（供 FBP 切换 / UAV 回退紧接 PushGpu）。
    bool ResolveSync(const char *trigger, GSDx11Vram &vram, bool markHostNewer) noexcept;

    // 仅 Present 非比对路径使用的非阻塞异步 resolve：收割已就绪旧槽并提交当前脏区。
    bool ResolveAsync(const char *trigger, GSDx11Vram &vram) noexcept;

    const GSDx11HwRtResolveStats &Stats() const noexcept { return stats_; }

private:
    struct ResolveSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> colorStaging;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthStaging;
        Microsoft::WRL::ComPtr<ID3D11Query> eventQuery;
        GSDx11HwRtTargetKey key{};
        GSDx11HwRtRect rect{};
        GSDx11PageSet pages{};
        bool hasColor = false;
        bool hasDepth = false;
        bool inFlight = false;
        uint64_t seq = 0ull;
        uint32_t texWidth = 0u;
        uint32_t texHeight = 0u;
    };

    enum class HarvestStatus : uint8_t
    {
        Ready = 0u,
        Pending = 1u,
        Error = 2u,
    };

    bool ensureSlotStaging(ResolveSlot &slot, uint32_t width, uint32_t height, bool needDepth) noexcept;
    bool submitToSlot(uint32_t slotIdx, bool flushCtx) noexcept;
    HarvestStatus harvestSlot(uint32_t slotIdx, bool wait, GSDx11Vram &vram,
                              bool markHostNewer, uint32_t &outPages) noexcept;
    bool harvestInOrder(bool wait, GSDx11Vram &vram, bool markHostNewer,
                        bool &outCopiedAny, uint32_t &outTotalPages) noexcept;
    void swizzleColorRectToHost(const uint8_t *mappedData, uint32_t rowPitch,
                                const GSDx11HwRtTargetKey &key, const GSDx11HwRtRect &rect) noexcept;
    void swizzleDepthRectToHost(const uint8_t *mappedData, uint32_t rowPitch,
                                const GSDx11HwRtTargetKey &key, const GSDx11HwRtRect &rect) noexcept;
    void traceLog(const char *trigger, const char *mode, const char *outcome,
                  uint32_t pageCount, bool hasDepth, uint64_t elapsedUs) const noexcept;
    void handleDeviceLost(const char *stage, HRESULT hr) noexcept;

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSDx11Device *device_ = nullptr;
    bool traceEnabled_ = false;

    bool targetActive_ = false;
    GSDx11HwRtTargetKey activeKey_{};
    ID3D11Texture2D *activeColorTex_ = nullptr; // 非拥有引用，由 HW_RT 纹理池管理生命周期
    ID3D11Texture2D *activeDepthTex_ = nullptr;

    bool colorDirty_ = false;
    bool depthDirty_ = false;
    GSDx11HwRtRect dirtyRect_{};
    GSDx11PageSet dirtyPages_{};

    std::array<ResolveSlot, kSlotCount> slots_{};
    uint32_t writeSlot_ = 0u;
    uint64_t nextSeq_ = 1ull;
    GSDx11HwRtResolveStats stats_{};
};
```
=== END FILE ===

=== FILE: src/lib/gs/dx11/gs_dx11_hwrt_resolve.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_hwrt_resolve.cpp
// R6-D14：HW_RT RTV/DSV → staging → hostVram 同步/异步围栏收割实现
#include "gs_dx11_hwrt_resolve.h"

#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <intrin.h>

namespace
{
uint64_t NowMicros() noexcept
{
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}
} // namespace

GSDx11HwRtResolver::~GSDx11HwRtResolver()
{
    Shutdown();
}

bool GSDx11HwRtResolver::Initialize(uint8_t *hostVram, uint32_t vramSize,
                                    GSDx11Device &device, bool traceEnabled) noexcept
{
    Shutdown();
    if (hostVram == nullptr || vramSize == 0u || !device.Ready()) return false;
    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    hostVram_ = hostVram;
    vramSize_ = std::min(vramSize, kGSDx11VramBytes);
    device_ = &device;
    traceEnabled_ = traceEnabled;

    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    qd.MiscFlags = 0u;
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        HRESULT hr = dev->CreateQuery(&qd, slots_[i].eventQuery.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slots_[i].eventQuery)
        {
            Shutdown();
            return false;
        }
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
        slots_[i].pages.clearAll();
    }
    writeSlot_ = 0u;
    nextSeq_ = 1ull;
    stats_ = GSDx11HwRtResolveStats{};
    return true;
}

void GSDx11HwRtResolver::Shutdown() noexcept
{
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        slots_[i].eventQuery.Reset();
        slots_[i].colorStaging.Reset();
        slots_[i].depthStaging.Reset();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
        slots_[i].pages.clearAll();
        slots_[i].texWidth = 0u;
        slots_[i].texHeight = 0u;
    }
    targetActive_ = false;
    activeKey_ = GSDx11HwRtTargetKey{};
    activeColorTex_ = nullptr;
    activeDepthTex_ = nullptr;
    colorDirty_ = false;
    depthDirty_ = false;
    dirtyRect_ = GSDx11HwRtRect{};
    dirtyPages_.clearAll();
    hostVram_ = nullptr;
    vramSize_ = 0u;
    device_ = nullptr;
    writeSlot_ = 0u;
    nextSeq_ = 1ull;
}

bool GSDx11HwRtResolver::SetActiveTarget(const GSDx11HwRtTargetKey &key,
                                         ID3D11Texture2D *colorTex,
                                         ID3D11Texture2D *depthTex) noexcept
{
    if (colorTex == nullptr || key.width == 0u || key.height == 0u) return false;
    targetActive_ = true;
    activeKey_ = key;
    activeColorTex_ = colorTex;
    activeDepthTex_ = depthTex;
    colorDirty_ = false;
    depthDirty_ = false;
    dirtyRect_ = GSDx11HwRtRect{};
    dirtyPages_.clearAll();
    return true;
}

void GSDx11HwRtResolver::InvalidateActiveTarget() noexcept
{
    // 主机整块写 VRAM 后作废当前 HW_RT 缓存，强制下次切入重新装载
    targetActive_ = false;
    activeColorTex_ = nullptr;
    activeDepthTex_ = nullptr;
    colorDirty_ = false;
    depthDirty_ = false;
    dirtyRect_ = GSDx11HwRtRect{};
    dirtyPages_.clearAll();
}

void GSDx11HwRtResolver::NoteHwRtDraw(const GSDx11HwRtRect &dirtyRect,
                                      bool wroteColor,
                                      bool wroteDepth,
                                      const GSDx11PageSet &colorPages,
                                      const GSDx11PageSet &depthPages) noexcept
{
    if (!targetActive_ || (!wroteColor && !wroteDepth)) return;

    const uint32_t l = std::min(dirtyRect.left, activeKey_.width);
    const uint32_t t = std::min(dirtyRect.top, activeKey_.height);
    const uint32_t r = std::min(dirtyRect.right, activeKey_.width);
    const uint32_t b = std::min(dirtyRect.bottom, activeKey_.height);
    if (l < r && t < b)
    {
        if (dirtyRect_.empty())
        {
            dirtyRect_ = GSDx11HwRtRect{l, t, r, b};
        }
        else
        {
            dirtyRect_.left = std::min(dirtyRect_.left, l);
            dirtyRect_.top = std::min(dirtyRect_.top, t);
            dirtyRect_.right = std::max(dirtyRect_.right, r);
            dirtyRect_.bottom = std::max(dirtyRect_.bottom, b);
        }
    }

    if (wroteColor)
    {
        colorDirty_ = true;
        dirtyPages_.orWith(colorPages);
    }
    if (wroteDepth && activeDepthTex_ != nullptr)
    {
        depthDirty_ = true;
        dirtyPages_.orWith(depthPages);
    }
}

bool GSDx11HwRtResolver::HasInFlight() const noexcept
{
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        if (slots_[i].inFlight) return true;
    }
    return false;
}

bool GSDx11HwRtResolver::ensureSlotStaging(ResolveSlot &slot, uint32_t width, uint32_t height, bool needDepth) noexcept
{
    if (device_ == nullptr || !device_->Ready()) return false;
    ID3D11Device *dev = device_->Device();
    if (dev == nullptr) return false;

    const bool needResize = (!slot.colorStaging || slot.texWidth < width || slot.texHeight < height);
    if (needResize)
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        HRESULT hr = dev->CreateTexture2D(&td, nullptr, slot.colorStaging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.colorStaging)
        {
            handleDeviceLost("HwRtCreateColorStaging", hr);
            return false;
        }
        slot.depthStaging.Reset();
        slot.texWidth = width;
        slot.texHeight = height;
    }

    if (needDepth && !slot.depthStaging)
    {
        D3D11_TEXTURE2D_DESC dd{};
        dd.Width = slot.texWidth;
        dd.Height = slot.texHeight;
        dd.MipLevels = 1u;
        dd.ArraySize = 1u;
        dd.Format = DXGI_FORMAT_R32_FLOAT;
        dd.SampleDesc.Count = 1u;
        dd.Usage = D3D11_USAGE_STAGING;
        dd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        HRESULT hr = dev->CreateTexture2D(&dd, nullptr, slot.depthStaging.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !slot.depthStaging)
        {
            handleDeviceLost("HwRtCreateDepthStaging", hr);
            return false;
        }
    }
    return true;
}

bool GSDx11HwRtResolver::submitToSlot(uint32_t slotIdx, bool flushCtx) noexcept
{
    if (device_ == nullptr || !device_->Ready() || slotIdx >= kSlotCount || !targetActive_ || activeColorTex_ == nullptr)
        return false;
    if (!colorDirty_ && !depthDirty_) return false;

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    ResolveSlot &slot = slots_[slotIdx];
    const bool needDepth = depthDirty_ && (activeDepthTex_ != nullptr);
    if (!ensureSlotStaging(slot, activeKey_.width, activeKey_.height, needDepth)) return false;

    // 拷贝前解除 RTV/DSV 绑定，防止驱动隐式同步或调试层警告
    ctx->OMSetRenderTargets(0u, nullptr, nullptr);

    GSDx11HwRtRect copyRect = dirtyRect_;
    if (copyRect.empty())
    {
        copyRect = GSDx11HwRtRect{0u, 0u, activeKey_.width, activeKey_.height};
    }

    const uint64_t rectArea = static_cast<uint64_t>(copyRect.right - copyRect.left) *
                              static_cast<uint64_t>(copyRect.bottom - copyRect.top);
    const uint64_t fullArea = static_cast<uint64_t>(activeKey_.width) * activeKey_.height;
    // 脏面积 < 75% 且尺寸匹配时走 CopySubresourceRegion 节省 HD 4400 UMA 带宽
    const bool useSubRegion = (fullArea > 0ull) && (rectArea * 4ull < fullArea * 3ull);

    if (colorDirty_)
    {
        if (!useSubRegion && slot.texWidth == activeKey_.width && slot.texHeight == activeKey_.height)
        {
            ctx->CopyResource(slot.colorStaging.Get(), activeColorTex_);
            ++stats_.fullCopies;
        }
        else
        {
            const D3D11_BOX box{copyRect.left, copyRect.top, 0u, copyRect.right, copyRect.bottom, 1u};
            ctx->CopySubresourceRegion(slot.colorStaging.Get(), 0u,
                                       copyRect.left, copyRect.top, 0u,
                                       activeColorTex_, 0u, &box);
            ++stats_.subRegionCopies;
        }
    }

    if (needDepth)
    {
        if (!useSubRegion && slot.texWidth == activeKey_.width && slot.texHeight == activeKey_.height)
        {
            ctx->CopyResource(slot.depthStaging.Get(), activeDepthTex_);
        }
        else
        {
            const D3D11_BOX box{copyRect.left, copyRect.top, 0u, copyRect.right, copyRect.bottom, 1u};
            ctx->CopySubresourceRegion(slot.depthStaging.Get(), 0u,
                                       copyRect.left, copyRect.top, 0u,
                                       activeDepthTex_, 0u, &box);
        }
    }

    // 在拷贝末尾插入 EVENT 围栏并刷新命令流
    ctx->End(slot.eventQuery.Get());
    if (flushCtx) ctx->Flush();

    slot.key = activeKey_;
    slot.rect = copyRect;
    slot.pages = dirtyPages_;
    slot.hasColor = colorDirty_;
    slot.hasDepth = needDepth;
    slot.inFlight = true;
    slot.seq = nextSeq_++;
    writeSlot_ = (slotIdx + 1u) % kSlotCount;

    // 立即清脏位，防止后续相邻触发点（如 FBP 切换后紧接 Present）重复 resolve
    colorDirty_ = false;
    depthDirty_ = false;
    dirtyRect_ = GSDx11HwRtRect{};
    dirtyPages_.clearAll();
    return true;
}

void GSDx11HwRtResolver::swizzleColorRectToHost(const uint8_t *mappedData, uint32_t rowPitch,
                                                const GSDx11HwRtTargetKey &key,
                                                const GSDx11HwRtRect &rect) noexcept
{
    const uint32_t psm = key.psm & 0x3Fu;
    const GSMem::PixelOffsetFn offsetFn = GSMem::TargetPixelOffset(psm);
    if (offsetFn == nullptr || hostVram_ == nullptr) return;

    const uint32_t fbpBlocks = key.fbp << 5u; // FBP 页号转 256B 块基址
    const bool is16 = (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S);
    const bool is24 = (psm == GS_PSM_CT24);

    for (uint32_t y = rect.top; y < rect.bottom; ++y)
    {
        const uint8_t *row = mappedData + static_cast<size_t>(y) * rowPitch;
        for (uint32_t x = rect.left; x < rect.right; ++x)
        {
            const uint64_t byteOff = offsetFn(fbpBlocks, key.fbw, x, y);
            const uint32_t px = *reinterpret_cast<const uint32_t *>(row + static_cast<size_t>(x) * 4u);
            if (is16)
            {
                if (byteOff + 2u > vramSize_) continue;
                const uint16_t r5 = static_cast<uint16_t>((px >> 3u) & 0x1Fu);
                const uint16_t g5 = static_cast<uint16_t>((px >> 11u) & 0x1Fu);
                const uint16_t b5 = static_cast<uint16_t>((px >> 19u) & 0x1Fu);
                const uint16_t a1 = static_cast<uint16_t>(((px >> 24u) >= 0x80u) ? 1u : 0u);
                const uint16_t packed = static_cast<uint16_t>(r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u));
                std::memcpy(hostVram_ + byteOff, &packed, 2u);
            }
            else if (is24)
            {
                if (byteOff + 4u > vramSize_) continue;
                uint32_t cur = 0u;
                std::memcpy(&cur, hostVram_ + byteOff, 4u);
                cur = (cur & 0xFF000000u) | (px & 0x00FFFFFFu);
                std::memcpy(hostVram_ + byteOff, &cur, 4u);
            }
            else
            {
                if (byteOff + 4u > vramSize_) continue;
                std::memcpy(hostVram_ + byteOff, &px, 4u);
            }
        }
    }
}

void GSDx11HwRtResolver::swizzleDepthRectToHost(const uint8_t *mappedData, uint32_t rowPitch,
                                                const GSDx11HwRtTargetKey &key,
                                                const GSDx11HwRtRect &rect) noexcept
{
    const uint32_t zpsm = key.zpsm & 0x3Fu;
    const GSMem::PixelOffsetFn offsetFn = GSMem::TargetPixelOffset(zpsm);
    if (offsetFn == nullptr || hostVram_ == nullptr) return;

    const uint32_t zbpBlocks = key.zbp << 5u;
    const bool is16 = (zpsm == GS_PSM_Z16 || zpsm == GS_PSM_Z16S);
    const bool is24 = (zpsm == GS_PSM_Z24);

    for (uint32_t y = rect.top; y < rect.bottom; ++y)
    {
        const uint8_t *row = mappedData + static_cast<size_t>(y) * rowPitch;
        for (uint32_t x = rect.left; x < rect.right; ++x)
        {
            const uint64_t byteOff = offsetFn(zbpBlocks, key.fbw, x, y);
            const float zf = *reinterpret_cast<const float *>(row + static_cast<size_t>(x) * 4u);
            const double clamped = std::clamp(static_cast<double>(zf), 0.0, 1.0);
            if (is16)
            {
                if (byteOff + 2u > vramSize_) continue;
                const uint16_t z16 = static_cast<uint16_t>(clamped * 65535.0 + 0.5);
                std::memcpy(hostVram_ + byteOff, &z16, 2u);
            }
            else if (is24)
            {
                if (byteOff + 4u > vramSize_) continue;
                const uint32_t z24 = static_cast<uint32_t>(clamped * 16777215.0 + 0.5) & 0x00FFFFFFu;
                uint32_t cur = 0u;
                std::memcpy(&cur, hostVram_ + byteOff, 4u);
                cur = (cur & 0xFF000000u) | z24;
                std::memcpy(hostVram_ + byteOff, &cur, 4u);
            }
            else
            {
                if (byteOff + 4u > vramSize_) continue;
                const uint32_t z32 = static_cast<uint32_t>(clamped * 16777216.0 + 0.5);
                std::memcpy(hostVram_ + byteOff, &z32, 4u);
            }
        }
    }
}

GSDx11HwRtResolver::HarvestStatus GSDx11HwRtResolver::harvestSlot(
    uint32_t slotIdx, bool wait, GSDx11Vram &vram, bool markHostNewer, uint32_t &outPages) noexcept
{
    outPages = 0u;
    if (slotIdx >= kSlotCount) return HarvestStatus::Error;
    ResolveSlot &slot = slots_[slotIdx];
    if (!slot.inFlight) return HarvestStatus::Ready;
    if (device_ == nullptr || !device_->Ready()) return HarvestStatus::Error;

    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return HarvestStatus::Error;

    BOOL done = FALSE;
    if (wait)
    {
        // 强制同步等待 EVENT 完成；使用 YieldProcessor 禁止 Sleep
        while (true)
        {
            const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 0u);
            if (qhr == S_OK && done != FALSE) break;
            if (FAILED(qhr))
            {
                handleDeviceLost("HwRtResolveQuerySync", qhr);
                return HarvestStatus::Error;
            }
            YieldProcessor();
        }
    }
    else
    {
        const HRESULT qhr = ctx->GetData(slot.eventQuery.Get(), &done, sizeof(done), 1u); // DONOTWAIT
        if (qhr == S_FALSE || (qhr == S_OK && done == FALSE))
        {
            ++stats_.asyncPendingSkips;
            return HarvestStatus::Pending;
        }
        if (FAILED(qhr))
        {
            handleDeviceLost("HwRtResolveQueryAsync", qhr);
            return HarvestStatus::Error;
        }
    }

    const UINT mapFlags = wait ? 0u : D3D11_MAP_FLAG_DO_NOT_WAIT;
    if (slot.hasColor && slot.colorStaging)
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = ctx->Map(slot.colorStaging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
        if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
        {
            ++stats_.asyncPendingSkips;
            return HarvestStatus::Pending;
        }
        if (FAILED(hr) || mapped.pData == nullptr)
        {
            handleDeviceLost("HwRtResolveMapColor", hr);
            return HarvestStatus::Error;
        }
        swizzleColorRectToHost(static_cast<const uint8_t *>(mapped.pData), mapped.RowPitch, slot.key, slot.rect);
        ctx->Unmap(slot.colorStaging.Get(), 0u);
    }

    if (slot.hasDepth && slot.depthStaging)
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = ctx->Map(slot.depthStaging.Get(), 0u, D3D11_MAP_READ, mapFlags, &mapped);
        if (!wait && hr == DXGI_ERROR_WAS_STILL_DRAWING)
        {
            ++stats_.asyncPendingSkips;
            return HarvestStatus::Pending;
        }
        if (FAILED(hr) || mapped.pData == nullptr)
        {
            handleDeviceLost("HwRtResolveMapDepth", hr);
            return HarvestStatus::Error;
        }
        swizzleDepthRectToHost(static_cast<const uint8_t *>(mapped.pData), mapped.RowPitch, slot.key, slot.rect);
        ctx->Unmap(slot.depthStaging.Get(), 0u);
    }

    // 剔除 UAV 在途异步槽中与本次 RTV resolve 重叠的页，防止旧 UAV 槽稍后倒灌覆写新像素
    vram.DiscardInFlightPages(slot.pages);
    if (markHostNewer)
    {
        vram.HostNewer().orWith(slot.pages);
    }
    else
    {
        vram.HostNewer().clearBits(slot.pages);
    }
    vram.GpuColorPages().clearBits(slot.pages);
    vram.GpuZPages().clearBits(slot.pages);

    outPages = slot.pages.count();
    stats_.resolvedPages += outPages;
    slot.pages.clearAll();
    slot.inFlight = false;
    slot.seq = 0ull;
    return HarvestStatus::Ready;
}

bool GSDx11HwRtResolver::harvestInOrder(bool wait, GSDx11Vram &vram, bool markHostNewer,
                                        bool &outCopiedAny, uint32_t &outTotalPages) noexcept
{
    outCopiedAny = false;
    outTotalPages = 0u;

    uint32_t order[kSlotCount]{};
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kSlotCount; ++i)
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
        device_->Context()->Flush();
    }

    for (uint32_t k = 0u; k < count; ++k)
    {
        uint32_t pages = 0u;
        const HarvestStatus st = harvestSlot(order[k], wait, vram, markHostNewer, pages);
        if (st == HarvestStatus::Error) return false;
        if (st == HarvestStatus::Pending) break; // 保序：旧槽未就绪不跨过收割新槽
        outCopiedAny = true;
        outTotalPages += pages;
    }
    return true;
}

bool GSDx11HwRtResolver::ResolveSync(const char *trigger, GSDx11Vram &vram, bool markHostNewer) noexcept
{
    if (!HasDirtyOrInFlight())
    {
        ++stats_.skippedClean;
        return true;
    }

    const uint64_t t0 = traceEnabled_ ? NowMicros() : 0ull;
    const bool hadDepth = depthDirty_;

    // 第一步：同步排干所有在途异步 resolve 槽
    bool drainedAny = false;
    uint32_t totalPages = 0u;
    if (!harvestInOrder(/*wait=*/true, vram, markHostNewer, drainedAny, totalPages))
    {
        traceLog(trigger, "sync", "error", totalPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
        return false;
    }

    // 第二步：若有新脏区则提交并同步收割
    if (HasDirtyWork())
    {
        const uint32_t slotIdx = writeSlot_;
        if (!submitToSlot(slotIdx, /*flushCtx=*/true))
        {
            traceLog(trigger, "sync", "error", totalPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
            return false;
        }
        uint32_t pages = 0u;
        const HarvestStatus st = harvestSlot(slotIdx, /*wait=*/true, vram, markHostNewer, pages);
        if (st != HarvestStatus::Ready)
        {
            traceLog(trigger, "sync", "error", totalPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
            return false;
        }
        totalPages += pages;
    }

    ++stats_.syncResolves;
    traceLog(trigger, "sync", "ready", totalPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
    return true;
}

bool GSDx11HwRtResolver::ResolveAsync(const char *trigger, GSDx11Vram &vram) noexcept
{
    if (!HasDirtyOrInFlight())
    {
        ++stats_.skippedClean;
        return true;
    }

    const uint64_t t0 = traceEnabled_ ? NowMicros() : 0ull;
    const bool hadDepth = depthDirty_;

    bool harvestedAny = false;
    uint32_t harvestedPages = 0u;
    if (!harvestInOrder(/*wait=*/false, vram, /*markHostNewer=*/false, harvestedAny, harvestedPages))
    {
        traceLog(trigger, "async", "error", harvestedPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
        return false;
    }
    if (harvestedAny) ++stats_.asyncHarvests;

    if (HasDirtyWork())
    {
        uint32_t freeSlot = kSlotCount;
        for (uint32_t offset = 0u; offset < kSlotCount; ++offset)
        {
            const uint32_t idx = (writeSlot_ + offset) % kSlotCount;
            if (!slots_[idx].inFlight) { freeSlot = idx; break; }
        }
        if (freeSlot < kSlotCount && submitToSlot(freeSlot, /*flushCtx=*/true))
        {
            ++stats_.asyncSubmits;
        }
        else
        {
            ++stats_.asyncPendingSkips;
        }
    }

    traceLog(trigger, "async", harvestedAny ? "ready" : "pending",
             harvestedPages, hadDepth, traceEnabled_ ? (NowMicros() - t0) : 0ull);
    return true;
}

void GSDx11HwRtResolver::traceLog(const char *trigger, const char *mode, const char *outcome,
                                  uint32_t pageCount, bool hasDepth, uint64_t elapsedUs) const noexcept
{
    if (!traceEnabled_) return;
    std::fprintf(stderr,
                 "[dx11-resolve] trigger=%s mode=%s res=%s fbp=0x%X fbw=%u psm=%u zbp=0x%X depth=%u pages=%u us=%llu\n",
                 trigger != nullptr ? trigger : "unknown",
                 mode != nullptr ? mode : "sync",
                 outcome != nullptr ? outcome : "ok",
                 activeKey_.fbp, activeKey_.fbw, activeKey_.psm, activeKey_.zbp,
                 hasDepth ? 1u : 0u,
                 pageCount,
                 static_cast<unsigned long long>(elapsedUs));
}

void GSDx11HwRtResolver::handleDeviceLost(const char *stage, HRESULT hr) noexcept
{
    InvalidateActiveTarget();
    for (uint32_t i = 0u; i < kSlotCount; ++i)
    {
        slots_[i].eventQuery.Reset();
        slots_[i].colorStaging.Reset();
        slots_[i].depthStaging.Reset();
        slots_[i].inFlight = false;
        slots_[i].seq = 0ull;
        slots_[i].pages.clearAll();
    }
    if (device_ != nullptr)
    {
        device_->MarkLost(false, stage, static_cast<long>(hr));
    }
}
```
=== END FILE ===

### 2.5 既有文件函数级落点补丁

#### 补丁 A：`src/lib/gs/dx11/gs_dx11_vram.h` & `gs_dx11_vram.cpp`（新增 `DiscardInFlightPages` 防旧 UAV 槽倒灌）
- **落点 1**：`gs_dx11_vram.h`，在 `InFlightPages()` 声明之后追加：
```cpp
    // R6-D14：从在途 UAV 异步回读槽剔除已被 HW_RT resolve 写回 hostVram_ 的页，防止旧槽倒灌覆盖
    void DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept;
```
- **落点 2**：`gs_dx11_vram.cpp`，在 `InFlightPages()` 定义之后追加：
```cpp
void GSDx11Vram::DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept
{
    if (pages.isEmpty()) return;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(pages);
        }
    }
}
```

#### 补丁 B：`src/lib/gs/dx11/gs_dx11_backend.cpp`（六触发点统一收口 + FBP 切换 + UAV 回退）
- **前置成员与头文件**：
  - 在 `gs_dx11_backend.cpp` 顶部增加 `#include "gs_dx11_hwrt_resolve.h"`；
  - 在 `GSDx11Backend` 头文件（`include/runtime/gs/dx11/gs_dx11_backend.h`）追加私有成员 `std::unique_ptr<GSDx11HwRtResolver> hwRtResolve_;` 及辅助方法声明：
    - `void PullAllGpuToHost(const char *trigger, bool markHostNewer = false) noexcept;`
    - `bool TransitionHwRtToUav(const char *trigger) noexcept;`
    - `bool ActivateHwTarget(const GSDx11HwRtTargetKey &key, ID3D11Texture2D *colorTex, ID3D11Texture2D *depthTex) noexcept;`
  - 在 `TryInitializeDevice` 中初始化：`hwRtResolve_ = std::make_unique<GSDx11HwRtResolver>(); if (!hwRtResolve_->Initialize(vram, vramSize, *device_, config_.resolveTrace)) return false;`；在 `~GSDx11Backend()` / `OnDeviceLost()` / `Initialize()` 失败分支中调用 `if (hwRtResolve_) hwRtResolve_->Shutdown();`；在 `Reset()` 中调用 `if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();`。

- **落点 1：新增三个统一收口函数（置于 `GSDx11Backend::OnDeviceLost` 之前）**：

```cpp
void GSDx11Backend::PullAllGpuToHost(const char *trigger, bool markHostNewer) noexcept
{
    if (!vram_ || !dxReady_ || deviceLost_) return;

    // 严格顺序 ①：先排干 UAV 在途异步槽与脏页，防止旧 UAV 帧倒灌覆盖后续 HW_RT resolve 结果
    vram_->PullGpu();
    if (device_ && !device_->Ready())
    {
        OnDeviceLost(trigger);
        return;
    }

    // 严格顺序 ②：再同步 resolve HW_RT (RTV/DSV) → staging → EVENT → hostVram_（不依赖 hostNewer_）
    if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync(trigger, *vram_, markHostNewer))
        {
            OnDeviceLost(trigger);
            return;
        }
    }
}

bool GSDx11Backend::TransitionHwRtToUav(const char *trigger) noexcept
{
    if (!dxReady_ || deviceLost_ || !vram_) return false;
    if (!hwRtResolve_ || (!hwRtResolve_->IsTargetActive() && !hwRtResolve_->HasDirtyOrInFlight()))
    {
        return true;
    }

    // UAV 回退分支纪律：① 同步 resolve RTV/DSV 回 host 并标脏对应页至 hostNewer_
    if (hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync(trigger, *vram_, /*markHostNewer=*/true))
        {
            OnDeviceLost(trigger);
            return false;
        }
    }

    // ② 解绑 RTV/DSV 并退出活跃 HW_RT 态
    if (ID3D11DeviceContext *ctx = device_ ? device_->Context() : nullptr; ctx != nullptr)
    {
        ctx->OMSetRenderTargets(0u, nullptr, nullptr);
    }
    hwRtResolve_->InvalidateActiveTarget();

    // ③ 显式 PushGpu() 把 resolve 回来的最新像素推回 gpuBuf_ 并同步 mirrorDirty_，再由后续 BindAndDraw 重绑 UAV
    vram_->PushGpu();
    return device_ && device_->Ready();
}

bool GSDx11Backend::ActivateHwTarget(const GSDx11HwRtTargetKey &key,
                                     ID3D11Texture2D *colorTex,
                                     ID3D11Texture2D *depthTex) noexcept
{
    if (!dxReady_ || deviceLost_ || !vram_ || !hwRtResolve_) return false;

    // 同目标直接复用：零 resolve、零 PushGpu，避免重复同步拖慢提交
    if (hwRtResolve_->IsTargetActive() && hwRtResolve_->ActiveKey() == key)
    {
        return true;
    }

    // FBP 切换纪律：① 旧目标有脏写或在途槽时先同步 resolve（内含清脏位，杜绝重复 resolve）
    if (hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync("FbpSwitch", *vram_, /*markHostNewer=*/true))
        {
            OnDeviceLost("FbpSwitch resolve failed");
            return false;
        }
        // ② 显式 PushGpu() 同步旧 FBP 像素至 gpuBuf_ 与 mirrorDirty_，彻底替代脆弱的 texOverlap 兜底
        vram_->PushGpu();
    }

    // ③ 切入新目标前排干残留 UAV 脏页，保证新 RTV 装载时与 gpuBuf_ 口径一致
    if (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty())
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready())
        {
            OnDeviceLost("FbpSwitch pre-pull device lost");
            return false;
        }
    }

    return hwRtResolve_->SetActiveTarget(key, colorTex, depthTex);
}
```

- **落点 2：六处触发点调用替换（`gs_dx11_backend.cpp`）**：
  1. **`BeginTransfer`（原第 553–577 行完整替换）**：
```cpp
void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        const bool hwRtPending = (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight());
        if (command.direction == 1u || command.direction == 2u)
        {
            PullAllGpuToHost("BeginTransfer");
        }
        else if (command.direction == 0u &&
                 (hwRtPending || vram_->HasInFlightPull() ||
                  !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            // Host→Local 标全脏前必须先排干 UAV 与 HW_RT，防止旧 hostVram_ 覆盖未收割像素
            PullAllGpuToHost("BeginTransfer");
        }
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}
```
  2. **`UploadImage`（原第 579–596 行完整替换）**：
```cpp
void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    const bool hwRtPending = (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight());
    if (vram_ && dxReady_ && !deviceLost_ &&
        (hwRtPending || vram_->HasInFlightPull() ||
         !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        PullAllGpuToHost("UploadImage");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}
```
  3. **`TextureFlush`（原第 608–616 行完整替换）**：
```cpp
void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        // PushGpu 前若存在未 resolve 的 HW_RT 脏目标，先同步落盘并显式推送，避免 gpuBuf_ 丢失 RTV 像素
        if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
        {
            (void)TransitionHwRtToUav("TextureFlushPush");
        }
        else
        {
            vram_->PushGpu();
            if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
        }
    }
}
```
  4. **`FlushPending` 入口（原第 1048 行 `if (config_.batchFlushDrain)` 之前插入 UAV 回退检查）**：
```cpp
    // R6-D14：本批即将走 UAV 光栅路径时，若当前仍挂着 HW_RT 表面，先 resolve → PushGpu → 解绑 RTV，再进入 BindAndDraw
    if (!config_.enableHwRt && hwRtResolve_ &&
        (hwRtResolve_->IsTargetActive() || hwRtResolve_->HasDirtyOrInFlight()))
    {
        if (!TransitionHwRtToUav("UavFallback"))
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
    }
```
  5. **`Sync` / `ReadVram` / `WriteVram` / `SnapshotVram` / `ConsumeLocalToHostBytes` / `LoadClut` / `ClearFramebuffer` / `Submit` 回退**：
     - 将上述函数体内的 `vram_->PullGpu(); if (device_ && !device_->Ready()) OnDeviceLost(...);` 统一替换为 `PullAllGpuToHost("<触发点名>");`（`const` 函数 `ReadVram`/`SnapshotVram` 通过 `const_cast<GSDx11Backend *>(this)->PullAllGpuToHost(...)` 调用）。
     - 在 `Sync` 中，`needPull` 判定追加 `|| (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())`，清 `gpuWroteSinceSync_ = false` 时同样校验 `(!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight())`。
     - 在 `WriteVram` / `ClearFramebuffer` / `Submit` CPU 回退标 `HostNewer().setAll()` 时，同步调用 `if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();`。
  6. **`Present`（原第 650–685 行完整替换）**：
```cpp
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_)
        {
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            // ① 先处理 UAV (gpuBuf_) 回读
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");

            // ② 再处理 HW_RT (RTV/DSV) resolve：仅非比对+异步模式允许双槽异步，其余强制同步
            if (dxReady_ && !deviceLost_ && hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }

            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}
```
WebChannel 会话已建立并关闭 (SID=ZvyKFo...2arQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_838c264010cb4e42 requestId=r_2504e2357c14ffed responseId=rc_371c307ba1a72023
生成遥测: 出 19.4K tok · 解码 142.4 t/s (峰值 227) · 端到端 81.3 t/s · 首字 94.5s · 总 237.8s

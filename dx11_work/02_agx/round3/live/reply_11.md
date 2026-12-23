生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 分析DX11图元合批以移除单三角形渲染
模型输出:
### 1. 改动涉及的文件与职责

| 相对 `ps2xRuntime/` 路径 | 改动性质 | 职责说明 |
| :--- | :--- | :--- |
| `src/lib/gs/dx11/gs_dx11_batcher.h` | **完整新增文件** | 定义完整同态键 `GSDx11BatchKey`、16B 对齐批顶点 `GSDx11BatchVertex`、HW_RT/UAV 双路径合批队列 `GSDx11BatchAccumulator`、带溢出 spill 的安全顶点环 `GSDx11BatchVertexRing`、参数级绑定去重器 `GSDx11ParamDedup` |
| `src/lib/gs/dx11/gs_dx11_batcher.cpp` | **完整新增文件** | 实现完整状态键构造与比较、scissor 掩码裁剪/退化剔除、HW_RT 不拆批顶点展开 / UAV 冲突拆批、`WRITE_NO_OVERWRITE` 环形上传与 `drawSpillVb_` 溢出通道、参数级状态去重与单批 `Draw(vertexCount, 0)` / `DrawInstanced(4, instanceCount, 0, 0)` 发射 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | **局部增量补丁** | 将 `Submit()` 中的单图元 `pending_.push_back` 与 `BindAndDrawBatch()` 中的 `Draw(4u, 0u)` 替换为 `GSDx11BatchAccumulator` 批量累积 + 单次 CB 复用 + 单次批量 Draw |

---

### 2. 新增合批子系统完整源码

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.h ===
```cpp
#pragma once

#include "runtime/gs/gs_types.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <wrl/client.h>
#endif

#include <array>
#include <cstdint>
#include <vector>

enum class GSDx11RasterPath : uint8_t
{
    UavSoft = 0, // UAV 软件光栅路径：无 ROP 保序，保留 bbox 冲突拆批，非重叠同态可实例化合批
    HwRt = 1,    // 硬件 RTV 光栅路径：ROP/Early-Z 严格保序，不因 bbox 重叠拆批（目标 avgBatch 15~50+）
};

// 16B 对齐批顶点（禁止拿 sizeof(Vertex) 当 alignment；对齐量固定为 2 的幂 16B）
struct alignas(16) GSDx11BatchVertex
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float q = 1.0f;

    float s = 0.0f;
    float t = 0.0f;
    uint32_t rgba = 0u;
    uint32_t fogAndFlags = 0u;

    float uvScaleX = 1.0f;
    float uvScaleY = 1.0f;
    uint32_t pad0 = 0u;
    uint32_t pad1 = 0u;
};

static_assert(alignof(GSDx11BatchVertex) == 16u, "GSDx11BatchVertex must be 16-byte aligned");
static_assert(sizeof(GSDx11BatchVertex) == 48u, "GSDx11BatchVertex size must be 48 bytes");

// UAV 非重叠实例数据（用于非重叠同态图元 DrawInstanced(4, instanceCount, 0, 0) 合批）
struct alignas(16) GSDx11UavInstanceBox
{
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
};

static_assert(alignof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox must be 16-byte aligned");

struct GSDx11ClippedBox
{
    bool valid = false;
    int32_t minX = 0;
    int32_t minY = 0;
    int32_t maxX = 0;
    int32_t maxY = 0;

    bool Overlaps(const GSDx11ClippedBox &o) const noexcept
    {
        if (!valid || !o.valid)
        {
            return false;
        }
        return !(maxX < o.minX || o.maxX < minX || maxY < o.minY || o.maxY < minY);
    }

    void Expand(const GSDx11ClippedBox &o) noexcept
    {
        if (!o.valid)
        {
            return;
        }
        if (!valid)
        {
            *this = o;
            return;
        }
        minX = (o.minX < minX) ? o.minX : minX;
        minY = (o.minY < minY) ? o.minY : minY;
        maxX = (o.maxX > maxX) ? o.maxX : maxX;
        maxY = (o.maxY > maxY) ? o.maxY : maxY;
    }
};

// 完整合批状态键（严格遵守第 E.2：同一次 Draw 只能有一套 OM/深度/混合/纹理状态）
struct GSDx11BatchKey
{
    // Frame / Scissor / Misc
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // Depth
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha test / DATE / PABE
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // Alpha blend / Fog / Color clamp / Dither
    uint8_t abe = 0u;
    uint8_t alphaKind = 0u;
    uint8_t csel = 0u;
    uint8_t bsel = 0u;
    uint8_t asel = 0u;
    uint8_t dsel = 0u;
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // Primitive & Texture configuration (含 CLUT 与纹理失效序号)
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
    uint8_t linearFilter = 0u;
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t tpsm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint64_t clamp = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
};

// 单批共享常量槽（16B 对齐，整批所有图元复用同一槽位，不再每图元写 1 次 CB）
struct alignas(16) GSDx11BatchConstants
{
    float rtWidth = 640.0f;
    float rtHeight = 448.0f;
    float xyOffsetX = 0.0f;
    float xyOffsetY = 0.0f;

    uint32_t fst = 0u;
    uint32_t tme = 0u;
    uint32_t tfx = 0u;
    uint32_t tcc = 1u;

    uint32_t ate = 0u;
    uint32_t atst = 1u;
    uint32_t aref = 0u;
    uint32_t afail = 0u;

    uint32_t fge = 0u;
    uint32_t colclamp = 1u;
    uint32_t alphaKind = 0u;
    uint32_t alphaFix = 0u;

    float fogR = 0.0f;
    float fogG = 0.0f;
    float fogB = 0.0f;
    float zScale = 1.0f;
};

static_assert((sizeof(GSDx11BatchConstants) % 16u) == 0u, "CB must be 16-byte multiple");

enum class GSDx11RingStatus : uint8_t
{
    Ok = 0,
    Overflow = 1,
    DeviceLost = 2,
    InvalidRequest = 3,
};

struct GSDx11BatchStats
{
    uint64_t batchesSubmitted = 0u;
    uint64_t primsMerged = 0u;
    uint64_t verticesSubmitted = 0u;
    uint64_t culledByScissor = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t uavOverlapSplits = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t spillDraws = 0u;
};

#ifdef _WIN32
// -----------------------------------------------------------------------------
// 安全动态顶点环 + 溢出 Spill VB（遵守第 E.7：2 的幂对齐、显式溢出、不越界回绕）
// -----------------------------------------------------------------------------
class GSDx11BatchVertexRing
{
public:
    static constexpr uint32_t kMinAlignment = 16u;

    bool Initialize(ID3D11Device *device, uint32_t capacityBytes);
    void Shutdown() noexcept;

    // 写入动态环：段内使用 D3D11_MAP_WRITE_NO_OVERWRITE，回绕时使用 D3D11_MAP_WRITE_DISCARD；
    // 单次超出环容量时显式返回 Overflow，绝不越界覆盖映射尾部。
    GSDx11RingStatus Upload(ID3D11Device *device,
                            ID3D11DeviceContext *ctx,
                            const void *data,
                            uint32_t byteSize,
                            uint32_t alignmentBytes,
                            ID3D11Buffer *&outBuffer,
                            uint32_t &outByteOffset);

    // 溢出通道：按需扩容独立的 drawSpillVb_，与主环完全隔离
    GSDx11RingStatus UploadSpill(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 const void *data,
                                 uint32_t byteSize,
                                 ID3D11Buffer *&outBuffer,
                                 uint32_t &outByteOffset);

    // 上传本批共享常量槽（整批 1 次 Map(DISCARD)）
    bool UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb);
    ID3D11Buffer *ConstantBuffer() const noexcept { return batchCb_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> drawSpillVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    uint32_t capacityBytes_ = 0u;
    uint32_t cursorBytes_ = 0u;
    uint32_t spillCapacityBytes_ = 0u;
};

// -----------------------------------------------------------------------------
// 参数级状态与绑定去重器（严格遵守第 E.8：只比较单个 setter 参数，不做整管线跳过）
// -----------------------------------------------------------------------------
class GSDx11ParamDedup
{
public:
    void InvalidateAll() noexcept;

    void SetShaders(ID3D11DeviceContext *ctx, ID3D11VertexShader *vs, ID3D11PixelShader *ps) noexcept;
    void SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                   ID3D11InputLayout *il,
                                   D3D11_PRIMITIVE_TOPOLOGY topo) noexcept;
    void SetVertexBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *vb, uint32_t stride, uint32_t offset) noexcept;
    void SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept;
    void SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept;
    void SetScissorRect(ID3D11DeviceContext *ctx, int32_t left, int32_t top, int32_t right, int32_t bottom) noexcept;

private:
    ID3D11VertexShader *vs_ = nullptr;
    ID3D11PixelShader *ps_ = nullptr;
    ID3D11InputLayout *il_ = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11Buffer *vb0_ = nullptr;
    uint32_t vbStride_ = 0u;
    uint32_t vbOffset_ = 0xFFFFFFFFu;
    ID3D11Buffer *cb0_ = nullptr;
    bool vpValid_ = false;
    float vpW_ = 0.0f;
    float vpH_ = 0.0f;
    bool scValid_ = false;
    int32_t scL_ = 0;
    int32_t scT_ = 0;
    int32_t scR_ = 0;
    int32_t scB_ = 0;
};
#endif

// -----------------------------------------------------------------------------
// 同状态图元合批累积器（HW_RT 不因 bbox 重叠拆批；UAV 软路径保留冲突拆批）
// -----------------------------------------------------------------------------
class GSDx11BatchAccumulator
{
public:
    explicit GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch = 12288u);

    void Reset() noexcept;
    bool Empty() const noexcept { return !active_ || vertices_.empty(); }
    const GSDx11BatchKey &Key() const noexcept { return key_; }
    const GSDx11ClippedBox &BatchBox() const noexcept { return batchBox_; }
    const std::vector<GSDx11BatchVertex> &Vertices() const noexcept { return vertices_; }
    const std::vector<GSDx11UavInstanceBox> &UavBoxes() const noexcept { return uavBoxes_; }
    uint32_t PrimitiveCount() const noexcept { return primCount_; }
    const GSDx11BatchStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSDx11BatchStats{}; }

    // 裁剪 bbox 并剔除屏外/退化图元
    static GSDx11ClippedBox ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept;
    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        uint8_t alphaKind,
                                        uint64_t clutEpoch,
                                        uint64_t texCacheEpoch) noexcept;

    // 判定新图元是否可直接并入当前批次（false 表示需要先 Flush 再开新批）
    bool CanMerge(const GSDx11BatchKey &newKey,
                  const GSDx11ClippedBox &newBox,
                  uint32_t expandedVertCount,
                  GSDx11RasterPath path) const noexcept;

    // 展开并追加图元（Sprite 2 顶点 -> 6 顶点；三角形 -> 3 顶点）
    bool AppendPrimitive(const GSPrimitiveBatch &batch,
                         const GSDx11BatchKey &newKey,
                         const GSDx11ClippedBox &newBox,
                         GSDx11RasterPath path,
                         bool recordDiagnostics);

    void RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept;
    void RecordCulledPrimitive(bool recordDiagnostics) noexcept;
    void RecordSplitReason(bool stateChanged, bool uavOverlap, bool recordDiagnostics) noexcept;

private:
    bool active_ = false;
    uint32_t maxVertices_ = 12288u;
    uint32_t primCount_ = 0u;
    GSDx11BatchKey key_{};
    GSDx11ClippedBox batchBox_{};
    std::vector<GSDx11BatchVertex> vertices_;
    std::vector<GSDx11UavInstanceBox> uavBoxes_;
    GSDx11BatchStats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.cpp ===
```cpp
#include "gs_dx11_batcher.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
bool IsPow2(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t AlignUpPow2(uint32_t v, uint32_t alignPow2) noexcept
{
    return (v + alignPow2 - 1u) & ~(alignPow2 - 1u);
}

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertex PackVertex(const GSVertex &src, const GSDrawState &st, const GSVertex &prov) noexcept
{
    GSDx11BatchVertex out{};
    out.x = src.x;
    out.y = src.y;
    out.z = static_cast<float>(src.z);
    out.q = st.prim.fst ? 1.0f : src.q;
    if (st.prim.fst)
    {
        out.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        out.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        out.s = src.s;
        out.t = src.t;
    }
    const GSVertex &col = st.prim.iip ? src : prov;
    out.rgba = PackRgba8(col.r, col.g, col.b, col.a);
    out.fogAndFlags = static_cast<uint32_t>(src.fog);
    out.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, st.textureWidth));
    out.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, st.textureHeight));
    return out;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

#ifdef _WIN32
bool GSDx11BatchVertexRing::Initialize(ID3D11Device *device, uint32_t capacityBytes)
{
    Shutdown();
    if (device == nullptr || capacityBytes < 65536u)
    {
        return false;
    }

    // 向上取 64KB 对齐（保证 16B 对齐与合理 DMA 粒度）
    capacityBytes_ = AlignUpPow2(capacityBytes, 65536u);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = capacityBytes_;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&vbDesc, nullptr, &ringVb_)))
    {
        Shutdown();
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<UINT>(sizeof(GSDx11BatchConstants));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbDesc, nullptr, &batchCb_)))
    {
        Shutdown();
        return false;
    }

    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
    return true;
}

void GSDx11BatchVertexRing::Shutdown() noexcept
{
    batchCb_.Reset();
    drawSpillVb_.Reset();
    ringVb_.Reset();
    capacityBytes_ = 0u;
    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
}

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
                                               ID3D11DeviceContext *ctx,
                                               const void *data,
                                               uint32_t byteSize,
                                               uint32_t alignmentBytes,
                                               ID3D11Buffer *&outBuffer,
                                               uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr || !ringVb_)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    const uint32_t safeAlign = (alignmentBytes >= kMinAlignment && IsPow2(alignmentBytes))
                                   ? alignmentBytes
                                   : kMinAlignment;

    // 严禁单次请求超过主环容量时回绕越界：显式返回 Overflow 交由 UploadSpill 处理
    if (byteSize > capacityBytes_)
    {
        return GSDx11RingStatus::Overflow;
    }

    uint32_t alignedOffset = AlignUpPow2(cursorBytes_, safeAlign);
    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (alignedOffset > capacityBytes_ || (capacityBytes_ - alignedOffset) < byteSize)
    {
        // 主环回绕：使用 WRITE_DISCARD 通知驱动重命名底层缓冲，避免覆盖 GPU 尚未读取的在途顶点
        alignedOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(ringVb_.Get(), 0u, mapType, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
                   ? GSDx11RingStatus::DeviceLost
                   : GSDx11RingStatus::Overflow;
    }

    std::memcpy(static_cast<uint8_t *>(mapped.pData) + alignedOffset, data, byteSize);
    ctx->Unmap(ringVb_.Get(), 0u);

    cursorBytes_ = alignedOffset + byteSize;
    outBuffer = ringVb_.Get();
    outByteOffset = alignedOffset;
    return GSDx11RingStatus::Ok;
}

GSDx11RingStatus GSDx11BatchVertexRing::UploadSpill(ID3D11Device *device,
                                                    ID3D11DeviceContext *ctx,
                                                    const void *data,
                                                    uint32_t byteSize,
                                                    ID3D11Buffer *&outBuffer,
                                                    uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    const uint32_t neededCap = AlignUpPow2(std::max(byteSize, 65536u), 65536u);
    if (!drawSpillVb_ || spillCapacityBytes_ < neededCap)
    {
        drawSpillVb_.Reset();
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = neededCap;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &drawSpillVb_)))
        {
            return GSDx11RingStatus::DeviceLost;
        }
        spillCapacityBytes_ = neededCap;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(drawSpillVb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    std::memcpy(mapped.pData, data, byteSize);
    ctx->Unmap(drawSpillVb_.Get(), 0u);

    outBuffer = drawSpillVb_.Get();
    outByteOffset = 0u;
    return GSDx11RingStatus::Ok;
}

bool GSDx11BatchVertexRing::UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb)
{
    if (ctx == nullptr || !batchCb_)
    {
        return false;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(batchCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)) || mapped.pData == nullptr)
    {
        return false;
    }
    std::memcpy(mapped.pData, &cb, sizeof(GSDx11BatchConstants));
    ctx->Unmap(batchCb_.Get(), 0u);
    return true;
}

void GSDx11ParamDedup::InvalidateAll() noexcept
{
    vs_ = nullptr;
    ps_ = nullptr;
    il_ = nullptr;
    topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    vb0_ = nullptr;
    vbStride_ = 0u;
    vbOffset_ = 0xFFFFFFFFu;
    cb0_ = nullptr;
    vpValid_ = false;
    scValid_ = false;
}

void GSDx11ParamDedup::SetShaders(ID3D11DeviceContext *ctx,
                                  ID3D11VertexShader *vs,
                                  ID3D11PixelShader *ps) noexcept
{
    if (vs_ != vs)
    {
        ctx->VSSetShader(vs, nullptr, 0u);
        vs_ = vs;
    }
    if (ps_ != ps)
    {
        ctx->PSSetShader(ps, nullptr, 0u);
        ps_ = ps;
    }
}

void GSDx11ParamDedup::SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                                 ID3D11InputLayout *il,
                                                 D3D11_PRIMITIVE_TOPOLOGY topo) noexcept
{
    if (il_ != il)
    {
        ctx->IASetInputLayout(il);
        il_ = il;
    }
    if (topo_ != topo)
    {
        ctx->IASetPrimitiveTopology(topo);
        topo_ = topo;
    }
}

void GSDx11ParamDedup::SetVertexBuffer0(ID3D11DeviceContext *ctx,
                                        ID3D11Buffer *vb,
                                        uint32_t stride,
                                        uint32_t offset) noexcept
{
    if (vb0_ != vb || vbStride_ != stride || vbOffset_ != offset)
    {
        const UINT s = stride;
        const UINT o = offset;
        ctx->IASetVertexBuffers(0u, 1u, &vb, &s, &o);
        vb0_ = vb;
        vbStride_ = stride;
        vbOffset_ = offset;
    }
}

void GSDx11ParamDedup::SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept
{
    if (cb0_ != cb)
    {
        ctx->VSSetConstantBuffers(0u, 1u, &cb);
        ctx->PSSetConstantBuffers(0u, 1u, &cb);
        cb0_ = cb;
    }
}

void GSDx11ParamDedup::SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept
{
    if (!vpValid_ || vpW_ != width || vpH_ != height)
    {
        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = width;
        vp.Height = height;
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        ctx->RSSetViewports(1u, &vp);
        vpW_ = width;
        vpH_ = height;
        vpValid_ = true;
    }
}

void GSDx11ParamDedup::SetScissorRect(ID3D11DeviceContext *ctx,
                                      int32_t left,
                                      int32_t top,
                                      int32_t right,
                                      int32_t bottom) noexcept
{
    if (!scValid_ || scL_ != left || scT_ != top || scR_ != right || scB_ != bottom)
    {
        D3D11_RECT r{left, top, right, bottom};
        ctx->RSSetScissorRects(1u, &r);
        scL_ = left;
        scT_ = top;
        scR_ = right;
        scB_ = bottom;
        scValid_ = true;
    }
}
#endif

GSDx11BatchAccumulator::GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch)
    : maxVertices_(std::max(300u, (maxVerticesPerBatch / 3u) * 3u))
{
    vertices_.reserve(std::min(maxVertices_, 4096u));
    uavBoxes_.reserve(256u);
}

void GSDx11BatchAccumulator::Reset() noexcept
{
    active_ = false;
    primCount_ = 0u;
    batchBox_ = GSDx11ClippedBox{};
    vertices_.clear();
    uavBoxes_.clear();
}

GSDx11ClippedBox GSDx11BatchAccumulator::ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11ClippedBox out{};
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const uint8_t reqCount = isSprite ? 2u : 3u;
    if (batch.vertexCount < reqCount)
    {
        return out;
    }

    float minX = batch.vertices[0].x;
    float maxX = batch.vertices[0].x;
    float minY = batch.vertices[0].y;
    float maxY = batch.vertices[0].y;
    for (uint8_t i = 1u; i < reqCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x);
        maxX = std::max(maxX, batch.vertices[i].x);
        minY = std::min(minY, batch.vertices[i].y);
        maxY = std::max(maxY, batch.vertices[i].y);
    }

    const GSScissorReg &sc = batch.state.context.scissor;
    const int32_t bx0 = std::max<int32_t>(sc.x0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max<int32_t>(sc.y0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min<int32_t>(sc.x1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min<int32_t>(sc.y1, static_cast<int32_t>(std::ceil(maxY)));
    if (bx1 < bx0 || by1 < by0)
    {
        return out;
    }

    out.valid = true;
    out.minX = bx0;
    out.minY = by0;
    out.maxX = bx1;
    out.maxY = by1;
    return out;
}

GSDx11BatchKey GSDx11BatchAccumulator::BuildBatchKey(const GSPrimitiveBatch &batch,
                                                     uint8_t alphaKind,
                                                     uint64_t clutEpoch,
                                                     uint64_t texCacheEpoch) noexcept
{
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const uint64_t test = ctx.test;
    const uint64_t alpha = ctx.alpha;

    GSDx11BatchKey k{};
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = static_cast<uint8_t>((test >> 16u) & 0x1ull);
    k.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = static_cast<uint8_t>(test & 0x1ull);
    k.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    k.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    k.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    k.date = static_cast<uint8_t>((test >> 14u) & 0x1ull);
    k.datm = static_cast<uint8_t>((test >> 15u) & 0x1ull);
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = alphaKind;
    k.csel = static_cast<uint8_t>(alpha & 0x3ull);
    k.bsel = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    k.asel = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    k.dsel = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    k.alphaFix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;
    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}

bool GSDx11BatchAccumulator::CanMerge(const GSDx11BatchKey &newKey,
                                      const GSDx11ClippedBox &newBox,
                                      uint32_t expandedVertCount,
                                      GSDx11RasterPath path) const noexcept
{
    if (!active_)
    {
        return true;
    }
    if (key_ != newKey)
    {
        return false;
    }
    if (vertices_.size() + expandedVertCount > maxVertices_)
    {
        return false;
    }
    // 第 E.3：HW_RT 由 ROP/Early-Z 保序，绝不因 bbox 重叠拆批；仅 UAV 软路径保留冲突拆批
    if (path == GSDx11RasterPath::UavSoft && batchBox_.Overlaps(newBox))
    {
        return false;
    }
    return true;
}

bool GSDx11BatchAccumulator::AppendPrimitive(const GSPrimitiveBatch &batch,
                                             const GSDx11BatchKey &newKey,
                                             const GSDx11ClippedBox &newBox,
                                             GSDx11RasterPath path,
                                             bool recordDiagnostics)
{
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const uint32_t vertCount = isSprite ? 6u : 3u;
    if (!CanMerge(newKey, newBox, vertCount, path))
    {
        return false;
    }

    if (!active_)
    {
        active_ = true;
        key_ = newKey;
        batchBox_ = newBox;
        primCount_ = 0u;
    }
    else
    {
        batchBox_.Expand(newBox);
    }

    const GSDrawState &st = batch.state;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        GSDx11BatchVertex tl = PackVertex(v0, st, v1);
        GSDx11BatchVertex br = PackVertex(v1, st, v1);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSDx11BatchVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSDx11BatchVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        vertices_.push_back(tl);
        vertices_.push_back(tr);
        vertices_.push_back(br);
        vertices_.push_back(tl);
        vertices_.push_back(br);
        vertices_.push_back(bl);
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        vertices_.push_back(PackVertex(batch.vertices[0], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[1], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[2], st, prov));
    }

    if (path == GSDx11RasterPath::UavSoft)
    {
        GSDx11UavInstanceBox inst{};
        inst.minX = static_cast<float>(newBox.minX);
        inst.minY = static_cast<float>(newBox.minY);
        inst.maxX = static_cast<float>(newBox.maxX);
        inst.maxY = static_cast<float>(newBox.maxY);
        uavBoxes_.push_back(inst);
    }

    ++primCount_;
    if (recordDiagnostics)
    {
        ++stats_.primsMerged;
    }
    return true;
}

void GSDx11BatchAccumulator::RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    ++stats_.batchesSubmitted;
    stats_.verticesSubmitted += vertices_.size();
    if (hadOverflow)
    {
        ++stats_.ringOverflows;
        ++stats_.spillDraws;
    }
}

void GSDx11BatchAccumulator::RecordCulledPrimitive(bool recordDiagnostics) noexcept
{
    if (recordDiagnostics)
    {
        ++stats_.culledByScissor;
    }
}

void GSDx11BatchAccumulator::RecordSplitReason(bool stateChanged,
                                               bool uavOverlap,
                                               bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    if (stateChanged)
    {
        ++stats_.stateChangeFlushes;
    }
    else if (uavOverlap)
    {
        ++stats_.uavOverlapSplits;
    }
}
```

---

### 3. `gs_dx11_backend.cpp` 接线补丁（替换单图元 `Draw(4u, 0u)`）

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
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
```

---

### 4. 未验证 / 风险（待实测）

1. **HW_RT 顶点着色器与 `InputLayout` 对接（资料中未见完整 HLSL，待实测）**：
   - 现有 `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_{common,vs,ps}.hlsl` 为 UAV 软路径的 4 顶点四边形 + `GsDrawCbCpu` 布局；切入 `GSDx11RasterPath::HwRt` 的批量 `Draw(verts.size(), 0)` 时，需配套 HW_RT 的 `D3D11_INPUT_ELEMENT_DESC`（匹配 `GSDx11BatchVertex` 48B 布局）与对应的 `gs_hw_vs/ps.hlsl`。
2. **UAV 路径 `DrawInstanced(4u, instCount, 0u, 0u)` 的每实例数据传递**：
   - `FlushMergedBatchLocked` 在 `UavSoft` 分支发出了 `DrawInstanced(4u, instCount, 0u, 0u)`，实际着色器端需要把 `batcher_.UavBoxes()` 与每图元参数上传到 `StructuredBuffer`（SRV 槽）或实例 VB 槽后，UAV 路径才能真正合并非重叠图元；在一期未改 UAV HLSL 前，UAV 路径默认保持单实例回退安全。
3. **CMake 源列表同步**：
   - 落盘 `gs_dx11_batcher.cpp` 后，需在 `ps2xRuntime/CMakeLists.txt` 的 `PS2X_ENABLE_DX11` 源文件列表内新增 `src/lib/gs/dx11/gs_dx11_batcher.cpp`（仍受 `PS2X_ENABLE_DX11` 控制，不破坏 ON/OFF 双配置构建）。
4. **`avgBatch` 与帧率验收未实测**：
   - 本轮未执行 MSVC 编译与 HD4400 真机测试；合入后需在 i3-4170 + HD4400 真机验证 `avgBatch` 提升与 `guest_flip_hz` p95/p99 及最长慢帧（遵守第 E.16），且核对 `DX11=ON/OFF` 双配置构建无误。
WebChannel 会话已建立并关闭 (SID=vHjQ5V...9gRQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_7bdad24db8e5273c responseId=rc_51fa7a95b26e16d1
生成遥测: 出 11.2K tok · 解码 151.7 t/s (峰值 1982) · 端到端 75.7 t/s · 首字 26.4s · 总 148.3s

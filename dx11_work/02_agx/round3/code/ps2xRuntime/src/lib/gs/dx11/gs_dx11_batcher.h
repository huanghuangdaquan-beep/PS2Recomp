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
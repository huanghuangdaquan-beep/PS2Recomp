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
    UavSoft = 0, // UAV 软件光栅路径：无 ROP 保序，保留全对 bbox 冲突拆批，统一 TRIANGLELIST
    HwRt = 1,    // 硬件 RTV 光栅路径：ROP/Early-Z 严格保序，不因 bbox 重叠拆批，统一 TRIANGLELIST
};

// LIST 拓扑下受影响顶点数/索引数常量集中定义（彻底消除 TRIANGLESTRIP 魔数 4u）
struct GSDx11ListGeometryLimits
{
    static constexpr uint32_t kTriangleVertexCount = 3u;
    static constexpr uint32_t kSpriteListVertexCount = 6u;     // 非索引 LIST：2 三角形共 6 顶点
    static constexpr uint32_t kSpriteIndexedVertexCount = 4u;  // 静态 IB 模式：4 角点
    static constexpr uint32_t kSpriteIndexedIndexCount = 6u;   // 静态 IB 模式：{0,1,2, 0,2,3}
    static constexpr uint32_t kUavQuadListVertexCount = 6u;    // UAV 实例盒：由原 STRIP 4 顶点改为 LIST 6 顶点
    static constexpr uint32_t kMaxIndexedSprites = 2048u;      // 2048*4 = 8192 < 65535，安全避开 R16_UINT 0xFFFF
    static constexpr uint32_t kDefaultMaxVertices = 12288u;    // 3 与 6 的公倍数（4096 三角形或 2048 Sprite）
    static constexpr uint32_t kDefaultMaxPrims = 256u;         // 对齐 config_.batchMaxPrims 上限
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

// UAV 非重叠实例数据（若启用实例盒发射，配合 TRIANGLELIST DrawInstanced(6, instanceCount, 0, 0)）
struct alignas(16) GSDx11UavInstanceBox
{
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
};

static_assert(alignof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox must be 16-byte aligned");
static_assert(sizeof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox size must be 16 bytes");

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

// 完整合批状态键（与仓库 DrawStateSig B4 口径完全对齐，并保留 epoch 字段防止两套键漂移）
struct GSDx11BatchKey
{
    // Frame / Scissor / XYOffset / Misc
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint16_t xyOffX = 0u;
    uint16_t xyOffY = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // Depth（仓库 ZMSK 极性：zmask=1 允许写入；键原样记录，门禁由 hwEvaluate 裁决）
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

    // Primitive & Texture configuration（补齐 texclut/cld/tex1/ctxt，含 CLUT 与纹理失效序号）
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
    uint8_t ctxt = 0u;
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
    uint8_t cld = 0u;
    uint8_t cbw = 0u;
    uint8_t cou = 0u;
    uint16_t cov = 0u;
    uint64_t clamp = 0u;
    uint32_t tex1Mmin = 0u;
    uint32_t tex1Pack = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
};

// 单批共享常量槽（16B 对齐，整批所有图元复用同一槽位）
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
    uint64_t indexedSpriteBatches = 0u;
    uint64_t primsMerged = 0u;
    uint64_t verticesSubmitted = 0u;
    uint64_t indicesSubmitted = 0u;
    uint64_t culledByScissor = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t uavOverlapSplits = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t spillDraws = 0u;
};

#ifdef _WIN32
// -----------------------------------------------------------------------------
// 安全动态顶点环 + 溢出 Spill VB + 静态 Sprite IB（2 的幂对齐、显式溢出、不越界回绕）
// -----------------------------------------------------------------------------
class GSDx11BatchVertexRing
{
public:
    static constexpr uint32_t kMinAlignment = 16u;

    bool Initialize(ID3D11Device *device, uint32_t capacityBytes);
    void Shutdown() noexcept;

    // 写入动态环：段内 WRITE_NO_OVERWRITE，回绕时 WRITE_DISCARD；超容量显式返回 Overflow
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

    // UAV 实例盒上传辅助（16B 对齐；若超主环容量自动走独立 spill，避免破坏主顶点流）
    GSDx11RingStatus UploadUavInstances(ID3D11Device *device,
                                        ID3D11DeviceContext *ctx,
                                        const GSDx11UavInstanceBox *boxes,
                                        uint32_t instanceCount,
                                        ID3D11Buffer *&outBuffer,
                                        uint32_t &outByteOffset,
                                        bool &outUsedSpill);

    // 上传本批共享常量槽（整批 1 次 Map(DISCARD)）
    bool UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb);
    ID3D11Buffer *ConstantBuffer() const noexcept { return batchCb_.Get(); }
    ID3D11Buffer *StaticSpriteIndexBuffer() const noexcept { return staticSpriteIb_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> drawSpillVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticSpriteIb_;
    uint32_t capacityBytes_ = 0u;
    uint32_t cursorBytes_ = 0u;
    uint32_t spillCapacityBytes_ = 0u;
};

// -----------------------------------------------------------------------------
// 参数级状态与绑定去重器（只比较单个 setter 参数，不做整管线跳过）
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
    void SetIndexBuffer(ID3D11DeviceContext *ctx, ID3D11Buffer *ib, DXGI_FORMAT fmt, uint32_t offset) noexcept;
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
    ID3D11Buffer *ib_ = nullptr;
    DXGI_FORMAT ibFmt_ = DXGI_FORMAT_UNKNOWN;
    uint32_t ibOffset_ = 0xFFFFFFFFu;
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
// 同状态图元合批累积器（全 TRIANGLELIST；HW_RT 不拆批；UAV 软路径全对 bbox 精确拆批）
// -----------------------------------------------------------------------------
class GSDx11BatchAccumulator
{
public:
    explicit GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch = GSDx11ListGeometryLimits::kDefaultMaxVertices,
                                    uint32_t maxPrimsPerBatch = GSDx11ListGeometryLimits::kDefaultMaxPrims);

    void ConfigureLimits(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch) noexcept;
    void Reset() noexcept;
    bool Empty() const noexcept { return !active_ || vertices_.empty(); }
    const GSDx11BatchKey &Key() const noexcept { return key_; }
    const GSDx11ClippedBox &BatchBox() const noexcept { return batchBox_; }
    const std::vector<GSDx11BatchVertex> &Vertices() const noexcept { return vertices_; }
    const std::vector<GSDx11UavInstanceBox> &UavBoxes() const noexcept { return uavBoxes_; }
    uint32_t PrimitiveCount() const noexcept { return primCount_; }
    bool IsIndexedSpriteBatch() const noexcept { return indexedSpriteMode_ && primCount_ > 0u; }
    uint32_t DrawVertexCount() const noexcept { return static_cast<uint32_t>(vertices_.size()); }
    uint32_t DrawIndexCount() const noexcept
    {
        return indexedSpriteMode_ ? (primCount_ * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount) : 0u;
    }
    const GSDx11BatchStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSDx11BatchStats{}; }

    // 计算当前图元在指定模式下展开的顶点数（非索引 LIST：三角 3 / Sprite 6；静态 IB Sprite：4）
    static uint32_t ExpandedVertexCount(const GSPrimitiveBatch &batch, bool allowIndexedSprite) noexcept;

    // 裁剪 bbox 并剔除屏外/退化图元
    static GSDx11ClippedBox ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept;
    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        uint8_t alphaKind,
                                        uint64_t clutEpoch,
                                        uint64_t texCacheEpoch) noexcept;

    // 判定新图元是否可直接并入当前批次（false 表示需要先 Flush 再开新批）
    bool CanMerge(const GSDx11BatchKey &newKey,
                  const GSDx11ClippedBox &newBox,
                  bool isSprite,
                  bool allowIndexedSprite,
                  GSDx11RasterPath path) const noexcept;

    // 展开并追加图元（全 TRIANGLELIST 口径；纯 Sprite 且开启静态 IB 时按 4 顶点紧凑写入）
    bool AppendPrimitive(const GSPrimitiveBatch &batch,
                         const GSDx11BatchKey &newKey,
                         const GSDx11ClippedBox &newBox,
                         GSDx11RasterPath path,
                         bool allowIndexedSprite,
                         bool recordDiagnostics);

    void RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept;
    void RecordCulledPrimitive(bool recordDiagnostics) noexcept;
    void RecordSplitReason(bool stateChanged, bool uavOverlap, bool recordDiagnostics) noexcept;

private:
    bool HasUavBoxConflict(const GSDx11ClippedBox &newBox) const noexcept;

    bool active_ = false;
    bool indexedSpriteMode_ = false;
    uint32_t maxVertices_ = GSDx11ListGeometryLimits::kDefaultMaxVertices;
    uint32_t maxPrims_ = GSDx11ListGeometryLimits::kDefaultMaxPrims;
    uint32_t primCount_ = 0u;
    GSDx11BatchKey key_{};
    GSDx11ClippedBox batchBox_{};
    std::vector<GSDx11ClippedBox> primBoxes_; // UAV 全对相交精确检测表（避免 Union AABB 假阳性拆批）
    std::vector<GSDx11BatchVertex> vertices_;
    std::vector<GSDx11UavInstanceBox> uavBoxes_;
    GSDx11BatchStats stats_{};
};
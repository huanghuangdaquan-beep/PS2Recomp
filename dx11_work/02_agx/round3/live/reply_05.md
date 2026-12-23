生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写你的图形渲染环源码文件以实现功能
模型输出:
=== FILE: src/lib/gs/gl/gs_gl_ring.h ===
```cpp
#pragma once

#include "gs_gl_device.h"
#include "runtime/gs/gl/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>

// 16B 对齐顶点结构（禁止拿 sizeof(Vertex) 当 alignment；对齐量必须为 2 的幂且 >= 16B）
struct alignas(16) GSGlVertex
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

static_assert(alignof(GSGlVertex) == 16u, "GSGlVertex must be 16-byte aligned");
static_assert(sizeof(GSGlVertex) == 48u, "GSGlVertex size must be 48 bytes (multiple of 16B)");

enum class GSGlRingMode : uint8_t
{
    SubDataOrphan = 0,      // GL 3.3 最保守路径：BufferSubData + 回绕时整段 orphan
    MapUnsyncFenced = 1,    // GL 3.3 默认路径：4 段 GLsync 围栏 + MapBufferRange(WRITE|UNSYNCHRONIZED)
    // [待实测 / 未验证路径，默认 OFF] GL 4.4 / ARB_buffer_storage 持久一致映射
    PersistentCoherent = 2,
};

enum class GSGlRingAllocStatus : uint8_t
{
    Ok = 0,
    Overflow = 1,       // 显式溢出：绝不擅自回绕越界覆盖映射尾部，由调用方转入 spill VBO
    DeviceLost = 2,
    InvalidRequest = 3,
};

enum class GSGlRingPurpose : uint8_t
{
    Draw = 0,           // 绘制顶点溢出时走独立 drawSpillVbo_
    Shuffle = 1,        // 重排/后处理溢出时走独立 shuffleSpillVbo_
};

struct GSGlRingSlice
{
    GSGlUint vbo = 0u;
    uint32_t byteOffset = 0u;
    uint32_t byteSize = 0u;
    void *cpuPtr = nullptr; // 仅 PersistentCoherent 或已映射区有效；SubData 路径由 UploadVertices 写入
    bool isSpill = false;
};

struct GSGlRingStats
{
    uint64_t totalAllocations = 0u;
    uint64_t totalBytesUploaded = 0u;
    uint64_t segmentWraps = 0u;
    uint64_t fenceWaits = 0u;
    uint64_t overflowCount = 0u;
    uint64_t spillUploads = 0u;
};

class GSGlRingBuffer
{
public:
    static constexpr uint32_t kNumSegments = 4u;
    static constexpr uint32_t kMinAlignment = 16u;

    GSGlRingBuffer() = default;
    ~GSGlRingBuffer();

    GSGlRingBuffer(const GSGlRingBuffer &) = delete;
    GSGlRingBuffer &operator=(const GSGlRingBuffer &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config);
    void Shutdown() noexcept;
    void Reset();

    GSGlRingMode ActiveMode() const noexcept { return mode_; }
    uint32_t TotalCapacityBytes() const noexcept { return totalBytes_; }
    uint32_t SegmentCapacityBytes() const noexcept { return segmentBytes_; }
    GSGlUint Vao() const noexcept { return vao_; }
    const GSGlRingStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlRingStats{}; }

    // 写入顶点流：优先写入主环（16B 对齐、围栏防 GPU 未读覆盖）；
    // 若单次请求超过段容量或无法安全推进，返回 Overflow 并由 UploadSpill 接管，绝不越界回绕。
    GSGlRingAllocStatus UploadVertices(const GSGlVertex *vertices,
                                       uint32_t vertexCount,
                                       uint32_t alignmentBytes,
                                       GSGlRingSlice &outSlice);

    // 溢出安全通道：绘制路径写入 drawSpillVbo_，shuffle 路径写入 shuffleSpillVbo_
    GSGlRingAllocStatus UploadSpill(GSGlRingPurpose purpose,
                                    const void *data,
                                    uint32_t byteSize,
                                    GSGlRingSlice &outSlice);

    // 在完成一批 Draw 后记录当前段 GPU 读取围栏，保护后续回绕不覆盖在途顶点
    void FenceCurrentSegment() noexcept;

    // 绑定 VAO 并将目标 VBO 的顶点属性指针指向 baseByteOffset（不跳过必要绑定）
    void BindForVertexDraw(GSGlUint vbo, uint32_t baseByteOffset) noexcept;

private:
    struct Segment
    {
        uint32_t baseOffset = 0u;
        GSGlSync fence = nullptr;
    };

    bool AdvanceSegmentLocked() noexcept;
    bool WaitSegmentFence(Segment &seg) noexcept;
    void SetupVaoAttribLayout(GSGlUint vbo, uint32_t baseByteOffset) noexcept;

    GSGlDevice *device_ = nullptr;
    GSGlRingMode mode_ = GSGlRingMode::MapUnsyncFenced;

    GSGlUint ringVbo_ = 0u;
    GSGlUint drawSpillVbo_ = 0u;
    GSGlUint shuffleSpillVbo_ = 0u;
    GSGlUint vao_ = 0u;

    uint32_t drawSpillCapacity_ = 0u;
    uint32_t shuffleSpillCapacity_ = 0u;

    uint32_t totalBytes_ = 0u;
    uint32_t segmentBytes_ = 0u;
    uint32_t activeSegment_ = 0u;
    uint32_t segmentCursor_ = 0u;

    uint8_t *persistentBasePtr_ = nullptr;
    std::array<Segment, kNumSegments> segments_{};

    // 参数级绑定去重（仅记录当前 VAO 所绑定的 VBO 与偏移）
    GSGlUint lastBoundVbo_ = 0u;
    uint32_t lastBoundBaseOffset_ = 0xFFFFFFFFu;
    GSGlRingStats stats_{};
};
```

=== FILE: src/lib/gs/gl/gs_gl_ring.cpp ===
```cpp
#include "gs_gl_ring.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr GSGlEnum kGlUnsignedInt = 0x1405u;
constexpr GSGlUint64 kRingFenceTimeoutNs = 500000000ull; // 500ms 围栏等待上限

bool IsPowerOfTwo(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t RoundUpPowerOfTwo(uint32_t v) noexcept
{
    if (v <= 1u)
    {
        return 1u;
    }
    --v;
    v |= v >> 1u;
    v |= v >> 2u;
    v |= v >> 4u;
    v |= v >> 8u;
    v |= v >> 16u;
    return v + 1u;
}

uint32_t AlignUpPow2(uint32_t offset, uint32_t alignPow2) noexcept
{
    return (offset + alignPow2 - 1u) & ~(alignPow2 - 1u);
}
} // namespace

GSGlRingBuffer::~GSGlRingBuffer()
{
    Shutdown();
}

bool GSGlRingBuffer::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }

    device_ = &device;

    // 环容量 clamp 到 [2, 16] MiB 并向上取 2 的幂，保证 4 个逻辑段均为 2 的幂且 16B 对齐
    const uint32_t clampedMiB = std::clamp(config.ringBufferMiB, 2u, 16u);
    const uint32_t pow2MiB = std::min(16u, RoundUpPowerOfTwo(clampedMiB));
    totalBytes_ = pow2MiB * 1024u * 1024u;
    segmentBytes_ = totalBytes_ / kNumSegments;

    for (uint32_t i = 0u; i < kNumSegments; ++i)
    {
        segments_[i].baseOffset = i * segmentBytes_;
        segments_[i].fence = nullptr;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.GenVertexArrays(1, &vao_);
    gl.GenBuffers(1, &ringVbo_);
    gl.GenBuffers(1, &drawSpillVbo_);
    gl.GenBuffers(1, &shuffleSpillVbo_);
    if (vao_ == 0u || ringVbo_ == 0u || drawSpillVbo_ == 0u || shuffleSpillVbo_ == 0u)
    {
        Shutdown();
        return false;
    }

    gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);

    // 模式选择：PersistentCoherent 仅在显式 opt-in 且设备支持 GL_ARB_buffer_storage 时启用；
    // 否则在 GL 3.3+（含 HD4400 GL 4.3）默认走 MapUnsyncFenced（4 段围栏保护），
    // 持久映射失败自动降级至 MapUnsyncFenced。
    bool persistentReady = false;
    if (config.enablePersistentRing &&
        device_->Caps().hasPersistentCoherentMap &&
        gl.BufferStorage != nullptr)
    {
        const GSGlBitfield storageFlags =
            gs_gl_const::kMapWriteBit | gs_gl_const::kMapPersistentBit | gs_gl_const::kMapCoherentBit;
        gl.BufferStorage(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_), nullptr, storageFlags);
        if (!device_->CheckAndHandleContextLoss())
        {
            void *mapped = gl.MapBufferRange(gs_gl_const::kArrayBuffer, 0,
                                             static_cast<GSGlSizeiptr>(totalBytes_), storageFlags);
            if (mapped != nullptr)
            {
                persistentBasePtr_ = static_cast<uint8_t *>(mapped);
                mode_ = GSGlRingMode::PersistentCoherent;
                persistentReady = true;
            }
        }
    }

    if (!persistentReady)
    {
        gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_),
                      nullptr, gs_gl_const::kStreamDraw);
        mode_ = device_->Caps().hasSync ? GSGlRingMode::MapUnsyncFenced : GSGlRingMode::SubDataOrphan;
    }

    gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);

    // 预启用 VAO 顶点属性槽位（共 4 个属性，总 stride = 48B）
    gl.BindVertexArray(vao_);
    gl.EnableVertexAttribArray(0u); // pos (x, y, z, q)
    gl.EnableVertexAttribArray(1u); // uv (s, t)
    gl.EnableVertexAttribArray(2u); // rgba, fogAndFlags (uvec2)
    gl.EnableVertexAttribArray(3u); // uvScale (uvScaleX, uvScaleY)
    gl.BindVertexArray(0u);

    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
    drawSpillCapacity_ = 0u;
    shuffleSpillCapacity_ = 0u;

    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlRingBuffer::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            for (Segment &seg : segments_)
            {
                if (seg.fence != nullptr && gl.DeleteSync != nullptr)
                {
                    gl.DeleteSync(seg.fence);
                    seg.fence = nullptr;
                }
            }
            if (persistentBasePtr_ != nullptr && ringVbo_ != 0u)
            {
                gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
                gl.UnmapBuffer(gs_gl_const::kArrayBuffer);
                gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
                persistentBasePtr_ = nullptr;
            }
            if (shuffleSpillVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &shuffleSpillVbo_);
                shuffleSpillVbo_ = 0u;
            }
            if (drawSpillVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &drawSpillVbo_);
                drawSpillVbo_ = 0u;
            }
            if (ringVbo_ != 0u)
            {
                gl.DeleteBuffers(1, &ringVbo_);
                ringVbo_ = 0u;
            }
            if (vao_ != 0u)
            {
                gl.DeleteVertexArrays(1, &vao_);
                vao_ = 0u;
            }
        }
    }

    persistentBasePtr_ = nullptr;
    totalBytes_ = 0u;
    segmentBytes_ = 0u;
    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    drawSpillCapacity_ = 0u;
    shuffleSpillCapacity_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
    device_ = nullptr;
}

void GSGlRingBuffer::Reset()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    for (Segment &seg : segments_)
    {
        if (seg.fence != nullptr)
        {
            WaitSegmentFence(seg);
            gl.DeleteSync(seg.fence);
            seg.fence = nullptr;
        }
    }
    activeSegment_ = 0u;
    segmentCursor_ = 0u;
    lastBoundVbo_ = 0u;
    lastBoundBaseOffset_ = 0xFFFFFFFFu;
}

GSGlRingAllocStatus GSGlRingBuffer::UploadVertices(const GSGlVertex *vertices,
                                                   uint32_t vertexCount,
                                                   uint32_t alignmentBytes,
                                                   GSGlRingSlice &outSlice)
{
    outSlice = GSGlRingSlice{};

    if (device_ == nullptr || !device_->IsReady())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }
    if (vertices == nullptr || vertexCount == 0u)
    {
        return GSGlRingAllocStatus::InvalidRequest;
    }

    // 对齐量必须是 2 的幂且 >= 16B（禁止拿 sizeof(Vertex) 当 alignment）
    const uint32_t safeAlign = (alignmentBytes >= kMinAlignment && IsPowerOfTwo(alignmentBytes))
                                   ? alignmentBytes
                                   : kMinAlignment;

    const uint64_t rawBytes64 = static_cast<uint64_t>(vertexCount) * sizeof(GSGlVertex);
    if (rawBytes64 > segmentBytes_)
    {
        ++stats_.overflowCount;
        return GSGlRingAllocStatus::Overflow;
    }
    const uint32_t byteSize = static_cast<uint32_t>(rawBytes64);

    uint32_t alignedCursor = AlignUpPow2(segmentCursor_, safeAlign);
    if (alignedCursor > segmentBytes_ || (segmentBytes_ - alignedCursor) < byteSize)
    {
        // 当前段剩余空间不足：先为当前段打围栏，再切换到下一段并等待下一段历史围栏完成
        FenceCurrentSegment();
        if (!AdvanceSegmentLocked())
        {
            return GSGlRingAllocStatus::DeviceLost;
        }
        alignedCursor = 0u;
        if (byteSize > segmentBytes_)
        {
            ++stats_.overflowCount;
            return GSGlRingAllocStatus::Overflow;
        }
    }

    const uint32_t ringOffset = segments_[activeSegment_].baseOffset + alignedCursor;
    // 终极越界防御：绝不允许 ringOffset + byteSize 越过 totalBytes_
    if (ringOffset > totalBytes_ || (totalBytes_ - ringOffset) < byteSize)
    {
        ++stats_.overflowCount;
        return GSGlRingAllocStatus::Overflow;
    }

    const GSGlProcs &gl = device_->Procs();
    if (mode_ == GSGlRingMode::PersistentCoherent && persistentBasePtr_ != nullptr)
    {
        std::memcpy(persistentBasePtr_ + ringOffset, vertices, byteSize);
    }
    else if (mode_ == GSGlRingMode::MapUnsyncFenced)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        void *mapped = gl.MapBufferRange(
            gs_gl_const::kArrayBuffer,
            static_cast<GSGlIntptr>(ringOffset),
            static_cast<GSGlSizeiptr>(byteSize),
            gs_gl_const::kMapWriteBit | gs_gl_const::kMapUnsynchronizedBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
            if (device_->CheckAndHandleContextLoss())
            {
                return GSGlRingAllocStatus::DeviceLost;
            }
            // 映射失败退回 SubData 路径而非越界拷贝
            mode_ = GSGlRingMode::SubDataOrphan;
            gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
            gl.BufferSubData(gs_gl_const::kArrayBuffer,
                             static_cast<GSGlIntptr>(ringOffset),
                             static_cast<GSGlSizeiptr>(byteSize),
                             vertices);
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
        }
        else
        {
            std::memcpy(mapped, vertices, byteSize);
            const GSGlBoolean unmapOk = gl.UnmapBuffer(gs_gl_const::kArrayBuffer);
            gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
            if (unmapOk == 0u)
            {
                device_->MarkDeviceLost("glUnmapBuffer returned GL_FALSE on ring VBO");
                return GSGlRingAllocStatus::DeviceLost;
            }
        }
    }
    else
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        gl.BufferSubData(gs_gl_const::kArrayBuffer,
                         static_cast<GSGlIntptr>(ringOffset),
                         static_cast<GSGlSizeiptr>(byteSize),
                         vertices);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
    }

    segmentCursor_ = alignedCursor + byteSize;
    ++stats_.totalAllocations;
    stats_.totalBytesUploaded += byteSize;

    outSlice.vbo = ringVbo_;
    outSlice.byteOffset = ringOffset;
    outSlice.byteSize = byteSize;
    outSlice.cpuPtr = (persistentBasePtr_ != nullptr) ? (persistentBasePtr_ + ringOffset) : nullptr;
    outSlice.isSpill = false;
    return GSGlRingAllocStatus::Ok;
}

GSGlRingAllocStatus GSGlRingBuffer::UploadSpill(GSGlRingPurpose purpose,
                                                const void *data,
                                                uint32_t byteSize,
                                                GSGlRingSlice &outSlice)
{
    outSlice = GSGlRingSlice{};

    if (device_ == nullptr || !device_->IsReady())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSGlRingAllocStatus::InvalidRequest;
    }

    GSGlUint &targetVbo = (purpose == GSGlRingPurpose::Shuffle) ? shuffleSpillVbo_ : drawSpillVbo_;
    uint32_t &targetCap = (purpose == GSGlRingPurpose::Shuffle) ? shuffleSpillCapacity_ : drawSpillCapacity_;

    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kArrayBuffer, targetVbo);
    // 溢出通道按需扩容或整块 orphan，绝不回绕覆盖主环在途数据
    const uint32_t allocBytes = AlignUpPow2(std::max(byteSize, 65536u), 4096u);
    if (allocBytes > targetCap)
    {
        targetCap = allocBytes;
    }
    gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(targetCap), nullptr, gs_gl_const::kStreamDraw);
    gl.BufferSubData(gs_gl_const::kArrayBuffer, 0, static_cast<GSGlSizeiptr>(byteSize), data);
    gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);

    if (device_->CheckAndHandleContextLoss())
    {
        return GSGlRingAllocStatus::DeviceLost;
    }

    ++stats_.spillUploads;
    stats_.totalBytesUploaded += byteSize;

    outSlice.vbo = targetVbo;
    outSlice.byteOffset = 0u;
    outSlice.byteSize = byteSize;
    outSlice.cpuPtr = nullptr;
    outSlice.isSpill = true;
    return GSGlRingAllocStatus::Ok;
}

void GSGlRingBuffer::FenceCurrentSegment() noexcept
{
    if (device_ == nullptr || !device_->IsReady() || !device_->Caps().hasSync)
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    Segment &seg = segments_[activeSegment_];
    if (seg.fence != nullptr)
    {
        gl.DeleteSync(seg.fence);
        seg.fence = nullptr;
    }
    seg.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
}

void GSGlRingBuffer::BindForVertexDraw(GSGlUint vbo, uint32_t baseByteOffset) noexcept
{
    if (device_ == nullptr || !device_->IsReady() || vbo == 0u)
    {
        return;
    }
    const GSGlProcs &gl = device_->Procs();
    gl.BindVertexArray(vao_);
    // 参数级去重：仅当 VBO 与基址偏移均未变时跳过重复属性指针设置
    if (lastBoundVbo_ != vbo || lastBoundBaseOffset_ != baseByteOffset)
    {
        SetupVaoAttribLayout(vbo, baseByteOffset);
        lastBoundVbo_ = vbo;
        lastBoundBaseOffset_ = baseByteOffset;
    }
}

bool GSGlRingBuffer::AdvanceSegmentLocked() noexcept
{
    activeSegment_ = (activeSegment_ + 1u) % kNumSegments;
    segmentCursor_ = 0u;
    ++stats_.segmentWraps;

    Segment &nextSeg = segments_[activeSegment_];
    if (nextSeg.fence != nullptr)
    {
        if (!WaitSegmentFence(nextSeg))
        {
            return false;
        }
        const GSGlProcs &gl = device_->Procs();
        gl.DeleteSync(nextSeg.fence);
        nextSeg.fence = nullptr;
    }
    else if (mode_ == GSGlRingMode::SubDataOrphan && activeSegment_ == 0u)
    {
        // 无 sync 的最保守降级路径：回绕到段 0 时执行一次整块 orphan
        const GSGlProcs &gl = device_->Procs();
        gl.BindBuffer(gs_gl_const::kArrayBuffer, ringVbo_);
        gl.BufferData(gs_gl_const::kArrayBuffer, static_cast<GSGlSizeiptr>(totalBytes_),
                      nullptr, gs_gl_const::kStreamDraw);
        gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
    }

    return !device_->CheckAndHandleContextLoss();
}

bool GSGlRingBuffer::WaitSegmentFence(Segment &seg) noexcept
{
    if (seg.fence == nullptr || device_ == nullptr || !device_->IsReady())
    {
        return true;
    }
    const GSGlProcs &gl = device_->Procs();
    GSGlEnum res = gl.ClientWaitSync(seg.fence, 0u, 0ull);
    if (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied)
    {
        return true;
    }
    ++stats_.fenceWaits;
    res = gl.ClientWaitSync(seg.fence, gs_gl_const::kSyncFlushCommandsBit, kRingFenceTimeoutNs);
    if (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied)
    {
        return true;
    }
    device_->MarkDeviceLost("ring segment fence wait failed or timed out");
    return false;
}

void GSGlRingBuffer::SetupVaoAttribLayout(GSGlUint vbo, uint32_t baseByteOffset) noexcept
{
    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);

    constexpr GSGlSizei kStride = static_cast<GSGlSizei>(sizeof(GSGlVertex));
    gl.VertexAttribPointer(0u, 4, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, x))));
    gl.VertexAttribPointer(1u, 2, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, s))));
    gl.VertexAttribIPointer(2u, 2, kGlUnsignedInt, kStride,
                            reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, rgba))));
    gl.VertexAttribPointer(3u, 2, gs_gl_const::kFloat, 0u, kStride,
                           reinterpret_cast<const void *>(static_cast<std::uintptr_t>(baseByteOffset + offsetof(GSGlVertex, uvScaleX))));
}
```

=== FILE: src/lib/gs/gl/gs_gl_state.h ===
```cpp
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/gl/gs_gl_backend.h"
#include "runtime/gs/gl/gs_gl_config.h"

#include <array>
#include <cstdint>
#include <vector>

// -----------------------------------------------------------------------------
// PS2 GS 寄存器位域解码（严格对应 gs_types.h GSContext 字段）
// -----------------------------------------------------------------------------
struct GSGlDecodedTest
{
    bool ate = false;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    bool date = false;
    bool datm = false;
    bool zte = false;
    uint8_t ztst = 0u;
};

struct GSGlDecodedAlpha
{
    uint8_t a = 0u;   // csel / A: 0=Cs, 1=Cd, 2=0
    uint8_t b = 0u;   // B: 0=Cs, 1=Cd, 2=0
    uint8_t c = 0u;   // asel / C: 0=As, 1=Ad, 2=FIX
    uint8_t d = 0u;   // D: 0=Cs, 1=Cd, 2=0
    uint8_t fix = 0u; // 8-bit 固定 Alpha（0x80 == 1.0）
};

struct GSGlDecodedClamp
{
    uint8_t wms = 0u;
    uint8_t wmt = 0u;
    uint16_t minu = 0u;
    uint16_t maxu = 0u;
    uint16_t minv = 0u;
    uint16_t maxv = 0u;
};

enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // (Cs - 0)  * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // (Cs - 0)  * FIX + Cd
    ReverseSubSrcAlpha = 5,  // (0  - Cs) * As + Cd
    Unsupported = 255,
};

struct GSGlBlendMapping
{
    GSGlAlphaKind kind = GSGlAlphaKind::Disabled;
    GSGlEnum eqRgb = 0x8006u;   // GL_FUNC_ADD
    GSGlEnum eqAlpha = 0x8006u; // GL_FUNC_ADD
    GSGlEnum srcRgb = 1u;       // GL_ONE
    GSGlEnum dstRgb = 0u;       // GL_ZERO
    GSGlEnum srcAlpha = 1u;     // GL_ONE
    GSGlEnum dstAlpha = 0u;     // GL_ZERO
    float constAlpha = 1.0f;
};

struct GSGlBbox
{
    uint32_t x0 = 0u;
    uint32_t y0 = 0u;
    uint32_t x1 = 0u;
    uint32_t y1 = 0u;

    bool Empty() const noexcept { return x1 <= x0 || y1 <= y0; }

    void Expand(const GSGlBbox &other) noexcept
    {
        if (other.Empty())
        {
            return;
        }
        if (Empty())
        {
            *this = other;
            return;
        }
        x0 = (other.x0 < x0) ? other.x0 : x0;
        y0 = (other.y0 < y0) ? other.y0 : y0;
        x1 = (other.x1 > x1) ? other.x1 : x1;
        y1 = (other.y1 > y1) ? other.y1 : y1;
    }
};

// -----------------------------------------------------------------------------
// 完整合批状态键（严格遵守第 E.2：同一次 Draw 只能有一套 OM/深度/混合/纹理状态）
// -----------------------------------------------------------------------------
struct GSGlBatchKey
{
    // 帧缓冲与裁剪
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

    // 深度配置
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha 测试与目的 Alpha 测试
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // 混合与颜色处理
    uint8_t abe = 0u;
    GSGlAlphaKind alphaKind = GSGlAlphaKind::Disabled;
    uint8_t csel = 0u; // ALPHA.A
    uint8_t bsel = 0u; // ALPHA.B
    uint8_t asel = 0u; // ALPHA.C
    uint8_t dsel = 0u; // ALPHA.D
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // 图元与纹理配置（含 CLUT 槽与失效序号，避免 CLUT 刷新后错误合批）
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
    uint8_t clutSlot = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSGlBatchKey &o) const noexcept;
    bool operator!=(const GSGlBatchKey &o) const noexcept { return !(*this == o); }
};

struct GSGlEvalResult
{
    bool accepted = false;
    GSGlRejectReason rejectReason = GSGlRejectReason::None;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    GSGlBbox clippedBbox{};
    GSGlPageSet targetPages{};
    std::array<GSGlVertex, 6u> expandedVerts{};
    uint32_t expandedVertCount = 0u;
    uint8_t colorMaskBits = 0x0Fu; // bit0=R, bit1=G, bit2=B, bit3=A
};

// 批次边界触发原因（明确排空与上传顺序）
enum class GSGlFlushBoundary : uint8_t
{
    StateChange = 0,
    VramHazard = 1,       // FBP/ZBP/CLUT/纹理/Transfer 冲突
    BatchFull = 2,
    SoftOverlapSplit = 3, // 仅 ImageStore 软路径冲突拆批；FboBlit 路径不因 bbox 重叠拆批
    ExplicitFlush = 4,
    PresentBoundary = 5,
    FallbackPreSync = 6,
};

struct GSGlBatchStats
{
    uint64_t batchesFlushed = 0u;
    uint64_t primsMerged = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t fallbackBatches = 0u;
    uint64_t culledPrims = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t softConflictSplits = 0u;
};

// 合批队列结构（gs_gl_backend.h 中前向声明的 struct GSGlBatchQueue 的完整定义）
struct GSGlBatchQueue
{
    bool active = false;
    GSGlBatchKey key{};
    GSGlBlendMapping blend{};
    uint8_t colorMaskBits = 0x0Fu;
    GSGlBbox batchBbox{};
    GSGlPageSet touchedPages{};
    uint32_t primCount = 0u;
    uint32_t maxVertices = 12288u;
    std::vector<GSGlVertex> vertices;
    GSGlBatchStats stats{};

    void ResetQueue() noexcept
    {
        active = false;
        batchBbox = GSGlBbox{};
        touchedPages.Clear();
        primCount = 0u;
        vertices.clear();
    }

    bool CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept;
    void Append(const GSGlEvalResult &eval);
};

// -----------------------------------------------------------------------------
// 参数级状态去重器（严格遵守第 E.8：只对具体 GL 调用参数去重，不做整条管线跳过 setter）
// -----------------------------------------------------------------------------
class GSGlStateTracker
{
public:
    void InvalidateAll() noexcept;

    void UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept;
    void BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept;
    void BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept;
    void SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetScissor(const GSGlProcs &gl, bool enable, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept;
    void SetCullDisabled(const GSGlProcs &gl) noexcept;
    void SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept;
    void SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    bool programValid_ = false;
    GSGlUint program_ = 0u;

    bool vaoValid_ = false;
    GSGlUint vao_ = 0u;

    bool arrayBufValid_ = false;
    GSGlUint arrayBuf_ = 0u;

    bool viewportValid_ = false;
    GSGlInt vpX_ = 0;
    GSGlInt vpY_ = 0;
    GSGlSizei vpW_ = 0;
    GSGlSizei vpH_ = 0;

    bool scissorValid_ = false;
    bool scissorEnabled_ = false;
    GSGlInt scX_ = 0;
    GSGlInt scY_ = 0;
    GSGlSizei scW_ = 0;
    GSGlSizei scH_ = 0;

    bool cullDisabledKnown_ = false;

    bool colorMaskValid_ = false;
    uint8_t colorMaskBits_ = 0x0Fu;

    bool blendValid_ = false;
    bool blendEnabled_ = false;
    GSGlEnum eqRgb_ = 0u;
    GSGlEnum eqAlpha_ = 0u;
    GSGlEnum srcRgb_ = 0u;
    GSGlEnum dstRgb_ = 0u;
    GSGlEnum srcAlpha_ = 0u;
    GSGlEnum dstAlpha_ = 0u;
    float constAlpha_ = 1.0f;

    bool depthDisabledKnown_ = false;
};

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept;
GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept;
GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept;
GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha) noexcept;

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept;
```

=== FILE: src/lib/gs/gl/gs_gl_state.cpp ===
```cpp
#include "gs_gl_state.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr GSGlEnum kGlCullFace = 0x0B44u;
constexpr GSGlEnum kGlFuncAdd = 0x8006u;
constexpr GSGlEnum kGlFuncReverseSubtract = 0x800Bu;
constexpr GSGlEnum kGlZero = 0u;
constexpr GSGlEnum kGlOne = 1u;
constexpr GSGlEnum kGlSrcAlpha = 0x0302u;
constexpr GSGlEnum kGlOneMinusSrcAlpha = 0x0303u;
constexpr GSGlEnum kGlConstantAlpha = 0x8003u;
constexpr GSGlEnum kGlOneMinusConstantAlpha = 0x8004u;

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

bool MapFrameMaskToColorMask(uint32_t fbmsk, uint8_t psm, uint8_t &outMaskBits) noexcept
{
    if (fbmsk == 0u)
    {
        outMaskBits = (psm == GS_PSM_CT24) ? 0x07u : 0x0Fu;
        return true;
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24)
    {
        const uint32_t rMask = fbmsk & 0x000000FFu;
        const uint32_t gMask = (fbmsk >> 8u) & 0x000000FFu;
        const uint32_t bMask = (fbmsk >> 16u) & 0x000000FFu;
        const uint32_t aMask = (fbmsk >> 24u) & 0x000000FFu;

        // 仅允许按整通道全开(0x00)或全禁(0xFF)映射到 glColorMask；部分位掩码回退 CPU
        const bool rClean = (rMask == 0x00u || rMask == 0xFFu);
        const bool gClean = (gMask == 0x00u || gMask == 0xFFu);
        const bool bClean = (bMask == 0x00u || bMask == 0xFFu);
        const bool aClean = (psm == GS_PSM_CT24) || (aMask == 0x00u || aMask == 0xFFu);
        if (!rClean || !gClean || !bClean || !aClean)
        {
            return false;
        }
        outMaskBits = 0u;
        if (rMask == 0x00u)
        {
            outMaskBits |= 0x01u;
        }
        if (gMask == 0x00u)
        {
            outMaskBits |= 0x02u;
        }
        if (bMask == 0x00u)
        {
            outMaskBits |= 0x04u;
        }
        if (psm == GS_PSM_CT32 && aMask == 0x00u)
        {
            outMaskBits |= 0x08u;
        }
        return true;
    }
    return false;
}

GSGlVertex BuildVertex(const GSVertex &src, const GSDrawState &state, const GSVertex &flatColorSrc) noexcept
{
    GSGlVertex v{};
    v.x = src.x;
    v.y = src.y;
    v.z = static_cast<float>(src.z);
    v.q = state.prim.fst ? 1.0f : src.q;

    if (state.prim.fst)
    {
        // FST=1: 12.4 定点 UV 像素坐标
        v.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        v.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        v.s = src.s;
        v.t = src.t;
    }

    const GSVertex &c = state.prim.iip ? src : flatColorSrc;
    v.rgba = PackRgba8(c.r, c.g, c.b, c.a);
    v.fogAndFlags = static_cast<uint32_t>(src.fog);
    v.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, state.textureWidth));
    v.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, state.textureHeight));
    return v;
}
} // namespace

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept
{
    GSGlDecodedTest d{};
    d.ate = (test & 0x1ull) != 0ull;
    d.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    d.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    d.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    d.date = ((test >> 14u) & 0x1ull) != 0ull;
    d.datm = ((test >> 15u) & 0x1ull) != 0ull;
    d.zte = ((test >> 16u) & 0x1ull) != 0ull;
    d.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    return d;
}

GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept
{
    GSGlDecodedAlpha d{};
    d.a = static_cast<uint8_t>(alpha & 0x3ull);
    d.b = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    d.c = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    d.d = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    d.fix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    return d;
}

GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept
{
    GSGlDecodedClamp d{};
    d.wms = static_cast<uint8_t>(clamp & 0x3ull);
    d.wmt = static_cast<uint8_t>((clamp >> 2u) & 0x3ull);
    d.minu = static_cast<uint16_t>((clamp >> 4u) & 0x3FFull);
    d.maxu = static_cast<uint16_t>((clamp >> 14u) & 0x3FFull);
    d.minv = static_cast<uint16_t>((clamp >> 24u) & 0x3FFull);
    d.maxv = static_cast<uint16_t>((clamp >> 34u) & 0x3FFull);
    return d;
}

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // PS2 混合公式：Cout = ((A - B) * C) >> 7 + D，其中 0=Cs, 1=Cd, 2=0；C 中 0=As, 1=Ad, 2=FIX
    // 仅放行可与 GL 硬件混合精确等价的组合，其余全部标记 Unsupported 保序回退 CPU
    const float fixNorm = std::clamp(static_cast<float>(alpha.fix) / 128.0f, 0.0f, 1.0f);

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        // (Cs - Cd) * As + Cd
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOneMinusSrcAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cs * As + Cd
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        // (Cs - Cd) * FIX + Cd
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        // Cs * FIX + Cd
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cd - Cs * As
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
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
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

bool GSGlBatchQueue::CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept
{
    if (!active)
    {
        return true;
    }
    if (key != eval.key)
    {
        return false;
    }
    if (vertices.size() + eval.expandedVertCount > maxVertices)
    {
        return false;
    }
    // 第 E.3：FboBlit 硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批；
    // 仅 ImageStore 软路径保留页冲突拆批。
    if (writeMode == GSGlWriteMode::ImageStore && touchedPages.Intersects(eval.targetPages))
    {
        return false;
    }
    return true;
}

void GSGlBatchQueue::Append(const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    for (uint32_t i = 0u; i < eval.expandedVertCount; ++i)
    {
        vertices.push_back(eval.expandedVerts[i]);
    }
    ++primCount;
}

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;

    // 1) 图元类型与顶点数校验
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE ||
                        st.prim.type == GS_PRIM_TRISTRIP ||
                        st.prim.type == GS_PRIM_TRIFAN);
    if (!isSprite && !isTri)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if ((isSprite && batch.vertexCount < 2u) || (isTri && batch.vertexCount < 3u))
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查（未证明安全一律保序回退 CPU）
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    // ATE 仅放行 afail==0（KEEP，等价片元 discard）；FB_ONLY/ZB_ONLY/RGB_ONLY 保序回退
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
    // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
    if (!config.enableDepthTest)
    {
        // 仅允许 ZTEST=ALWAYS(1) 且不依赖真实深度写入的状态通过（具体 zmask 极性待核实，保守要求 zmask==true 对齐现仓库 dx11_eval）
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
    else if (test.zte && test.ztst > 3u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        // 一期放行 REPEAT(0) / CLAMP(1)，REGION_CLAMP(2) / REGION_REPEAT(3) 保序回退
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = isSprite ? 2u : 3u;
    float minX = batch.vertices[0].x;
    float maxX = batch.vertices[0].x;
    float minY = batch.vertices[0].y;
    float maxY = batch.vertices[0].y;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x);
        maxX = std::max(maxX, batch.vertices[i].x);
        minY = std::min(minY, batch.vertices[i].y);
        maxY = std::max(maxY, batch.vertices[i].y);
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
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
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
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
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 展开为三角形顶点（Sprite 2 顶点 -> 2 三角形 6 顶点；三角形 -> 3 顶点）
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[0] = tl;
        res.expandedVerts[1] = tr;
        res.expandedVerts[2] = br;
        res.expandedVerts[3] = tl;
        res.expandedVerts[4] = br;
        res.expandedVerts[5] = bl;
        res.expandedVertCount = 6u;
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[0] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[1] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[2] = BuildVertex(batch.vertices[2], st, prov);
        res.expandedVertCount = 3u;
    }

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

// -----------------------------------------------------------------------------
// GSGlStateTracker（仅参数级去重）
// -----------------------------------------------------------------------------
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendValid_ = false;
    depthDisabledKnown_ = false;
}

void GSGlStateTracker::UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept
{
    if (!programValid_ || program_ != program)
    {
        gl.UseProgram(program);
        program_ = program;
        programValid_ = true;
    }
}

void GSGlStateTracker::BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept
{
    if (!vaoValid_ || vao_ != vao)
    {
        gl.BindVertexArray(vao);
        vao_ = vao;
        vaoValid_ = true;
    }
}

void GSGlStateTracker::BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept
{
    if (!arrayBufValid_ || arrayBuf_ != vbo)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);
        arrayBuf_ = vbo;
        arrayBufValid_ = true;
    }
}

void GSGlStateTracker::SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept
{
    if (!viewportValid_ || vpX_ != x || vpY_ != y || vpW_ != w || vpH_ != h)
    {
        gl.Viewport(x, y, w, h);
        vpX_ = x;
        vpY_ = y;
        vpW_ = w;
        vpH_ = h;
        viewportValid_ = true;
    }
}

void GSGlStateTracker::SetScissor(const GSGlProcs &gl,
                                  bool enable,
                                  GSGlInt x,
                                  GSGlInt y,
                                  GSGlSizei w,
                                  GSGlSizei h) noexcept
{
    if (!scissorValid_ || scissorEnabled_ != enable)
    {
        if (enable)
        {
            gl.Enable(gs_gl_const::kScissorTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kScissorTest);
        }
        scissorEnabled_ = enable;
    }
    if (enable && (!scissorValid_ || scX_ != x || scY_ != y || scW_ != w || scH_ != h))
    {
        gl.Scissor(x, y, w, h);
        scX_ = x;
        scY_ = y;
        scW_ = w;
        scH_ = h;
    }
    scissorValid_ = true;
}

void GSGlStateTracker::SetCullDisabled(const GSGlProcs &gl) noexcept
{
    if (!cullDisabledKnown_)
    {
        gl.Disable(kGlCullFace);
        cullDisabledKnown_ = true;
    }
}

void GSGlStateTracker::SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept
{
    if (!colorMaskValid_ || colorMaskBits_ != maskBits)
    {
        gl.ColorMask((maskBits & 0x01u) ? 1u : 0u,
                     (maskBits & 0x02u) ? 1u : 0u,
                     (maskBits & 0x04u) ? 1u : 0u,
                     (maskBits & 0x08u) ? 1u : 0u);
        colorMaskBits_ = maskBits;
        colorMaskValid_ = true;
    }
}

void GSGlStateTracker::SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept
{
    const bool wantEnable = (blend.kind != GSGlAlphaKind::Disabled && blend.kind != GSGlAlphaKind::Unsupported);
    if (!blendValid_ || blendEnabled_ != wantEnable)
    {
        if (wantEnable)
        {
            gl.Enable(gs_gl_const::kBlend);
        }
        else
        {
            gl.Disable(gs_gl_const::kBlend);
        }
        blendEnabled_ = wantEnable;
    }

    if (wantEnable)
    {
        if (!blendValid_ || eqRgb_ != blend.eqRgb || eqAlpha_ != blend.eqAlpha)
        {
            gl.BlendEquationSeparate(blend.eqRgb, blend.eqAlpha);
            eqRgb_ = blend.eqRgb;
            eqAlpha_ = blend.eqAlpha;
        }
        if (!blendValid_ || srcRgb_ != blend.srcRgb || dstRgb_ != blend.dstRgb ||
            srcAlpha_ != blend.srcAlpha || dstAlpha_ != blend.dstAlpha)
        {
            gl.BlendFuncSeparate(blend.srcRgb, blend.dstRgb, blend.srcAlpha, blend.dstAlpha);
            srcRgb_ = blend.srcRgb;
            dstRgb_ = blend.dstRgb;
            srcAlpha_ = blend.srcAlpha;
            dstAlpha_ = blend.dstAlpha;
        }
        if (!blendValid_ || constAlpha_ != blend.constAlpha)
        {
            gl.BlendColor(0.0f, 0.0f, 0.0f, blend.constAlpha);
            constAlpha_ = blend.constAlpha;
        }
    }
    blendValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    if (!depthDisabledKnown_)
    {
        gl.Disable(gs_gl_const::kDepthTest);
        gl.DepthMask(0u);
        depthDisabledKnown_ = true;
    }
}
```

### 未验证 / 风险（待实测）

1. **`GSVertex::x/y` 与 `GSXYOffsetReg::ofx/ofy` 的坐标系口径（资料中未见，需自行验证）**：
   - `EvaluateGlBatch()` 目前直接使用 `batch.vertices[i].x/y` 作为已减去 `xyoffset` 的屏幕像素坐标；落盘前需对照 `ps2xRuntime/src/lib/gs/gs_frontend.cpp` 确认前端构造 `GSPrimitiveBatch` 时是否已完成 `ofx/ofy` 扣除，若未扣除则需在 `BuildVertex` 与 bbox 计算前统一减去 `ofx / 16.0f`、`ofy / 16.0f`。
2. **`GSZbufReg::zmask` 位极性（遵守 E.14，待核实）**：
   - `EvaluateGlBatch()` 在 `config.enableDepthTest == false`（默认 OFF）下暂按当前仓库 `gs_dx11_eval.cpp` 口径（`!ctx.zbuf.zmask || (test.zte && test.ztst != 1u)` → reject）保守回退；开启硬件深度前必须对照仓库 `GSCpuBackend` 实测确认 `zmask` 极性。
3. **HD4400（GL 4.3，驱动 20.19.15.4531）上的环形 VBO 路径实测**：
   - HD4400 实测为 GL 4.3，默认走 `MapUnsyncFenced`（4 段 `GLsync` + `GL_MAP_UNSYNCHRONIZED_BIT`）；`PersistentCoherent`（GL 4.4 / `GL_ARB_buffer_storage`）默认 OFF。在低带宽 DDR3-1333 UMA + 2C4T 下，`MapUnsyncFenced` 与 `SubDataOrphan` 的 `guest_flip_hz` p95/p99 表现需在真机实测对比，确认无隐式驱动同步。
4. **PS2 Alpha 混合 2× 倍率（`0x80 == 1.0`）**：
   - PS2 硬件中 `As = 0x80` 对应 1.0，而 GL `GL_SRC_ALPHA` 以 `0xFF == 1.0` 归一化；下一轮着色器（`gs_gl_shaders`）需在片元输出 Alpha 时按 `min(a * 2.0, 1.0)`（或等效缩放）对齐 `SrcAlpha` 混合倍率，并对照 `GSCpuBackend` 校验半透明画面一致性。
WebChannel 会话已建立并关闭 (SID=sa7y71...gzMA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_c38fba7e2ef322ee responseId=rc_a0c9ee9bbdbc0545
生成遥测: 出 15.3K tok · 解码 150.9 t/s (峰值 363) · 端到端 111.3 t/s · 首字 30.4s · 总 137.1s

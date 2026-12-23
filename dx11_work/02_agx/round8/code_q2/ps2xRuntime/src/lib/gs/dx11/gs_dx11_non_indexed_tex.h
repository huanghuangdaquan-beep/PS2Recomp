// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_non_indexed_tex.h
// R6-D2：非索引颜色纹理（CT32/CT24/CT16/CT16S）解码槽位管理。
// 参照 GSDx11ClutState 索引纹理缓存范式：
// 1) 由 hostVram 经 GSMem::ReadCT32/CT24/CT16/CT16S 解 swizzle 为行优先 R8G8B8A8_UNORM；
// 2) 固定上限 16 槽 + 32 MiB 软内存上限，LRU 淘汰；复用的大槽通过 UpdateSubresource 子矩形上传；
// 3) 资源/格式失败仅粘性关闭本模块（回退基线/CPU），不触发整卡 OnDeviceLost。
#pragma once

#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

class GSDx11Device;

struct GSDx11NonIndexedTexStats
{
    uint64_t hits = 0ull;
    uint64_t misses = 0ull;
    uint64_t uploads = 0ull;
    uint64_t evictions = 0ull;
    uint64_t pageInvalidations = 0ull;
    uint64_t fullInvalidations = 0ull;
    uint64_t allocBytes = 0ull;
};

class GSDx11NonIndexedTex
{
public:
    static constexpr uint32_t kCacheCapacity = 16u;
    // 软内存上限 32 MiB（单张 PS2 最大 1024x1024 RGBA8 = 4 MiB；适配 12GB DDR3 UMA）
    static constexpr uint64_t kMaxCacheBytes = 32ull * 1024ull * 1024ull;
    static constexpr uint32_t kMaxTexDim = 1024u;

    GSDx11NonIndexedTex() noexcept = default;
    ~GSDx11NonIndexedTex() { Shutdown(); }

    GSDx11NonIndexedTex(const GSDx11NonIndexedTex &) = delete;
    GSDx11NonIndexedTex &operator=(const GSDx11NonIndexedTex &) = delete;

    // 探测 R8G8B8A8_UNORM 的 TEXTURE2D + SHADER_LOAD + SHADER_SAMPLE 能力。
    // 失败仅置 stickyFallback_=true，不触发整卡设备丢失。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }
    const GSDx11NonIndexedTexStats &Stats() const noexcept { return stats_; }

    static bool IsSupportedPsm(uint8_t psm) noexcept;
    // 计算给定非索引纹理覆盖的 VRAM 物理页集合（tbp0 已是 256B 块单位）
    static GSDx11PageSet ComputeCoveredPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept;

    // Host->Local / WriteVram / ClearFramebuffer / TextureFlush 时全量失效（保留底层纹理以便复用）
    void InvalidateAll() noexcept;
    // GPU 写回颜色/深度脏页后，按页集精准失效存在地址别名的纹理槽位
    void InvalidatePages(const GSDx11PageSet &writtenPages) noexcept;

    // 获取或解码上传 (tbp0, tbw, psm, w, h, vramWriteEpoch) 对应的 R8G8B8A8_UNORM SRV（绑至 t1）。
    // 返回 nullptr 表示参数不受支持或创建失败（调用方应回退基线/CPU）。
    ID3D11ShaderResourceView *EnsureTexSrv(const GSTex0Reg &tex0,
                                           uint16_t width,
                                           uint16_t height,
                                           uint32_t vramWriteEpoch) noexcept;

private:
    struct TexKey
    {
        uint32_t tbp0 = 0u;
        uint8_t tbw = 0u;
        uint8_t psm = 0u;
        uint16_t width = 0u;
        uint16_t height = 0u;
        uint32_t uploadedEpoch = 0u;

        bool operator==(const TexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && uploadedEpoch == o.uploadedEpoch;
        }
    };

    struct TexEntry
    {
        bool valid = false;
        TexKey key{};
        uint64_t lastUseSeq = 0ull;
        uint16_t allocW = 0u;
        uint16_t allocH = 0u;
        GSDx11PageSet coveredPages{};
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    void ReleaseEntryResources(TexEntry &entry) noexcept;
    void EnforceMemoryBudget(uint64_t incomingBytes, size_t protectedIdx) noexcept;
    void DecodeToScratchRgba8(const GSTex0Reg &tex0, uint32_t texW, uint32_t texH) noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    char lastError_[160]{};

    std::array<TexEntry, kCacheCapacity> cache_{};
    // 复用解码行优先缓冲，避免每次上传在热路径反复堆分配
    std::vector<uint32_t> scratchRgba8_;
    uint64_t useSeq_ = 0ull;
    uint64_t totalAllocBytes_ = 0ull;
    GSDx11NonIndexedTexStats stats_{};
};
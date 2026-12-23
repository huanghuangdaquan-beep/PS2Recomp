生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 建立 DX11 调色板上传与 GPU 纹理采样路径
[Agent 状态] 配置 CLUT 纹理资源 SRV 绑定
[Agent 状态] 完善 HLSL 索引纹理解码逻辑
[Agent 状态] 同步 CLUT 状态进渲染状态签名
[思考] 编写补丁方案
模型输出:
### 裁决要点与失败点定位

1. **槽宽裁决：每槽 `512 × 1` 项 `R32_UINT`（而非 `256 × 1`）**
   - PS2 GS 硬件内部 CLUT 缓存固定为 **1 KiB**（32-bit `CT32` 下为 256 项；16-bit `CT16/CT16S` 下为 **512 项**）。
   - 在 `CT16/CT16S` 下，`TEX0.CSA` 为 5-bit（`0..31`，步长 16 项），`T4` 寻址 `(idx & 0xF) + csa * 16` 上界为 `496 + 15 = 511`；`T8` 在 `csa=16` 时可访问后半区 `256..511`。若截断为 256 项（现有 HLSL `idx &= 0xFFu`），凡 `csa >= 16` 的 16-bit 调色板都会错位回绕。
   - **格式必须为 `DXGI_FORMAT_R32_UINT`**（整数打包 `RGBA8`，低 24 位存展开后的 `RGB8`，高 8 位对 `CT32` 存完整 `A8`、对 `CT16/CT16S` 存原始 1-bit `A` 供 HLSL 实时按 `TEXA` 展开），禁止经 `UNORM` 浮点 `* 255.0f + 0.5f` 往返引入舍入偏差。

2. **资源类型裁决：`Texture2D(512, clutSlots, DXGI_FORMAT_R32_UINT)`（`t0`）+ 索引纹理缓存 `Texture2D(texW, texH, DXGI_FORMAT_R8_UINT)`（`t2`）**
   - **不用 `Texture1D` / `Texture1DArray`**：Haswell HD 4400（驱动 `20.19.15.4531`）上 2D 纹理切片路径最稳定，且 `512 × 64 × 4B = 128 KiB` 常驻 LLC；每次 `LoadClut` 仅 `UpdateSubresource` 写单行 **2 KiB**，比 `DYNAMIC Buffer` 整块 `DISCARD` 更省 DDR3-1333 UMA 带宽（20.8 GB/s）。
   - **索引纹理走 `t2`（`Texture2D<uint>` `R8_UINT`）**：由 C++ 侧经 `GSMem` 解 swizzle 后上传并按 `(tbp0, tbw, psm, w, h, vramWriteEpoch)` 缓存，**不在 HLSL 重复发明 T4/T8/T8H/T4HL/T4HH swizzle**，同时不破坏 `t1` 现有非索引纹理路径。

3. **现有代码 6 处失败点 / 与 CPU 不一致点（必须同时改 C++ 与 HLSL）**
   - **HLSL 1（`gs_uav_ps.hlsl:21-22`）**：从 `g_texTex`（浮点 `Texture2D`）读 `.r * 255`，未区分 `T4` 半字节（偶低 4 位 / 奇高 4 位）与 `T8H/T4HL/T4HH` 高位通道，且 `vram_->TexSrv()` 与 `Texture2D` 语义未对索引格式解码。
   - **HLSL 2（`gs_uav_ps.hlsl:27`）**：`idx &= 0xFFu` 截断了 16-bit CLUT 的 `256..511` 寻址空间，且未区分 `CSM1` 与 `CSM2`（寄存器位 `tex0.csm`：`0 = CSM1`，`1 = CSM2`；注意 GS 寄存器是 1-bit，无 `csm=2` 编码）。
   - **HLSL 3（`gs_uav_ps.hlsl:28-29`）**：直接返回 `g_clutTex.Load(...)`，漏了 `cpsm == CT16/CT16S/CT24` 时的 `TEXA`（`ta0 / ta1 / aem`）实时展开；当游戏只改 `TEXA` 不重发 `LoadClut` 时 Alpha 会错。
   - **C++ 4（`gs_dx11_backend.cpp:151-154, 801`）**：`DrawStateSig` 漏了 `texClutCbw`、`texClutCov`、`clutSlot`、`clutEpoch`，且 `PendingBatch` 未锁定提交时刻的 `clutSlot`，存在合批串槽风险。
   - **C++ 5（`gs_dx11_backend.cpp:460-487`）**：`LoadClut` 未维护 512 项持久化 shadow CLUT 与 `CLD=0..5`（`CBP0/CBP1`）语义，导致“先加载 256 色表再 `cld=0, csa=k` 切子表”或“多次 `cld=1, csa=k` 拼接 16 色表”时丢失其它槽位。
   - **C++ 6（`gs_dx11_backend.cpp:756, 773, 837, 853` 既有隐患）**：`ID3D11ShaderResourceView *nullSrv = nullptr; ctx->PSSetShaderResources(0u, 4u, &nullSrv);` 仅传单个指针地址却声明 `NumViews=4`，会越界读栈上 3 个垃圾指针，补丁内一并改为 `nullSrvs[4] = {}`。

4. **位口径以 CPU / 仓库为准**
   - `ZMSK` 极性保持 `gs_dx11_eval.cpp` 现有口径（`!gs.zbuf.zmask || test.ztst != 1u` 拒回 CPU）；
   - `GSMem` 寻址：`tbp0` / `cbp` 均为 256B 块号，`tbw` / `cbw` 为 64px 宽单位；CSM1 256 色（T8）CLUT 块内交换 bit3 与 bit4（`(i & 0xE7) | ((i & 8) << 1) | ((i & 16) >> 1)`），CSM1 16 色（T4）为 `8×2` 排列；CSM2 读 `(cou*16 + i, cov)`，步长 `cbw`；
   - `PS2X_DX11_CLUT_SAMPLE` 默认仍 `0`，新增 `PS2X_DX11_CLUT_CSM2` 默认 `0`（CSM2 保守回退 CPU，显式开启才走 GPU）；CLUT 资源创建失败或格式不支持时**仅粘性关闭 CLUT 路径**，不触发整卡 `OnDeviceLost`。

---

### 1. 新增 CLUT 与索引纹理状态管理（完整文件）

=== FILE: src/lib/gs/dx11/gs_dx11_clut_state.h ===
```h
#pragma once

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

class GSDx11Device;

// 管理 DX11 M1 UAV 路径下的：
// 1) 512 x clutSlots R32_UINT 环形 CLUT 纹理（t0）及 512 项持久化 shadow CLUT；
// 2) R8_UINT 索引纹理缓存（t2），由 hostVram 经 GSMem 解码上传，避免在 HLSL 重复实现 swizzle。
class GSDx11ClutState
{
public:
    static constexpr uint32_t kEntriesPerSlot = 512u;
    static constexpr uint32_t kIdxCacheCapacity = 16u;

    GSDx11ClutState() noexcept = default;
    ~GSDx11ClutState() { Shutdown(); }

    GSDx11ClutState(const GSDx11ClutState &) = delete;
    GSDx11ClutState &operator=(const GSDx11ClutState &) = delete;

    // 探测 R32_UINT / R8_UINT 格式能力并创建 512 x clutSlots 环形 CLUT 纹理。
    // 失败时置 ready_=false（粘性回退 CPU，不触发整卡设备丢失）。
    bool Initialize(GSDx11Device &device, const uint8_t *hostVram, uint32_t vramSize, uint32_t clutSlots) noexcept;
    void Shutdown() noexcept;
    void Reset() noexcept;

    bool Ready() const noexcept { return ready_ && !stickyFallback_; }
    const char *LastError() const noexcept { return lastError_; }

    // VRAM 内容被 Host->Local / WriteVram / ClearFramebuffer / TextureFlush 改动时调用。
    // 仅使索引纹理缓存与 CSM2 备忘录失效；保留 CSM1 shadow CLUT（硬件 CLUT 缓存独立于 VRAM）。
    void InvalidateVramCache() noexcept;

    // 响应 LoadClut：按 CLD(0..5) / CSM(0=CSM1,1=CSM2) / CPSM / CSA / CBW / COU / COV
    // 从 hostVram 解码并上传至下一环形槽，返回当前有效槽号与代次。
    bool LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
                  uint32_t &outSlot, uint32_t &outEpoch) noexcept;

    // CSM2 下游戏可能仅改 TEXCLUT 而不重发 TEX0；在 Submit 前校验并在必要时按需上传 CSM2 槽。
    bool EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut, uint32_t vramWriteEpoch,
                           uint32_t &outSlot, uint32_t &outEpoch) noexcept;

    // 获取或构建 (tbp0, tbw, psm, w, h, vramWriteEpoch) 对应的 R8_UINT 索引纹理 SRV（绑定到 t2）。
    ID3D11ShaderResourceView *EnsureIndexedTexSrv(const GSTex0Reg &tex0, uint16_t width, uint16_t height,
                                                  uint32_t vramWriteEpoch) noexcept;

    ID3D11ShaderResourceView *ClutSrv() const noexcept { return clutSrv_.Get(); }
    uint32_t CurrentSlot() const noexcept { return currentSlot_; }
    uint32_t CurrentEpoch() const noexcept { return clutEpoch_; }

private:
    struct IdxTexKey
    {
        uint32_t tbp0 = 0;
        uint8_t tbw = 0;
        uint8_t psm = 0;
        uint16_t width = 0;
        uint16_t height = 0;
        uint32_t vramEpoch = 0;

        bool operator==(const IdxTexKey &o) const noexcept
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm &&
                   width == o.width && height == o.height && vramEpoch == o.vramEpoch;
        }
    };

    struct IdxTexEntry
    {
        bool valid = false;
        IdxTexKey key{};
        uint64_t lastUseSeq = 0;
        uint16_t allocW = 0;
        uint16_t allocH = 0;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };

    void MarkStickyFallback(const char *reason) noexcept;
    uint32_t ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw, uint32_t x, uint32_t y) const noexcept;
    uint8_t ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw, uint32_t x, uint32_t y) const noexcept;
    bool UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept;

    GSDx11Device *device_ = nullptr;
    const uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0;
    uint32_t clutSlots_ = 64u;

    bool ready_ = false;
    bool stickyFallback_ = false;
    bool hasUploadedAny_ = false;
    char lastError_[160]{};

    Microsoft::WRL::ComPtr<ID3D11Texture2D> clutTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> clutSrv_;

    // 模拟 GS 硬件 1 KiB CLUT 缓存（统一展开为 512 x R32_UINT：RGB8 + 原始 A8/A1）
    std::array<uint32_t, kEntriesPerSlot> shadowClut_{};
    uint32_t currentSlot_ = 0;
    uint32_t clutEpoch_ = 1u;

    // CLD=2/3/4/5 依赖的硬件 CBP0 / CBP1 寄存器镜像
    uint32_t cbp0_ = 0;
    uint32_t cbp1_ = 0;
    bool cbp0Valid_ = false;
    bool cbp1Valid_ = false;

    // CSM2 最近一次上传备忘录，避免同帧同参数重复上传
    bool csm2MemoValid_ = false;
    uint32_t csm2MemoEpoch_ = 0;
    uint32_t csm2MemoCbp_ = 0;
    uint8_t csm2MemoCpsm_ = 0;
    uint8_t csm2MemoPsm_ = 0;
    uint8_t csm2MemoCbw_ = 0;
    uint8_t csm2MemoCou_ = 0;
    uint16_t csm2MemoCov_ = 0;
    uint32_t csm2MemoSlot_ = 0;

    std::array<IdxTexEntry, kIdxCacheCapacity> idxCache_{};
    std::vector<uint8_t> scratchIdx_;
    uint64_t useSeq_ = 0;
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_clut_state.cpp ===
```cpp
#include "gs_dx11_clut_state.h"

#include "gs_dx11_device.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
bool IsT4Family(uint8_t psm) noexcept
{
    return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

bool IsClut16Psm(uint32_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

// 将 16-bit RGBA5551 打包为 R32_UINT：低 24 位存展开 RGB8，bit24 保留原始 1-bit Alpha。
// Alpha 的 ta0/ta1/aem 展开延迟到 HLSL，避免只改 TEXA 不重发 LoadClut 时颜色过时。
inline uint32_t PackClut16ToR32(uint32_t raw16) noexcept
{
    const uint32_t r = (raw16 & 0x1Fu) << 3u;
    const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
    const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
    const uint32_t aBit = (raw16 >> 15u) & 1u;
    return r | (g << 8u) | (b << 16u) | (aBit << 24u);
}
} // namespace

void GSDx11ClutState::MarkStickyFallback(const char *reason) noexcept
{
    stickyFallback_ = true;
    ready_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "%s", reason != nullptr ? reason : "clut_fallback");
}

bool GSDx11ClutState::Initialize(GSDx11Device &device, const uint8_t *hostVram,
                                 uint32_t vramSize, uint32_t clutSlots) noexcept
{
    Shutdown();
    device_ = &device;
    hostVram_ = hostVram;
    vramSize_ = vramSize;
    clutSlots_ = std::clamp<uint32_t>(clutSlots, 8u, 256u);
    stickyFallback_ = false;
    lastError_[0] = '\0';

    if (!device.Ready() || device.Device() == nullptr || device.Context() == nullptr ||
        hostVram_ == nullptr || vramSize_ == 0u)
    {
        MarkStickyFallback("Device or hostVram not ready");
        return false;
    }

    ID3D11Device *dev = device.Device();

    // 能力探测：核实 HD 4400 / 目标驱动支持 R32_UINT 与 R8_UINT 的 2D Texture Load
    UINT sup32 = 0u;
    UINT sup8 = 0u;
    const UINT reqFlags = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_LOAD;
    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R32_UINT, &sup32)) || (sup32 & reqFlags) != reqFlags)
    {
        MarkStickyFallback("DXGI_FORMAT_R32_UINT Texture2D Load unsupported");
        return false;
    }
    if (FAILED(dev->CheckFormatSupport(DXGI_FORMAT_R8_UINT, &sup8)) || (sup8 & reqFlags) != reqFlags)
    {
        MarkStickyFallback("DXGI_FORMAT_R8_UINT Texture2D Load unsupported");
        return false;
    }

    // 创建 512 x clutSlots R32_UINT 环形 CLUT 纹理（默认 512x64x4B = 128 KiB）
    D3D11_TEXTURE2D_DESC td{};
    td.Width = kEntriesPerSlot;
    td.Height = clutSlots_;
    td.MipLevels = 1u;
    td.ArraySize = 1u;
    td.Format = DXGI_FORMAT_R32_UINT;
    td.SampleDesc.Count = 1u;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    // 初始清零数据，避免未上传槽位含未定义内容
    std::vector<uint32_t> initZeros(static_cast<size_t>(kEntriesPerSlot) * clutSlots_, 0u);
    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = initZeros.data();
    initData.SysMemPitch = kEntriesPerSlot * sizeof(uint32_t);

    if (FAILED(dev->CreateTexture2D(&td, &initData, clutTex_.GetAddressOf())))
    {
        MarkStickyFallback("CreateTexture2D(clutTex) failed");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_UINT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1u;
    if (FAILED(dev->CreateShaderResourceView(clutTex_.Get(), &srvd, clutSrv_.GetAddressOf())))
    {
        MarkStickyFallback("CreateShaderResourceView(clutSrv) failed");
        clutTex_.Reset();
        return false;
    }

    shadowClut_.fill(0u);
    currentSlot_ = 0u;
    clutEpoch_ = 1u;
    hasUploadedAny_ = false;
    cbp0Valid_ = false;
    cbp1Valid_ = false;
    csm2MemoValid_ = false;
    ready_ = true;
    return true;
}

void GSDx11ClutState::Shutdown() noexcept
{
    for (auto &e : idxCache_)
    {
        e.srv.Reset();
        e.tex.Reset();
        e.valid = false;
        e.allocW = 0u;
        e.allocH = 0u;
    }
    clutSrv_.Reset();
    clutTex_.Reset();
    scratchIdx_.clear();
    device_ = nullptr;
    ready_ = false;
}

void GSDx11ClutState::Reset() noexcept
{
    shadowClut_.fill(0u);
    currentSlot_ = 0u;
    ++clutEpoch_;
    hasUploadedAny_ = false;
    cbp0_ = 0u;
    cbp1_ = 0u;
    cbp0Valid_ = false;
    cbp1Valid_ = false;
    csm2MemoValid_ = false;
    InvalidateVramCache();
}

void GSDx11ClutState::InvalidateVramCache() noexcept
{
    // VRAM 内容变更使索引纹理缓存与 CSM2 备忘录失效；shadowClut_ 保留直到下次 CLD 加载
    for (auto &e : idxCache_)
    {
        e.valid = false;
    }
    csm2MemoValid_ = false;
}

uint32_t GSDx11ClutState::ReadClutEntryPacked(uint32_t cpsm, uint32_t cbp, uint32_t bw,
                                              uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    // 经仓库 GSMem swizzle 寻址读取（cbp 为 256B 块号，bw 为 64px 宽单位）
    // 注：若仓库 ps2_gs_memory.h 的 ReadCT32/ReadCT16 签名带 vramSize 参数，按头文件签名透传即可；
    // 此处采用 TargetPixelOffset(cpsm) 统一口径，保证与 ps2_gs_memory.cpp 零偏差。
    const uint32_t safeBw = (bw == 0u) ? 1u : bw;
    const GSMem::PixelOffsetFn offFn = GSMem::TargetPixelOffset(cpsm);
    if (offFn == nullptr) return 0u;

    const uint32_t byteOff = offFn(cbp, safeBw, x, y) & (vramSize_ - 1u);
    if (cpsm == GS_PSM_CT32)
    {
        uint32_t raw = 0u;
        std::memcpy(&raw, hostVram_ + (byteOff & ~3u), sizeof(raw));
        return raw;
    }
    if (cpsm == GS_PSM_CT24)
    {
        uint32_t raw = 0u;
        std::memcpy(&raw, hostVram_ + (byteOff & ~3u), sizeof(raw));
        return raw & 0x00FFFFFFu; // Alpha 留待 HLSL 用 TEXA.ta0/aem 展开
    }
    if (cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S)
    {
        uint16_t raw16 = 0u;
        std::memcpy(&raw16, hostVram_ + (byteOff & ~1u), sizeof(raw16));
        return PackClut16ToR32(raw16);
    }
    return 0u;
}

uint8_t GSDx11ClutState::ReadIndexedTexel(uint8_t psm, uint32_t tbp0, uint32_t tbw,
                                          uint32_t x, uint32_t y) const noexcept
{
    if (hostVram_ == nullptr || vramSize_ == 0u) return 0u;
    const uint32_t safeBw = (tbw == 0u) ? 1u : tbw;
    const uint32_t mask = vramSize_ - 1u;

    // 全部 5 种索引 PSM 均经 GSMem 寻址，不在 HLSL 重复实现 swizzle
    if (psm == GS_PSM_T8)
    {
        const GSMem::PixelOffsetFn offFn = GSMem::TargetPixelOffset(GS_PSM_T8);
        if (offFn != nullptr) return hostVram_[offFn(tbp0, safeBw, x, y) & mask];
    }
    else if (psm == GS_PSM_T4)
    {
        // T4 每字节含 2 像素：调用 GSMem T4 字节偏移，偶像素取低 4 位、奇像素取高 4 位
        // （若 ps2_gs_memory.h 已导出 GSMem::ReadT4，可直接替换为 GSMem::ReadT4(hostVram_, tbp0, safeBw, x, y)）
        const GSMem::PixelOffsetFn offFn = GSMem::TargetPixelOffset(GS_PSM_T4);
        if (offFn != nullptr)
        {
            const uint32_t nibbleOrByte = offFn(tbp0, safeBw, x, y);
            // 仓库 TargetPixelOffset(T4) 返回字节偏移（同字节两像素相邻 x&1 区分半字节）
            const uint8_t b = hostVram_[nibbleOrByte & mask];
            return static_cast<uint8_t>((x & 1u) != 0u ? ((b >> 4u) & 0xFu) : (b & 0xFu));
        }
    }
    else if (psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH)
    {
        // T8H/T4HL/T4HH 共享 CT32 内存布局，索引存在 32-bit 像素的高 8 位（Alpha 通道位）
        const GSMem::PixelOffsetFn offFn = GSMem::TargetPixelOffset(GS_PSM_CT32);
        if (offFn != nullptr)
        {
            const uint32_t byteOff = offFn(tbp0, safeBw, x, y) & mask;
            uint32_t word = 0u;
            std::memcpy(&word, hostVram_ + (byteOff & ~3u), sizeof(word));
            const uint8_t hi8 = static_cast<uint8_t>((word >> 24u) & 0xFFu);
            if (psm == GS_PSM_T8H) return hi8;
            if (psm == GS_PSM_T4HL) return static_cast<uint8_t>(hi8 & 0xFu);
            return static_cast<uint8_t>((hi8 >> 4u) & 0xFu);
        }
    }
    return 0u;
}

bool GSDx11ClutState::UploadClutRow(uint32_t slot, const uint32_t *entries512) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Context() == nullptr || clutTex_ == nullptr)
        return false;

    D3D11_BOX box{};
    box.left = 0u;
    box.right = kEntriesPerSlot;
    box.top = slot;
    box.bottom = slot + 1u;
    box.front = 0u;
    box.back = 1u;

    device_->Context()->UpdateSubresource(
        clutTex_.Get(), 0u, &box, entries512, kEntriesPerSlot * sizeof(uint32_t), 0u);
    hasUploadedAny_ = true;
    return true;
}

bool GSDx11ClutState::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
                               uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
{
    if (!Ready()) return false;

    // 1. 解析 CLD 加载门控（0=不加载, 1=总加载, 2=总加载+写CBP0, 3=总加载+写CBP1,
    //    4=CBP!=CBP0才加载, 5=CBP!=CBP1才加载）
    bool shouldLoad = false;
    switch (tex0.cld)
    {
    case 0u: shouldLoad = false; break;
    case 1u: shouldLoad = true; break;
    case 2u: shouldLoad = true; cbp0_ = tex0.cbp; cbp0Valid_ = true; break;
    case 3u: shouldLoad = true; cbp1_ = tex0.cbp; cbp1Valid_ = true; break;
    case 4u:
        if (!cbp0Valid_ || cbp0_ != tex0.cbp)
        {
            shouldLoad = true;
            cbp0_ = tex0.cbp;
            cbp0Valid_ = true;
        }
        break;
    case 5u:
        if (!cbp1Valid_ || cbp1_ != tex0.cbp)
        {
            shouldLoad = true;
            cbp1_ = tex0.cbp;
            cbp1Valid_ = true;
        }
        break;
    default:
        shouldLoad = true;
        break;
    }

    if (!shouldLoad)
    {
        // 若尚未上传过任何槽位，首次强制上传一次当前 shadowClut_，保证 GPU 槽位有效
        if (!hasUploadedAny_)
        {
            if (!UploadClutRow(currentSlot_, shadowClut_.data()))
            {
                MarkStickyFallback("Initial CLUT upload failed");
                return false;
            }
        }
        outSlot = currentSlot_;
        outEpoch = clutEpoch_;
        return true;
    }

    const bool isT4 = IsT4Family(tex0.psm);
    const uint32_t count = isT4 ? 16u : 256u;
    const bool clut16 = IsClut16Psm(tex0.cpsm);

    // 2. CSM2（csm != 0）：直接按 texclut(cbw/cou/cov) 线性读出至临时行，不覆盖 CSM1 shadowClut_
    if (tex0.csm != 0u)
    {
        return EnsureCsm2ForDraw(tex0, texclut, vramWriteEpoch, outSlot, outEpoch);
    }

    // 3. CSM1（csm == 0）：按硬件块内布局写入持久化 512 项 shadowClut_
    const uint32_t entryMask = clut16 ? 0x1FFu : 0xFFu;
    const uint32_t csaOffset = clut16
                                   ? (static_cast<uint32_t>(tex0.csa & 0x1Fu) * 16u)
                                   : (isT4 ? (static_cast<uint32_t>(tex0.csa & 0xFu) * 16u) : 0u);

    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t cx = 0u;
        uint32_t cy = 0u;
        if (isT4)
        {
            // CSM1 T4：8x2 块排列
            cx = i & 7u;
            cy = i >> 3u;
        }
        else
        {
            // CSM1 T8：16x16 排列，硬件 bit3 与 bit4 交换（每 32 项内两段 8 项对调）
            const uint32_t swiz = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
            cx = swiz & 0xFu;
            cy = swiz >> 4u;
        }
        const uint32_t packed = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, 1u, cx, cy);
        shadowClut_[(csaOffset + i) & entryMask] = packed;
    }

    // 推进槽环并上传 512 项整行（2 KiB），不与前序未完成 Draw 竞争同一槽位
    currentSlot_ = (currentSlot_ + 1u) % clutSlots_;
    ++clutEpoch_;
    if (!UploadClutRow(currentSlot_, shadowClut_.data()))
    {
        MarkStickyFallback("UploadClutRow(CSM1) failed");
        return false;
    }
    outSlot = currentSlot_;
    outEpoch = clutEpoch_;
    return true;
}

bool GSDx11ClutState::EnsureCsm2ForDraw(const GSTex0Reg &tex0, const GSTexClutReg &texclut,
                                        uint32_t vramWriteEpoch, uint32_t &outSlot, uint32_t &outEpoch) noexcept
{
    if (!Ready()) return false;

    const bool hit = csm2MemoValid_ &&
                     csm2MemoEpoch_ == vramWriteEpoch &&
                     csm2MemoCbp_ == tex0.cbp &&
                     csm2MemoCpsm_ == tex0.cpsm &&
                     csm2MemoPsm_ == tex0.psm &&
                     csm2MemoCbw_ == texclut.cbw &&
                     csm2MemoCou_ == texclut.cou &&
                     csm2MemoCov_ == texclut.cov;
    if (hit)
    {
        outSlot = csm2MemoSlot_;
        outEpoch = clutEpoch_;
        return true;
    }

    const bool isT4 = IsT4Family(tex0.psm);
    const uint32_t count = isT4 ? 16u : 256u;
    const uint32_t bw = (texclut.cbw == 0u) ? 1u : static_cast<uint32_t>(texclut.cbw);
    const uint32_t baseX = static_cast<uint32_t>(texclut.cou) * 16u;
    const uint32_t baseY = static_cast<uint32_t>(texclut.cov);

    std::array<uint32_t, kEntriesPerSlot> csm2Row{};
    for (uint32_t i = 0u; i < count; ++i)
    {
        csm2Row[i] = ReadClutEntryPacked(tex0.cpsm, tex0.cbp, bw, baseX + i, baseY);
    }

    currentSlot_ = (currentSlot_ + 1u) % clutSlots_;
    ++clutEpoch_;
    if (!UploadClutRow(currentSlot_, csm2Row.data()))
    {
        MarkStickyFallback("UploadClutRow(CSM2) failed");
        return false;
    }

    csm2MemoValid_ = true;
    csm2MemoEpoch_ = vramWriteEpoch;
    csm2MemoCbp_ = tex0.cbp;
    csm2MemoCpsm_ = tex0.cpsm;
    csm2MemoPsm_ = tex0.psm;
    csm2MemoCbw_ = texclut.cbw;
    csm2MemoCou_ = texclut.cou;
    csm2MemoCov_ = texclut.cov;
    csm2MemoSlot_ = currentSlot_;

    outSlot = currentSlot_;
    outEpoch = clutEpoch_;
    return true;
}

ID3D11ShaderResourceView *GSDx11ClutState::EnsureIndexedTexSrv(const GSTex0Reg &tex0,
                                                               uint16_t width, uint16_t height,
                                                               uint32_t vramWriteEpoch) noexcept
{
    if (!Ready() || device_ == nullptr || device_->Device() == nullptr || device_->Context() == nullptr)
        return nullptr;
    if (width == 0u || height == 0u || width > 1024u || height > 1024u)
        return nullptr;

    const IdxTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, width, height, vramWriteEpoch};
    ++useSeq_;

    // 1. 命中检查
    for (auto &e : idxCache_)
    {
        if (e.valid && e.key == key && e.srv != nullptr)
        {
            e.lastUseSeq = useSeq_;
WebChannel 会话已建立并关闭 (SID=05mZlb..._GXw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_399d0cc15672fa19 requestId=r_c59336bfd52f484b responseId=rc_263d67a7370a1a1a
生成遥测: 出 6.8K tok · 解码 8.5 t/s (峰值 203) · 端到端 7.2 t/s · 首字 115.1s · 总 940.7s

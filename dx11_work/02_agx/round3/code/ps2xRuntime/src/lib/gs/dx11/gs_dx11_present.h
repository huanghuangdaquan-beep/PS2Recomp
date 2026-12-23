#pragma once

#if defined(_WIN32)

#include "gs_dx11_tex_state.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>
#include <vector>
#include <wrl/client.h>

namespace ps2x::gs::dx11
{

enum class GSDx11PullScope : uint8_t
{
    DisplayRectOnly = 0,
    SelectedPagesOnly = 1,
    FullVram4MiB = 2,
};

struct GSDx11DisplaySourceRect
{
    bool valid = false;
    uint32_t fbp = 0u;   // in 256-byte blocks (matching GSFrameReg::fbp)
    uint32_t fbw = 1u;   // in 64-pixel units
    uint8_t psm = GS_PSM_CT32;
    uint32_t dbx = 0u;
    uint32_t dby = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSDx11PageMask pages{};
};

struct GSDx11DisplayDecodeResult
{
    bool valid = false;
    bool usedPreferred = false;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSDx11PageMask combinedPages{};
};

// Decodes display rectangle(s) and exact 8KB page union from GSPresentationRequest.
// Uses preferredSource -> dispfb1/display1 & dispfb2/display2 -> contextFrames[2].
GSDx11DisplayDecodeResult DecodePresentationDisplayInfo(const GSPresentationRequest &request) noexcept;

// Computes exact 8KB page mask for a single framebuffer rectangle [x0, x0+w) x [y0, y0+h).
GSDx11PageMask ComputeFramebufferRectPages(uint32_t fbpBlocks,
                                           uint32_t fbwUnits,
                                           uint8_t psm,
                                           uint32_t x0,
                                           uint32_t y0,
                                           uint32_t width,
                                           uint32_t height) noexcept;

// Computes single-pixel 8KB page mask for ReadVram(psm, base, bw, x, y).
GSDx11PageMask ComputeSinglePixelVramPage(uint32_t psm,
                                          uint32_t baseBlocks,
                                          uint32_t bwUnits,
                                          uint32_t x,
                                          uint32_t y) noexcept;

// Double-buffered staging readback for Present display rect (VRAM buffer runs OR 2D RTV texture).
// Supports both synchronous fenced readback and 1-frame pipelined async harvest (R2-15 / E.6).
class GSDx11PresentReadback
{
public:
    static constexpr uint32_t kSlotCount = 2u;

    bool Initialize(ID3D11Device *device, uint32_t vramSizeBytes) noexcept;
    void Reset() noexcept;
    void Shutdown() noexcept;

    // Copies ONLY contiguous runs of (dirtyPages & displayPages) into staging slot,
    // inserts D3D11_QUERY_EVENT fence, and harvests either current slot (sync) or previous slot (async).
    // Writes harvested page ranges into hostVram and returns resolved pages in outResolvedPages.
    // Returns false only on D3D11 device-removed or staging map failure.
    bool PullDisplayRectPages(ID3D11Device *device,
                              ID3D11DeviceContext *ctx,
                              ID3D11Buffer *writableVramBuf,
                              uint8_t *hostVram,
                              uint32_t hostVramSize,
                              const GSDx11PageMask &dirtyPages,
                              const GSDx11PageMask &displayPages,
                              bool asyncHarvest,
                              GSDx11PageMask &outResolvedPages) noexcept;

    // Optional 2D RTV staging path (for future single-circuit direct RGBA8 Present without cpu_->Present).
    // Copies rtvTex [0..width, 0..height) to double-buffered 2D staging texture + fence.
    bool SubmitAndHarvestRtv2D(ID3D11Device *device,
                               ID3D11DeviceContext *ctx,
                               ID3D11Texture2D *rtvTex,
                               uint32_t width,
                               uint32_t height,
                               bool asyncHarvest,
                               std::vector<uint8_t> &outPixels) noexcept;

    // Drains any pending async buffer slot into hostVram (call on Reset/Sync/Finish).
    bool DrainPendingAsyncSlots(ID3D11Device *device,
                                ID3D11DeviceContext *ctx,
                                uint8_t *hostVram,
                                uint32_t hostVramSize,
                                GSDx11PageMask &outResolvedPages) noexcept;

private:
    struct ByteRange
    {
        uint32_t start = 0u;
        uint32_t end = 0u;
    };

    struct BufferSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> stagingBuf;
        Microsoft::WRL::ComPtr<ID3D11Query> fence;
        uint32_t capacityBytes = 0u;
        bool pending = false;
        GSDx11PageMask pendingPages{};
        std::vector<ByteRange> ranges;
        std::vector<uint32_t> stagingOffsets;
    };

    struct Tex2DSlot
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> stagingTex;
        Microsoft::WRL::ComPtr<ID3D11Query> fence;
        uint32_t width = 0u;
        uint32_t height = 0u;
        bool pending = false;
    };

    bool EnsureBufferSlotCapacity(ID3D11Device *device, BufferSlot &slot, uint32_t neededBytes) noexcept;
    bool EnsureTex2DSlot(ID3D11Device *device, Tex2DSlot &slot, uint32_t width, uint32_t height) noexcept;
    bool WaitSlotFence(ID3D11Device *device, ID3D11DeviceContext *ctx, ID3D11Query *fence) noexcept;
    bool HarvestBufferSlot(ID3D11Device *device,
                           ID3D11DeviceContext *ctx,
                           BufferSlot &slot,
                           uint8_t *hostVram,
                           uint32_t hostVramSize,
                           GSDx11PageMask &outResolvedPages) noexcept;
    bool HarvestTex2DSlot(ID3D11Device *device,
                          ID3D11DeviceContext *ctx,
                          Tex2DSlot &slot,
                          std::vector<uint8_t> &outPixels) noexcept;

    std::array<BufferSlot, kSlotCount> bufSlots_{};
    std::array<Tex2DSlot, kSlotCount> texSlots_{};
    uint32_t bufWriteIdx_ = 0u;
    uint32_t texWriteIdx_ = 0u;
    uint32_t vramSizeBytes_ = 0u;
};

// Frame pacing & guest/host separation (R2-27 + E.16).
// Timestamp MUST be recorded AFTER pull/harvest completes so GPU backpressure is not
// charged to the next frame's Present interval.
struct GSDx11FramePacingSummary
{
    uint64_t hostPresentCount = 0ull;
    uint64_t guestFlipCount = 0ull;
    double hostP95Ms = 0.0;
    double hostP99Ms = 0.0;
    double hostWorstMs = 0.0;
    double guestP95Ms = 0.0;
    double guestP99Ms = 0.0;
    double guestWorstMs = 0.0;
};

class GSDx11FramePacingStats
{
public:
    static constexpr uint32_t kWindowSize = 256u;

    void Reset() noexcept;

    // Call strictly AFTER GPU pull/harvest completes.
    // isGuestFlip: true when vsyncTick advanced or sourceFbp flipped (guest vid::Flip).
    void RecordAfterHarvest(bool diagEnabled, uint64_t vsyncTick, uint32_t sourceFbp) noexcept;

    GSDx11FramePacingSummary ComputeSummary() const noexcept;

    uint64_t HostPresentCount() const noexcept { return hostPresentCount_; }
    uint64_t GuestFlipCount() const noexcept { return guestFlipCount_; }

private:
    static double QueryNowMs() noexcept;
    static void ComputePercentiles(const std::array<double, kWindowSize> &samples,
                                   uint32_t count,
                                   double &outP95,
                                   double &outP99,
                                   double &outWorst) noexcept;

    uint64_t hostPresentCount_ = 0ull;
    uint64_t guestFlipCount_ = 0ull;
    uint64_t lastVsyncTick_ = 0ull;
    uint32_t lastSourceFbp_ = 0xFFFFFFFFu;
    bool hasPrevSample_ = false;

    double lastHostWallMs_ = 0.0;
    double lastGuestWallMs_ = 0.0;

    std::array<double, kWindowSize> hostWindowMs_{};
    uint32_t hostWindowWrite_ = 0u;
    uint32_t hostWindowCount_ = 0u;

    std::array<double, kWindowSize> guestWindowMs_{};
    uint32_t guestWindowWrite_ = 0u;
    uint32_t guestWindowCount_ = 0u;
};

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，4 Neon）
// 接口签名已按真实 gs_backend.h 核对（Present->PresentationFrame / ClearFramebuffer->bool /
// Consume->uint32_t / ReadVram 5 参 / WriteVram 6 参）。
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_backend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

struct GSRegisters;
class GSCpuBackend;
class GSDx11Device;
class GSDx11Vram;
class GSDx11Shaders;
class GSDx11RingBuffer;
class GSDx11ClutState;

class GSDx11Backend final : public GSRasterBackend
{
public:
    explicit GSDx11Backend(const GSDx11Config &config = LoadGSDx11ConfigFromEnv()) noexcept;
    ~GSDx11Backend() override;

    GSDx11Backend(const GSDx11Backend &) = delete;
    GSDx11Backend &operator=(const GSDx11Backend &) = delete;
    GSDx11Backend(GSDx11Backend &&) = delete;
    GSDx11Backend &operator=(GSDx11Backend &&) = delete;

    // 非虚辅助扩展（不改动 GSRasterBackend 16 个纯虚 + 虚析构签名）
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;
    void SetCpuRasterThreads(uint32_t participants) noexcept;
    bool IsDxReady() const noexcept { return dxReady_ && !deviceLost_; }
    bool IsDeviceLost() const noexcept { return deviceLost_; }
    const char *LastError() const noexcept { return lastError_; }

    // 16 个纯虚方法（与 gs_backend.h 逐字一致）
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;
    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;
    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;
    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;
    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;
    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // R2-6：可观测性计数（只读快照，供面板/周期日志使用；默认不打印）
    uint64_t AcceptedCount() const noexcept { return acceptedCount_; }
    uint64_t FallbackCount() const noexcept { return fallbackCount_; }
    uint64_t ClutSkipCount() const noexcept { return clutSkipCount_; }
    uint64_t RejectCount(uint32_t reason) const noexcept
    {
        return reason < rejectCounts_.size() ? rejectCounts_[reason] : 0ull;
    }

private:
    struct PendingBatch
    {
        GSPrimitiveBatch batch{};
        GSDx11BlendMapping blend{};
        GSDx11Bbox bbox{};
        uint32_t clutSlot = 0u;  // 锁定提交时刻的 CLUT 槽号，禁止跨 CLUT 合批
        uint32_t clutEpoch = 0u; // 锁定提交时刻的 CLUT 失效序号
    };

    bool TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept;
    void FlushPending() noexcept;
    void PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept;
    bool BindAndDrawBatch(const PendingBatch &item) noexcept;
    // R2-3：把同一状态签名的连续图元合批进一次 Draw(4*count)。失败返回 false，
    // 调用方回退逐图元 Draw。
    bool BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept;
    void OnDeviceLost(const char *reason) noexcept;
    void MaybeLogStats() noexcept;

    GSDx11Config config_{};
    const GSRegisters *displayRegs_ = nullptr;
    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSDx11Device> device_;
    std::unique_ptr<GSDx11Vram> vram_;
    std::unique_ptr<GSDx11Shaders> shaders_;
    std::unique_ptr<GSDx11RingBuffer> vertexRing_;
    std::unique_ptr<GSDx11RingBuffer> constRing_;
    std::unique_ptr<GSDx11ClutState> clutState_;

    std::vector<PendingBatch> pending_;
    GSDx11PageSet batchColorPages_{};
    GSDx11PageSet batchZPages_{};
    mutable std::recursive_mutex mtx_;

    bool dxReady_ = false;
    bool deviceLost_ = false;
    bool clutMemoValid_ = false;
    GSTex0Reg lastClutTex0_{};
    GSTexClutReg lastClutReg_{};
    uint64_t vramWriteEpoch_ = 0ull;
    uint64_t clutMemoEpoch_ = 0ull;
    uint32_t clutSlotCursor_ = 0u;
    uint32_t clutEpoch_ = 1u;

    uint64_t acceptedCount_ = 0ull;
    uint64_t fallbackCount_ = 0ull;
    uint64_t clutSkipCount_ = 0ull;
    std::array<uint64_t, 32> rejectCounts_{};
    // R2-5：自上次回拷以来是否有 GPU 写入；无脏页时 Present 跳过 PullGpu。
    mutable bool gpuWroteSinceSync_ = false;
    char lastError_[256]{};
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);

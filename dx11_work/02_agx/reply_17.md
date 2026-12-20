生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Drafting C++20 source files for DX11 backend integration
[Agent 状态] Generating GSDx11Backend header and implementation files
[思考] 处理gs_dx11_backend文件的大小以推进后端模块编译
模型输出:
### 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_backend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

struct GSRegisters;
class GSCpuBackend;
class GSDx11Device;
class GSDx11Vram;
class GSDx11Shaders;
class GSDx11RingBuffer;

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

private:
    struct PendingBatch
    {
        GSPrimitiveBatch batch{};
        GSDx11BlendMapping blend{};
        GSDx11Bbox bbox{};
    };

    bool TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept;
    void FlushPending() noexcept;
    void PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept;
    bool BindAndDrawBatch(const PendingBatch &item) noexcept;
    void OnDeviceLost(const char *reason) noexcept;

    GSDx11Config config_{};
    const GSRegisters *displayRegs_ = nullptr;
    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSDx11Device> device_;
    std::unique_ptr<GSDx11Vram> vram_;
    std::unique_ptr<GSDx11Shaders> shaders_;
    std::unique_ptr<GSDx11RingBuffer> vertexRing_;
    std::unique_ptr<GSDx11RingBuffer> constRing_;

    std::vector<PendingBatch> pending_;
    GSDx11PageSet batchColorPages_{};
    GSDx11PageSet batchZPages_{};

    bool dxReady_ = false;
    bool deviceLost_ = false;
    bool clutMemoValid_ = false;
    GSTex0Reg lastClutTex0_{};
    GSTexClutReg lastClutReg_{};
    uint64_t vramWriteEpoch_ = 0ull;
    uint64_t clutMemoEpoch_ = 0ull;
    uint32_t clutSlotCursor_ = 0u;

    uint64_t acceptedCount_ = 0ull;
    uint64_t fallbackCount_ = 0ull;
    uint64_t clutSkipCount_ = 0ull;
    std::array<uint64_t, 32> rejectCounts_{};
    char lastError_[256]{};
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_vram.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/gs_cpu_backend.h"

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

GSDx11PageSet EstimateTargetPages(uint32_t baseBlocks, uint32_t fbw, uint8_t psm, const GSDx11Bbox &box) noexcept
{
    if (!box.valid || fbw == 0u) return {};
    const uint32_t bpp = (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
    const uint32_t strideBytes = fbw * 64u * bpp;
    const uint32_t startByte = baseBlocks * 256u + static_cast<uint32_t>(box.minY) * strideBytes;
    const uint32_t rows = static_cast<uint32_t>(box.maxY - box.minY + 1);
    return GSDx11PageSet::pagesForRect(startByte, rows * strideBytes);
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
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    if (cpu_) cpu_->SetRasterThreads(participants);
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    device_ = std::make_unique<GSDx11Device>(config_);
    if (!device_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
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
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, sizeof(VsInputCpu), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, sizeof(GsDrawCbCpu), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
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
    ctx.enableHwBlend = false; // 一期未验混合风险默认回退 CPU
    ctx.hasZ = !gs.zbuf.zmask;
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
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // 未验批合批默认 OFF：先冲刷挂起图元保证严格保序
    if (!config_.enableBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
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
    batchColorPages_.orWith(EstimateTargetPages(batch.state.context.frame.fbp, batch.state.context.frame.fbw, batch.state.context.frame.psm, box));
    if (!batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(EstimateTargetPages(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw, batch.state.context.zbuf.psm, box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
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
    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();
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
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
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
    Flush
WebChannel 会话已建立并关闭 (SID=A29jYg...bPVQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_faec27f7eac6785c responseId=rc_4938017e8c48cb9d
生成遥测: 出 3.6K tok · 解码 156.6 t/s (峰值 190) · 端到端 76.7 t/s · 首字 23.6s · 总 47.5s

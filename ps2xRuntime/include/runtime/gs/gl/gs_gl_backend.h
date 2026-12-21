// File: ps2xRuntime/include/runtime/gs/gl/gs_gl_backend.h
// OpenGL GS 光栅后端（round2 增量，digest R2-11..R2-20）。
// 默认回退 GSCpuBackend：上下文/着色器/离屏渲染任一失败即 sticky 委托 CPU，
// 不崩、不卡。GPU 光栅路径由 PS2X_GL_GPU_RASTER=1 显式解锁，默认关。
#pragma once

#include "runtime/gs/gs_backend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

class GSCpuBackend;
class GSGlContext;
struct GSRegisters;

class GSGlBackend final : public GSRasterBackend
{
public:
    GSGlBackend() noexcept;
    ~GSGlBackend() override;

    GSGlBackend(const GSGlBackend &) = delete;
    GSGlBackend &operator=(const GSGlBackend &) = delete;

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

    bool IsGlReady() const noexcept { return glReady_; }
    const char *GlRenderer() const noexcept;
    const char *GlVersion() const noexcept;
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;

private:
    struct GlVertex
    {
        float x = 0.0f, y = 0.0f;
        float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
    };

    bool InitGlRaster() noexcept;
    void ShutdownGlRaster() noexcept;
    bool AcceptableForGl(const GSPrimitiveBatch &batch) const noexcept;
    void AppendQuad(const GSPrimitiveBatch &batch) noexcept;
    void FlushPendingGl() noexcept;

    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSGlContext> gl_;

    bool glReady_ = false;        // GL 上下文 + 着色器就绪（sticky）
    bool gpuRasterEnabled_ = false; // PS2X_GL_GPU_RASTER=1，默认关
    bool glDebug_ = false;
    bool glRasterReady_ = false;

    uint32_t glProgram_ = 0u;
    uint32_t glVao_ = 0u;
    uint32_t glVbo_ = 0u;
    std::vector<GlVertex> pendingGlVerts_{};

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
};

std::unique_ptr<GSRasterBackend> CreateGSGlBackend(const GSRegisters *displayRegs = nullptr);
bool IsGlBackendRequestedFromEnv() noexcept;

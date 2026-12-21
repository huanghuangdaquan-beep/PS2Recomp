// File: ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp
#include "runtime/gs/gl/gs_gl_backend.h"
#include "runtime/gs/gl/gs_gl_context.h"
#include "runtime/gs/gs_cpu_backend.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
constexpr uint32_t GL_VERTEX_SHADER = 0x8B31;
constexpr uint32_t GL_FRAGMENT_SHADER = 0x8B30;
constexpr uint32_t GL_ARRAY_BUFFER = 0x8892;
constexpr uint32_t GL_STATIC_DRAW = 0x88E4;
constexpr uint32_t GL_DYNAMIC_DRAW = 0x88E8;
constexpr uint32_t GL_TRIANGLES = 0x0004;
constexpr uint32_t GL_COMPILE_STATUS = 0x8B81;
constexpr uint32_t GL_LINK_STATUS = 0x8B82;

const char *kGlVs = R"(#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec4 aCol;
out vec4 vCol;
void main()
{
    gl_Position = vec4(aPos, 0.0, 1.0);
    vCol = aCol;
})";

const char *kGlFs = R"(#version 330 core
in vec4 vCol;
out vec4 oCol;
void main()
{
    oCol = vCol;
})";

bool BoolEnv(const char *name, bool def) noexcept
{
    const char *e = std::getenv(name);
    if (e == nullptr) return def;
    return e[0] == '1' || (e[0] == 't' && e[1] == 'r');
}

const char *StrEnv(const char *name) noexcept
{
    return std::getenv(name);
}

uint32_t CompileShader(const GSGlFunctions &f, uint32_t type, const char *src, char *log, size_t logSize) noexcept
{
    uint32_t sh = f.CreateShader(type);
    if (sh == 0u) return 0u;
    const char *srcs[1] = {src};
    int32_t lens[1] = {static_cast<int32_t>(std::strlen(src))};
    f.ShaderSource(sh, 1, srcs, lens);
    f.CompileShader(sh);
    int32_t ok = 0;
    f.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        if (log != nullptr) f.GetShaderInfoLog(sh, static_cast<int32_t>(logSize), nullptr, log);
        f.DeleteShader(sh);
        return 0u;
    }
    return sh;
}
} // namespace

GSGlBackend::GSGlBackend() noexcept
{
    cpu_ = std::make_unique<GSCpuBackend>();
    gpuRasterEnabled_ = BoolEnv("PS2X_GL_GPU_RASTER", false);
    glDebug_ = BoolEnv("PS2X_GL_DEBUG", false);
}

GSGlBackend::~GSGlBackend()
{
    ShutdownGlRaster();
}

bool IsGlBackendRequestedFromEnv() noexcept
{
    const char *be = StrEnv("PS2X_GS_BACKEND");
    if (be != nullptr && std::strcmp(be, "gl") == 0) return true;
    return BoolEnv("PS2X_GS_GL", false);
}

std::unique_ptr<GSRasterBackend> CreateGSGlBackend(const GSRegisters *displayRegs)
{
    auto backend = std::make_unique<GSGlBackend>();
    if (displayRegs != nullptr) backend->SetDisplayRegisters(displayRegs);
    return backend;
}

void GSGlBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    hostVram_ = vram;
    vramSize_ = vramSize;
    if (cpu_) cpu_->Initialize(vram, vramSize);

    gl_ = std::make_unique<GSGlContext>();
    if (!gl_->Initialize())
    {
        gl_.reset();
        glReady_ = false;
        if (glDebug_) std::fprintf(stderr, "[gl] context init failed, fallback CPU\n");
        return;
    }

    if (!InitGlRaster())
    {
        // 上下文可用但着色器/管线未就绪：仍标记未就绪，GPU 路径委托 CPU。
        glReady_ = false;
        if (glDebug_) std::fprintf(stderr, "[gl] raster init failed, fallback CPU\n");
        return;
    }
    glReady_ = true;
    if (glDebug_)
    {
        std::fprintf(stderr, "[gl] ready: renderer=%s version=%s\n", gl_->Renderer(), gl_->Version());
    }
}

bool GSGlBackend::InitGlRaster() noexcept
{
    if (!gl_ || !gl_->Ready()) return false;
    if (!gl_->MakeCurrent()) return false;

    const GSGlFunctions &f = gl_->Functions();
    char log[256]{};
    uint32_t vs = CompileShader(f, GL_VERTEX_SHADER, kGlVs, log, sizeof(log));
    uint32_t fs = CompileShader(f, GL_FRAGMENT_SHADER, kGlFs, log, sizeof(log));
    if (vs == 0u || fs == 0u)
    {
        if (glDebug_) std::fprintf(stderr, "[gl] shader compile: %s\n", log);
        if (vs) f.DeleteShader(vs);
        if (fs) f.DeleteShader(fs);
        gl_->ReleaseCurrent();
        return false;
    }

    uint32_t prog = f.CreateProgram();
    f.AttachShader(prog, vs);
    f.AttachShader(prog, fs);
    f.LinkProgram(prog);
    int32_t linked = 0;
    f.GetProgramiv(prog, GL_LINK_STATUS, &linked);
    f.DeleteShader(vs);
    f.DeleteShader(fs);
    if (!linked)
    {
        f.GetProgramInfoLog(prog, sizeof(log), nullptr, log);
        if (glDebug_) std::fprintf(stderr, "[gl] link: %s\n", log);
        f.DeleteProgram(prog);
        gl_->ReleaseCurrent();
        return false;
    }
    glProgram_ = prog;

    f.GenVertexArrays(1, &glVao_);
    f.BindVertexArray(glVao_);
    f.GenBuffers(1, &glVbo_);
    f.BindBuffer(GL_ARRAY_BUFFER, glVbo_);
    f.BufferData(GL_ARRAY_BUFFER, static_cast<int64_t>(sizeof(GlVertex) * 64u), nullptr, GL_DYNAMIC_DRAW);
    f.VertexAttribPointer(0, 2, 0x1406 /*GL_FLOAT*/, 0, sizeof(GlVertex), reinterpret_cast<const void *>(0));
    f.VertexAttribPointer(1, 4, 0x1406 /*GL_FLOAT*/, 0, sizeof(GlVertex), reinterpret_cast<const void *>(8));
    f.EnableVertexAttribArray(0);
    f.EnableVertexAttribArray(1);
    f.BindVertexArray(0u);

    gl_->ReleaseCurrent();
    glRasterReady_ = true;
    return true;
}

void GSGlBackend::ShutdownGlRaster() noexcept
{
    if (gl_ && glReady_)
    {
        gl_->MakeCurrent();
        const GSGlFunctions &f = gl_->Functions();
        if (glVbo_) f.DeleteBuffers(1, &glVbo_);
        if (glVao_) f.DeleteVertexArrays(1, &glVao_);
        if (glProgram_) f.DeleteProgram(glProgram_);
        gl_->ReleaseCurrent();
    }
    glVbo_ = 0u;
    glVao_ = 0u;
    glProgram_ = 0u;
    glRasterReady_ = false;
    glReady_ = false;
    pendingGlVerts_.clear();
    gl_.reset();
}

void GSGlBackend::Reset()
{
    if (cpu_) cpu_->Reset();
    pendingGlVerts_.clear();
}

bool GSGlBackend::AcceptableForGl(const GSPrimitiveBatch &batch) const noexcept
{
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme || st.prim.abe || st.prim.fge || st.prim.aa1 || st.pabe ||
        st.prim.fst || st.dthe != 0u || st.colclamp == 0u)
        return false;
    switch (gs.frame.psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
        break;
    default:
        return false;
    }
    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1) return false;
    // 深度：无 Z 写入，或 ZTST=Always；其余保守回退 CPU。
    if (gs.zbuf.zmask)
    {
        const uint64_t test = gs.test;
        const uint8_t ztst = static_cast<uint8_t>((test >> 4) & 3u);
        if (ztst != 1u) return false;
    }
    return true;
}

void GSGlBackend::AppendQuad(const GSPrimitiveBatch &batch) noexcept
{
    auto ndc = [](float px) -> float { return (px / 2048.0f) * 2.0f - 1.0f; };
    const auto &v = batch.vertices;
    GlVertex q[6];
    for (int k = 0; k < 6; ++k)
    {
        const auto &sv = v[k < 3 ? k : 2];
        q[k] = GlVertex{ndc(sv.x), ndc(sv.y),
                        sv.r / 255.0f, sv.g / 255.0f, sv.b / 255.0f, sv.a / 255.0f};
    }
    // 三角形扇展开：(v0,v1,v2) (v0,v2,v3=v2)
    std::memcpy(&q[3], &q[0], sizeof(GlVertex));
    std::memcpy(&q[4], &q[2], sizeof(GlVertex));
    std::memcpy(&q[5], &q[2], sizeof(GlVertex));
    pendingGlVerts_.insert(pendingGlVerts_.end(), q, q + 6);
}

void GSGlBackend::FlushPendingGl() noexcept
{
    if (!glRasterReady_ || pendingGlVerts_.empty()) return;
    if (!gl_->MakeCurrent()) return;

    const GSGlFunctions &f = gl_->Functions();
    f.UseProgram(glProgram_);
    f.BindVertexArray(glVao_);
    f.BindBuffer(GL_ARRAY_BUFFER, glVbo_);
    const int64_t bytes = static_cast<int64_t>(pendingGlVerts_.size() * sizeof(GlVertex));
    f.BufferData(GL_ARRAY_BUFFER, bytes, pendingGlVerts_.data(), GL_DYNAMIC_DRAW);
    f.DrawArrays(GL_TRIANGLES, 0, static_cast<int32_t>(pendingGlVerts_.size()));
    f.BindVertexArray(0u);
    gl_->ReleaseCurrent();
    pendingGlVerts_.clear();
}

void GSGlBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (!glReady_ || !gpuRasterEnabled_ || !AcceptableForGl(batch))
    {
        if (cpu_) cpu_->Submit(batch);
        return;
    }
    AppendQuad(batch);
}

void GSGlBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    if (cpu_) cpu_->LoadClut(tex0, texclut);
}

void GSGlBackend::BeginTransfer(const GSTransferCommand &command)
{
    FlushPendingGl();
    if (cpu_) cpu_->BeginTransfer(command);
}

void GSGlBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    FlushPendingGl();
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
}

void GSGlBackend::Flush()
{
    FlushPendingGl();
    if (cpu_) cpu_->Flush();
}

void GSGlBackend::TextureFlush()
{
    FlushPendingGl();
    if (cpu_) cpu_->TextureFlush();
}

void GSGlBackend::Sync(GSSyncReason reason)
{
    FlushPendingGl();
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSGlBackend::Present(const GSPresentationRequest &request)
{
    FlushPendingGl();
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSGlBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    FlushPendingGl();
    return cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
}

uint32_t GSGlBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSGlBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSGlBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
}

void GSGlBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSGlBackend::GetTransferSnapshot() const
{
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

const char *GSGlBackend::GlRenderer() const noexcept
{
    return gl_ ? gl_->Renderer() : "none";
}

const char *GSGlBackend::GlVersion() const noexcept
{
    return gl_ ? gl_->Version() : "none";
}

void GSGlBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

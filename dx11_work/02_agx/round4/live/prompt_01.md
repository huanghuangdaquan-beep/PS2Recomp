# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q1：GL 闭环读回失效定位（老骨架 gs_gl_backend.cpp + glhw GSGlHwBackend）

## 现象
独立自检 `gl_selfcheck2.cpp`（提交 1 个 tme=0 / abe=0 / fst=0、cmap/ctxt 默认、fbp=0 / fbw=1 / psm=CT32、scissor 0..255、ztst=Always、ofx=ofy=0 的纯色三角 (100,100)(140,100)(120,140)，rgba(255,60,60,255)）在 Intel HD4400 上只打印了 primitive 诊断行，随后无任何像素读回行、无 PASS/FAIL。运行记录原文如下：


----- FILE: dx11_work/03_impl/smoke/gl_selfcheck2_run.txt -----
[selfcheck2] STATUS: GL backend ready renderer=Intel(R) HD Graphics 4400 version=4.3.0 - Build 20.19.15.4531
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=1 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x20000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)

----- END FILE -----


## 待诊断源码（现状原文，逐字贴入）

### 1) 自检程序

----- FILE: dx11_work/03_impl/smoke/gl_selfcheck2.cpp -----
// Standalone GL closed-loop self-check (not part of the runtime build).
// P0-1 闭环验证：经 GSGlBackend 提交一个纯色三角 → FBO 离屏渲染 → 脏区读回 →
// 按 CT32 swizzle 写回 host VRAM → ReadVram 反读验证颜色。
// GL 上下文不可用（GDI Generic / <3.3）时报告 FALLBACK 并以 0 退出（与 gl_selfcheck 同口径）。
#include "runtime/gs/gl/gs_gl_backend.h"

#include <cstdio>
#include <cstdint>
#include <vector>

int main()
{
    std::vector<uint8_t> vram(static_cast<size_t>(4u) * 1024u * 1024u, 0u);

    GSGlBackend backend;
    backend.Initialize(vram.data(), static_cast<uint32_t>(vram.size()));

    if (!backend.IsGlReady())
    {
        std::printf("[selfcheck2] STATUS: FALLBACK (GL context unavailable) - delegate CPU\n");
        return 0;
    }
    std::printf("[selfcheck2] STATUS: GL backend ready renderer=%s version=%s\n",
                backend.GlRenderer(), backend.GlVersion());

    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.tme = false;
    batch.state.prim.abe = false;
    batch.state.prim.fge = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = 0u;
    gs.frame.fbw = 1u;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = 255u;
    gs.scissor.y1 = 255u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    // ztst=1 (Always)：test bits 17..18 = 1
    gs.test = (1ull << 17);
    batch.state.colclamp = 1u;

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};

    backend.Submit(batch);
    backend.Flush();
    GSPresentationRequest req{};
    backend.Present(req);

    const uint32_t px = 120u, py = 120u;
    const uint32_t value = backend.ReadVram(GS_PSM_CT32, 0u, 1u, px, py);
    const uint32_t r = value & 0xFFu;
    const uint32_t g = (value >> 8) & 0xFFu;
    const uint32_t b = (value >> 16) & 0xFFu;
    const uint32_t a = (value >> 24) & 0xFFu;
    std::printf("[selfcheck2] STATUS: readback CT32@(%u,%u) RGBA=(%u,%u,%u,%u) raw=0x%08X\n",
                px, py, r, g, b, a, value);

    const bool pass = r >= 200u && g >= 30u && g <= 110u && b >= 30u && b <= 110u && a == 255u;
    std::printf("[selfcheck2] STATUS: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 3;
}

----- END FILE -----


### 2) 老骨架后端 `gs/gl/gs_gl_backend.cpp`（当前自检 include 的就是它）

----- FILE: ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp
#include "runtime/gs/gl/gs_gl_backend.h"
#include "runtime/gs/gl/gs_gl_context.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"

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

constexpr uint32_t GL_TEXTURE_2D = 0x0DE1;
constexpr uint32_t GL_RGBA8 = 0x8058;
constexpr uint32_t GL_RGBA = 0x1908;
constexpr uint32_t GL_UNSIGNED_BYTE = 0x1401;
constexpr uint32_t GL_COLOR_BUFFER_BIT = 0x4000;
constexpr uint32_t GL_FRAMEBUFFER = 0x8D40;
constexpr uint32_t GL_COLOR_ATTACHMENT0 = 0x8CE0;
constexpr uint32_t GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr uint32_t GL_SCISSOR_TEST = 0x0C11;

constexpr int32_t kFboSize = 2048;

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

// 与 GSCpuBackend::encodeFramePixelPSMCT16 同口径（5R5G5B1A）。
uint16_t EncodeCT16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint16_t>(((r >> 3) & 0x1Fu) |
                                 (((g >> 3) & 0x1Fu) << 5) |
                                 (((b >> 3) & 0x1Fu) << 10) |
                                 ((a >= 0x80u) ? 0x8000u : 0u));
}
} // namespace

GSGlBackend::GSGlBackend() noexcept
{
    cpu_ = std::make_unique<GSCpuBackend>();
    // P0-1 闭环落地后：PS2X_GS_BACKEND=gl 时 GPU 光栅默认开；PS2X_GL_GPU_RASTER=0 为 kill-switch。
    gpuRasterEnabled_ = BoolEnv("PS2X_GL_GPU_RASTER", true);
    // 闭环未真机验证前默认双画 CPU；PS2X_GL_DUAL_SUBMIT=0 关闭双画（自担未验证风险）。
    dualSubmit_ = BoolEnv("PS2X_GL_DUAL_SUBMIT", true);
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
    // cpu_ 构造时已 call_once 初始化 GSMem 页表；这里先把 host VRAM 交给 CPU 后端。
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

bool GSGlBackend::EnsureFbo() noexcept
{
    if (fboReady_) return true;
    if (!gl_ || !gl_->Ready()) return false;
    const GSGlFunctions &f = gl_->Functions();
    if (f.GenFramebuffers == nullptr || f.GenTextures == nullptr || f.TexImage2D == nullptr ||
        f.FramebufferTexture2D == nullptr || f.CheckFramebufferStatus == nullptr)
        return false;

    f.GenTextures(1, &glFboTex_);
    f.BindTexture(GL_TEXTURE_2D, glFboTex_);
    f.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kFboSize, kFboSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    f.TexParameteri(GL_TEXTURE_2D, 0x2801 /*GL_TEXTURE_MIN_FILTER*/, 0x2600 /*GL_NEAREST*/);
    f.TexParameteri(GL_TEXTURE_2D, 0x2800 /*GL_TEXTURE_MAG_FILTER*/, 0x2600 /*GL_NEAREST*/);

    f.GenFramebuffers(1, &glFbo_);
    f.BindFramebuffer(GL_FRAMEBUFFER, glFbo_);
    f.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glFboTex_, 0);
    const uint32_t status = f.CheckFramebufferStatus(GL_FRAMEBUFFER);
    f.BindFramebuffer(GL_FRAMEBUFFER, 0u);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        if (glDebug_) std::fprintf(stderr, "[gl] FBO incomplete 0x%04X\n", static_cast<unsigned>(status));
        return false;
    }
    fboReady_ = true;
    return true;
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
    f.BufferData(GL_ARRAY_BUFFER, static_cast<int64_t>(sizeof(GlVertex) * 1024u), nullptr, GL_DYNAMIC_DRAW);
    f.VertexAttribPointer(0, 2, 0x1406 /*GL_FLOAT*/, 0, sizeof(GlVertex), reinterpret_cast<const void *>(0));
    f.VertexAttribPointer(1, 4, 0x1406 /*GL_FLOAT*/, 0, sizeof(GlVertex), reinterpret_cast<const void *>(8));
    f.EnableVertexAttribArray(0);
    f.EnableVertexAttribArray(1);
    f.BindVertexArray(0u);

    if (!EnsureFbo())
    {
        gl_->ReleaseCurrent();
        return false;
    }

    gl_->ReleaseCurrent();
    glRasterReady_ = true;
    return true;
}

void GSGlBackend::ShutdownGlRaster() noexcept
{
    if (gl_ && glReady_)
    {
        if (gl_->MakeCurrent())
        {
            const GSGlFunctions &f = gl_->Functions();
            if (glFboTex_ && f.DeleteTextures) f.DeleteTextures(1, &glFboTex_);
            if (glFbo_ && f.DeleteFramebuffers) f.DeleteFramebuffers(1, &glFbo_);
            if (glVbo_) f.DeleteBuffers(1, &glVbo_);
            if (glVao_) f.DeleteVertexArrays(1, &glVao_);
            if (glProgram_) f.DeleteProgram(glProgram_);
            gl_->ReleaseCurrent();
        }
    }
    glFboTex_ = 0u;
    glFbo_ = 0u;
    glVbo_ = 0u;
    glVao_ = 0u;
    glProgram_ = 0u;
    fboReady_ = false;
    glRasterReady_ = false;
    glReady_ = false;
    pendingGlVerts_.clear();
    pendingRect_ = GlDirtyRect{};
    gl_.reset();
}

void GSGlBackend::Reset()
{
    if (cpu_) cpu_->Reset();
    pendingGlVerts_.clear();
    pendingRect_ = GlDirtyRect{};
}

bool GSGlBackend::AcceptableForGl(const GSPrimitiveBatch &batch) const noexcept
{
    const auto &st = batch.state;
    const auto &gs = st.context;
    // P1-8：仅放行 3 顶点三角族；POINT/LINE/STRIP/FAN/SPRITE 一律回退 CPU。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE) return false;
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

void GSGlBackend::AppendTriangle(const GSPrimitiveBatch &batch) noexcept
{
    auto ndc = [](float px) -> float { return (px / static_cast<float>(kFboSize)) * 2.0f - 1.0f; };
    const auto &v = batch.vertices;
    for (int k = 0; k < 3; ++k)
    {
        const auto &sv = v[k];
        pendingGlVerts_.push_back(GlVertex{ndc(sv.x), ndc(sv.y),
                        sv.r / 255.0f, sv.g / 255.0f, sv.b / 255.0f, sv.a / 255.0f});
    }
    const auto &gs = batch.state.context;
    pendingTarget_.fbp = gs.frame.fbp;
    pendingTarget_.fbw = gs.frame.fbw;
    pendingTarget_.psm = gs.frame.psm;
    pendingTarget_.scX0 = gs.scissor.x0;
    pendingTarget_.scY0 = gs.scissor.y0;
    pendingTarget_.scX1 = gs.scissor.x1;
    pendingTarget_.scY1 = gs.scissor.y1;
    pendingTarget_.fbmsk = gs.frame.fbmsk;

    // 脏区并集：取三顶点像素坐标 ∩ scissor（与 DX11 computePrimBbox 同口径）。
    for (int k = 0; k < 3; ++k)
    {
        int32_t px = static_cast<int32_t>(std::floor(v[k].x));
        int32_t py = static_cast<int32_t>(std::floor(v[k].y));
        px = std::max<int32_t>(px, gs.scissor.x0);
        px = std::min<int32_t>(px, gs.scissor.x1);
        py = std::max<int32_t>(py, gs.scissor.y0);
        py = std::min<int32_t>(py, gs.scissor.y1);
        pendingRect_.Union(px, py);
    }
}

void GSGlBackend::WriteBackRegion(const GlTargetState &target, const GlDirtyRect &rect,
                                  const uint8_t *readback, int32_t readbackW) noexcept
{
    if (hostVram_ == nullptr || !rect.valid || readback == nullptr || readbackW <= 0) return;

    using WriteVramFunc = void (*)(uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    using ReadVramFunc = uint32_t (*)(uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t);
    WriteVramFunc write = nullptr;
    ReadVramFunc read = nullptr;
    switch (target.psm)
    {
    case GS_PSM_CT32: write = GSMem::WriteCT32; read = GSMem::ReadCT32; break;
    case GS_PSM_CT24: write = GSMem::WriteCT24; read = GSMem::ReadCT24; break;
    case GS_PSM_CT16: write = GSMem::WriteCT16; read = GSMem::ReadCT16; break;
    case GS_PSM_CT16S: write = GSMem::WriteCT16S; read = GSMem::ReadCT16S; break;
    default: return;
    }

    const bool sixteen = (target.psm == GS_PSM_CT16 || target.psm == GS_PSM_CT16S);
    const uint32_t mask = sixteen ? (static_cast<uint32_t>(target.fbmsk) & 0xFFFFu) : target.fbmsk;
    const int32_t w = rect.maxX - rect.minX + 1;
    const int32_t h = rect.maxY - rect.minY + 1;

    for (int32_t iy = 0; iy < h; ++iy)
    {
        // FBO 原点在左下：readback 行序自上而下 = PS2 y 自高向低。
        const int32_t py = rect.maxY - iy;
        for (int32_t ix = 0; ix < w; ++ix)
        {
            const int32_t px = rect.minX + ix;
            const uint32_t idx = static_cast<uint32_t>(iy * readbackW + ix) * 4u;
            const uint8_t r = readback[idx + 0];
            const uint8_t g = readback[idx + 1];
            const uint8_t b = readback[idx + 2];
            const uint8_t a = readback[idx + 3];

            uint32_t value;
            if (sixteen)
            {
                value = static_cast<uint32_t>(EncodeCT16(r, g, b, a));
            }
            else if (target.psm == GS_PSM_CT24)
            {
                value = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
                        (static_cast<uint32_t>(b) << 16u);
            }
            else
            {
                value = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
                        (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
            }
            if (mask != 0u)
            {
                const uint32_t old = read(hostVram_, target.fbp, target.fbw, px, py);
                value = (value & ~mask) | (old & mask);
            }
            write(hostVram_, target.fbp, target.fbw, px, py, sixteen ? (value & 0xFFFFu) : value);
        }
    }
}

void GSGlBackend::FlushPendingGl() noexcept
{
    if (!glRasterReady_ || pendingGlVerts_.empty()) return;
    // P1-7：MakeCurrent→GL 调用→ReleaseCurrent 整段互斥，避免异步 GS 线程与主线程串上下文。
    std::lock_guard<std::mutex> lock(glMutex_);
    if (!gl_->MakeCurrent()) return;

    const GSGlFunctions &f = gl_->Functions();
    if (!EnsureFbo())
    {
        gl_->ReleaseCurrent();
        return;
    }

    f.UseProgram(glProgram_);
    f.BindVertexArray(glVao_);
    f.BindBuffer(GL_ARRAY_BUFFER, glVbo_);
    const int64_t bytes = static_cast<int64_t>(pendingGlVerts_.size() * sizeof(GlVertex));
    f.BufferData(GL_ARRAY_BUFFER, bytes, pendingGlVerts_.data(), GL_DYNAMIC_DRAW);

    // P0-1：渲染到离屏 FBO（不是隐藏窗口默认帧缓冲）。
    f.BindFramebuffer(GL_FRAMEBUFFER, glFbo_);
    f.Viewport(0, 0, kFboSize, kFboSize);
    // P2-2：应用 scissor（PS2 x0..x1 / y0..y1 闭区间）。
    f.Enable(GL_SCISSOR_TEST);
    f.Scissor(pendingTarget_.scX0, pendingTarget_.scY0,
               static_cast<int32_t>(pendingTarget_.scX1 - pendingTarget_.scX0 + 1u),
               static_cast<int32_t>(pendingTarget_.scY1 - pendingTarget_.scY0 + 1u));
    f.ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    f.Clear(GL_COLOR_BUFFER_BIT);

    f.DrawArrays(GL_TRIANGLES, 0, static_cast<int32_t>(pendingGlVerts_.size()));

    // 脏区（bbox 并集 ∩ scissor）阻塞读回。PBO/Fence 异步收割未做（见报告 P1-5 同类项）。
    const int32_t w = pendingRect_.maxX - pendingRect_.minX + 1;
    const int32_t h = pendingRect_.maxY - pendingRect_.minY + 1;
    if (w > 0 && h > 0 && f.ReadPixels != nullptr)
    {
        std::vector<uint8_t> readback(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
        // GL 原点左下：读取矩形底行 = PS2 y=maxY。
        f.ReadPixels(pendingRect_.minX, kFboSize - 1 - pendingRect_.maxY, w, h,
                     GL_RGBA, GL_UNSIGNED_BYTE, readback.data());
        WriteBackRegion(pendingTarget_, pendingRect_, readback.data(), w);
    }

    f.BindFramebuffer(GL_FRAMEBUFFER, 0u);
    f.BindVertexArray(0u);
    gl_->ReleaseCurrent();

    pendingGlVerts_.clear();
    pendingRect_ = GlDirtyRect{};
}

void GSGlBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (!glReady_ || !gpuRasterEnabled_ || !AcceptableForGl(batch))
    {
        if (cpu_) cpu_->Submit(batch);
        return;
    }
    // 保险：闭环未真机验证前，同一图元同时双画 CPU（PS2X_GL_DUAL_SUBMIT=0 关闭）。
    if (dualSubmit_ && cpu_) cpu_->Submit(batch);

    // 目标（帧缓冲/scissor）变化时先冲刷挂起的旧目标图元。
    const auto &gs = batch.state.context;
    GlTargetState next{};
    next.fbp = gs.frame.fbp;
    next.fbw = gs.frame.fbw;
    next.psm = gs.frame.psm;
    next.scX0 = gs.scissor.x0;
    next.scY0 = gs.scissor.y0;
    next.scX1 = gs.scissor.x1;
    next.scY1 = gs.scissor.y1;
    next.fbmsk = gs.frame.fbmsk;
    if (pendingRect_.valid && !(pendingTarget_ == next)) FlushPendingGl();

    AppendTriangle(batch);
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

----- END FILE -----


### 3) 真正被 `PS2X_GS_BACKEND=gl` 选中的 glhw 后端：头文件

----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h -----
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_types.h"
#include "runtime/gs/glhw/gs_gl_config.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class GSCpuBackend;
class GSGlDevice;
struct GSGlVram;
struct GSRegisters;
class GSGlRingBuffer;
class GSGlShaders;
struct GSGlBatchQueue;
struct GSGlClutCache;

enum class GSGlRejectReason : uint8_t
{
    None = 0,
    BackendFallbackOnly,
    InvalidVertexCount,
    UnsupportedPrimType,
    UnsupportedFramePsm,
    UnsupportedFrameMask,
    UnsupportedDepthConfig,
    UnsupportedAlphaTest,
    UnsupportedDestAlphaTest,
    UnsupportedAlphaBlend,
    UnsupportedTexturePsm,
    UnsupportedTextureClampOrFilter,
    UnsupportedFogOrDitherOrScanmsk,
    CulledByScissor,
    Count
};

struct GSGlDiagnosticsSnapshot
{
    uint64_t gpuAcceptedPrims = 0u;
    uint64_t cpuFallbackPrims = 0u;
    uint64_t batchesSubmitted = 0u;
    uint64_t totalVerticesSubmitted = 0u;
    uint64_t pboReadbackCount = 0u;
    uint64_t pboSyncWaitCount = 0u;
    uint64_t vramUploadBytes = 0u;
    uint64_t vramReadbackBytes = 0u;
    std::array<uint64_t, static_cast<size_t>(GSGlRejectReason::Count)> rejectCounts{};
};

// 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
// 本头文件不暴露 <Windows.h>、<GL/gl.h>、wglCreateContextAttribsARB 或任何 glad/GLEW 外部符号。
class GSGlHwBackend final : public GSRasterBackend
{
public:
    GSGlHwBackend();
    explicit GSGlHwBackend(const GSGlConfig &config);
    ~GSGlHwBackend() override;

    GSGlHwBackend(const GSGlHwBackend &) = delete;
    GSGlHwBackend &operator=(const GSGlHwBackend &) = delete;
    GSGlHwBackend(GSGlHwBackend &&) = delete;
    GSGlHwBackend &operator=(GSGlHwBackend &&) = delete;

    // -------------------------------------------------------------------------
    // GSRasterBackend 16 个纯虚方法完整覆盖（签名与 gs_backend.h 逐字一致）
    // -------------------------------------------------------------------------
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

    // -------------------------------------------------------------------------
    // 非虚公有辅助方法（状态探测 / 诊断查询 / CPU 兜底线程配置）
    // -------------------------------------------------------------------------
    bool IsHardwareActive() const noexcept;
    bool IsDeviceLost() const noexcept;
    uint32_t GetActiveGlVersionPacked() const noexcept;
    GSGlPathMode GetActivePathMode() const noexcept;
    const GSGlConfig &GetConfig() const noexcept;
    GSGlDiagnosticsSnapshot GetDiagnosticsSnapshot() const;
    void ResetDiagnostics();
    void SetCpuRasterThreads(uint32_t threads);
    // 前端非虚绑定入口：本后端经 GSPresentationRequest 取显示源帧，不持有 GSRegisters 指针，
    // 此处保留与 CPU/DX11 后端一致的调用入口以满足前端 dynamic_cast 绑定，当前无额外副作用。
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;

private:
    bool IsFallbackOnlyLocked() const noexcept;
    void FlushPendingLocked() const;
    void OnDeviceLostLocked(const char *reason) noexcept;
    void MaybeEmitDiagnosticsLocked() const;

    // 互斥锁（锁序约定：GS 外部锁 → GSGlHwBackend::mtx_ → cpu_）
    mutable std::recursive_mutex mtx_;

    // -------------------------------------------------------------------------
    // 被包裹的 CPU 软件回退后端（初始化失败 / 设备丢失 / 不支持状态时全部委托它）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSCpuBackend> cpu_;

    // -------------------------------------------------------------------------
    // GL 子系统组件（不透明前向声明，隔离 WGL/GL 函数指针与平台头）
    // -------------------------------------------------------------------------
    std::unique_ptr<GSGlDevice> ctx_;              // 离屏 WGL 上下文、版本降级探测与线程绑定
    mutable std::unique_ptr<GSGlVram> vram_;        // 4 MiB TBO、FBO 池、8KB 脏页簿记、双 PBO 异步读回
    std::unique_ptr<GSGlRingBuffer> ring_;          // 16B 对齐顶点环形 VBO（GLsync 围栏保护；持久映射路径待实测默认 OFF）
    std::unique_ptr<GSGlShaders> shaders_;          // GLSL 330/430 着色器与参数级 uniform/状态去重缓存
    std::unique_ptr<GSGlClutCache> clut_;           // 256×1 RGBA8 CLUT 纹理槽与脏标
    mutable std::unique_ptr<GSGlBatchQueue> pending_; // 当前同态合批队列（完整 GSGlBatchKey + 展开顶点）

    // -------------------------------------------------------------------------
    // 粘性运行状态、VRAM 宿主指针与一次性解析配置
    // -------------------------------------------------------------------------
    GSGlConfig cfg_{};
    bool glReady_ = false;                          // 上下文 + 必需扩展 + 基线着色器全部就绪后置 true
    bool deviceLost_ = false;                       // 粘性设备丢失/失败标记，Reset() 不复活，强制留在 cpu_
    uint32_t activeGlVersionPacked_ = 0u;           // 例如 460 / 430 / 330；回退 CPU 时为 0
    GSGlPathMode activePathMode_ = GSGlPathMode::CpuFallback; // Image43 分支属未验证路径，默认 OFF

    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    uint64_t texCacheEpoch_ = 0u;                   // TextureFlush() 递增，驱动 render-to-texture 写后读同步
    uint64_t vramWriteEpoch_ = 0u;
    uint64_t presentFrameCounter_ = 0u;

    // -------------------------------------------------------------------------
    // 诊断计数器（仅在 cfg_.enableDiagnostics == true 时周期输出）
    // -------------------------------------------------------------------------
    mutable GSGlDiagnosticsSnapshot diag_{};
};

// 工厂入口：env PS2X_GS_BACKEND=gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）选中本后端；
// 初始化失败时后端内部粘性回退 GSCpuBackend。
std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv();
----- END FILE -----


### 4) glhw 配置项

----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h -----
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    // 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;

    // 环形 VBO 总容量（MiB），解析时 clamp 到 [2, 16] 且向上取 2 的幂
    uint32_t ringBufferMiB = 4u;

    // 单批最大顶点数，解析时 clamp 到 [300, 65532] 且向下取 3 的倍数
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；置 0 退回同步读回用于排障对照）
    bool enablePboReadback = true;

    // [待实测 / 未验证路径，默认 OFF] 上一帧 PBO 围栏未就绪时直接复用旧帧避免等待
    bool pboNonBlocking = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage；实测未证明正收益前不翻默认
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 需核实仓库内 GSCpuBackend 的 GSZbufReg::zmask 位极性后方可开启
    bool enableDepthTest = false;

    // 诊断开关默认 OFF；关闭时热路径仅做单次 bool 读 + 预测分支，不做字符串扫描
    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;

    // 故障注入探测钩子（PS2X_GL_FAIL_TEST=none|context|shaders|runtime_loss），默认关闭
    GSGlFailTest failTest = GSGlFailTest::None;

    // 可选外部 GLSL 覆盖目录（PS2X_GL_SHADER_DIR）；为空时使用内嵌着色器源码
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
----- END FILE -----


### 5) glhw 状态解码与准入深度门（ztst/zmask/zte 位口径）

----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp -----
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
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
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
    // 准入收窄后仅 TRIANGLE 3 顶点可达；sprite/strip/fan 分支保留为不可达兜底，
    // 此处恢复变量声明以兼容既有展开/bbox 代码路径。
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    // 1) 图元类型与顶点数校验
    // agx round5 复核（P0-1）：strip/fan/sprite 的几何展开与桥接尚未逐真机验证，
    // 在展开确认前准入只放行单一 TRIANGLE 3 顶点；其余图元一律保序回退 CPU。
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    if (!isTri)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }
    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx >> 4);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy >> 4);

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
    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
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
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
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
----- END FILE -----


### 6) glhw 后端实现（Submit / FlushPendingLocked / Present / ReadVram / Sync / SnapshotVram）

----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp -----
#include "runtime/gs/glhw/gs_gl_hw_backend.h"

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "gs_gl_ring.h"
#include "gs_gl_shaders.h"
#include "gs_gl_state.h"
#include "gs_gl_vram.h"
#include "runtime/gs/gs_cpu_backend.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

// -----------------------------------------------------------------------------
// 内部 CLUT 缓存与运行期辅助状态（gs_gl_hw_backend.h 中前向声明的 GSGlClutCache 完整定义）
// -----------------------------------------------------------------------------
struct GSGlClutCache
{
    std::array<uint32_t, 256u> rgba256{};
    GSTransferCommand activeTransfer{};
    GSGlPageSet activeTransferDstPages{};
    bool transferActive = false;
    GSGlStateTracker stateTracker{};
    bool runtimeLossTriggered = false;

    void Reset() noexcept
    {
        rgba256.fill(0u);
        activeTransfer = GSTransferCommand{};
        activeTransferDstPages.Clear();
        transferActive = false;
        stateTracker.InvalidateAll();
        runtimeLossTriggered = false;
    }

    // 直接从 hostVram_ 解码 256 项 RGBA8 CLUT（不假设 GSCpuBackend 暴露私有 m_clut）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        const uint32_t entryCount = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH)
                                        ? 16u
                                        : 256u;
        const uint32_t baseBytes = (tex0.cbp * 256u) & (kGsVramSizeBytes - 1u);
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        const uint32_t stridePx = std::max<uint32_t>(1u, texclut.cbw) * 64u;

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                // CSM1: 16x16（T8）或 8x2（T4）布局
                x = (entryCount == 16u) ? (i & 7u) : (i & 15u);
                y = (entryCount == 16u) ? (i >> 3u) : (i >> 4u);
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                const uint32_t off = (baseBytes + (y * stridePx + x) * 4u) & (kGsVramSizeBytes - 1u);
                uint32_t val = 0u;
                std::memcpy(&val, hostVram + off, 4u);
                rgba256[dstIdx] = val;
            }
            else
            {
                // CT16 / CT16S
                const uint32_t off = (baseBytes + (y * stridePx + x) * 2u) & (kGsVramSizeBytes - 1u);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram + off, 2u);
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
};

namespace
{
GSGlPageSet ComputeFallbackTargetPages(const GSPrimitiveBatch &batch) noexcept
{
    const GSContext &ctx = batch.state.context;
    const uint32_t x0 = ctx.scissor.x0;
    const uint32_t y0 = ctx.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(ctx.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(ctx.scissor.y1) + 1u;
    return ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                 std::max(1u, ctx.frame.fbw),
                                 ctx.frame.psm,
                                 x0,
                                 y0,
                                 x1,
                                 y1);
}

GSGlPageSet ComputeClutSourcePages(const GSTex0Reg &tex0) noexcept
{
    GSGlPageSet pages;
    const uint32_t basePage = (tex0.cbp >> 5u) & (kGsTotalPages - 1u);
    pages.Set(basePage);
    if (tex0.csm != 0u)
    {
        pages.Set((basePage + 1u) & (kGsTotalPages - 1u));
    }
    return pages;
}

float ComputeZScaleForPsm(uint8_t zpsm) noexcept
{
    switch (zpsm)
    {
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return 1.0f / 65535.0f;
    case GS_PSM_Z24:
        return 1.0f / 16777215.0f;
    case GS_PSM_Z32:
    default:
        return 1.0f / 4294967295.0f;
    }
}
} // namespace

// -----------------------------------------------------------------------------
// 构造 / 析构
// -----------------------------------------------------------------------------
GSGlHwBackend::GSGlHwBackend()
    : GSGlHwBackend(LoadGSGlConfigFromEnv())
{
}

GSGlHwBackend::GSGlHwBackend(const GSGlConfig &config)
    : cpu_(std::make_unique<GSCpuBackend>()),
      cfg_(config)
{
}

GSGlHwBackend::~GSGlHwBackend()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 销毁顺序：先标记停止硬件并排空队列，再按反向依赖依次释放 GL 子系统，绝不在持锁时 join 外部线程
    glReady_ = false;
    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
    pending_.reset();
}

// -----------------------------------------------------------------------------
// 1. Initialize
// -----------------------------------------------------------------------------
void GSGlHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    hostVram_ = vram;
    vramSize_ = vramSize;
    glReady_ = false;
    deviceLost_ = false;
    activeGlVersionPacked_ = 0u;
    activePathMode_ = GSGlPathMode::CpuFallback;
    texCacheEpoch_ = 1u;
    vramWriteEpoch_ = 1u;
    presentFrameCounter_ = 0u;
    diag_ = GSGlDiagnosticsSnapshot{};

    if (!cpu_)
    {
        cpu_ = std::make_unique<GSCpuBackend>();
    }
    cpu_->Initialize(vram, vramSize);

    // 清理可能存在的旧 GL 子系统实例，不留半初始化对象
    if (shaders_) { shaders_->Shutdown(); shaders_.reset(); }
    if (ring_) { ring_->Shutdown(); ring_.reset(); }
    if (vram_) { vram_->Shutdown(); vram_.reset(); }
    if (ctx_) { ctx_->Shutdown(); ctx_.reset(); }
    clut_.reset();
    pending_.reset();

    if (hostVram_ == nullptr || vramSize_ < kGsVramSizeBytes)
    {
        OnDeviceLostLocked("invalid host VRAM buffer");
        return;
    }

    ctx_ = std::make_unique<GSGlDevice>();
    if (!ctx_->Initialize(cfg_))
    {
        OnDeviceLostLocked("GSGlDevice::Initialize failed");
        return;
    }

    vram_ = std::make_unique<GSGlVram>();
    if (!vram_->Initialize(*ctx_, cfg_, hostVram_, vramSize_))
    {
        OnDeviceLostLocked("GSGlVram::Initialize failed");
        return;
    }

    ring_ = std::make_unique<GSGlRingBuffer>();
    if (!ring_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlRingBuffer::Initialize failed");
        return;
    }

    shaders_ = std::make_unique<GSGlShaders>();
    if (!shaders_->Initialize(*ctx_, cfg_))
    {
        OnDeviceLostLocked("GSGlShaders::Initialize failed");
        return;
    }

    clut_ = std::make_unique<GSGlClutCache>();
    clut_->Reset();

    pending_ = std::make_unique<GSGlBatchQueue>();
    pending_->maxVertices = cfg_.maxBatchVertices;
    pending_->vertices.reserve(std::min<uint32_t>(cfg_.maxBatchVertices, 4096u));

    glReady_ = true;
    deviceLost_ = false;
    activeGlVersionPacked_ = ctx_->Caps().PackedVersion();
    activePathMode_ = (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore && shaders_->HasImageStoreProgram())
                          ? GSGlPathMode::Image43
                          : GSGlPathMode::Fbo33;
}

// -----------------------------------------------------------------------------
// 2. Reset
// -----------------------------------------------------------------------------
void GSGlHwBackend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        pending_->ResetQueue();
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->Reset();
            ring_->Reset();
            shaders_->InvalidateUniformCache();
            clut_->Reset();
        }
        else
        {
            OnDeviceLostLocked("Reset MakeCurrent failed");
        }
    }

    // 粘性 deviceLost_ 不因 Reset() 复活；始终同步重置 CPU 回退后端
    ++texCacheEpoch_;
    ++vramWriteEpoch_;
    presentFrameCounter_ = 0u;
    cpu_->Reset();
}

// -----------------------------------------------------------------------------
// 3. Submit
// -----------------------------------------------------------------------------
void GSGlHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 回退委托规则：未就绪或设备已粘性丢失 -> 直接透传 cpu_
    if (IsFallbackOnlyLocked())
    {
        cpu_->Submit(batch);
        return;
    }

    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_);
    if (!eval.accepted)
    {
        if (eval.rejectReason == GSGlRejectReason::CulledByScissor)
        {
            if (cfg_.enableDiagnostics)
            {
                ++pending_->stats.culledPrims;
                ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
            }
            return;
        }

        // 不支持的图元/状态：先冲刷已累积的 GL 批次，仅拉回受影响目标页，再保序回退 cpu_
        if (cfg_.enableDiagnostics)
        {
            ++diag_.cpuFallbackPrims;
            ++pending_->stats.fallbackBatches;
            ++diag_.rejectCounts[static_cast<size_t>(eval.rejectReason)];
        }

        if (pending_->active)
        {
            FlushPendingLocked();
            if (IsFallbackOnlyLocked())
            {
                cpu_->Submit(batch);
                return;
            }
        }

        const GSGlPageSet fallbackPages = ComputeFallbackTargetPages(batch);
        if (vram_->HasGpuDirtyOverlap(fallbackPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(fallbackPages);
            }
            else
            {
                OnDeviceLostLocked("Submit fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }

        cpu_->Submit(batch);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(fallbackPages);
            ++vramWriteEpoch_;
        }
        return;
    }

    // 准入放行：检查是否可并入当前同态批次（硬件 FBO 路径不因 bbox 重叠拆批）
    if (!pending_->CanAppend(eval, vram_->ActiveWriteMode()))
    {
        if (cfg_.enableDiagnostics && pending_->active)
        {
            if (pending_->key != eval.key)
            {
                ++pending_->stats.stateChangeFlushes;
            }
            else if (vram_->ActiveWriteMode() == GSGlWriteMode::ImageStore)
            {
                ++pending_->stats.softConflictSplits;
            }
        }
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->Submit(batch);
            return;
        }
    }

    pending_->Append(eval);
    if (cfg_.enableDiagnostics)
    {
        ++diag_.gpuAcceptedPrims;
    }
}

// -----------------------------------------------------------------------------
// 4. LoadClut
// -----------------------------------------------------------------------------
void GSGlHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->LoadClut(tex0, texclut);
        return;
    }

    const GSGlPageSet clutSrcPages = ComputeClutSourcePages(tex0);
    // 若当前待提交批启用了纹理采样，或 CLUT 源页存在 GPU 未回写脏页，先排空批次
    if (pending_->active && (pending_->key.tme != 0u || pending_->touchedPages.Intersects(clutSrcPages)))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(clutSrcPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(clutSrcPages);
        }
        else
        {
            OnDeviceLostLocked("LoadClut PullGpuPagesToHost MakeCurrent failed");
            cpu_->LoadClut(tex0, texclut);
            return;
        }
    }

    // 更新 CPU 权威 CLUT 并解码至 GL 256x1 RGBA8 槽（递增 clutEpoch_，不重解码 R8 索引纹理）
    cpu_->LoadClut(tex0, texclut);
    clut_->DecodeFromHostVram(hostVram_, vramSize_, tex0, texclut);
    vram_->UpdateClut(tex0, texclut, clut_->rgba256.data());
}

// -----------------------------------------------------------------------------
// 5. BeginTransfer
// -----------------------------------------------------------------------------
void GSGlHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->BeginTransfer(command);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->BeginTransfer(command);
            return;
        }
    }

    const uint32_t w = command.trxreg.rrw;
    const uint32_t h = command.trxreg.rrh;

    // 方向 1=Local->Host, 2=Local->Local 需要先确保源页已从 GPU 同步回 hostVram_
    if ((command.direction == 1u || command.direction == 2u) && w > 0u && h > 0u)
    {
        const GSGlPageSet srcPages = ComputeGsPagesForRect(
            command.bitbltbuf.sbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.sbw),
            command.bitbltbuf.spsm,
            command.trxpos.ssax,
            command.trxpos.ssay,
            static_cast<uint32_t>(command.trxpos.ssax) + w,
            static_cast<uint32_t>(command.trxpos.ssay) + h);

        if (vram_->HasGpuDirtyOverlap(srcPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(srcPages);
            }
            else
            {
                OnDeviceLostLocked("BeginTransfer PullGpuPagesToHost MakeCurrent failed");
                cpu_->BeginTransfer(command);
                return;
            }
        }
    }

    // 方向 0=Host->Local, 2=Local->Local 登记目标页区间
    GSGlPageSet dstPages{};
    if ((command.direction == 0u || command.direction == 2u) && w > 0u && h > 0u)
    {
        dstPages = ComputeGsPagesForRect(
            command.bitbltbuf.dbp * 32u,
            std::max<uint32_t>(1u, command.bitbltbuf.dbw),
            command.bitbltbuf.dpsm,
            command.trxpos.dsax,
            command.trxpos.dsay,
            static_cast<uint32_t>(command.trxpos.dsax) + w,
            static_cast<uint32_t>(command.trxpos.dsay) + h);
    }

    clut_->activeTransfer = command;
    clut_->activeTransferDstPages = dstPages;
    clut_->transferActive = (command.direction == 0u);

    // 委托 CPU 后端执行精确传输簿记与 Local->Local/Local->Host 队列维护
    cpu_->BeginTransfer(command);

    if (command.direction == 2u && dstPages.Any())
    {
        vram_->MarkHostDirtyPages(dstPages);
        ++vramWriteEpoch_;
    }
}

// -----------------------------------------------------------------------------
// 6. UploadImage
// -----------------------------------------------------------------------------
void GSGlHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->UploadImage(data, sizeBytes);
        return;
    }

    if (pending_->active)
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->UploadImage(data, sizeBytes);
            return;
        }
    }

    // 由 cpu_->UploadImage 按 PS2 格式精确写入 hostVram_，避免整块 4 MiB 冗余拷贝
    cpu_->UploadImage(data, sizeBytes);

    if (clut_->transferActive && clut_->activeTransferDstPages.Any())
    {
        vram_->MarkHostDirtyPages(clut_->activeTransferDstPages);
    }
    else
    {
        vram_->MarkHostDirtyAll();
    }
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 7. Flush
// -----------------------------------------------------------------------------
void GSGlHwBackend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
            {
                // 仅推进命令队列，严禁在 Flush() 热路径调用 glFinish()
                ctx_->Procs().Flush();
            }
            else if (!guard.IsBound())
            {
                OnDeviceLostLocked("Flush MakeCurrent failed");
            }
        }
    }

    cpu_->Flush();
}

// -----------------------------------------------------------------------------
// 8. TextureFlush
// -----------------------------------------------------------------------------
void GSGlHwBackend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        // TEXFLUSH 绝不当 no-op：先排空待批，再推进纹理 epoch 强制后续采样同步写后读
        if (pending_->active)
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked())
        {
            ++texCacheEpoch_;
            vram_->OnTextureFlush();
        }
    }

    cpu_->TextureFlush();
}

// -----------------------------------------------------------------------------
// 9. Sync
// -----------------------------------------------------------------------------
void GSGlHwBackend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        cpu_->Sync(reason);
        return;
    }

    // 按 GSSyncReason 分级等待/排空：Presentation 不触发整块 4 MiB 回拷；
    // LocalToHost / DebugReadback / Finish / Reset 通过 per-RT fence resolve 脏页，不引入忙等自旋。
    if (reason == GSSyncReason::Presentation)
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound() && ctx_->Procs().Flush != nullptr)
        {
            ctx_->Procs().Flush();
        }
    }
    else
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullAllGpuDirtyToHost();
        }
        else
        {
            OnDeviceLostLocked("Sync PullAllGpuDirtyToHost MakeCurrent failed");
        }
    }

    cpu_->Sync(reason);
}

// -----------------------------------------------------------------------------
// 私有辅助：粘性状态判断、批提交冲刷、设备丢失清理、诊断输出
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsFallbackOnlyLocked() const noexcept
{
    return !glReady_ || deviceLost_ || !ctx_ || !ctx_->IsReady() || !vram_ || !ring_ || !shaders_ || !pending_;
}

void GSGlHwBackend::OnDeviceLostLocked(const char *reason) noexcept
{
    deviceLost_ = true;
    glReady_ = false;
    activePathMode_ = GSGlPathMode::CpuFallback;
    activeGlVersionPacked_ = 0u;

    if (pending_)
    {
        pending_->ResetQueue();
    }
    if (ctx_)
    {
        ctx_->MarkDeviceLost(reason);
    }
    if (shaders_)
    {
        shaders_->Shutdown();
        shaders_.reset();
    }
    if (ring_)
    {
        ring_->Shutdown();
        ring_.reset();
    }
    if (vram_)
    {
        vram_->Shutdown();
        vram_.reset();
    }
    if (ctx_)
    {
        ctx_->Shutdown();
        ctx_.reset();
    }
    clut_.reset();
}

void GSGlHwBackend::FlushPendingLocked() const
{
    if (IsFallbackOnlyLocked() || !pending_->active || pending_->vertices.empty())
    {
        return;
    }

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=runtime_loss
    if (cfg_.failTest == GSGlFailTest::RuntimeLoss && clut_ && !clut_->runtimeLossTriggered)
    {
        clut_->runtimeLossTriggered = true;
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("PS2X_GL_FAIL_TEST=runtime_loss");
        return;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("FlushPending MakeCurrent failed");
        return;
    }

    const GSGlBatchKey &k = pending_->key;
    const GSFrameReg frameReg{k.fbp, k.fbw, k.fpsm, k.fbmsk};
    const uint32_t minHeight = std::max<uint32_t>(static_cast<uint32_t>(k.scissorY1) + 1u, pending_->batchBbox.y1);

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(frameReg, minHeight);
    if (rt == nullptr)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("AcquireRenderTarget failed");
        return;
    }

    const GSZbufReg zbufReg{k.zbp, k.zpsm, k.zmask != 0u};
    const GSZbufReg *zbufPtr = (cfg_.enableDepthTest && k.zte != 0u) ? &zbufReg : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindRenderTargetForDraw failed");
        return;
    }

    GSGlResolvedTexture resolvedTex{};
    if (k.tme != 0u)
    {
        GSTex0Reg tex0{};
        tex0.tbp0 = k.tbp0;
        tex0.tbw = k.tbw;
        tex0.psm = k.tpsm;
        tex0.tw = k.tw;
        tex0.th = k.th;
        tex0.tcc = k.tcc;
        tex0.tfx = k.tfx;
        tex0.cbp = k.cbp;
        tex0.cpsm = k.cpsm;
        tex0.csm = k.csm;
        tex0.csa = k.csa;

        const GSTexaReg texa{k.ta0, k.aem != 0u, k.ta1};
        if (!vram_->ResolveAndBindTexture(tex0, texa, k.linearFilter != 0u, rt, resolvedTex))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ResolveAndBindTexture failed");
            return;
        }
    }

    // 1) 上传批顶点至环形 VBO（溢出时显式转入独立 drawSpillVbo_，绝不越界回绕）
    const uint32_t vertCount = static_cast<uint32_t>(pending_->vertices.size());
    GSGlRingSlice slice{};
    GSGlRingAllocStatus allocStatus =
        ring_->UploadVertices(pending_->vertices.data(), vertCount, GSGlRingBuffer::kMinAlignment, slice);
    if (allocStatus == GSGlRingAllocStatus::Overflow)
    {
        if (cfg_.enableDiagnostics)
        {
            ++pending_->stats.ringOverflows;
        }
        allocStatus = ring_->UploadSpill(GSGlRingPurpose::Draw,
                                         pending_->vertices.data(),
                                         vertCount * static_cast<uint32_t>(sizeof(GSGlVertex)),
                                         slice);
    }
    if (allocStatus != GSGlRingAllocStatus::Ok)
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("RingBuffer upload failed");
        return;
    }

    // 2) 设置批级 uniform（参数级去重）
    const GSGlDecodedClamp clampDec = DecodeGsClampReg(k.clamp);
    GSGlBatchUniformParams u{};
    u.rtWidth = static_cast<float>(rt->width);
    u.rtHeight = static_cast<float>(rt->height);
    // A2：xyoffset 12.4 定点 -> 像素（/16），由 VS 对顶点做减号扣减；与 CPU 后端同口径。
    u.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    u.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    u.fst = k.fst;
    u.tme = k.tme;
    u.texPathKind = static_cast<uint32_t>(resolvedTex.pathKind);
    u.filterLinear = k.linearFilter;
    u.tfx = k.tfx;
    u.tcc = k.tcc;
    u.wms = clampDec.wms;
    u.wmt = clampDec.wmt;
    u.ate = k.ate;
    u.atst = k.atst;
    u.aref = k.aref;
    u.afail = k.afail;
    u.fge = k.fge;
    u.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    u.enableDepth = (cfg_.enableDepthTest && k.zte != 0u) ? 1u : 0u;
    u.alphaScale2x = (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                      pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha)
                         ? 1u
                         : 0u;
    u.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    u.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    u.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    u.zScale = ComputeZScaleForPsm(k.zpsm);
    u.fbpBlocks = k.fbp * 32u;
    u.fbwUnits = k.fbw;
    u.fpsm = k.fpsm;

    const GSGlWriteMode writeMode = vram_->ActiveWriteMode();
    if (writeMode == GSGlWriteMode::ImageStore)
    {
        if (!vram_->BindVramForImageStore(0u))
        {
            const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindVramForImageStore failed");
            return;
        }
    }

    if (!shaders_->BindAndApplyUniforms(clut_->stateTracker, writeMode, u))
    {
        const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("BindAndApplyUniforms failed");
        return;
    }

    // 3) 参数级去重应用固定管线状态并提交单次 DrawArrays
    const GSGlProcs &gl = ctx_->Procs();
    const GSGlInt scX = static_cast<GSGlInt>(k.scissorX0);
    const GSGlInt scY = static_cast<GSGlInt>(k.scissorY0);
    const GSGlSizei scW = static_cast<GSGlSizei>(k.scissorX1 >= k.scissorX0 ? (k.scissorX1 - k.scissorX0 + 1u) : 0u);
    const GSGlSizei scH = static_cast<GSGlSizei>(k.scissorY1 >= k.scissorY0 ? (k.scissorY1 - k.scissorY0 + 1u) : 0u);

    clut_->stateTracker.SetViewport(gl, 0, 0, static_cast<GSGlSizei>(rt->width), static_cast<GSGlSizei>(rt->height));
    clut_->stateTracker.SetScissor(gl, true, scX, scY, scW, scH);
    clut_->stateTracker.SetCullDisabled(gl);
    clut_->stateTracker.SetColorMask(gl, pending_->colorMaskBits);
    clut_->stateTracker.SetBlend(gl, pending_->blend);
    if (!cfg_.enableDepthTest || k.zte == 0u)
    {
        clut_->stateTracker.SetDepthDisabled(gl);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);

    if (cfg_.enableDiagnostics)
    {
        ++diag_.batchesSubmitted;
        diag_.totalVerticesSubmitted += vertCount;
        ++pending_->stats.batchesFlushed;
        pending_->stats.primsMerged += pending_->primCount;
    }

    pending_->ResetQueue();
}

void GSGlHwBackend::MaybeEmitDiagnosticsLocked() const
{
    if (!cfg_.enableDiagnostics || cfg_.diagnosticsIntervalFrames == 0u)
    {
        return;
    }
    if ((presentFrameCounter_ % cfg_.diagnosticsIntervalFrames) != 0u)
    {
        return;
    }
    const double avgBatch = (diag_.batchesSubmitted > 0u)
                                ? (static_cast<double>(pending_->stats.primsMerged) /
                                   static_cast<double>(diag_.batchesSubmitted))
                                : 0.0;
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
}

#include <chrono>

namespace
{
struct GSGlDisplayRect
{
    GSFrameReg source{};
    uint32_t displayFbp = 0u;
    uint32_t width = 640u;
    uint32_t height = 448u;
    bool usedPreferred = false;
};

void DecodeDisplayRegDims(uint64_t displayReg, uint32_t fallbackW, uint32_t &outW, uint32_t &outH) noexcept
{
    const uint32_t magh = static_cast<uint32_t>((displayReg >> 23u) & 0xFull) + 1u;
    const uint32_t magv = static_cast<uint32_t>((displayReg >> 27u) & 0x3ull) + 1u;
    const uint32_t dw = static_cast<uint32_t>((displayReg >> 32u) & 0xFFFull) + 1u;
    const uint32_t dh = static_cast<uint32_t>((displayReg >> 44u) & 0x7FFull) + 1u;

    uint32_t w = (magh > 0u) ? (dw / magh) : 0u;
    uint32_t h = (magv > 0u) ? (dh / magv) : 0u;
    if (w < 64u || w > 1280u)
    {
        w = std::clamp(fallbackW, 64u, 1280u);
    }
    if (h < 64u || h > 1024u)
    {
        h = 448u;
    }
    outW = w;
    outH = h;
}

GSFrameReg DecodeDispfbReg(uint64_t dispfb) noexcept
{
    GSFrameReg f{};
    f.fbp = static_cast<uint32_t>(dispfb & 0x1FFull);
    f.fbw = static_cast<uint32_t>((dispfb >> 9u) & 0x3Full);
    f.psm = static_cast<uint8_t>((dispfb >> 15u) & 0x1Full);
    f.fbmsk = 0u;
    if (f.fbw == 0u)
    {
        f.fbw = 10u; // 640px 保底步长
    }
    return f;
}

GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

std::string ReadEnvLower(const char *name)
{
    std::string raw;
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
    {
        raw.assign(buf);
        std::free(buf);
    }
#else
    if (const char *v = std::getenv(name); v != nullptr)
    {
        raw.assign(v);
    }
#endif
    for (char &c : raw)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return raw;
}
} // namespace

// -----------------------------------------------------------------------------
// 10. Present
// -----------------------------------------------------------------------------
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧（无 GPU 脏页）-> 零 GPU 读回，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：显示区同时存在 GPU 渲染与 CPU 回退图元，或关闭了 PBO 读回 ->
    // 仅拉回显示矩形相交页到 hostVram_（不拉整块 4 MiB），再由 cpu_ 产出混合后完整画面
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 仅异步读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割上一帧 PBO，再提交本帧显示矩形的异步 PBO ReadPixels + FenceSync
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 首帧或上一帧未完成且未开启非阻塞复帧时，等待当前槽围栏以保证画面有效
        if (!harvested && submitted && !cfg_.pboNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
    }

    // frameWall 时间戳严格打在 pull/收割完成之后（对照 R2-27）
    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 若非阻塞模式下首帧尚未收割到 PBO，安全回退到 cpu_->Present
    return cpu_->Present(request);
}

// -----------------------------------------------------------------------------
// 11. ClearFramebuffer
// -----------------------------------------------------------------------------
bool GSGlHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    // 先排空待批，严格保持 Clear 与前后图元的顺序语义
    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const uint32_t x0 = context.scissor.x0;
    const uint32_t y0 = context.scissor.y0;
    const uint32_t x1 = static_cast<uint32_t>(context.scissor.x1) + 1u;
    const uint32_t y1 = static_cast<uint32_t>(context.scissor.y1) + 1u;
    if (x1 <= x0 || y1 <= y0)
    {
        return true;
    }

    const GSGlPageSet clearPages = ComputeGsPagesForRect(context.frame.fbp * 32u,
                                                         std::max(1u, context.frame.fbw),
                                                         context.frame.psm,
                                                         x0,
                                                         y0,
                                                         x1,
                                                         y1);

    const bool hwClearSupported =
        (context.frame.psm == GS_PSM_CT32 || context.frame.psm == GS_PSM_CT24) &&
        (context.frame.fbmsk == 0u);

    if (!hwClearSupported)
    {
        if (vram_->HasGpuDirtyOverlap(clearPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(clearPages);
            }
            else
            {
                OnDeviceLostLocked("ClearFramebuffer fallback MakeCurrent failed");
            }
        }
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        if (!IsFallbackOnlyLocked())
        {
            vram_->MarkHostDirtyPages(clearPages);
            ++vramWriteEpoch_;
        }
        return ok;
    }

    GSGlScopedMakeCurrent guard(*ctx_);
    if (!guard.IsBound())
    {
        OnDeviceLostLocked("ClearFramebuffer MakeCurrent failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    GSGlRenderTarget *rt = vram_->AcquireRenderTarget(context.frame, y1);
    if (rt == nullptr)
    {
        vram_->PullGpuPagesToHost(clearPages);
        const bool ok = cpu_->ClearFramebuffer(context, rgba);
        vram_->MarkHostDirtyPages(clearPages);
        ++vramWriteEpoch_;
        return ok;
    }

    // 深度清理由 ZBP 拥有：若启用了硬件深度，则按 context.zbuf.zbp 绑定对应深度纹理一并清零
    const GSZbufReg *zbufPtr = cfg_.enableDepthTest ? &context.zbuf : nullptr;
    if (!vram_->BindRenderTargetForDraw(*rt, zbufPtr))
    {
        OnDeviceLostLocked("ClearFramebuffer BindRenderTargetForDraw failed");
        return cpu_->ClearFramebuffer(context, rgba);
    }

    const GSGlProcs &gl = ctx_->Procs();
    const float r = static_cast<float>(rgba & 0xFFu) * (1.0f / 255.0f);
    const float g = static_cast<float>((rgba >> 8u) & 0xFFu) * (1.0f / 255.0f);
    const float b = static_cast<float>((rgba >> 16u) & 0xFFu) * (1.0f / 255.0f);
    const float a = static_cast<float>((rgba >> 24u) & 0xFFu) * (1.0f / 255.0f);

    gl.Enable(gs_gl_const::kScissorTest);
    gl.Scissor(static_cast<GSGlInt>(x0),
               static_cast<GSGlInt>(y0),
               static_cast<GSGlSizei>(x1 - x0),
               static_cast<GSGlSizei>(y1 - y0));
    gl.ColorMask(1u, 1u, 1u, (context.frame.psm == GS_PSM_CT32) ? 1u : 0u);
    gl.ClearColor(r, g, b, a);

    GSGlBitfield clearMask = gs_gl_const::kColorBufferBit;
    if (zbufPtr != nullptr)
    {
        gl.DepthMask(1u);
        clearMask |= gs_gl_const::kDepthBufferBit;
    }
    gl.Clear(clearMask);

    // 失效参数级状态跟踪器，避免后续 Draw 沿用 Clear 的 scissor/colorMask
    clut_->stateTracker.InvalidateAll();
    vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1);
    return true;
}

// -----------------------------------------------------------------------------
// 12. ConsumeLocalToHostBytes
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked() && pending_->active)
    {
        FlushPendingLocked();
    }
    // BeginTransfer(direction==1) 已按精确源页集拉回 hostVram_，此处由 cpu_ 消费字节队列
    return cpu_->ConsumeLocalToHostBytes(dst, maxBytes);
}

// -----------------------------------------------------------------------------
// 13. ReadVram (const)
// -----------------------------------------------------------------------------
uint32_t GSGlHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (!IsFallbackOnlyLocked())
    {
        const GSGlPageSet pixelPage = ComputeGsPagesForRect(
            base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

        if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
        {
            FlushPendingLocked();
        }
        if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(pixelPage))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                // 经 per-RT fence + staging PBO 仅 resolve 命中页至 hostVram_
                vram_->PullGpuPagesToHost(pixelPage);
            }
        }
    }

    return cpu_->ReadVram(psm, base, bw, x, y);
}

// -----------------------------------------------------------------------------
// 14. WriteVram
// -----------------------------------------------------------------------------
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    if (pending_->active && pending_->touchedPages.Intersects(pixelPage))
    {
        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    if (vram_->HasGpuDirtyOverlap(pixelPage))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(pixelPage);
        }
        else
        {
            OnDeviceLostLocked("WriteVram PullGpuPagesToHost MakeCurrent failed");
            cpu_->WriteVram(psm, base, bw, x, y, value);
            return;
        }
    }

    cpu_->WriteVram(psm, base, bw, x, y, value);
    // 严格按精确单页标脏，绝不整行/整帧标脏
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}

// -----------------------------------------------------------------------------
// 15. SnapshotVram (const)
// -----------------------------------------------------------------------------
void GSGlHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    // 与 Present 仅局部读回显示矩形不同，SnapshotVram 要求完整 4 MiB VRAM 一致：
    // 先冲刷待批，再将所有含 GPU 脏页的 RT 经 fence resolve 回 hostVram_。
    if (!IsFallbackOnlyLocked())
    {
        FlushPendingLocked();
        if (!IsFallbackOnlyLocked())
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullAllGpuDirtyToHost();
            }
        }
    }

    cpu_->SnapshotVram(out);
}

// -----------------------------------------------------------------------------
// 16. GetTransferSnapshot (const)
// -----------------------------------------------------------------------------
GSTransferSnapshot GSGlHwBackend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_->GetTransferSnapshot();
}

// -----------------------------------------------------------------------------
// 非虚公有辅助方法
// -----------------------------------------------------------------------------
bool GSGlHwBackend::IsHardwareActive() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return !IsFallbackOnlyLocked();
}

bool GSGlHwBackend::IsDeviceLost() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return deviceLost_;
}

uint32_t GSGlHwBackend::GetActiveGlVersionPacked() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activeGlVersionPacked_;
}

GSGlPathMode GSGlHwBackend::GetActivePathMode() const noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return activePathMode_;
}

const GSGlConfig &GSGlHwBackend::GetConfig() const noexcept
{
    return cfg_;
}

GSGlDiagnosticsSnapshot GSGlHwBackend::GetDiagnosticsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    GSGlDiagnosticsSnapshot snap = diag_;
    if (vram_)
    {
        const GSGlVramStats &vs = vram_->Stats();
        snap.pboReadbackCount = vs.pboReadbacks;
        snap.pboSyncWaitCount = vs.pboSyncWaits;
        snap.vramUploadBytes = vs.hostToGpuBytes;
        snap.vramReadbackBytes = vs.gpuToHostBytes;
    }
    return snap;
}

void GSGlHwBackend::ResetDiagnostics()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    diag_ = GSGlDiagnosticsSnapshot{};
    if (vram_)
    {
        vram_->ResetStats();
    }
    if (ring_)
    {
        ring_->ResetStats();
    }
    if (pending_)
    {
        pending_->stats = GSGlBatchStats{};
    }
}

void GSGlHwBackend::SetCpuRasterThreads(uint32_t threads)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 若仓库 GSCpuBackend 暴露线程数设置接口，在此透传；默认保持无副作用安全调用
    (void)threads;
}

void GSGlHwBackend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    // 本后端经 GSPresentationRequest 取得显示源帧，不持有 GSRegisters 指针；
    // 保留与 CPU/DX11 后端一致的前端绑定入口，当前无额外副作用。
    (void)regs;
}

// -----------------------------------------------------------------------------
// 工厂入口：env PS2X_GS_BACKEND=cpu|dx11|gl（别名 PS2X_GS_GL=1 / PS2X_GL=1）
// 默认 OFF（未设置时返回 GSCpuBackend）；GL 初始化失败时 GSGlHwBackend 内部粘性回退 cpu_
// -----------------------------------------------------------------------------
bool ShouldSelectGSGlHwBackendFromEnv()
{
    const std::string backend = ReadEnvLower("PS2X_GS_BACKEND");
    if (!backend.empty())
    {
        return (backend == "gl" || backend == "opengl");
    }
    const std::string alias1 = ReadEnvLower("PS2X_GS_GL");
    if (alias1 == "1" || alias1 == "true" || alias1 == "on")
    {
        return true;
    }
    const std::string alias2 = ReadEnvLower("PS2X_GL");
    if (alias2 == "1" || alias2 == "true" || alias2 == "on")
    {
        return true;
    }
    return false;
}

std::unique_ptr<GSRasterBackend> CreateGSGlHwBackendFromEnv()
{
    if (!ShouldSelectGSGlHwBackendFromEnv())
    {
        return std::make_unique<GSCpuBackend>();
    }
    return std::make_unique<GSGlHwBackend>(LoadGSGlConfigFromEnv());
}
----- END FILE -----


## 请逐条定位并回答

1. **闭环失败点判定**：对照上面源码，指出自检为何只到 `[gs:prim]` 就没下文。候选清单逐项给结论（是/否/存疑），并引用代码行：
   - a) 准入拒绝（ztst 位提取位置、zmask/zte 极性、psm/scissor/图元类型门）；
   - b) FBO 未建 / 未绑 / 未 complete；
   - c) ReadPixels 到 PBO 后未 Map、未回收；
   - d) swizzle 写回地址错误（fbw 单位、行步长、y 翻转、CT16/CT24/CT32 编码）；
   - e) Present 取错源（直接退 CPU 路径、显示矩形未覆盖三角、GPU 脏页未拉回 host）；
   - f) ReadVram 委托 cpu_ 后，GPU 回写对 host VRAM 不可见（时序/epoch/脏页标记）；
   - g) 自检 include 的是老骨架 `GSGlBackend`，而非 glhw `GSGlHwBackend`：env 选择路径与工厂函数现状（`CreateGSGlHwBackendFromEnv` / `ShouldSelectGSGlHwBackendFromEnv`）实际指向谁？老骨架是否已不在选择链上？

2. **可直接测真后端的完整自检代码**：给出新的独立自检（不进运行时构建，风格同 `gl_selfcheck2.cpp`），直接实例化 `GSGlHwBackend`（必要时显式构造 `GSGlConfig` 打开诊断），流程必须是：
   - `Initialize(vram, size)`；未就绪/设备丢失时打印 FALLBACK 并以 0 退出；
   - 提交同一纯色三角（坐标、颜色、scissor、ztst=Always、fbw 口径写清楚；若 fbw=1 与三角坐标 100..140 不匹配，说明 PS2 fbw 单位与应取宽度，给出正确取值）；
   - `Flush()` → `Present(req)`；
   - 经 `ReadVram(CT32, fbp, fbw, x, y)` 反读 120,120 附近像素做颜色校验（容差口径写明），并在自检内直接用 GSMem `ReadCT32` 读同一 host VRAM 交叉核对；
   - 打印诊断快照（gpuAcceptedPrims / cpuFallbackPrims / batchesSubmitted / rejectCounts），输出 PASS/FAIL 与退出码；
   - 覆盖两种读回路径：显示区完全 GPU 持有（PBO 路径）与混合回退（PullGpuPagesToHost 路径）下的校验口径。
   给出完整 `.cpp` 文件（含 include、main、校验函数），不要省略。

3. **glhw 闭环回写最小修正**：基于源码审查，列出 glhw 在"GPU 渲染 → 回写 host VRAM → ReadVram/SnapshotVram 可读"链路上尚缺或口径错误的点（深度附件同步、脏页标记、PBO 收割时机、ReadVram 拉回、CT32/CT24/CT16 swizzle 写回）。每条给：问题定位、最小补丁（函数级完整片段，标明落点文件/函数）、默认开关/env 名；若某条链路现状已正确，明确写"现状正确，无需改"。

注意：老骨架 `gs/gl/` 的 ztst 提取 `(test >> 4) & 3` 与 glhw `(test >> 17) & 3` 不一致，需明确哪个是 PS2 硬件正确口径、骨架那处是否为 bug。

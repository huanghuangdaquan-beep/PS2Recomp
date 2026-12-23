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


# Q8（R6-D10）glhw 五段补丁：FBO 深度/host Z、纹理增量上传、非阻塞 PBO、隐藏 HGLRC+互斥、GPU ABE

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 配置现状（`gs_gl_config.cpp:122-125`）：`enablePboReadback` 默认 true；`pboNonBlocking=0`；`enablePersistentRing=0`；`enableDepthTest=0`；未见增量纹理上传、隐藏上下文复用、GPU ABE 混合的独立配置项。
- 已有底座：
  - `gs_gl_device.cpp:226-233` RAII 上下文绑定守卫（`GSGlScopedMakeCurrent`）；`:430-460` `MakeCurrentInternal`；`:505` offscreen hidden window 兜底；`:574` dummyRc；`:722-744` offscreen WGL Core context；`:854/858` `glFramebufferTexture2D`/`glFenceSync` 函数指针。
  - `gs_gl_hw_backend.cpp:1092` 双 PBO + `GL_SYNC_FENCE` 异步读回显示矩形；`gs_gl_vram.h:22` FboBlit 枚举。
- 上游 GL 能力分级：4.6→4.3 逐级尝试，GLSL 430，拿不到硬件渲染器降级软件光栅兜底；目标机 HD4400（GL 4.3，驱动 20.19.15.4531）。
- round5 Q5 五段裁决（参考回执 `reply_05.md`）：
  - a) FBO 深度附件与 host Z：深度脏页与颜色页集分开追踪；槽复用/换帧前把 Z 回读 host；深度测试/附件在状态切换、回读、Present、设备丢失路径按序解绑；未完成整数 Z 归一化/反深度前，GEQUAL/GREATER/NEVER 维持拒绝。
  - b) 纹理增量上传：脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效；页集来源/清位不破坏现有非索引镜像路径。
  - c) 非阻塞 PBO 双槽流水：`glFenceSync` + `GetSynciv` 非阻塞探测；首帧/槽未就绪回退 CPU 不读空；阻塞与回放比对路径强制同步（`glWaitSync`）；fence 清理/设备丢失粘性；`pboNonBlocking` 口径。
  - d) 隐藏窗口 HGLRC + 互斥：保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；上下文属性与 device 初始化对齐。
  - e) ABE 走 GPU：现状已部分支持（5 种组合映射 + tcc=0 顶点 Alpha / tcc=1 纹理 Alpha + `0x80==1.0`）；3 处缺陷：`fix>0x80` 静默截断（须 Unsupported 回退）、单源混合污染 FBO Alpha（可选双源 `o_blendAlpha` 根治）、可精确硬件化组合覆盖不足；完整 `(A,B,C,D)→GL eq/src/dst` 支持表与回退表（C=1 Ad、fix>0x80、双倍项、PABE/FBA 回退）。

## 要回答的问题（五段逐段独立：开关默认 0、最小验收用例、回退判据；先结论后完整代码）

### 段 a) FBO 深度附件 / host Z 跟踪
- 按 ZBP 建深度纹理；ATE/ZTEST 走真实深度；深度脏页与颜色页集分开追踪；槽复用/换帧前 Z 回读 host；状态切换/回读/Present/设备丢失路径的附件解绑顺序。
- 维持拒绝口径：整数 Z 归一化/反深度未完成前，GEQUAL/GREATER/NEVER 不解锁；列出当前仍回退 CPU 的深度组合。
- 开关 `PS2X_GL_FBO_DEPTH` 默认 0。

### 段 b) 纹理增量上传
- 脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效；页集来源/清位不破坏现有非索引镜像路径。
- 开关 `PS2X_GL_TEX_INCREMENTAL` 默认 0。

### 段 c) 非阻塞 PBO 双槽流水
- `glFenceSync` + `GetSynciv` 非阻塞探测；首帧/槽未就绪回退 CPU 不读空；阻塞与回放比对路径强制 `glWaitSync`；fence 清理/设备丢失粘性；与现有 `enablePboReadback`/`pboNonBlocking` 的关系。
- 开关 `PS2X_GL_PBO_NONBLOCKING` 默认 0（沿用既有 `pboNonBlocking`）。

### 段 d) 隐藏窗口 HGLRC + 互斥
- 复用离屏上下文，绑定/释放加锁，替代每帧 MakeCurrent 抖动；保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；上下文属性与 device 初始化对齐。
- EE/GS/Vif1Worker 多线程下绑定守卫与锁顺序，避免持锁 join 死锁（R2-46）。
- 开关 `PS2X_GL_HIDDEN_RC` 默认 0。

### 段 e) GPU ABE 混合
- 完整 `(A,B,C,D)→GL blend equation/src/dst` 支持表；可映射子集清单；必须回退 CPU 的组合（C=1 Ad、fix>0x80、双倍项、PABE/FBA）；`fix>0x80` 不再静默截断，走 Unsupported 回退；单源混合污染 FBO Alpha 的处理（可选双源 `o_blendAlpha`，注明 GL 4.3/HD4400 双源可用性）。
- 开关 `PS2X_GL_GPU_ABE` 默认 0。

### 公共要求
- 每段给：最小验收用例（GL 4.6/4.3 两级驱动观察点）、回退判据、风险（驱动差异、深度/混合映射错致色偏或遮挡错误、上下文线程归属）。
- config 增补字段定义、env 名、默认值、读取落点（`gs_gl_config.h`/`gs_gl_config.cpp`）；所有新段默认关，旧路径零改动。
- 顺序建议：哪段风险最低应先做；五段之间依赖关系。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`glsl`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留能力探测与 CPU/旧路径回退。

## 现状源码与参考回执 FILE 块


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp -----
#include "runtime/gs/glhw/gs_gl_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace
{
std::string ToLowerAscii(const std::string &in)
{
    std::string out = in;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool GetEnvStr(const char *name, std::string &out)
{
    out.clear();
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return false;
    }
    out.assign(buf);
    std::free(buf);
    return !out.empty();
#else
    const char *v = std::getenv(name);
    if (v == nullptr || v[0] == '\0')
    {
        return false;
    }
    out.assign(v);
    return true;
#endif
}

bool GetEnvBool(const char *name, bool defaultVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    const std::string lower = ToLowerAscii(s);
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off")
    {
        return false;
    }
    return defaultVal;
}

uint32_t GetEnvU32(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    std::string s;
    if (!GetEnvStr(name, s))
    {
        return defaultVal;
    }
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
    {
        return defaultVal;
    }
    const uint32_t v = static_cast<uint32_t>(parsed);
    return std::clamp(v, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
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
} // namespace

GSGlConfig LoadGSGlConfigFromEnv()
{
    GSGlConfig cfg{};

    std::string pathStr;
    if (GetEnvStr("PS2X_GL_PATH", pathStr))
    {
        const std::string lower = ToLowerAscii(pathStr);
        if (lower == "auto")
        {
            cfg.requestedPath = GSGlPathMode::Auto;
        }
        else if (lower == "image43")
        {
            cfg.requestedPath = GSGlPathMode::Image43;
        }
        else
        {
            cfg.requestedPath = GSGlPathMode::Fbo33;
        }
    }

    const uint32_t ringMiB = GetEnvU32("PS2X_GL_RING_MB", 4u, 2u, 16u);
    cfg.ringBufferMiB = std::min(16u, RoundUpPow2(ringMiB));

    const uint32_t maxVerts = GetEnvU32("PS2X_GL_MAX_BATCH_VERTS", 12288u, 300u, 65532u);
    cfg.maxBatchVertices = (maxVerts / 3u) * 3u;

    cfg.enablePboReadback = GetEnvBool("PS2X_GL_PBO_READBACK", true);
    cfg.pboNonBlocking = GetEnvBool("PS2X_GL_PBO_NONBLOCK", false);
    cfg.enablePersistentRing = GetEnvBool("PS2X_GL_PERSISTENT_RING", false);
    cfg.enableDepthTest = GetEnvBool("PS2X_GL_ENABLE_DEPTH", false);

    cfg.enableDiagnostics = GetEnvBool("PS2X_GL_DIAG", false) || GetEnvBool("PS2X_GL_DEBUG", false);
    cfg.diagnosticsIntervalFrames = GetEnvU32("PS2X_GL_DIAG_INTERVAL", 120u, 10u, 3600u);

    std::string failStr;
    if (GetEnvStr("PS2X_GL_FAIL_TEST", failStr))
    {
        const std::string lower = ToLowerAscii(failStr);
        if (lower == "context")
        {
            cfg.failTest = GSGlFailTest::Context;
        }
        else if (lower == "shaders")
        {
            cfg.failTest = GSGlFailTest::Shaders;
        }
        else if (lower == "runtime_loss")
        {
            cfg.failTest = GSGlFailTest::RuntimeLoss;
        }
    }

    GetEnvStr("PS2X_GL_SHADER_DIR", cfg.shaderOverrideDir);
    return cfg;
}
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp -----
#include "gs_gl_device.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <GL/gl.h>
// winnt.h 把 MemoryBarrier 定义为 __faststorefence 宏；这里取消，避免把 procs_.MemoryBarrier 成员名展开。
#undef MemoryBarrier
#endif

namespace
{
#ifdef _WIN32
// WGL_ARB_create_context / WGL_ARB_create_context_profile 常量
constexpr int kWglContextMajorVersionArb = 0x2091;
constexpr int kWglContextMinorVersionArb = 0x2092;
constexpr int kWglContextFlagsArb = 0x2094;
constexpr int kWglContextProfileMaskArb = 0x9126;
constexpr int kWglContextCoreProfileBitArb = 0x00000001;
constexpr int kWglContextForwardCompatibleBitArb = 0x0002;
constexpr int kWglContextDebugBitArb = 0x0001;

// WGL_ARB_pixel_format / WGL_EXT_framebuffer_sRGB 常量
constexpr int kWglDrawToWindowArb = 0x2001;
constexpr int kWglSupportOpenGlArb = 0x2010;
constexpr int kWglDoubleBufferArb = 0x2011;
constexpr int kWglAccelerationArb = 0x2003;
constexpr int kWglFullAccelerationArb = 0x2027;
constexpr int kWglPixelTypeArb = 0x2013;
constexpr int kWglTypeRgbaArb = 0x202B;
constexpr int kWglColorBitsArb = 0x2014;
constexpr int kWglAlphaBitsArb = 0x201B;
constexpr int kWglDepthBitsArb = 0x2022;
constexpr int kWglFramebufferSrgbCapableArb = 0x20A9;

using PfnWglGetExtensionsStringArb = const char *(WINAPI *)(HDC);
using PfnWglGetExtensionsStringExt = const char *(WINAPI *)();
using PfnWglCreateContextAttribsArb = HGLRC(WINAPI *)(HDC, HGLRC, const int *);
using PfnWglChoosePixelFormatArb = BOOL(WINAPI *)(HDC, const int *, const FLOAT *, UINT, int *, UINT *);

constexpr wchar_t kOffscreenWindowClassName[] = L"PS2X_GS_GL_OFFSCREEN_WND_V1";

bool IsInvalidWglProc(void *p) noexcept
{
    const auto addr = reinterpret_cast<std::uintptr_t>(p);
    return addr == 0u || addr == 1u || addr == 2u || addr == 3u || addr == static_cast<std::uintptr_t>(-1);
}

bool EnsureOffscreenWindowClassRegistered() noexcept
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW existing{};
    if (GetClassInfoExW(hInst, kOffscreenWindowClassName, &existing) != 0)
    {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hInst;
    wc.lpszClassName = kOffscreenWindowClassName;
    if (RegisterClassExW(&wc) != 0)
    {
        return true;
    }
    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

HWND CreateHiddenWindow() noexcept
{
    if (!EnsureOffscreenWindowClassRegistered())
    {
        return nullptr;
    }
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    return CreateWindowExW(
        0,
        kOffscreenWindowClassName,
        L"ps2x_gs_gl_hidden",
        WS_POPUP,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        hInst,
        nullptr);
}
#endif

std::string ToLowerAscii(const char *s)
{
    if (s == nullptr)
    {
        return {};
    }
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool ReadEnvString(const char *name, std::string &out)
{
    out.clear();
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return false;
    }
    out.assign(buf);
    std::free(buf);
    return !out.empty();
#else
    const char *val = std::getenv(name);
    if (val == nullptr || val[0] == '\0')
    {
        return false;
    }
    out.assign(val);
    return true;
#endif
}

bool ReadEnvBool(const char *name, bool defaultValue)
{
    std::string val;
    if (!ReadEnvString(name, val))
    {
        return defaultValue;
    }
    const std::string lower = ToLowerAscii(val.c_str());
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on")
    {
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off")
    {
        return false;
    }
    return defaultValue;
}

bool HasExtensionToken(const std::string &extList, const char *target) noexcept
{
    if (extList.empty() || target == nullptr || target[0] == '\0')
    {
        return false;
    }
    const size_t targetLen = std::strlen(target);
    size_t pos = 0;
    while (pos < extList.size())
    {
        while (pos < extList.size() && extList[pos] == ' ')
        {
            ++pos;
        }
        const size_t start = pos;
        while (pos < extList.size() && extList[pos] != ' ')
        {
            ++pos;
        }
        if (pos - start == targetLen && extList.compare(start, targetLen, target) == 0)
        {
            return true;
        }
    }
    return false;
}

bool IsKnownSoftwareRenderer(const std::string &vendorLower, const std::string &rendererLower) noexcept
{
    if (vendorLower.empty() || rendererLower.empty())
    {
        return true;
    }
    if (rendererLower.find("gdi generic") != std::string::npos)
    {
        return true;
    }
    if (vendorLower.find("microsoft") != std::string::npos)
    {
        return true;
    }
    if (rendererLower.find("llvmpipe") != std::string::npos ||
        rendererLower.find("softpipe") != std::string::npos ||
        rendererLower.find("swrast") != std::string::npos ||
        rendererLower.find("swiftshader") != std::string::npos ||
        rendererLower.find("basic render driver") != std::string::npos)
    {
        return true;
    }
    return false;
}

template <typename FnPtr>
bool AssignProc(const GSGlDevice &device, const char *name, FnPtr &outFn) noexcept
{
    void *raw = device.ResolveGlProc(name);
    outFn = reinterpret_cast<FnPtr>(raw);
    return outFn != nullptr;
}
} // namespace

// -----------------------------------------------------------------------------
// GSGlScopedMakeCurrent
// -----------------------------------------------------------------------------
GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && changed_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, changed_);
    }
}

// -----------------------------------------------------------------------------
// GSGlDevice
// -----------------------------------------------------------------------------
GSGlDevice::~GSGlDevice()
{
    Shutdown();
}

bool GSGlDevice::Initialize(const GSGlConfig &config)
{
    Shutdown();

    // 一次性解析诊断与测试开关（默认全部 OFF；热路径不再扫描环境变量）
    debugEnabled_ = config.enableDiagnostics || ReadEnvBool("PS2X_GL_DEBUG", false);
    optInReuseCurrentContext_ = ReadEnvBool("PS2X_GL_REUSE_CURRENT_CTX", false);

    failContextTest_ = (config.failTest == GSGlFailTest::Context);
    failShadersTest_ = (config.failTest == GSGlFailTest::Shaders);

    std::string failTestEnv;
    if (ReadEnvString("PS2X_GL_FAIL_TEST", failTestEnv))
    {
        const std::string lower = ToLowerAscii(failTestEnv.c_str());
        if (lower == "context")
        {
            failContextTest_ = true;
        }
        else if (lower == "shaders")
        {
            failShadersTest_ = true;
        }
    }

    if (failContextTest_)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=context triggered; falling back to CPU backend.\n");
        }
        MarkDeviceLost("PS2X_GL_FAIL_TEST=context");
        return false;
    }

#ifndef _WIN32
    if (debugEnabled_)
    {
        std::fprintf(stderr, "[GS-GL] OpenGL WGL backend is only supported on Windows; falling back to CPU.\n");
    }
    MarkDeviceLost("non-Windows platform");
    return false;
#else
    opengl32Module_ = static_cast<void *>(LoadLibraryW(L"opengl32.dll"));
    if (opengl32Module_ == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to load opengl32.dll; falling back to CPU.\n");
        }
        MarkDeviceLost("LoadLibraryW(opengl32.dll) failed");
        return false;
    }

    ownerThreadId_ = std::this_thread::get_id();

    // 默认走独立离屏隐藏窗口 + wglCreateContextAttribsARB，避免跨线程/状态污染 raylib 主上下文；
    // 仅当用户显式开启 PS2X_GL_REUSE_CURRENT_CTX=1 时才尝试复用当前线程已绑定的上下文（未实测路径）。
    bool contextCreated = false;
    if (optInReuseCurrentContext_)
    {
        contextCreated = TryAdoptCurrentContext();
    }
    if (!contextCreated)
    {
        contextCreated = CreateOffscreenCoreContext();
    }

    if (!contextCreated)
    {
        CleanupPlatformHandles();
        MarkDeviceLost("WGL Core context creation failed");
        return false;
    }

    bool ok = false;
    {
        GSGlScopedMakeCurrent guard(*this);
        if (guard.IsBound() && LoadGlProcs() && ProbeCapabilities())
        {
            ok = caps_.SupportsGl33Baseline();
        }
    }

    if (!ok)
    {
        if (debugEnabled_)
        {
            LogCapabilities();
            std::fprintf(stderr, "[GS-GL] Hardware GL 3.3+ baseline check failed; cleaning up and falling back to CPU.\n");
        }
        CleanupPlatformHandles();
        caps_ = GSGlCaps{};
        procs_ = GSGlProcs{};
        MarkDeviceLost("GL 3.3+ hardware baseline or proc loading failed");
        return false;
    }

    glReady_ = true;
    deviceLost_.store(false, std::memory_order_release);
    if (debugEnabled_)
    {
        LogCapabilities();
    }
    return true;
#endif
}

void GSGlDevice::Shutdown() noexcept
{
    glReady_ = false;
    CleanupPlatformHandles();
    caps_ = GSGlCaps{};
    procs_ = GSGlProcs{};
    ownerThreadId_ = std::thread::id{};
}

void GSGlDevice::MarkDeviceLost(const char *reason) noexcept
{
    const bool alreadyLost = deviceLost_.exchange(true, std::memory_order_acq_rel);
    glReady_ = false;
    if (!alreadyLost && debugEnabled_ && reason != nullptr)
    {
        std::fprintf(stderr, "[GS-GL] Sticky device lost set (%s); delegating all future calls to GSCpuBackend.\n",
                     reason);
    }
}

bool GSGlDevice::CheckAndHandleContextLoss() noexcept
{
    if (!IsReady())
    {
        return true;
    }
    if (caps_.hasGraphicsResetStatus && procs_.GetGraphicsResetStatus != nullptr)
    {
        const GSGlEnum status = procs_.GetGraphicsResetStatus();
        if (status != gs_gl_const::kNoError)
        {
            MarkDeviceLost("glGetGraphicsResetStatus reported reset");
            return true;
        }
    }
    if (procs_.GetError != nullptr)
    {
        const GSGlEnum err = procs_.GetError();
        if (err == gs_gl_const::kContextLost || err == gs_gl_const::kOutOfMemory)
        {
            MarkDeviceLost(err == gs_gl_const::kContextLost ? "GL_CONTEXT_LOST" : "GL_OUT_OF_MEMORY");
            return true;
        }
    }
    return false;
}

void *GSGlDevice::ResolveGlProc(const char *name) const noexcept
{
#ifndef _WIN32
    (void)name;
    return nullptr;
#else
    if (name == nullptr || name[0] == '\0')
    {
        return nullptr;
    }
    void *p = reinterpret_cast<void *>(wglGetProcAddress(name));
    if (!IsInvalidWglProc(p))
    {
        return p;
    }
    if (opengl32Module_ != nullptr)
    {
        p = reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(opengl32Module_), name));
        if (p != nullptr)
        {
            return p;
        }
    }
    return nullptr;
#endif
}

bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

#ifndef _WIN32
    return false;
#else
    if (hdc_ == nullptr || hglrc_ == nullptr || deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        return true;
    }

    // 复用外部上下文（如 raylib 主上下文）时严禁跨线程窃取所有权
    if (!ownsContext_ && std::this_thread::get_id() != ownerThreadId_)
    {
        MarkDeviceLost("adopted external GL context accessed from non-owner thread");
        return false;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    outChanged = true;
    return true;
#endif
}

void GSGlDevice::RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept
{
#ifndef _WIN32
    (void)prevDc;
    (void)prevRc;
    (void)changed;
#else
    if (!changed)
    {
        return;
    }
    if (prevDc != nullptr && prevRc != nullptr)
    {
        wglMakeCurrent(static_cast<HDC>(prevDc), static_cast<HGLRC>(prevRc));
    }
    else
    {
        wglMakeCurrent(nullptr, nullptr);
    }
#endif
}

bool GSGlDevice::TryAdoptCurrentContext() noexcept
{
#ifndef _WIN32
    return false;
#else
    // [待实测 / 未验证路径] 复用 raylib 已创建的 GL 上下文：仅在显式 opt-in 且当前线程已有上下文时生效
    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == nullptr || curRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_REUSE_CURRENT_CTX=1 requested, but no current WGL context; "
                                 "falling back to offscreen hidden window.\n");
        }
        return false;
    }

    hdc_ = static_cast<void *>(curDc);
    hglrc_ = static_cast<void *>(curRc);
    hwnd_ = nullptr;
    ownsContext_ = false;
    caps_.adoptedExistingContext = true;

    if (debugEnabled_)
    {
        std::fprintf(stderr, "[GS-GL] Adopted existing current WGL context on owner thread (non-owning).\n");
    }
    return true;
#endif
}

bool GSGlDevice::CreateOffscreenCoreContext() noexcept
{
#ifndef _WIN32
    return false;
#else
    // 保存调用线程原有 WGL 上下文（例如 raylib/GLFW），退出函数前恢复
    HDC savedDc = wglGetCurrentDC();
    HGLRC savedRc = wglGetCurrentContext();
    auto restoreSaved = [&]() noexcept {
        if (savedDc != nullptr && savedRc != nullptr)
        {
            wglMakeCurrent(savedDc, savedRc);
        }
        else
        {
            wglMakeCurrent(nullptr, nullptr);
        }
    };

    // 第 1 步：创建临时离屏窗口与 GL 1.1 Dummy 上下文以解析 WGL 扩展入口
    HWND dummyWnd = CreateHiddenWindow();
    if (dummyWnd == nullptr)
    {
        return false;
    }
    HDC dummyDc = GetDC(dummyWnd);
    if (dummyDc == nullptr)
    {
        DestroyWindow(dummyWnd);
        return false;
    }

    PIXELFORMATDESCRIPTOR dummyPfd{};
    dummyPfd.nSize = sizeof(PIXELFORMATDESCRIPTOR);
    dummyPfd.nVersion = 1;
    dummyPfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    dummyPfd.iPixelType = PFD_TYPE_RGBA;
    dummyPfd.cColorBits = 32;
    dummyPfd.cAlphaBits = 8;
    dummyPfd.cDepthBits = 24;
    dummyPfd.iLayerType = PFD_MAIN_PLANE;

    const int dummyPf = ChoosePixelFormat(dummyDc, &dummyPfd);
    if (dummyPf == 0 || SetPixelFormat(dummyDc, dummyPf, &dummyPfd) == FALSE)
    {
        ReleaseDC(dummyWnd, dummyDc);
        DestroyWindow(dummyWnd);
        return false;
    }

    HGLRC dummyRc = wglCreateContext(dummyDc);
    if (dummyRc == nullptr || wglMakeCurrent(dummyDc, dummyRc) == FALSE)
    {
        if (dummyRc != nullptr)
        {
            wglDeleteContext(dummyRc);
        }
        ReleaseDC(dummyWnd, dummyDc);
        DestroyWindow(dummyWnd);
        restoreSaved();
        return false;
    }

    auto pWglGetExtArb = reinterpret_cast<PfnWglGetExtensionsStringArb>(wglGetProcAddress("wglGetExtensionsStringARB"));
    auto pWglGetExtExt = reinterpret_cast<PfnWglGetExtensionsStringExt>(wglGetProcAddress("wglGetExtensionsStringEXT"));
    auto pWglCreateCtxAttribs =
        reinterpret_cast<PfnWglCreateContextAttribsArb>(wglGetProcAddress("wglCreateContextAttribsARB"));
    auto pWglChoosePfArb =
        reinterpret_cast<PfnWglChoosePixelFormatArb>(wglGetProcAddress("wglChoosePixelFormatARB"));

    std::string wglExtStr;
    if (!IsInvalidWglProc(reinterpret_cast<void *>(pWglGetExtArb)))
    {
        const char *s = pWglGetExtArb(dummyDc);
        if (s != nullptr)
        {
            wglExtStr.assign(s);
        }
    }
    else if (!IsInvalidWglProc(reinterpret_cast<void *>(pWglGetExtExt)))
    {
        const char *s = pWglGetExtExt();
        if (s != nullptr)
        {
            wglExtStr.assign(s);
        }
    }

    caps_.hasWglCreateContext = HasExtensionToken(wglExtStr, "WGL_ARB_create_context") &&
                                !IsInvalidWglProc(reinterpret_cast<void *>(pWglCreateCtxAttribs));
    caps_.hasWglCreateContextProfile = HasExtensionToken(wglExtStr, "WGL_ARB_create_context_profile");
    const bool hasWglPixelFormat = HasExtensionToken(wglExtStr, "WGL_ARB_pixel_format") &&
                                   !IsInvalidWglProc(reinterpret_cast<void *>(pWglChoosePfArb));
    const bool hasWglSrgb = HasExtensionToken(wglExtStr, "WGL_EXT_framebuffer_sRGB") ||
                            HasExtensionToken(wglExtStr, "WGL_ARB_framebuffer_sRGB");
    caps_.hasFramebufferSrgb = hasWglSrgb;

    // 销毁 Dummy 上下文与窗口
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummyRc);
    ReleaseDC(dummyWnd, dummyDc);
    DestroyWindow(dummyWnd);

    if (!caps_.hasWglCreateContext || !caps_.hasWglCreateContextProfile)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] WGL_ARB_create_context(_profile) unavailable.\n");
        }
        restoreSaved();
        return false;
    }

    // 第 2 步：创建正式离屏隐藏窗口并选择支持硬件加速（可选 sRGB）的像素格式
    HWND realWnd = CreateHiddenWindow();
    if (realWnd == nullptr)
    {
        restoreSaved();
        return false;
    }
    HDC realDc = GetDC(realWnd);
    if (realDc == nullptr)
    {
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    int chosenPf = 0;
    if (hasWglPixelFormat)
    {
        int attribs[24]{};
        int idx = 0;
        attribs[idx++] = kWglDrawToWindowArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglSupportOpenGlArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglDoubleBufferArb;
        attribs[idx++] = 1;
        attribs[idx++] = kWglAccelerationArb;
        attribs[idx++] = kWglFullAccelerationArb;
        attribs[idx++] = kWglPixelTypeArb;
        attribs[idx++] = kWglTypeRgbaArb;
        attribs[idx++] = kWglColorBitsArb;
        attribs[idx++] = 32;
        attribs[idx++] = kWglAlphaBitsArb;
        attribs[idx++] = 8;
        attribs[idx++] = kWglDepthBitsArb;
        attribs[idx++] = 24;
        if (hasWglSrgb)
        {
            attribs[idx++] = kWglFramebufferSrgbCapableArb;
            attribs[idx++] = 1;
        }
        attribs[idx++] = 0;

        UINT numFormats = 0;
        if (pWglChoosePfArb(realDc, attribs, nullptr, 1, &chosenPf, &numFormats) == FALSE || numFormats == 0)
        {
            chosenPf = 0;
        }
    }

    PIXELFORMATDESCRIPTOR realPfd{};
    if (chosenPf != 0)
    {
        DescribePixelFormat(realDc, chosenPf, sizeof(PIXELFORMATDESCRIPTOR), &realPfd);
    }
    else
    {
        realPfd = dummyPfd;
        chosenPf = ChoosePixelFormat(realDc, &realPfd);
    }

    if (chosenPf == 0 || SetPixelFormat(realDc, chosenPf, &realPfd) == FALSE)
    {
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    // 第 3 步：能力分级逐级尝试 GL 4.6 -> 4.5 -> 4.4 -> 4.3 -> 4.2 -> 3.3 Core
    // 禁止假设 4.3+ 一定可用（参考机 HD4400 实际可能只报 GL 3.3）
    struct VersionAttempt
    {
        int major;
        int minor;
    };
    constexpr std::array<VersionAttempt, 6> kAttempts{{
        {4, 6},
        {4, 5},
        {4, 4},
        {4, 3},
        {4, 2},
        {3, 3},
    }};

    HGLRC realRc = nullptr;
    for (const VersionAttempt &attempt : kAttempts)
    {
        const int contextFlags =
            kWglContextForwardCompatibleBitArb | (debugEnabled_ ? kWglContextDebugBitArb : 0);
        const int ctxAttribs[] = {
            kWglContextMajorVersionArb,
            attempt.major,
            kWglContextMinorVersionArb,
            attempt.minor,
            kWglContextProfileMaskArb,
            kWglContextCoreProfileBitArb,
            kWglContextFlagsArb,
            contextFlags,
            0,
        };

        realRc = pWglCreateCtxAttribs(realDc, nullptr, ctxAttribs);
        if (realRc != nullptr)
        {
            if (debugEnabled_)
            {
                std::fprintf(stderr, "[GS-GL] Created offscreen WGL Core context %d.%d.\n",
                             attempt.major, attempt.minor);
            }
            break;
        }
    }

    if (realRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to create any WGL Core context (4.6 down to 3.3).\n");
        }
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    hwnd_ = static_cast<void *>(realWnd);
    hdc_ = static_cast<void *>(realDc);
    hglrc_ = static_cast<void *>(realRc);
    ownsContext_ = true;

    restoreSaved();
    return true;
#endif
}

bool GSGlDevice::LoadGlProcs() noexcept
{
    bool requiredOk = true;

    // GL 1.1 必需入口
    requiredOk &= AssignProc(*this, "glGetError", procs_.GetError);
    requiredOk &= AssignProc(*this, "glGetString", procs_.GetString);
    requiredOk &= AssignProc(*this, "glGetIntegerv", procs_.GetIntegerv);
    requiredOk &= AssignProc(*this, "glEnable", procs_.Enable);
    requiredOk &= AssignProc(*this, "glDisable", procs_.Disable);
    requiredOk &= AssignProc(*this, "glViewport", procs_.Viewport);
    requiredOk &= AssignProc(*this, "glScissor", procs_.Scissor);
    requiredOk &= AssignProc(*this, "glClearColor", procs_.ClearColor);
    requiredOk &= AssignProc(*this, "glClear", procs_.Clear);
    requiredOk &= AssignProc(*this, "glColorMask", procs_.ColorMask);
    requiredOk &= AssignProc(*this, "glDepthMask", procs_.DepthMask);
    requiredOk &= AssignProc(*this, "glDepthFunc", procs_.DepthFunc);
    requiredOk &= AssignProc(*this, "glBlendFunc", procs_.BlendFunc);
    requiredOk &= AssignProc(*this, "glDrawArrays", procs_.DrawArrays);
    requiredOk &= AssignProc(*this, "glReadPixels", procs_.ReadPixels);
    requiredOk &= AssignProc(*this, "glFinish", procs_.Finish);
    requiredOk &= AssignProc(*this, "glFlush", procs_.Flush);
    requiredOk &= AssignProc(*this, "glGenTextures", procs_.GenTextures);
    requiredOk &= AssignProc(*this, "glDeleteTextures", procs_.DeleteTextures);
    requiredOk &= AssignProc(*this, "glBindTexture", procs_.BindTexture);
    requiredOk &= AssignProc(*this, "glTexParameteri", procs_.TexParameteri);
    requiredOk &= AssignProc(*this, "glTexImage2D", procs_.TexImage2D);
    requiredOk &= AssignProc(*this, "glTexSubImage2D", procs_.TexSubImage2D);
    requiredOk &= AssignProc(*this, "glPixelStorei", procs_.PixelStorei);
    requiredOk &= AssignProc(*this, "glReadBuffer", procs_.ReadBuffer);
    requiredOk &= AssignProc(*this, "glDrawBuffer", procs_.DrawBuffer);

    // GL 1.3 - 3.3 Core 必需入口
    requiredOk &= AssignProc(*this, "glGetStringi", procs_.GetStringi);
    requiredOk &= AssignProc(*this, "glActiveTexture", procs_.ActiveTexture);
    requiredOk &= AssignProc(*this, "glBlendFuncSeparate", procs_.BlendFuncSeparate);
    requiredOk &= AssignProc(*this, "glBlendEquationSeparate", procs_.BlendEquationSeparate);
    requiredOk &= AssignProc(*this, "glBlendColor", procs_.BlendColor);

    requiredOk &= AssignProc(*this, "glGenBuffers", procs_.GenBuffers);
    requiredOk &= AssignProc(*this, "glDeleteBuffers", procs_.DeleteBuffers);
    requiredOk &= AssignProc(*this, "glBindBuffer", procs_.BindBuffer);
    requiredOk &= AssignProc(*this, "glBufferData", procs_.BufferData);
    requiredOk &= AssignProc(*this, "glBufferSubData", procs_.BufferSubData);
    requiredOk &= AssignProc(*this, "glMapBufferRange", procs_.MapBufferRange);
    requiredOk &= AssignProc(*this, "glUnmapBuffer", procs_.UnmapBuffer);
    requiredOk &= AssignProc(*this, "glTexBuffer", procs_.TexBuffer);

    requiredOk &= AssignProc(*this, "glGenVertexArrays", procs_.GenVertexArrays);
    requiredOk &= AssignProc(*this, "glDeleteVertexArrays", procs_.DeleteVertexArrays);
    requiredOk &= AssignProc(*this, "glBindVertexArray", procs_.BindVertexArray);
    requiredOk &= AssignProc(*this, "glEnableVertexAttribArray", procs_.EnableVertexAttribArray);
    requiredOk &= AssignProc(*this, "glVertexAttribPointer", procs_.VertexAttribPointer);
    requiredOk &= AssignProc(*this, "glVertexAttribIPointer", procs_.VertexAttribIPointer);

    requiredOk &= AssignProc(*this, "glCreateShader", procs_.CreateShader);
    requiredOk &= AssignProc(*this, "glDeleteShader", procs_.DeleteShader);
    requiredOk &= AssignProc(*this, "glShaderSource", procs_.ShaderSource);
    requiredOk &= AssignProc(*this, "glCompileShader", procs_.CompileShader);
    requiredOk &= AssignProc(*this, "glGetShaderiv", procs_.GetShaderiv);
    requiredOk &= AssignProc(*this, "glGetShaderInfoLog", procs_.GetShaderInfoLog);

    requiredOk &= AssignProc(*this, "glCreateProgram", procs_.CreateProgram);
    requiredOk &= AssignProc(*this, "glDeleteProgram", procs_.DeleteProgram);
    requiredOk &= AssignProc(*this, "glAttachShader", procs_.AttachShader);
    requiredOk &= AssignProc(*this, "glLinkProgram", procs_.LinkProgram);
    requiredOk &= AssignProc(*this, "glGetProgramiv", procs_.GetProgramiv);
    requiredOk &= AssignProc(*this, "glGetProgramInfoLog", procs_.GetProgramInfoLog);
    requiredOk &= AssignProc(*this, "glUseProgram", procs_.UseProgram);
    requiredOk &= AssignProc(*this, "glGetUniformLocation", procs_.GetUniformLocation);
    requiredOk &= AssignProc(*this, "glUniform1i", procs_.Uniform1i);
    requiredOk &= AssignProc(*this, "glUniform1ui", procs_.Uniform1ui);
    requiredOk &= AssignProc(*this, "glUniform1f", procs_.Uniform1f);
    requiredOk &= AssignProc(*this, "glUniform2f", procs_.Uniform2f);
    requiredOk &= AssignProc(*this, "glUniform4f", procs_.Uniform4f);
    requiredOk &= AssignProc(*this, "glUniform4ui", procs_.Uniform4ui);
    requiredOk &= AssignProc(*this, "glUniform4iv", procs_.Uniform4iv);

    requiredOk &= AssignProc(*this, "glGenFramebuffers", procs_.GenFramebuffers);
    requiredOk &= AssignProc(*this, "glDeleteFramebuffers", procs_.DeleteFramebuffers);
    requiredOk &= AssignProc(*this, "glBindFramebuffer", procs_.BindFramebuffer);
    requiredOk &= AssignProc(*this, "glFramebufferTexture2D", procs_.FramebufferTexture2D);
    requiredOk &= AssignProc(*this, "glCheckFramebufferStatus", procs_.CheckFramebufferStatus);
    requiredOk &= AssignProc(*this, "glBlitFramebuffer", procs_.BlitFramebuffer);

    requiredOk &= AssignProc(*this, "glFenceSync", procs_.FenceSync);
    requiredOk &= AssignProc(*this, "glClientWaitSync", procs_.ClientWaitSync);
    requiredOk &= AssignProc(*this, "glDeleteSync", procs_.DeleteSync);

    // 可选 GL 4.2+ / 扩展入口（允许为空，由 ProbeCapabilities 保守降级能力位）
    AssignProc(*this, "glBindImageTexture", procs_.BindImageTexture);
    AssignProc(*this, "glMemoryBarrier", procs_.MemoryBarrier);
    AssignProc(*this, "glBufferStorage", procs_.BufferStorage);
    if (!AssignProc(*this, "glTextureBarrier", procs_.TextureBarrier))
    {
        AssignProc(*this, "glTextureBarrierNV", procs_.TextureBarrier);
    }
    if (!AssignProc(*this, "glGetGraphicsResetStatus", procs_.GetGraphicsResetStatus))
    {
        AssignProc(*this, "glGetGraphicsResetStatusARB", procs_.GetGraphicsResetStatus);
    }

    return requiredOk;
}

bool GSGlDevice::ProbeCapabilities() noexcept
{
    if (procs_.GetString == nullptr || procs_.GetIntegerv == nullptr || procs_.GetStringi == nullptr)
    {
        return false;
    }

    const char *vendorRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kVendor));
    const char *rendererRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kRenderer));
    const char *versionRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kVersion));
    const char *glslRaw = reinterpret_cast<const char *>(procs_.GetString(gs_gl_const::kShadingLanguageVersion));

    caps_.vendor = vendorRaw != nullptr ? vendorRaw : "";
    caps_.renderer = rendererRaw != nullptr ? rendererRaw : "";
    caps_.versionString = versionRaw != nullptr ? versionRaw : "";
    caps_.glslVersionString = glslRaw != nullptr ? glslRaw : "";

    const std::string vendorLower = ToLowerAscii(vendorRaw);
    const std::string rendererLower = ToLowerAscii(rendererRaw);
    caps_.isHardwareRenderer = !IsKnownSoftwareRenderer(vendorLower, rendererLower);

    GSGlInt maj = 0;
    GSGlInt min = 0;
    procs_.GetIntegerv(gs_gl_const::kMajorVersion, &maj);
    procs_.GetIntegerv(gs_gl_const::kMinorVersion, &min);
    if (maj > 0)
    {
        caps_.majorVersion = static_cast<uint32_t>(maj);
        caps_.minorVersion = (min >= 0) ? static_cast<uint32_t>(min) : 0u;
    }

    GSGlInt maxTex = 0;
    GSGlInt maxTbo = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxTextureSize, &maxTex);
    procs_.GetIntegerv(gs_gl_const::kMaxTextureBufferSize, &maxTbo);
    caps_.maxTextureSize = (maxTex > 0) ? static_cast<uint32_t>(maxTex) : 0u;
    caps_.maxTextureBufferSize = (maxTbo > 0) ? static_cast<uint32_t>(maxTbo) : 0u;

    // 枚举 Core Profile 扩展列表
    bool extImageLoadStore = false;
    bool extBufferStorage = false;
    bool extTextureBarrier = false;
    bool extFramebufferSrgb = false;
    bool extRobustness = false;

    GSGlInt numExt = 0;
    procs_.GetIntegerv(gs_gl_const::kNumExtensions, &numExt);
    for (GSGlInt i = 0; i < numExt; ++i)
    {
        const char *ext = reinterpret_cast<const char *>(
            procs_.GetStringi(gs_gl_const::kExtensions, static_cast<GSGlUint>(i)));
        if (ext == nullptr)
        {
            continue;
        }
        if (std::strcmp(ext, "GL_ARB_shader_image_load_store") == 0)
        {
            extImageLoadStore = true;
        }
        else if (std::strcmp(ext, "GL_ARB_buffer_storage") == 0)
        {
            extBufferStorage = true;
        }
        else if (std::strcmp(ext, "GL_ARB_texture_barrier") == 0 ||
                 std::strcmp(ext, "GL_NV_texture_barrier") == 0)
        {
            extTextureBarrier = true;
        }
        else if (std::strcmp(ext, "GL_ARB_framebuffer_sRGB") == 0 ||
                 std::strcmp(ext, "GL_EXT_framebuffer_sRGB") == 0)
        {
            extFramebufferSrgb = true;
        }
        else if (std::strcmp(ext, "GL_ARB_robustness") == 0 ||
                 std::strcmp(ext, "GL_KHR_robustness") == 0)
        {
            extRobustness = true;
        }
    }

    const bool ver42Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 2u);
    const bool ver44Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 4u);
    const bool ver45Plus = (caps_.majorVersion > 4u) || (caps_.majorVersion == 4u && caps_.minorVersion >= 5u);

    caps_.hasSync = (procs_.FenceSync != nullptr && procs_.ClientWaitSync != nullptr && procs_.DeleteSync != nullptr);
    caps_.hasFramebufferSrgb = caps_.hasFramebufferSrgb || extFramebufferSrgb || (caps_.majorVersion >= 3u);

    // 仅当版本/扩展满足且函数指针非空时置位，否则保守降级为 false
    caps_.hasImageLoadStore = (ver42Plus || extImageLoadStore) &&
                              (procs_.BindImageTexture != nullptr) &&
                              (procs_.MemoryBarrier != nullptr);
    caps_.hasPersistentCoherentMap = (ver44Plus || extBufferStorage) &&
                                     (procs_.BufferStorage != nullptr);
    caps_.hasTextureBarrier = (ver45Plus || extTextureBarrier) &&
                              (procs_.TextureBarrier != nullptr);
    caps_.hasGraphicsResetStatus = (ver45Plus || extRobustness) &&
                                   (procs_.GetGraphicsResetStatus != nullptr);

    // 4 MiB VRAM TBO 需要至少 1M 个 R32UI texel（若驱动不支持则降级失败）
    constexpr uint32_t kMinVramTexels = 1024u * 1024u;
    if (caps_.maxTextureBufferSize < kMinVramTexels)
    {
        return false;
    }

    return caps_.SupportsGl33Baseline();
}

void GSGlDevice::LogCapabilities() const noexcept
{
    std::fprintf(
        stderr,
        "[GS-GL] Caps: GL %u.%u (%s) | Vendor='%s' | Renderer='%s' | GLSL='%s' | HW=%d | Adopted=%d | "
        "imageStore=%d | persistentMap=%d | texBarrier=%d | sRGB=%d | resetStatus=%d | maxTex=%u | maxTBO=%u\n",
        caps_.majorVersion,
        caps_.minorVersion,
        caps_.versionString.c_str(),
        caps_.vendor.c_str(),
        caps_.renderer.c_str(),
        caps_.glslVersionString.c_str(),
        caps_.isHardwareRenderer ? 1 : 0,
        caps_.adoptedExistingContext ? 1 : 0,
        caps_.hasImageLoadStore ? 1 : 0,
        caps_.hasPersistentCoherentMap ? 1 : 0,
        caps_.hasTextureBarrier ? 1 : 0,
        caps_.hasFramebufferSrgb ? 1 : 0,
        caps_.hasGraphicsResetStatus ? 1 : 0,
        caps_.maxTextureSize,
        caps_.maxTextureBufferSize);
}

void GSGlDevice::CleanupPlatformHandles() noexcept
{
#ifdef _WIN32
    if (ownsContext_)
    {
        if (hglrc_ != nullptr)
        {
            if (wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(static_cast<HGLRC>(hglrc_));
        }
        if (hdc_ != nullptr && hwnd_ != nullptr)
        {
            ReleaseDC(static_cast<HWND>(hwnd_), static_cast<HDC>(hdc_));
        }
        if (hwnd_ != nullptr)
        {
            DestroyWindow(static_cast<HWND>(hwnd_));
        }
    }

    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
----- END FILE -----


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

    // round3 Q1：阻塞模式（pboNonBlocking==false）下若 PBO 未收割到，必须先把显示区 GPU 脏页拉回
    // hostVram_ 再委托 cpu_->Present，避免回退产出黑帧/旧帧；非阻塞首帧允许回退旧帧。
    if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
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
        // round6 R6-1：ReadVram/WriteVram 的 base 契约与 CPU 一致 = GSMem 块单位（256B/块），
        // 直传 ComputeGsPagesForRect（其第一参数即 block 基址，basePage=base>>5）；不再 ×32u。
        // fbp/zbp 属页单位，进入本函数前已由调用侧按帧缓冲寄存器换算。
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
            else
            {
                const_cast<GSGlHwBackend *>(this)->OnDeviceLostLocked("ReadVram PullGpuPagesToHost MakeCurrent failed");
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

    // round6 R6-1：base 为 GSMem 块单位（与 CPU WriteVramUnlocked 直传一致），直传页集计算；
    // 不再 ×32u（fbp/zbp 页单位换算只在帧缓冲/深度寄存器进页集路径做）。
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


----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels);

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
----- END FILE -----


----- FILE: dx11_work/02_agx/round5/live/reply_05.md -----
生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 优化硬件渲染路径的深度同步、纹理上传与读回机制
[Agent 状态] 配置 FBO 深度附件同步与脏页追踪
[思考] 审查提供的源代码以修复C++代码问题
模型输出:
以下按 **公共配置项增补** + **a–e 五项** 逐项给出裁决要点、完整函数级补丁（严格对齐 `HEAD=dd71039` 现有签名与 `GSGlPageSet` / `GSMem` 口径）、验证方式与未验证风险。所有新能力默认保持现有保守口径，均带独立 env kill-switch 与 CPU 回退。

---

## 公共配置项增补（供 a–e 复用）

**落点**：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h`（替换 `struct GSGlConfig` 定义；对应 `LoadGSGlConfigFromEnv()` 解析下表 env）

```cpp
// 落点：ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h 替换 struct GSGlConfig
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
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;
    uint32_t ringBufferMiB = 4u;
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；PS2X_GL_PBO_READBACK=0 退回同步读回）
    bool enablePboReadback = true;

    // 非阻塞 PBO 双槽收割（默认 OFF；PS2X_GL_PBO_NONBLOCKING=1 开启，回放比对模式下强制关闭）
    bool pboNonBlocking = false;

    // 回放比对模式（默认 OFF；PS2X_GL_REPLAY_COMPARE=1 强制所有 Present 同步收割，禁止复帧）
    bool replayCompareMode = false;

    // 纹理脏行带增量上传（默认 OFF 保持保守全量口径；PS2X_GL_TEX_INCREMENTAL=1 开启）
    bool enableIncrementalTexUpload = false;

    // 独立隐藏窗口严格单线程约束（默认 OFF，由设备互斥锁串行化；PS2X_GL_STRICT_OWNER_THREAD=1 跨线程即粘性降级）
    bool strictOwnerThread = false;

    // 强制上下文上限为 GL 3.3 Core（默认 OFF；PS2X_GL_FORCE_GL33=1 跳过 4.6..4.2 探测）
    bool forceGl33Context = false;

    // ABE 透明混合走 GPU 开关（默认 ON 与现状一致；PS2X_GL_ABE_GPU=0 强制全部 abe=1 回退 CPU）
    bool enableGpuAlphaBlend = true;

    // 双源混合保留未放大 FBO Alpha（默认 OFF；PS2X_GL_DUAL_SRC_BLEND=1 开启，不支持时自动降级）
    bool enableDualSourceBlend = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 深度测试与深度附件写回总开关（PS2X_GL_ENABLE_DEPTH_TEST=1 开启）
    bool enableDepthTest = false;

    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;
    GSGlFailTest failTest = GSGlFailTest::None;
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
```

---

## a) FBO 深度附件与 host Z 同步

### 裁决要点
- **失败点定位**：
  1. `GSGlDepthSlot` 缺少独立的 `zDirtyPages` 与脏矩形（`dirtyMinX/Y/MaxX/Y`），`AttachDepthForZbp` 复用旧槽、`ResolveRenderTargetToHost`、`PullGpuPagesToHost`、`PullAllGpuDirtyToHost`、`DestroyRenderTarget` 均未将 FBO 深度附件回写到 `hostVram_`。
  2. `GSGlStateTracker` 只有单向 `SetDepthDisabled()`：一旦某批调用过 `SetDepthDisabled`，后续开启深度的批次不会重新 `glEnable(GL_DEPTH_TEST)` / `glDepthFunc(GL_ALWAYS)` / `glDepthMask(1)`；且 `ClearFramebuffer` 改了 `glDepthMask(1)` 仅靠 `InvalidateAll()` 补救，缺少双向深度状态追踪。
  3. 前序 `r4code` 草案调用了不存在的 `zDirtyPages.Empty()`、`gpuNewer_.ClearBits()` 和 `WriteGsVramPixel()`，需对齐仓库 `GSGlPageSet`（`Any()`/`Subtract()`）与 `GSMem::WriteZ32/WriteZ24/WriteZ16/WriteZ16S`。
- **裁决口径**：
  - **Z 脏页独立追踪**：在 `GSGlDepthSlot` 维护 `zDirtyPages` + 脏矩形，在 `GSGlVram` 维护与颜色 `gpuNewer_` 分离的 `gpuDepthNewer_`；仅当 `cfg_.enableDepthTest && k.zte != 0u && k.zmask != 0u`（遵循仓库 `zmask=1` 放行口径，且仍拒 `GEQUAL/GREATER/NEVER`）或 `ClearFramebuffer` 启用深度清零时标脏 Z 页。
  - **槽复用/换帧前回写**：`AttachDepthForZbp` 淘汰槽前、RT 扩容/淘汰前、`PullGpuPagesToHost`、`PullAllGpuDirtyToHost` 均通过 `stagingReadbackPbo_` + `glFenceSync`/`glClientWaitSync` 将脏深度槽回写到 `hostVram_`（走 `GSMem::WriteZ*` swizzle）。
  - **解绑与状态顺序**：绘制关闭深度时 `SetDepthState(gl, false, kAlways, false)` + `BindRenderTargetForDraw(rt, nullptr)` 解绑 `GL_DEPTH_ATTACHMENT`；读回深度若临时挂接非当前槽，读完立即恢复 `rt.activeDepthSlot`；设备丢失时只清理主机状态、不再调 GL。
  - **保守门禁不变**：`EvaluateGlBatch` 维持 `if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u)) reject`，`enableDepthTest` 默认 `false`。

### 完整函数级补丁

#### 补丁 a-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补常量）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kAlways = 0x0207u;
```

#### 补丁 a-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` 与 `gs_gl_state.cpp`（替换 `SetDepthDisabled` 为双向 `SetDepthState`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h 替换 GSGlStateTracker 的深度方法与成员
    void SetDepthState(const GSGlProcs &gl, bool enableTest, GSGlEnum depthFunc, bool writeMask) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    // 替换原 bool depthDisabledKnown_ = false;
    bool depthValid_ = false;
    bool depthTestEnabled_ = false;
    GSGlEnum depthFunc_ = 0x0207u; // GL_ALWAYS
    bool depthWriteMask_ = false;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 替换 InvalidateAll 与 SetDepthDisabled，新增 SetDepthState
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
    depthValid_ = false;
}

void GSGlStateTracker::SetDepthState(const GSGlProcs &gl,
                                     bool enableTest,
                                     GSGlEnum depthFunc,
                                     bool writeMask) noexcept
{
    if (!depthValid_ || depthTestEnabled_ != enableTest)
    {
        if (enableTest)
        {
            gl.Enable(gs_gl_const::kDepthTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kDepthTest);
        }
        depthTestEnabled_ = enableTest;
    }
    if (enableTest && (!depthValid_ || depthFunc_ != depthFunc))
    {
        gl.DepthFunc(depthFunc);
        depthFunc_ = depthFunc;
    }
    if (!depthValid_ || depthWriteMask_ != writeMask)
    {
        gl.DepthMask(writeMask ? 1u : 0u);
        depthWriteMask_ = writeMask;
    }
    depthValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    SetDepthState(gl, false, gs_gl_const::kAlways, false);
}
```

#### 补丁 a-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（扩展 `GSGlDepthSlot` 与 `GSGlVram` 深度同步接口）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 struct GSGlDepthSlot
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;

    // 独立于颜色 rtDirtyPages 的深度脏页集与脏矩形
    GSGlPageSet zDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
};

// 落点：GSGlVram public 区新增
    void MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;

// 落点：GSGlVram private 区新增方法与成员
    void ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot);
    void ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt);
    void EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                        const GSGlDepthSlot &slot,
                                        uint32_t x0,
                                        uint32_t y0,
                                        uint32_t w,
                                        uint32_t h,
                                        const float *depthPixels);

    // 与颜色 gpuNewer_ 分离的深度 GPU 脏页集
    GSGlPageSet gpuDepthNewer_{};
    mutable std::vector<float> scratchDepth_;
```

#### 补丁 a-4：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（深度脏页标脏、槽复用前 PBO 回写、全路径拉回）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 顶部新增 #include <cmath>
#include <cmath>

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 新增 MarkRtDepthDirtyRect
void GSGlVram::MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept
{
    if (rt.activeDepthSlot >= GSGlRenderTarget::kMaxDepthSlots || x1 <= x0 || y1 <= y0)
    {
        return;
    }
    GSGlDepthSlot &slot = rt.depthSlots[rt.activeDepthSlot];
    if (!slot.valid || slot.depthTex == 0u)
    {
        return;
    }

    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    // ZBP 为页单位，ComputeGsPagesForRect 首参为 64-word block 单位（zbp * 32u）
    const GSGlPageSet zPages = ComputeGsPagesForRect(slot.zbp * 32u, rt.key.fbw, slot.zpsm, cx0, cy0, cx1, cy1);
    if (!slot.zDirtyPages.Any())
    {
        slot.dirtyMinX = cx0;
        slot.dirtyMinY = cy0;
        slot.dirtyMaxX = cx1;
        slot.dirtyMaxY = cy1;
    }
    else
    {
        slot.dirtyMinX = std::min(slot.dirtyMinX, cx0);
        slot.dirtyMinY = std::min(slot.dirtyMinY, cy0);
        slot.dirtyMaxX = std::max(slot.dirtyMaxX, cx1);
        slot.dirtyMaxY = std::max(slot.dirtyMaxY, cy1);
    }

    slot.zDirtyPages.UnionWith(zPages);
    gpuDepthNewer_.UnionWith(zPages);
    hostNewer_.Subtract(zPages);
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 AttachDepthForZbp
bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 已知 (zbp, zpsm)：直接重绑，零分配
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 查找空闲槽
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 超过 4 份深度槽：复用最久未用槽前必须先将其 Z 脏页回写到 host VRAM
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        GSGlDepthSlot &evictSlot = rt.depthSlots[targetSlot];
        if (evictSlot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, evictSlot);
            // ResolveDepthSlotToHost 结束后恢复绘制 FBO 绑定
            gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 新增 ResolveDepthSlotToHost / ResolveAllDirtyDepthSlotsForRt / EncodeFloatDepthRectToHostVram
void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (!slot.zDirtyPages.Any() || slot.depthTex == 0u || device_ == nullptr || !device_->IsReady() || hostVram_ == nullptr)
    {
        return;
    }
    const uint32_t x0 = slot.dirtyMinX;
    const uint32_t y0 = slot.dirtyMinY;
    const uint32_t w = (slot.dirtyMaxX > x0) ? (std::min(rt.width, slot.dirtyMaxX) - x0) : 0u;
    const uint32_t h = (slot.dirtyMaxY > y0) ? (std::min(rt.height, slot.dirtyMaxY) - y0) : 0u;
    if (w == 0u || h == 0u)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t byteCount = w * h * static_cast<uint32_t>(sizeof(float));

    // 临时将目标深度槽挂到 kReadFramebuffer，读完后恢复原 activeDepthSlot 附着
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.PixelStorei(kGlPackAlignment, 4);

    bool readOk = false;
    if (enablePboReadback_ && stagingReadbackPbo_ != 0u)
    {
        // 对齐颜色回读路径：staging PBO + FenceSync + ClientWaitSync + MapBufferRange
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
        if (stagingReadbackCapacity_ < byteCount)
        {
            gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                          nullptr, gs_gl_const::kStreamRead);
            stagingReadbackCapacity_ = byteCount;
        }
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);

        GSGlSync fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
        if (fence != nullptr)
        {
            gl.ClientWaitSync(fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            gl.DeleteSync(fence);
        }

        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped != nullptr)
        {
            EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, static_cast<const float *>(mapped));
            gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
            stats_.gpuToHostBytes += byteCount;
            readOk = true;
        }
        else
        {
            device_->CheckAndHandleContextLoss();
        }
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    }

    if (!readOk && !device_->IsDeviceLost())
    {
        // PBO 关闭或映射失败时的同步直读回退
        scratchDepth_.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, scratchDepth_.data());
        EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, scratchDepth_.data());
        stats_.gpuToHostBytes += byteCount;
    }

    // 恢复原深度附件绑定，避免破坏后续绘制状态
    const GSGlUint restoreTex = (rt.activeDepthSlot < GSGlRenderTarget::kMaxDepthSlots &&
                                 rt.depthSlots[rt.activeDepthSlot].valid)
                                    ? rt.depthSlots[rt.activeDepthSlot].depthTex
                                    : 0u;
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, restoreTex, 0);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    gpuDepthNewer_.Subtract(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
    ++hostWriteEpoch_;
}

void GSGlVram::ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt)
{
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.valid && slot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, slot);
        }
    }
}

void GSGlVram::EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                              const GSGlDepthSlot &slot,
                                              uint32_t x0,
                                              uint32_t y0,
                                              uint32_t w,
                                              uint32_t h,
                                              const float *depthPixels)
{
    using namespace GSMem;
    const double zMax = (slot.zpsm == GS_PSM_Z16 || slot.zpsm == GS_PSM_Z16S)
                            ? 65535.0
                            : ((slot.zpsm == GS_PSM_Z24) ? 16777215.0 : 4294967295.0);
    const uint32_t zBw = std::max<uint32_t>(1u, rt.key.fbw);

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const float zf = std::clamp(depthPixels[static_cast<size_t>(row) * w + col], 0.0f, 1.0f);
            const uint32_t zInt = static_cast<uint32_t>(std::llround(static_cast<double>(zf) * zMax));
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            // bp=slot.zbp 与颜色写回 WriteCT32(hostVram_, rt.key.fbp, ...) 同口径
            switch (slot.zpsm)
            {
            case GS_PSM_Z32:
                WriteZ32(hostVram_, slot.zbp, zBw, gx, gy, zInt);
                break;
            case GS_PSM_Z24:
                WriteZ24(hostVram_, slot.zbp, zBw, gx, gy, zInt & 0x00FFFFFFu);
                break;
            case GS_PSM_Z16:
                WriteZ16(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            case GS_PSM_Z16S:
                WriteZ16S(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            default:
                break;
            }
        }
    }
}

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 PullGpuPagesToHost / PullAllGpuDirtyToHost / HasGpuDirtyOverlap
// （同时在 Initialize/Shutdown/Reset 中对 gpuDepthNewer_.Clear()，在 AcquireRenderTarget 扩容与 EvictOldestRenderTargetIfNeeded 淘汰前追加 ResolveAllDirtyDepthSlotsForRt）
void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
        for (GSGlDepthSlot &slot : kv.second.depthSlots)
        {
            if (slot.valid && slot.zDirtyPages.Intersects(neededPages))
            {
                ResolveDepthSlotToHost(kv.second, slot);
            }
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
        ResolveAllDirtyDepthSlotsForRt(kv.second);
    }
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages) || gpuDepthNewer_.Intersects(pages);
}
```

#### 补丁 a-5：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（`FlushPendingLocked` 与 `ClearFramebuffer` 接入深度状态与 Z 标脏）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp FlushPendingLocked 替换原深度状态设置与 DrawArrays 后标脏段
    const bool depthActive = (cfg_.enableDepthTest && k.zte != 0u);
    // 遵循仓库保守口径：仅放行 zmask==1 且 ztst==1(ALWAYS)；启用时显式打开 GL_DEPTH_TEST + GL_ALWAYS + DepthMask
    if (depthActive)
    {
        clut_->stateTracker.SetDepthState(gl, true, gs_gl_const::kAlways, k.zmask != 0u);
    }
    else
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
    if (depthActive && k.zmask != 0u)
    {
        vram_->MarkRtDepthDirtyRect(*rt,
                                    pending_->batchBbox.x0,
                                    pending_->batchBbox.y0,
                                    pending_->batchBbox.x1,
                                    pending_->batchBbox.y1);
    }

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ClearFramebuffer 末尾追加（在 MarkRtDirtyRect 之后）
    if (zbufPtr != nullptr)
    {
        vram_->MarkRtDepthDirtyRect(*rt, x0, y0, x1, y1);
    }
```

### 验证方式
1. 开启 `PS2X_GL_ENABLE_DEPTH_TEST=1`：提交 5 个不同 `zbp` 的 `ALWAYS + zmask=1` 图元触发第 5 槽 LRU 淘汰，调用 `ReadVram(GS_PSM_Z24, zbp0 * 32u, fbw, x, y)`，验证读回值与顶点 Z 一致（误差 $\le 1$ LSB）。
2. 提交一个 `GEQUAL`/`GREATER`/`NEVER` 图元，检查 `diag_.rejectCounts[UnsupportedDepthConfig]` 递增且走 CPU 回退；验证回退前已将重叠 `zbp` 脏页拉回 `hostVram_`。
3. 交替提交有深度与无深度批次，确认 `glDisable(GL_DEPTH_TEST)` 与 `GL_DEPTH_ATTACHMENT=0` 解绑后不污染无深度批次。

### 未验证风险
- `GL_DEPTH_COMPONENT32F`（24-bit 尾数）对 `GS_PSM_Z32` 低 8 位存在精度截断，完全无损 Z32 仍需整数深度归一化完成后再放开。
- HD 4400 驱动 `20.19.15.4531` 下 `glReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)` 走 PBO 的实测吞吐与延迟尚未在目标机压测（已保留 `!enablePboReadback_` 直读回退）。

---

## b) 纹理增量上传

### 裁决要点
- **失败点定位**：
  1. `gs_gl_vram.cpp` 中 `ResolveAndBindTexture` 用 `entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages)` 判断是否上传；但 `hostNewer_` 初始化为 `SetAll()` 且纹理上传从不清位，导致**任意无关页的 `WriteVram`/`UploadImage`/`TextureFlush`** 递增 `hostWriteEpoch_` 后，所有缓存纹理都会重新全量解码并调 `glTexImage2D` 反复重分配显存。
  2. `SyncHostDirtyToRenderTarget` 对 RT 同样无条件全矩形 `DecodeHostVramRectToRgba8` + `glTexSubImage2D`。
- **裁决口径**：
  - **逐页写序号表 `pageWriteEpoch_[512]`**：精确记录每页最近一次 host 写或 GPU→Host 回写的 epoch；纹理缓存只比对 `entry.coveredPages` 中 `pageWriteEpoch_[p] > entry.uploadedEpoch` 的页，**不清除 `hostNewer_`**（以免影响 RT/TBO 消费同一批 host 脏页）。
  - **首次全量 + 增量脏行带**：首次创建纹理仍用 `glTexImage2D` 分配并全量上传；后续仅对脏页映射出的合并 Y 行带 `[bandY0, bandY1)` 解码并调 `glTexSubImage2D`（若脏行覆盖 $\ge 75\%$ 高度或 `enableIncrementalTexUpload == false` 则合并单次全量上传，避免碎片化调用）。
  - **R2T 屏障与 `TextureFlush` epoch**：`OnTextureFlush()` 推进独立 `texFlushEpoch_`（不污染 `pageWriteEpoch_`）；`ResolveAndBindTexture` 优先检查所有与 `texPages` 相交的 `rtCache_`（同格式采样时，当前写 RT 走 `TextureBarrier` 或 `selfSampleCopyTex` 隔离副本，非当前写 RT 在 GL 4.2+ 插 `glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT)`；跨格式重解释则 `ResolveRenderTargetToHost` 更新 `pageWriteEpoch_` 触发增量重传）。
  - **开关口径**：`cfg_.enableIncrementalTexUpload` 默认 `false`（env `PS2X_GL_TEX_INCREMENTAL=1` 启用）。

### 完整函数级补丁

#### 补丁 b-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlBitfield kFramebufferBarrierBit = 0x00000400u;
```

#### 补丁 b-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（增量页序号与行带辅助声明）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h 替换 DirectTexEntry / PaletteTexEntry 并在 private 区新增成员与方法
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    // 新增辅助：按行带 [y0, y1) 解码直接色 / 调色板纹理（避免全图解码）
    void DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t y0,
                                 uint32_t bandH,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t y0,
                                uint32_t bandH,
                                std::vector<uint8_t> &outIndices) const;
    void CollectDirtyRowBands(uint32_t baseBlocks,
                              uint32_t bwUnits,
                              uint8_t psm,
                              uint32_t width,
                              uint32_t height,
                              uint64_t sinceEpoch,
                              std::vector<std::pair<uint32_t, uint32_t>> &outBands) const;

    bool enableIncrementalTexUpload_ = false;
    std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
    uint64_t texFlushEpoch_ = 1u;
```

#### 补丁 b-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（逐页 epoch 维护、脏行带收集、增量上传与 R2T 屏障）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 匿名命名空间新增页高辅助函数
namespace
{
uint32_t PageHeightForPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return 32u;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
    case GS_PSM_T8:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 64u;
    case GS_PSM_T4:
        return 128u;
    default:
        return 32u;
    }
}
} // namespace

// 落点：GSGlVram::Initialize 中紧接 enablePboReadback_ 初始化处追加：
    enableIncrementalTexUpload_ = config.enableIncrementalTexUpload;
    pageWriteEpoch_.fill(1u);
    texFlushEpoch_ = 1u;

// 落点：替换 MarkHostDirtyPages / MarkHostDirtyAll / OnTextureFlush
void GSGlVram::MarkHostDirtyPages(const GSGlPageSet &pages) noexcept
{
    if (!pages.Any())
    {
        return;
    }
    hostNewer_.UnionWith(pages);
    gpuNewer_.Subtract(pages);
    gpuDepthNewer_.Subtract(pages);
    ++hostWriteEpoch_;
    // 精确推进受影响页的写序号，避免无关纹理被误判过期
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (pages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
}

void GSGlVram::MarkHostDirtyAll() noexcept
{
    hostNewer_.SetAll();
    gpuNewer_.Clear();
    gpuDepthNewer_.Clear();
    ++hostWriteEpoch_;
    pageWriteEpoch_.fill(hostWriteEpoch_);
}

void GSGlVram::OnTextureFlush() noexcept
{
    // TEXFLUSH 绝不当 no-op：推进 texFlushEpoch_，强制下次采样复核 R2T 屏障与脏页，
    // 但不伪造全 512 页 host 写入，避免无谓重传未改动纹理
    ++texFlushEpoch_;
}

// 落点：在 ResolveRenderTargetToHost 末尾 `++hostWriteEpoch_;` 之后追加：
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (rt.rtDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
// （注意：上述循环须放在 `rt.rtDirtyPages.Clear();` 之前执行！）

// 落点：新增 CollectDirtyRowBands / DecodeDirectBandToRgba8 / DecodePalettedBandToR8
void GSGlVram::CollectDirtyRowBands(uint32_t baseBlocks,
                                    uint32_t bwUnits,
                                    uint8_t psm,
                                    uint32_t width,
                                    uint32_t height,
                                    uint64_t sinceEpoch,
                                    std::vector<std::pair<uint32_t, uint32_t>> &outBands) const
{
    outBands.clear();
    if (width == 0u || height == 0u)
    {
        return;
    }
    const uint32_t stepY = std::min(height, PageHeightForPsm(psm));
    uint32_t dirtyRows = 0u;

    for (uint32_t y0 = 0u; y0 < height; y0 += stepY)
    {
        const uint32_t y1 = std::min(height, y0 + stepY);
        const GSGlPageSet bandPages = ComputeGsPagesForRect(baseBlocks, bwUnits, psm, 0u, y0, width, y1);
        bool bandDirty = false;
        for (uint32_t p = 0u; p < kGsTotalPages; ++p)
        {
            if (bandPages.Test(p) && pageWriteEpoch_[p] > sinceEpoch)
            {
                bandDirty = true;
                break;
            }
        }
        if (bandDirty)
        {
            dirtyRows += (y1 - y0);
            if (!outBands.empty() && outBands.back().second == y0)
            {
                outBands.back().second = y1; // 合并相邻脏行带
            }
            else
            {
                outBands.emplace_back(y0, y1);
            }
        }
    }

    // 脏行占比 >= 75% 或未开启增量开关时合并为单次全图上传，避免碎提交
    if (!outBands.empty() && (!enableIncrementalTexUpload_ || dirtyRows * 4u >= height * 3u))
    {
        outBands.clear();
        outBands.emplace_back(0u, height);
    }
}

void GSGlVram::DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t y0,
                                       uint32_t bandH,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * bandH * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * width + x) * 4u];
            if (tex0.psm == GS_PSM_CT32)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                std::memcpy(dst, hostVram_ + off, 4u);
            }
            else if (tex0.psm == GS_PSM_CT24)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                dst[0] = hostVram_[off + 0u];
                dst[1] = hostVram_[off + 1u];
                dst[2] = hostVram_[off + 2u];
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
            }
            else
            {
                const uint32_t off = LinearWordAddr16(tex0.tbp0, bw, x, y);
                uint16_t raw = 0u;
                std::memcpy(&raw, hostVram_ + off, 2u);
                ExpandCt16ToRgba8(raw, texa, dst);
            }
        }
    }
}

void GSGlVram::DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t y0,
                                      uint32_t bandH,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * bandH);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);

    for (uint32_t row = 0u; row < bandH; ++row)
    {
        const uint32_t y = y0 + row;
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            if (tex0.psm == GS_PSM_T8)
            {
                idx = hostVram_[LinearByteAddr8(tex0.tbp0, bw, x, y)];
            }
            else if (tex0.psm == GS_PSM_T4)
            {
                const uint32_t byteOff = LinearByteAddr8(tex0.tbp0, bw, x >> 1u, y);
                const uint8_t b = hostVram_[byteOff];
                idx = (x & 1u) ? static_cast<uint8_t>((b >> 4u) & 0x0Fu) : static_cast<uint8_t>(b & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T8H)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = hostVram_[off + 3u];
            }
            else if (tex0.psm == GS_PSM_T4HL)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>(hostVram_[off + 3u] & 0x0Fu);
            }
            else if (tex0.psm == GS_PSM_T4HH)
            {
                const uint32_t off = LinearWordAddr32(tex0.tbp0, bw, x, y);
                idx = static_cast<uint8_t>((hostVram_[off + 3u] >> 4u) & 0x0Fu);
            }
            outIndices[static_cast<size_t>(row) * width + x] = idx;
        }
    }
}

// 落点：替换 GSGlVram::ResolveAndBindTexture 中的 R2T 非自采样屏障 + 路径 2/路径 1 上传段
    // （在 exactRtMatch 分支中，若 overlappingRt != currentlyBoundDrawRt，追加显式 R2T 内存屏障）
            if (overlappingRt == currentlyBoundDrawRt)
            {
                // ... 保留原有 TextureBarrier / selfSampleCopyTex 隔离逻辑 ...
            }
            else if (gl.MemoryBarrier != nullptr)
            {
                // R2T 屏障：确保前序 FBO 颜色写入对后续纹理采样可见
                gl.MemoryBarrier(gs_gl_const::kTextureFetchBarrierBit | gs_gl_const::kFramebufferBarrierBit);
            }

    // 路径 2（调色板纹理）：首次全量 TexImage2D，后续按脏行带 TexSubImage2D
    if (IsPalettedPsm(tex0.psm))
    {
        const GSGlPaletteTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th};
        PaletteTexEntry &entry = paletteTexCache_[key];
        const bool isFirstAlloc = (entry.indexTex == 0u);
        if (isFirstAlloc)
        {
            gl.GenTextures(1, &entry.indexTex);
            entry.width = texW;
            entry.height = texH;
            entry.coveredPages = texPages;
            entry.uploadedEpoch = 0u;
        }

        gl.ActiveTexture(gs_gl_const::kTexture0);
        gl.BindTexture(gs_gl_const::kTexture2D, entry.indexTex);

        if (isFirstAlloc)
        {
            DecodePalettedBandToR8(tex0, texW, 0u, texH, scratchR8_);
            gl.PixelStorei(kGlUnpackAlignment, 1);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
            gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
            gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlR8),
                          static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                          kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
            entry.uploadedEpoch = hostWriteEpoch_;
            entry.lastTexFlushEpoch = texFlushEpoch_;
            ++stats_.paletteTexUploads;
            stats_.hostToGpuBytes += scratchR8_.size();
        }
        else if (entry.uploadedEpoch < hostWriteEpoch_)
        {
            std::vector<std::pair<uint32_t, uint32_t>> bands;
            CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                                 texW, texH, entry.uploadedEpoch, bands);
            if (!bands.empty())
            {
                gl.PixelStorei(kGlUnpackAlignment, 1);
                for (const auto &[by0, by1] : bands)
                {
                    const uint32_t bh = by1 - by0;
                    DecodePalettedBandToR8(tex0, texW, by0, bh, scratchR8_);
                    gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                     static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                     kGlRed, gs_gl_const::kUnsignedByte, scratchR8_.data());
                    stats_.hostToGpuBytes += scratchR8_.size();
                }
                ++stats_.paletteTexUploads;
            }
            entry.uploadedEpoch = hostWriteEpoch_;
            entry.lastTexFlushEpoch = texFlushEpoch_;
        }
        else
        {
            entry.lastTexFlushEpoch = texFlushEpoch_;
        }

        // 同步 CLUT 纹理槽到 t1（保持原逻辑不变）
        gl.ActiveTexture(kGlTexture1);
        gl.BindTexture(gs_gl_const::kTexture2D, clutTex_);
        if (clutDirty_)
        {
            gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0, 256, 1,
                             gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, clutShadow_.data());
            clutDirty_ = false;
            ++stats_.clutUploads;
            stats_.hostToGpuBytes += 256u * 4u;
        }

        if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
        {
            outResolved.pathKind = GSGlTexPathKind::Paletted;
        }
        outResolved.unit0Tex = entry.indexTex;
        outResolved.unit1ClutTex = clutTex_;
        return true;
    }

    // 路径 1（直接色纹理）：首次全量 TexImage2D，后续按脏行带 TexSubImage2D
    const GSGlDirectTexKey key{tex0.tbp0, tex0.tbw, tex0.psm, tex0.tw, tex0.th,
                               texa.ta0, texa.ta1, static_cast<uint8_t>(texa.aem ? 1u : 0u)};
    DirectTexEntry &entry = directTexCache_[key];
    const bool isFirstAlloc = (entry.tex == 0u);
    if (isFirstAlloc)
    {
        gl.GenTextures(1, &entry.tex);
        entry.width = texW;
        entry.height = texH;
        entry.coveredPages = texPages;
        entry.uploadedEpoch = 0u;
    }

    gl.ActiveTexture(gs_gl_const::kTexture0);
    gl.BindTexture(gs_gl_const::kTexture2D, entry.tex);
    const GSGlInt filter = linearFilter ? kGlLinear : kGlNearest;
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, filter);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
    gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);

    if (isFirstAlloc)
    {
        DecodeDirectBandToRgba8(tex0, texa, texW, 0u, texH, scratchRgba_);
        gl.PixelStorei(kGlUnpackAlignment, 4);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(gs_gl_const::kRgba8),
                      static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(texH), 0,
                      gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
        ++stats_.directTexUploads;
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else if (entry.uploadedEpoch < hostWriteEpoch_)
    {
        std::vector<std::pair<uint32_t, uint32_t>> bands;
        CollectDirtyRowBands(tex0.tbp0, std::max<uint32_t>(1u, tex0.tbw), tex0.psm,
                             texW, texH, entry.uploadedEpoch, bands);
        if (!bands.empty())
        {
            gl.PixelStorei(kGlUnpackAlignment, 4);
            for (const auto &[by0, by1] : bands)
            {
                const uint32_t bh = by1 - by0;
                DecodeDirectBandToRgba8(tex0, texa, texW, by0, bh, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, static_cast<GSGlInt>(by0),
                                 static_cast<GSGlSizei>(texW), static_cast<GSGlSizei>(bh),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
            ++stats_.directTexUploads;
        }
        entry.uploadedEpoch = hostWriteEpoch_;
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }
    else
    {
        entry.lastTexFlushEpoch = texFlushEpoch_;
    }

    if (outResolved.pathKind != GSGlTexPathKind::Reinterpret)
    {
        outResolved.pathKind = GSGlTexPathKind::DirectColor;
    }
    outResolved.unit0Tex = entry.tex;
    return true;
```

### 验证方式
1. 开启 `PS2X_GL_TEX_INCREMENTAL=1`：对 256×256 `CT32` 纹理首次采样后，仅通过 `WriteVram` 改写第 1 页（前 32 行），再次采样，检查 `stats_.hostToGpuBytes` 增量应为 `256 * 32 * 4 = 32768 B`（而非全图 `262144 B`）。
2. 向无关 VRAM 页执行 `UploadImage` 后调用 `TextureFlush()`，再次采样原纹理，验证 `stats_.directTexUploads` 不增加（0 字节重传）。
3. 将 FBO 渲染结果作为纹理采样（同格式与跨格式各 1 组），逐像素比对 CPU 后端结果。

### 未验证风险
- 当前 `DecodeDirectBandToRgba8` / `DecodePalettedBandToR8` 仍沿用原文件的线性偏移辅助函数，未改写为 `GSMem` swizzle LUT（避免在本补丁中引入与既有非索引镜像路径的交叉行为变化）；待纹理 swizzle 专项统一替换。

---

## c) 非阻塞 PBO 收割路径真正启用

### 裁决要点
- **失败点定位**：
  1. `GSGlProcs` 未加载 `glGetSynciv` 与 `glWaitSync`，非阻塞探测依赖 `glClientWaitSync(0, 0)`，在部分 Intel 驱动上可能隐式触发轻量同步。
  2. **首帧/未就绪黑屏缺陷**：在 `GSGlHwBackend::Present()` 尾部，当 `cfg_.pboNonBlocking == true` 且首帧/旧槽未就绪（`harvested == false`）时，代码跳过 `PullGpuPagesToHost(dispPages)` 直接 `return cpu_->Present(request)`——而此时 `hostVram_` 尚无 GPU 渲染内容，**直接产出黑屏**。
  3. **槽覆写竞态与回放隔离缺失**：`SubmitAsyncPresentReadback` 覆写仍在途的槽时只删 fence 未 orphan 缓冲区；`GSGlConfig` 缺少 `replayCompareMode` 强制同步隔离。
- **裁决口径**：
  - **非阻塞探测**：优先使用 `glGetSynciv(slot.fence, GL_SYNC_STATUS, 1, nullptr, &status)` 检查 `GL_SIGNALED`（零阻塞），`GetSynciv == nullptr` 时回退 `ClientWaitSync(..., 0, 0)`；空槽或未就绪槽绝不 `MapBufferRange`。
  - **不黑屏验收条件**：`GSGlClutCache` 缓存 `lastValidPresentFrame`；非阻塞模式下若旧槽未就绪：已有匹配尺寸的缓存有效帧则复用（零阻塞），否则（首帧或尺寸变化）回退 `PullGpuPagesToHost(dispPages)` + `cpu_->Present(request)`，绝不读空 PBO 或出黑帧。
  - **阻塞 / 回放比对强制同步**：`!cfg_.pboNonBlocking || cfg_.replayCompareMode` 时禁用非阻塞复用，强制同步收割本帧槽（`glClientWaitSync(GL_SYNC_FLUSH_COMMANDS_BIT)` + 阻塞 `glMapBufferRange`；注：`glWaitSync` 为 GPU 端等待，CPU 端读取仍须由 `glClientWaitSync` 保证可见性）。
  - **设备丢失粘性**：`MapBufferRange == nullptr` 或超时/上下文丢失时，依次解绑 PBO → 解绑 FBO → 删除全部 in-flight `GLsync` → `MarkDeviceLost` → 粘性回退 `cpu_->Present`。

### 完整函数级补丁

#### 补丁 c-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h` 与 `gs_gl_device.cpp`（加载 `glGetSynciv` / `glWaitSync`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kSyncStatus = 0x9114u;
inline constexpr GSGlEnum kUnsignaled = 0x9118u;
inline constexpr GSGlEnum kSignaled = 0x9119u;
inline constexpr GSGlUint64 kTimeoutIgnored = 0xFFFFFFFFFFFFFFFFull;

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h struct GSGlProcs 内 DeleteSync 之后追加
    void(GS_GL_APIENTRY *GetSynciv)(GSGlSync sync, GSGlEnum pname, GSGlSizei bufSize,
                                    GSGlSizei *length, GSGlInt *values) = nullptr;
    void(GS_GL_APIENTRY *WaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp LoadGlProcs 中 glDeleteSync 之后追加
    requiredOk &= AssignProc(*this, "glGetSynciv", procs_.GetSynciv);
    AssignProc(*this, "glWaitSync", procs_.WaitSync); // 可选 GPU 端同步入口
```

#### 补丁 c-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（替换 `SubmitAsyncPresentReadback` 与 `TryHarvestPresentReadback`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp 替换 SubmitAsyncPresentReadback 与 TryHarvestPresentReadback
bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    const bool wasInFlight = slot.inFlight;
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }
    slot.inFlight = false;

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    // 容量不足或覆写仍在途槽时执行 buffer orphaning，避免与 GPU 异步写入冲突
    if (slot.capacityBytes < neededBytes || wasInFlight)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    gl.Flush();

    // 槽位翻转：presentWriteSlot_ 指向旧槽（下一帧优先收割），presentWriteSlot_^1u 为本帧刚提交槽
    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto cleanupAllPresentFencesOnLoss = [&]() noexcept
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);
        for (PresentPboSlot &s : presentPbos_)
        {
            if (s.fence != nullptr && gl.DeleteSync != nullptr)
            {
                gl.DeleteSync(s.fence);
                s.fence = nullptr;
            }
            s.inFlight = false;
            s.width = 0u;
            s.height = 0u;
        }
    };

    auto isSignaledNonBlocking = [&](GSGlSync fence) noexcept -> bool
    {
        if (gl.GetSynciv != nullptr)
        {
            GSGlInt status = static_cast<GSGlInt>(gs_gl_const::kUnsignaled);
            GSGlSizei len = 0;
            gl.GetSynciv(fence, gs_gl_const::kSyncStatus, 1, &len, &status);
            return (len == 1 && static_cast<GSGlEnum>(status) == gs_gl_const::kSignaled);
        }
        const GSGlEnum res = gl.ClientWaitSync(fence, 0u, 0ull);
        return (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied);
    };

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        // 防读空 PBO：槽未在途、无 fence 或尺寸为 0 立即返回 false
        if (!slot.inFlight || slot.fence == nullptr || slot.width == 0u || slot.height == 0u)
        {
            return false;
        }

        if (!isSignaledNonBlocking(slot.fence))
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            const GSGlEnum waitRes =
                gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                if (waitRes == gs_gl_const::kWaitFailed)
                {
                    cleanupAllPresentFencesOnLoss();
                    device_->MarkDeviceLost("Present PBO ClientWaitSync returned GL_WAIT_FAILED");
                }
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            cleanupAllPresentFencesOnLoss();
            if (!device_->CheckAndHandleContextLoss())
            {
                device_->MarkDeviceLost("Present PBO MapBufferRange returned nullptr");
            }
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞或回放比对路径：强同步收割本帧刚提交槽 (^1u)，并清理旧槽残留 fence
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞双槽流水：仅非阻塞收割上一帧旧槽；旧槽未就绪再探测本帧槽
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}
```

#### 补丁 c-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（`GSGlClutCache` 增加有效帧缓存，替换 `Present` 路径 C 与尾部兜底）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp struct GSGlClutCache 内新增成员并在 Reset() 清空
    PresentationFrame lastValidPresentFrame{};
    // Reset() 中追加：
    lastValidPresentFrame = PresentationFrame{};

// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp 替换 Present() 路径 C 至函数末尾
    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GLsync 读回显示矩形
    // 回放比对模式下强制关闭非阻塞复帧，确保逐帧精确对齐 CPU 基准
    const bool useNonBlocking = cfg_.pboNonBlocking && !cfg_.replayCompareMode;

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

        uint32_t outW = 0u;
        uint32_t outH = 0u;
        // 1) 非阻塞路径先尝试收割上一帧旧槽；阻塞/回放比对路径直接提交本帧后同步收割
        if (useNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        }
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        if (!harvested && submitted && !useNonBlocking)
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
            if (clut_)
            {
                clut_->lastValidPresentFrame = frame;
            }
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 非阻塞模式且槽未就绪：若已有同尺寸/同源有效帧则复用，避免黑屏与阻塞；
    // 首帧或分辨率变化（无缓存有效帧）则拉回显示页走 CPU，绝不产出黑帧或读空 PBO
    if (useNonBlocking && clut_ && static_cast<bool>(clut_->lastValidPresentFrame) &&
        clut_->lastValidPresentFrame.width == disp.width &&
        clut_->lastValidPresentFrame.height == disp.height &&
        clut_->lastValidPresentFrame.sourceFbp == disp.source.fbp)
    {
        return clut_->lastValidPresentFrame;
    }

    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);
```

### 验证方式
1. `PS2X_GL_PBO_NONBLOCKING=1` 连续提交 10 帧不同纯色 Clear + Present：验证第 0 帧非黑屏（回退 CPU 产出有效帧），第 1–9 帧 `pboSyncWaitCount == 0` 且无黑帧。
2. `PS2X_GL_PBO_NONBLOCKING=1 PS2X_GL_REPLAY_COMPARE=1`：验证每帧像素与 CPU 后端 0 延迟逐帧一致（强制同步生效）。
3. 注入 `PS2X_GL_FAIL_TEST=runtime_loss` 后调用 `Present`，验证设备粘性降级且无 `GLsync` 泄漏。

### 未验证风险
- HD 4400 驱动 `20.19.15.4531` 下 `glGetSynciv(GL_SYNC_STATUS)` 在极少数老驱动版本上可能直到 `glFlush()` 后才推进信号；当前 `SubmitAsyncPresentReadback` 尾部已显式调用 `gl.Flush()`，仍需在目标机确认首帧后第 2 帧即可命中 `GL_SIGNALED`。

---

## d) 独立隐藏窗口 HGLRC + 互斥

### 裁决要点
- **失败点定位**：
  1. `GSGlDevice` 自身无互斥锁：`GSGlScopedMakeCurrent` 若被渲染线程与主线程（raylib）并发调用，对同一 `HGLRC` 并发 `wglMakeCurrent` 在 WGL 下会失败（`ERROR_BUSY`）并误触设备丢失。
  2. **长期句柄泄漏风险**：Windows 要求 `DestroyWindow(hwnd_)` 必须在创建该窗口的线程执行；若 `Initialize()` 与 `Shutdown()` 不在同一线程，`DestroyWindow` 会静默失败导致 `HWND`/`HDC` 泄漏。
  3. **上下文属性未对齐 `forceGl33Context`**：当前版本探测写死 `4.6..3.3`，缺少强制 3.3 Core 的上下文级降级开关。
- **裁决口径**：
  - **设备级可重入互斥锁 `contextMtx_`** 由 `GSGlScopedMakeCurrent` 持有至作用域结束：锁内保存 `prevDc/prevRc` → 绑定隐藏窗口 `hdc_/hglrc_` → 离开作用域必恢复 `prevDc/prevRc`（与 raylib 主线程上下文零冲突）。
  - **跨线程检测与粘性降级**：复用外部上下文（`!ownsContext_`）或开启 `strictOwnerThread` 时，跨线程立即 `MarkDeviceLost`；默认独立隐藏窗口模式下由 `contextMtx_` 串行化，若 `wglMakeCurrent` 失败则粘性降级到 `GSCpuBackend`。
  - **重复创建去重与句柄防泄漏**：`Initialize()` 持锁先 `Shutdown()` 清理旧实例；记录 `windowThreadId_`，跨线程销毁时通过 `PostMessageW(hwnd, WM_CLOSE, 0, 0)` 避免静默泄漏，并用原子活跃计数做诊断校验。

### 完整函数级补丁

#### 补丁 d-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（为 `GSGlScopedMakeCurrent` 与 `GSGlDevice` 增加互斥锁与线程/去重状态）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 顶部新增 #include <mutex>
#include <mutex>

// 落点：替换 class GSGlScopedMakeCurrent
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }

private:
    GSGlDevice *device_ = nullptr;
    std::unique_lock<std::recursive_mutex> lock_;
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};

// 落点：GSGlDevice private 区新增成员（紧接 ownerThreadId_ 之后）
    mutable std::recursive_mutex contextMtx_;
    uint32_t windowCreatorOsTid_ = 0u;
    bool strictOwnerThread_ = false;
    bool forceGl33Context_ = false;
```

#### 补丁 d-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp`（替换 `GSGlScopedMakeCurrent`、`Initialize`、`MakeCurrentInternal`、`CreateOffscreenCoreContext` 版本探测段、`CleanupPlatformHandles`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp 替换 GSGlScopedMakeCurrent 构造/析构
GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device),
      lock_(device.contextMtx_)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && changed_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, changed_);
    }
    // lock_ 在 RestoreCurrentInternal 之后析构，保证 HGLRC 解绑/恢复后再放锁
}

// 落点：GSGlDevice::Initialize 中在 debugEnabled_ 解析之后追加：
    strictOwnerThread_ = config.strictOwnerThread || ReadEnvBool("PS2X_GL_STRICT_OWNER_THREAD", false);
    forceGl33Context_ = config.forceGl33Context || ReadEnvBool("PS2X_GL_FORCE_GL33", false);

// 落点：替换 GSGlDevice::MakeCurrentInternal
bool GSGlDevice::MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept
{
    outPrevDc = nullptr;
    outPrevRc = nullptr;
    outChanged = false;

#ifndef _WIN32
    return false;
#else
    if (hdc_ == nullptr || hglrc_ == nullptr || deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    // 外部上下文（如 raylib 主上下文）或显式严格单线程模式下禁止跨线程切换
    if ((!ownsContext_ || strictOwnerThread_) && std::this_thread::get_id() != ownerThreadId_)
    {
        MarkDeviceLost(ownsContext_ ? "owned GL context accessed from non-owner thread (strict mode)"
                                    : "adopted external GL context accessed from non-owner thread");
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        return true;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    outChanged = true;
    return true;
#endif
}

// 落点：替换 GSGlDevice::CreateOffscreenCoreContext 第 3 步版本尝试循环与句柄赋值段
    struct VersionAttempt
    {
        int major;
        int minor;
    };
    constexpr std::array<VersionAttempt, 6> kAttempts{{
        {4, 6},
        {4, 5},
        {4, 4},
        {4, 3},
        {4, 2},
        {3, 3},
    }};

    HGLRC realRc = nullptr;
    for (const VersionAttempt &attempt : kAttempts)
    {
        // PS2X_GL_FORCE_GL33=1 时跳过 4.6..4.2，直接创建 GL 3.3 Core
        if (forceGl33Context_ && (attempt.major > 3 || attempt.minor > 3))
        {
            continue;
        }
        const int contextFlags =
            kWglContextForwardCompatibleBitArb | (debugEnabled_ ? kWglContextDebugBitArb : 0);
        const int ctxAttribs[] = {
            kWglContextMajorVersionArb,
            attempt.major,
            kWglContextMinorVersionArb,
            attempt.minor,
            kWglContextProfileMaskArb,
            kWglContextCoreProfileBitArb,
            kWglContextFlagsArb,
            contextFlags,
            0,
        };

        realRc = pWglCreateCtxAttribs(realDc, nullptr, ctxAttribs);
        if (realRc != nullptr)
        {
            if (debugEnabled_)
            {
                std::fprintf(stderr, "[GS-GL] Created offscreen WGL Core context %d.%d.\n",
                             attempt.major, attempt.minor);
            }
            break;
        }
    }

    if (realRc == nullptr)
    {
        if (debugEnabled_)
        {
            std::fprintf(stderr, "[GS-GL] Failed to create any WGL Core context.\n");
        }
        ReleaseDC(realWnd, realDc);
        DestroyWindow(realWnd);
        restoreSaved();
        return false;
    }

    hwnd_ = static_cast<void *>(realWnd);
    hdc_ = static_cast<void *>(realDc);
    hglrc_ = static_cast<void *>(realRc);
    windowCreatorOsTid_ = static_cast<uint32_t>(GetCurrentThreadId());
    ownsContext_ = true;

    restoreSaved();
    return true;

// 落点：替换 GSGlDevice::CleanupPlatformHandles
void GSGlDevice::CleanupPlatformHandles() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_)
    {
        if (hglrc_ != nullptr)
        {
            if (wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(static_cast<HGLRC>(hglrc_));
        }
        if (hdc_ != nullptr && hwnd_ != nullptr)
        {
            ReleaseDC(static_cast<HWND>(hwnd_), static_cast<HDC>(hdc_));
        }
        if (hwnd_ != nullptr)
        {
            HWND wnd = static_cast<HWND>(hwnd_);
            if (windowCreatorOsTid_ == static_cast<uint32_t>(GetCurrentThreadId()))
            {
                DestroyWindow(wnd);
            }
            else
            {
                // Windows 不允许跨线程 DestroyWindow；发送 WM_CLOSE 避免静默吞错
                PostMessageW(wnd, WM_CLOSE, 0, 0);
            }
        }
    }

    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    windowCreatorOsTid_ = 0u;
    ownsContext_ = false;

    if (opengl32Module_ != nullptr)
    {
        FreeLibrary(static_cast<HMODULE>(opengl32Module_));
        opengl32Module_ = nullptr;
    }
#else
    hglrc_ = nullptr;
    hdc_ = nullptr;
    hwnd_ = nullptr;
    windowCreatorOsTid_ = 0u;
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
```

### 验证方式
1. 在 raylib 5.5 已创建主窗口并绑定主 `HGLRC` 的线程上，连续调用 100 次 `Initialize()` / `Shutdown()`，每次前后断言 `wglGetCurrentContext()` 与 raylib 主上下文完全一致，且 Windows 任务管理器 GDI / USER 对象句柄数无单调增长。
2. 开 `PS2X_GL_STRICT_OWNER_THREAD=1` 在子线程调用 `Submit()`，验证立即触发 `MarkDeviceLost` 并安全回退 `GSCpuBackend` 不崩溃。
3. 开 `PS2X_GL_FORCE_GL33=1` 启动，检查诊断日志 `Caps: GL 3.3`。

### 未验证风险
- 跨线程 `PostMessageW(WM_CLOSE)` 仅在原创建线程存在消息泵时才会真正回收隐藏窗口；若调用方在无消息循环的后台线程创建后又在主线程销毁，仍应由上层保证 `Initialize`/`Shutdown` 同线程配对。

---

## e) ABE / 透明图元走 GPU

### 裁决要点
- **先回答现状**：现有 glhw shader 与状态层 **已部分支持 ABE**（已映射 5 种 `(A,B,C,D)` 到 `glBlendEquationSeparate`/`glBlendFuncSeparate`/`glBlendColor`，shader 已支持 `tcc=0` 顶点 Alpha 与 `tcc=1` 纹理 Alpha 及 `0x80 == 1.0` 的 `alphaScale2x`），但存在 **3 处必须修补的缺陷**：
  1. **`alpha.fix > 0x80` 被静默截断**：`MapGsAlphaBlend` 对 `fix / 128.0f` 做了 `clamp(..., 1.0f)`，但 PS2 `FIX` 可达 `0xFF`（$\approx 1.992\times$），GL `glBlendColor` 无法表达 $> 1.0$，必须判 `Unsupported` 回退 CPU。
  2. **单源混合污染 FBO Alpha**：现有 shader 把 `o_color.a` 乘 `255/128` 供 `GL_SRC_ALPHA` 使用，但同时用 `srcAlpha=GL_ONE, dstAlpha=GL_ZERO` 写进 FBO，导致 CT32 帧缓冲 Alpha 被错误放大 2 倍（`0x80` 变成 `0xFF`）。补丁通过可选双源混合（`o_color` 保持原始未放大 Alpha，`o_blendAlpha` 输出 2x Alpha 供 `GL_SRC1_ALPHA`）根治。
  3. **可精确硬件化的组合覆盖不足**：补齐 `(2,0,2,1)`、`(1,0,0,0)`、`(1,0,2,0)`、`(0,2,0,2)`、`(0,2,2,2)` 及 `A==B` / `A=2,B=2` 退化组合，减少不必要的 CPU 回退，同时绝不一刀切过滤透明混合。

#### PS2 ALPHA `(A, B, C, D)` 映射与不支持判定表
PS2 公式：$C_{\text{out}} = \lfloor (A - B) \times C / 128 \rfloor + D$（$A,B,D \in \{0:\text{Cs}, 1:\text{Cd}, 2:0\}$；$C \in \{0:\text{As}, 1:\text{Ad}, 2:\text{FIX}\}$）

| 组别 | `(A, B, C, D)` | 数学语义 | GL `eqRgb` | `srcRgb` | `dstRgb` | `srcAlpha / dstAlpha` | 附加条件 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **支持** | `(0, 1, 0, 1)` | $(C_s - C_d)A_s + C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE_MINUS_SRC_ALPHA` / `ONE_MINUS_SRC1_ALPHA` | `ONE / ZERO` | 常规半透 |
| **支持** | `(0, 2, 0, 1)` | $C_s A_s + C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 粒子/光晕叠加 |
| **支持** | `(2, 0, 0, 1)` | $C_d - C_s A_s$ | `FUNC_REVERSE_SUBTRACT` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 阴影减法 |
| **支持** | `(1, 0, 0, 0)` | $C_s(1-A_s) + C_d A_s$ | `FUNC_ADD` | `ONE_MINUS_SRC_ALPHA` / `ONE_MINUS_SRC1_ALPHA` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE / ZERO` | 反向插值 |
| **支持** | `(0, 2, 0, 2)` | $C_s A_s$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ZERO` | `ONE / ZERO` | 预乘输出 |
| **支持** | `(0, 1, 2, 1)` | $(C_s - C_d)\text{FIX} + C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE_MINUS_CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(0, 2, 2, 1)` | $C_s \text{FIX} + C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(2, 0, 2, 1)` | $C_d - C_s \text{FIX}$ | `FUNC_REVERSE_SUBTRACT` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(1, 0, 2, 0)` | $C_s(1-\text{FIX}) + C_d \text{FIX}$ | `FUNC_ADD` | `ONE_MINUS_CONSTANT_ALPHA` | `CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `(0, 2, 2, 2)` | $C_s \text{FIX}$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ZERO` | `ONE / ZERO` | `fix <= 0x80` |
| **支持** | `A == B`（含 `2,2`） | $D$（$C_s / C_d / 0$） | `FUNC_ADD` | `D==0?ONE:ZERO` | `D==1?ONE:ZERO` | `ONE / ZERO` | 任意 `C` |
| **回退 CPU** | 任意 `C == 1` (`Ad`) | 依赖目标 Alpha 2x 倍率 | — | — | — | — | GL `DST_ALPHA` 缺 2x |
| **回退 CPU** | 任意 `C == 2` 且 `fix > 0x80` | 因子 $> 1.0$ 增益 | — | — | — | — | `BlendColor` 截断到 1.0 |
| **回退 CPU** | `(0,1,*,0)` / `(1,2,*,1)` / `(0,2,*,0)` 等双倍项 | 含 $2C_s$ 或 $2C_d$ 系数 | — | — | — | — | GL 单次混合无法表达 |
| **回退 CPU** | `PABE == 1` 或 `FBA != 0` | 逐像素条件 ABE / 写 Alpha 置顶位 | — | — | — | — | 已在 `EvaluateGlBatch` 拒绝 |

- **纹理 Alpha (`tcc`/`TEXA`) vs 顶点固定 Alpha**：
  - `tme == 0` 或 `tcc == 0`：Alpha 来自顶点色 `v_color.a`（`GSVertex::a`，`0x80 == 1.0`）。
  - `tme == 1 && tcc == 1`：Alpha 经 `ApplyTextureFunction` 由纹理 Alpha（CT32 原始 Alpha / CT24 `TEXA.TA0` / CT16 `TEXA.TA0|TA1|AEM` / CLUT Alpha）与顶点 Alpha 按 `TFX`（`MODULATE` 2x、`DECAL` 直取、`HIGHLIGHT` 相加、`HIGHLIGHT2` 直取）合成后再进入 Alpha Test 与 Blend。

### 完整函数级补丁

#### 补丁 e-1：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 增补双源混合因子）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h 命名空间 gs_gl_const 内追加
inline constexpr GSGlEnum kSrc1Alpha = 0x8589u;
inline constexpr GSGlEnum kOneMinusSrc1Alpha = 0x88FBu;
```

#### 补丁 e-2：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` 与 `gs_gl_state.cpp`（扩展 `GSGlAlphaKind` 与 `MapGsAlphaBlend`）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h 替换 enum class GSGlAlphaKind 与 MapGsAlphaBlend 声明
enum class GSGlAlphaKind : uint8_t
{
    Disabled = 0,
    SrcAlphaInvSrcAlpha = 1, // (Cs - Cd) * As + Cd
    AdditiveSrcAlpha = 2,    // Cs * As + Cd
    FixAlphaBlend = 3,       // (Cs - Cd) * FIX + Cd
    AdditiveFixAlpha = 4,    // Cs * FIX + Cd
    ReverseSubSrcAlpha = 5,  // Cd - Cs * As
    ReverseSubFixAlpha = 6,  // Cd - Cs * FIX
    InvSrcAlphaBlend = 7,    // (Cd - Cs) * As + Cs
    InvFixAlphaBlend = 8,    // (Cd - Cs) * FIX + Cs
    MulSrcAlpha = 9,         // Cs * As
    MulFixAlpha = 10,        // Cs * FIX
    CopySrc = 11,            // Cs (A == B, D == 0)
    KeepDst = 12,            // Cd (A == B, D == 1)
    ZeroOut = 13,            // 0  (A == B, D == 2)
    Unsupported = 255,
};

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha, bool useDualSource = false) noexcept;
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 替换 MapGsAlphaBlend，并在 EvaluateGlBatch 第 5 节接入开关
GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha, bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // 1) A == B 退化为纯 D（与 C 无关，不会引入 Ad 或 >1.0 增益误差）
    if (alpha.a == alpha.b)
    {
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        if (alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::CopySrc;
            m.srcRgb = kGlOne;
            m.dstRgb = kGlZero;
            return m;
        }
        if (alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::KeepDst;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlOne;
            return m;
        }
        if (alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::ZeroOut;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlZero;
            return m;
        }
    }

    // 2) C == 1 (Ad) 需目标 Alpha 2x，GL 固定混合无法精确表达 -> 回退 CPU
    if (alpha.c == 1u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 3) C == 2 (FIX) 且 fix > 0x80 表示 >1.0 增益，GL BlendColor 会截断到 1.0 -> 回退 CPU
    if (alpha.c == 2u && alpha.fix > 0x80u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const GSGlEnum srcA = useDualSource ? gs_gl_const::kSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? gs_gl_const::kOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;
    const float fixNorm = static_cast<float>(alpha.fix) * (1.0f / 128.0f);

    // As 系列 (C == 0)
    if (alpha.c == 0u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = invSrcA;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::InvSrcAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = invSrcA; m.dstRgb = srcA;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::MulSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA; m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
    }

    // FIX 系列 (C == 2, fix <= 0x80)
    if (alpha.c == 2u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::FixAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOneMinusConstantAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveFixAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubFixAlpha;
            m.eqRgb = kGlFuncReverseSubtract; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::InvFixAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlOneMinusConstantAlpha; m.dstRgb = kGlConstantAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::MulFixAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

// 落点：EvaluateGlBatch 第 5 节替换原 Alpha 混合检查块
    // 5) Alpha 混合检查（PS2X_GL_ABE_GPU=0 时将全部 abe=1 回退 CPU 便于 A/B 排障）
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    if (st.prim.abe && !config.enableGpuAlphaBlend)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableDualSourceBlend);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
```

#### 补丁 e-3：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` 与 `gs_gl_hw_backend.cpp`（双源混合可选输出 + `alphaScale2x` 完整判定）
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 新增 kFragmentFboDualSrcMain 并在 Initialize 中按 config.enableDualSourceBlend && supportsDualSourceBlend_ 选用
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendAlpha;

void main()
{
    bool dropFrag = false;
    // 双源混合路径：关闭单源内的 alphaScale2x 覆盖，o_color.a 保留 PS2 原始未放大 Alpha 写入 FBO，
    // o_blendAlpha.a 承载 2x 混合系数供 GL_SRC1_ALPHA 使用
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    float scaledA = clamp(outCol.a * (255.0 / 128.0), 0.0, 1.0);
    o_color = outCol;
    o_blendAlpha = vec4(0.0, 0.0, 0.0, scaledA);
}
)GLSL";

// 落点：GSGlShaders::Initialize 构造 fsFboSrc 处替换
    const bool useDualSrcShader = config.enableDualSourceBlend && supportsDualSourceBlend_;
    fsFboSrc = versionHeader + kFragmentCommonHelpers +
               (useDualSrcShader ? kFragmentFboDualSrcMain : kFragmentFboMain);
```

```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp FlushPendingLocked 替换 u.alphaScale2x 计算
    // 仅单源混合且使用 As 因子时需在 ShadeGsFragment 中 2x 放大 Alpha；
    // 双源混合下 o_blendAlpha.a 独立承载 2x，避免污染 FBO Alpha 通道
    const bool usesSrcAlphaFactor =
        (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::InvSrcAlphaBlend ||
         pending_->blend.kind == GSGlAlphaKind::MulSrcAlpha);
    const bool dualSrcActive = cfg_.enableDualSourceBlend && shaders_->SupportsDualSourceBlend();
    u.alphaScale2x = (usesSrcAlphaFactor && !dualSrcActive) ? 1u : 0u;
```

### 验证方式（逐像素自检用例）
构建 4 组 64×64 `CT32` 离屏自检（每组同时跑 `GSCpuBackend` 与 `GSGlHwBackend`，逐像素比对 `ReadVram`）：
1. **纯色叠加（Additive `Cs*As+Cd`）**：底色 `(40, 60, 80, 0x80)`，叠加顶点色 `(100, 100, 100, 0x40)`（`As=0x40` 即 `0.5`），预期 RGB 为 `(90, 110, 130)`（允许 $\pm 1$ 舍入误差）；开启 `PS2X_GL_DUAL_SRC_BLEND=1` 时验证目标 Alpha 保持 `0x40` 而非 `0x80`。
2. **纹理 Alpha（`tme=1, tcc=1, tfx=DECAL`, `(Cs-Cd)*As+Cd`）**：底色 `(200, 0, 0, 0x80)`，纹理像素 `(0, 200, 0, 0x40)`，预期 RGB 为 `(100, 100, 0)`。
3. **边界 `alpha=0` 与 `alpha=0x80 / 0xFF`**：
   - `As=0x00` 混合 `(Cs-Cd)*As+Cd`：结果必须严格等于底色 `Cd`；
   - `As=0x80` 混合 `(Cs-Cd)*As+Cd`：结果必须严格等于源色 `Cs`；
   - `As=0xFF` 与 `FIX=0xFF`：`FIX=0xFF` 验证 `diag_.rejectCounts[UnsupportedAlphaBlend]` 递增并回退 CPU 产出精确 2x 饱和值。
4. **Kill-switch 对照**：设置 `PS2X_GL_ABE_GPU=0`，确认全部透明图元 `cpuFallbackPrims` 递增且与 CPU 后端 0 差异。

### 未验证风险
- **As > 0x80（`0x81..0xFF`）**：当 `tme=1 && tcc=1` 时，CPU 准入阶段无法预知纹理像素内是否存在 `As > 0x80`；GL 硬件混合会将 `As * 255/128` 截断到 `1.0`（无法表达超亮过曝混合）。若后续实测游戏依赖 `As > 0x80` 的超饱和叠加，需通过 `PS2X_GL_ABE_GPU=0` 定位并按需扩展检测。
- **HD 4400 双源混合**：驱动 `20.19.15.4531` 虽支持 GL 4.3 / `GL_ARB_blend_func_extended`，但 `layout(location = 0, index = 1)` 在 GLSL 330 下需确认是否需要 `#extension GL_ARB_explicit_attrib_location` 或驱动版本校验（当前默认 `enableDualSourceBlend = false`，不影响默认路径）。
WebChannel 会话已建立并关闭 (SID=D9sTc8...NLWQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_ff4ece6494ecc750 requestId=r_6205ecfc864e29e6 responseId=rc_5445905601befcde
生成遥测: 出 21.9K tok · 解码 140.2 t/s (峰值 632) · 端到端 81.1 t/s · 首字 103.4s · 总 269.6s

----- END FILE -----


生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写 GL 设备和上下文的完整代码实现
模型输出:
=== FILE: src/lib/gs/gl/gs_gl_device.h ===
```cpp
#pragma once

#include "runtime/gs/gl/gs_gl_config.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

#ifdef _WIN32
#define GS_GL_APIENTRY __stdcall
#else
#define GS_GL_APIENTRY
#endif

// -----------------------------------------------------------------------------
// 独立于 glad/GLEW 与 <GL/gl.h> 的最小 GL 类型与常量定义（避免污染平台宏）
// -----------------------------------------------------------------------------
using GSGlEnum = uint32_t;
using GSGlBoolean = uint8_t;
using GSGlBitfield = uint32_t;
using GSGlInt = int32_t;
using GSGlUint = uint32_t;
using GSGlSizei = int32_t;
using GSGlUbyte = uint8_t;
using GSGlFloat = float;
using GSGlChar = char;
using GSGlIntptr = std::intptr_t;
using GSGlSizeiptr = std::ptrdiff_t;
using GSGlUint64 = uint64_t;
struct GSGlSyncOpaque;
using GSGlSync = GSGlSyncOpaque *;

namespace gs_gl_const
{
inline constexpr GSGlEnum kNoError = 0x0000u;
inline constexpr GSGlEnum kOutOfMemory = 0x0505u;
inline constexpr GSGlEnum kContextLost = 0x0507u;

inline constexpr GSGlEnum kVendor = 0x1F00u;
inline constexpr GSGlEnum kRenderer = 0x1F01u;
inline constexpr GSGlEnum kVersion = 0x1F02u;
inline constexpr GSGlEnum kShadingLanguageVersion = 0x8B8Cu;
inline constexpr GSGlEnum kMajorVersion = 0x821Bu;
inline constexpr GSGlEnum kMinorVersion = 0x821Cu;
inline constexpr GSGlEnum kNumExtensions = 0x821Du;
inline constexpr GSGlEnum kExtensions = 0x1F03u;
inline constexpr GSGlEnum kMaxTextureSize = 0x0D33u;
inline constexpr GSGlEnum kMaxTextureBufferSize = 0x8C2Bu;

inline constexpr GSGlEnum kColorBufferBit = 0x00004000u;
inline constexpr GSGlEnum kDepthBufferBit = 0x00000100u;
inline constexpr GSGlEnum kTriangles = 0x0004u;
inline constexpr GSGlEnum kScissorTest = 0x0C11u;
inline constexpr GSGlEnum kBlend = 0x0BE2u;
inline constexpr GSGlEnum kDepthTest = 0x0B71u;
inline constexpr GSGlEnum kFramebufferSrgb = 0x8DB9u;

inline constexpr GSGlEnum kUnsignedByte = 0x1401u;
inline constexpr GSGlEnum kFloat = 0x1406u;
inline constexpr GSGlEnum kRgba = 0x1908u;
inline constexpr GSGlEnum kBgra = 0x80E1u;
inline constexpr GSGlEnum kRgba8 = 0x8058u;
inline constexpr GSGlEnum kR32Ui = 0x8236u;

inline constexpr GSGlEnum kTexture2D = 0x0DE1u;
inline constexpr GSGlEnum kTextureBuffer = 0x8C2Au;
inline constexpr GSGlEnum kTexture0 = 0x84C0u;
inline constexpr GSGlEnum kArrayBuffer = 0x8892u;
inline constexpr GSGlEnum kPixelPackBuffer = 0x88EBu;

inline constexpr GSGlEnum kStreamDraw = 0x88E0u;
inline constexpr GSGlEnum kDynamicDraw = 0x88E8u;
inline constexpr GSGlEnum kStreamRead = 0x88E1u;

inline constexpr GSGlBitfield kMapReadBit = 0x0001u;
inline constexpr GSGlBitfield kMapWriteBit = 0x0002u;
inline constexpr GSGlBitfield kMapInvalidateRangeBit = 0x0004u;
inline constexpr GSGlBitfield kMapUnsynchronizedBit = 0x0020u;
inline constexpr GSGlBitfield kMapPersistentBit = 0x0040u;
inline constexpr GSGlBitfield kMapCoherentBit = 0x0080u;

inline constexpr GSGlEnum kSyncGpuCommandsComplete = 0x9117u;
inline constexpr GSGlBitfield kSyncFlushCommandsBit = 0x00000001u;
inline constexpr GSGlEnum kAlreadySignaled = 0x911Au;
inline constexpr GSGlEnum kConditionSatisfied = 0x911Cu;
inline constexpr GSGlEnum kTimeoutExpired = 0x911Bu;
inline constexpr GSGlEnum kWaitFailed = 0x911Du;

inline constexpr GSGlEnum kFramebuffer = 0x8D40u;
inline constexpr GSGlEnum kReadFramebuffer = 0x8CA8u;
inline constexpr GSGlEnum kDrawFramebuffer = 0x8CA9u;
inline constexpr GSGlEnum kColorAttachment0 = 0x8CE0u;
inline constexpr GSGlEnum kFramebufferComplete = 0x8CD5u;

inline constexpr GSGlEnum kVertexShader = 0x8B31u;
inline constexpr GSGlEnum kFragmentShader = 0x8B30u;
inline constexpr GSGlEnum kCompileStatus = 0x8B81u;
inline constexpr GSGlEnum kLinkStatus = 0x8B82u;
inline constexpr GSGlEnum kInfoLogLength = 0x8B84u;

inline constexpr GSGlBitfield kShaderImageAccessBarrierBit = 0x00000020u;
inline constexpr GSGlBitfield kTextureFetchBarrierBit = 0x00000008u;
} // namespace gs_gl_const

// -----------------------------------------------------------------------------
// GL 能力分级结构（供着色器路径与环形缓冲路径选择；探测失败一律保守降级）
// -----------------------------------------------------------------------------
struct GSGlCaps
{
    uint32_t majorVersion = 0u;
    uint32_t minorVersion = 0u;
    uint32_t maxTextureSize = 0u;
    uint32_t maxTextureBufferSize = 0u;

    bool isHardwareRenderer = false;
    bool adoptedExistingContext = false;

    bool hasWglCreateContext = false;
    bool hasWglCreateContextProfile = false;
    bool hasFramebufferSrgb = false;
    bool hasSync = false;

    // 可选高版本能力（同时要求扩展/版本满足且函数指针非空）
    bool hasImageLoadStore = false;         // GL 4.2+ 或 GL_ARB_shader_image_load_store
    bool hasPersistentCoherentMap = false;  // GL 4.4+ 或 GL_ARB_buffer_storage
    bool hasTextureBarrier = false;         // GL 4.5+ / GL_ARB_texture_barrier / GL_NV_texture_barrier
    bool hasGraphicsResetStatus = false;    // GL 4.5+ / GL_ARB_robustness / GL_KHR_robustness

    std::string vendor;
    std::string renderer;
    std::string versionString;
    std::string glslVersionString;

    uint32_t PackedVersion() const noexcept
    {
        return majorVersion * 100u + minorVersion * 10u;
    }

    bool SupportsGlsl430() const noexcept
    {
        return (majorVersion > 4u) || (majorVersion == 4u && minorVersion >= 3u);
    }

    bool SupportsGl33Baseline() const noexcept
    {
        return isHardwareRenderer && hasSync &&
               ((majorVersion > 3u) || (majorVersion == 3u && minorVersion >= 3u));
    }
};

// -----------------------------------------------------------------------------
// 手写 GL 函数指针表（仅链接 opengl32，经 GetProcAddress / wglGetProcAddress 解析）
// -----------------------------------------------------------------------------
struct GSGlProcs
{
    // GL 1.1 Core
    GSGlEnum(GS_GL_APIENTRY *GetError)() = nullptr;
    const GSGlUbyte *(GS_GL_APIENTRY *GetString)(GSGlEnum name) = nullptr;
    void(GS_GL_APIENTRY *GetIntegerv)(GSGlEnum pname, GSGlInt *data) = nullptr;
    void(GS_GL_APIENTRY *Enable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Disable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Viewport)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *Scissor)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *ClearColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;
    void(GS_GL_APIENTRY *Clear)(GSGlBitfield mask) = nullptr;
    void(GS_GL_APIENTRY *ColorMask)(GSGlBoolean r, GSGlBoolean g, GSGlBoolean b, GSGlBoolean a) = nullptr;
    void(GS_GL_APIENTRY *DepthMask)(GSGlBoolean flag) = nullptr;
    void(GS_GL_APIENTRY *DepthFunc)(GSGlEnum func) = nullptr;
    void(GS_GL_APIENTRY *BlendFunc)(GSGlEnum sfactor, GSGlEnum dfactor) = nullptr;
    void(GS_GL_APIENTRY *DrawArrays)(GSGlEnum mode, GSGlInt first, GSGlSizei count) = nullptr;
    void(GS_GL_APIENTRY *ReadPixels)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height,
                                     GSGlEnum format, GSGlEnum type, void *pixels) = nullptr;
    void(GS_GL_APIENTRY *Finish)() = nullptr;
    void(GS_GL_APIENTRY *Flush)() = nullptr;
    void(GS_GL_APIENTRY *GenTextures)(GSGlSizei n, GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *DeleteTextures)(GSGlSizei n, const GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *BindTexture)(GSGlEnum target, GSGlUint texture) = nullptr;
    void(GS_GL_APIENTRY *TexParameteri)(GSGlEnum target, GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *TexImage2D)(GSGlEnum target, GSGlInt level, GSGlInt internalformat,
                                     GSGlSizei width, GSGlSizei height, GSGlInt border,
                                     GSGlEnum format, GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *TexSubImage2D)(GSGlEnum target, GSGlInt level, GSGlInt xoffset, GSGlInt yoffset,
                                        GSGlSizei width, GSGlSizei height, GSGlEnum format,
                                        GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *PixelStorei)(GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *ReadBuffer)(GSGlEnum src) = nullptr;
    void(GS_GL_APIENTRY *DrawBuffer)(GSGlEnum buf) = nullptr;

    // GL 1.3 - 3.3 Core
    const GSGlUbyte *(GS_GL_APIENTRY *GetStringi)(GSGlEnum name, GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *ActiveTexture)(GSGlEnum texture) = nullptr;
    void(GS_GL_APIENTRY *BlendFuncSeparate)(GSGlEnum srcRGB, GSGlEnum dstRGB,
                                            GSGlEnum srcAlpha, GSGlEnum dstAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendEquationSeparate)(GSGlEnum modeRGB, GSGlEnum modeAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;

    void(GS_GL_APIENTRY *GenBuffers)(GSGlSizei n, GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteBuffers)(GSGlSizei n, const GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *BindBuffer)(GSGlEnum target, GSGlUint buffer) = nullptr;
    void(GS_GL_APIENTRY *BufferData)(GSGlEnum target, GSGlSizeiptr size, const void *data, GSGlEnum usage) = nullptr;
    void(GS_GL_APIENTRY *BufferSubData)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr size, const void *data) = nullptr;
    void *(GS_GL_APIENTRY *MapBufferRange)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr length,
                                           GSGlBitfield access) = nullptr;
    GSGlBoolean(GS_GL_APIENTRY *UnmapBuffer)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *TexBuffer)(GSGlEnum target, GSGlEnum internalformat, GSGlUint buffer) = nullptr;

    void(GS_GL_APIENTRY *GenVertexArrays)(GSGlSizei n, GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *DeleteVertexArrays)(GSGlSizei n, const GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *BindVertexArray)(GSGlUint array) = nullptr;
    void(GS_GL_APIENTRY *EnableVertexAttribArray)(GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                              GSGlBoolean normalized, GSGlSizei stride,
                                              const void *pointer) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribIPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                               GSGlSizei stride, const void *pointer) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateShader)(GSGlEnum type) = nullptr;
    void(GS_GL_APIENTRY *DeleteShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *ShaderSource)(GSGlUint shader, GSGlSizei count, const GSGlChar *const *string,
                                       const GSGlInt *length) = nullptr;
    void(GS_GL_APIENTRY *CompileShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *GetShaderiv)(GSGlUint shader, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetShaderInfoLog)(GSGlUint shader, GSGlSizei bufSize, GSGlSizei *length,
                                           GSGlChar *infoLog) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateProgram)() = nullptr;
    void(GS_GL_APIENTRY *DeleteProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *AttachShader)(GSGlUint program, GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *LinkProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *GetProgramiv)(GSGlUint program, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetProgramInfoLog)(GSGlUint program, GSGlSizei bufSize, GSGlSizei *length,
                                            GSGlChar *infoLog) = nullptr;
    void(GS_GL_APIENTRY *UseProgram)(GSGlUint program) = nullptr;
    GSGlInt(GS_GL_APIENTRY *GetUniformLocation)(GSGlUint program, const GSGlChar *name) = nullptr;
    void(GS_GL_APIENTRY *Uniform1i)(GSGlInt location, GSGlInt v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1ui)(GSGlInt location, GSGlUint v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1f)(GSGlInt location, GSGlFloat v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform2f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1) = nullptr;
    void(GS_GL_APIENTRY *Uniform4f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1, GSGlFloat v2, GSGlFloat v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4ui)(GSGlInt location, GSGlUint v0, GSGlUint v1, GSGlUint v2, GSGlUint v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4iv)(GSGlInt location, GSGlSizei count, const GSGlInt *value) = nullptr;

    void(GS_GL_APIENTRY *GenFramebuffers)(GSGlSizei n, GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteFramebuffers)(GSGlSizei n, const GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *BindFramebuffer)(GSGlEnum target, GSGlUint framebuffer) = nullptr;
    void(GS_GL_APIENTRY *FramebufferTexture2D)(GSGlEnum target, GSGlEnum attachment,
                                               GSGlEnum textarget, GSGlUint texture, GSGlInt level) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *CheckFramebufferStatus)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *BlitFramebuffer)(GSGlInt srcX0, GSGlInt srcY0, GSGlInt srcX1, GSGlInt srcY1,
                                          GSGlInt dstX0, GSGlInt dstY0, GSGlInt dstX1, GSGlInt dstY1,
                                          GSGlBitfield mask, GSGlEnum filter) = nullptr;

    GSGlSync(GS_GL_APIENTRY *FenceSync)(GSGlEnum condition, GSGlBitfield flags) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *ClientWaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
    void(GS_GL_APIENTRY *DeleteSync)(GSGlSync sync) = nullptr;

    // 可选 GL 4.2 - 4.5 / 扩展入口（加载失败时保持 nullptr，对应能力位降级为 false）
    void(GS_GL_APIENTRY *BindImageTexture)(GSGlUint unit, GSGlUint texture, GSGlInt level,
                                           GSGlBoolean layered, GSGlInt layer,
                                           GSGlEnum access, GSGlEnum format) = nullptr;
    void(GS_GL_APIENTRY *MemoryBarrier)(GSGlBitfield barriers) = nullptr;
    void(GS_GL_APIENTRY *BufferStorage)(GSGlEnum target, GSGlSizeiptr size, const void *data,
                                        GSGlBitfield flags) = nullptr;
    void(GS_GL_APIENTRY *TextureBarrier)() = nullptr;
    GSGlEnum(GS_GL_APIENTRY *GetGraphicsResetStatus)() = nullptr;
};

class GSGlDevice;

// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：在持锁前提下临时绑定本设备 HGLRC，离开作用域恢复先前的 DC/RC
// -----------------------------------------------------------------------------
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
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};

// -----------------------------------------------------------------------------
// GL 设备与 WGL 上下文封装（对应架构中的 GSGlContext / GSGlDevice）
// 能力分级：GL 4.6 → 4.5 → 4.4 → 4.3 → 4.2 → 3.3 Core 逐级尝试；
// 拿不到硬件渲染器（如 Microsoft GDI Generic 1.1）立即判失败，由调用方粘性回退 GSCpuBackend。
// -----------------------------------------------------------------------------
class GSGlDevice
{
public:
    GSGlDevice() = default;
    ~GSGlDevice();

    GSGlDevice(const GSGlDevice &) = delete;
    GSGlDevice &operator=(const GSGlDevice &) = delete;
    GSGlDevice(GSGlDevice &&) = delete;
    GSGlDevice &operator=(GSGlDevice &&) = delete;

    // 初始化顺序：读取一次性诊断 env -> 故障注入检查 -> 复用(opt-in)或创建离屏 WGL Core 上下文
    // -> 解析 GL 函数指针 -> 硬件渲染器校验与能力位分级。任一步失败自动清理所有半初始化句柄。
    bool Initialize(const GSGlConfig &config);

    // 销毁前提：调用方必须先切换至 CPU 后端并排空队列，且不得在持锁状态下 join 外部线程。
    void Shutdown() noexcept;

    bool IsReady() const noexcept { return glReady_ && !deviceLost_.load(std::memory_order_acquire); }
    bool IsDeviceLost() const noexcept { return deviceLost_.load(std::memory_order_acquire); }
    bool IsDebugEnabled() const noexcept { return debugEnabled_; }
    bool ShouldFailShadersTest() const noexcept { return failShadersTest_; }

    // 粘性标记设备丢失，后续所有提交由上层退回 GSCpuBackend
    void MarkDeviceLost(const char *reason) noexcept;
    bool CheckAndHandleContextLoss() noexcept;

    const GSGlCaps &Caps() const noexcept { return caps_; }
    const GSGlProcs &Procs() const noexcept { return procs_; }
    std::thread::id OwnerThreadId() const noexcept { return ownerThreadId_; }

    // 解析单个 GL 函数指针（wglGetProcAddress 优先，失败时回退 opengl32.dll GetProcAddress）
    void *ResolveGlProc(const char *name) const noexcept;

private:
    friend class GSGlScopedMakeCurrent;

    bool MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept;
    void RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept;

    bool TryAdoptCurrentContext() noexcept;
    bool CreateOffscreenCoreContext() noexcept;
    bool LoadGlProcs() noexcept;
    bool ProbeCapabilities() noexcept;
    void LogCapabilities() const noexcept;
    void CleanupPlatformHandles() noexcept;

    // 平台不透明句柄（Windows 下对应 HMODULE / HWND / HDC / HGLRC）
    void *opengl32Module_ = nullptr;
    void *hwnd_ = nullptr;
    void *hdc_ = nullptr;
    void *hglrc_ = nullptr;
    bool ownsContext_ = false;

    std::thread::id ownerThreadId_{};
    bool glReady_ = false;
    std::atomic<bool> deviceLost_{false};

    // 诊断与故障注入状态（Initialize 阶段一次性解析，热路径只读 bool）
    bool debugEnabled_ = false;
    bool failContextTest_ = false;
    bool failShadersTest_ = false;
    bool optInReuseCurrentContext_ = false;

    GSGlCaps caps_{};
    GSGlProcs procs_{};
};

// 兼容头文件前向声明别名（gs_gl_backend.h 中使用的 GSGlContext 指向 GSGlDevice）
using GSGlContext = GSGlDevice;
```

=== FILE: src/lib/gs/gl/gs_gl_device.cpp ===
```cpp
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
```

### 未验证 / 风险（待实测）

1. **复用 raylib 已创建 GL 上下文（`PS2X_GL_REUSE_CURRENT_CTX=1`，默认 OFF）**：
   - 未实测在 raylib 5.5（GLFW/WGL）主上下文上直接复用时，GL 状态（VAO/FBO/Scissor/Blend/ActiveTexture）与 raylib 2D 呈现循环的交互影响；且在异步 GS 线程启用时，外部上下文无法跨线程绑定（当前代码已在跨线程访问 adopted context 时触发粘性 `MarkDeviceLost` 回退 CPU）。因此默认走**独立离屏隐藏窗口 + `wglCreateContextAttribsARB`**。
2. **离屏 WGL 上下文跨线程 `wglMakeCurrent` 行为（Intel HD4400 真机未实测）**：
   - `GSGlScopedMakeCurrent` 会在进入时切换 `wglMakeCurrent`、退出时恢复原线程的 DC/RC；若 `Submit`/`Flush` 与 `Present` 分别位于不同线程，需在 Windows + HD4400 真机上实测频繁 `wglMakeCurrent` 的开销与驱动稳定性。
3. **HD4400 驱动对 `WGL_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB` 与 `GL_MAX_TEXTURE_BUFFER_SIZE` 的实际回报**：
   - 资料中未见 HD4400 在该环境下的实测驱动回报值；当前代码要求 `GL_MAX_TEXTURE_BUFFER_SIZE >= 1,048,576`（对应 4 MiB `GL_R32UI` TBO）且尝试 4.6→3.3 Core。若老版本 Intel 驱动拒绝 `WGL_CONTEXT_FORWARD_COMPATIBLE_BIT_ARB` 或上报的 TBO 上限不足，需实测调整或触发回退。
4. **编译与故障注入联调未实测**：
   - 本轮未执行 MSVC 实际编译与运行；`PS2X_GL_FAIL_TEST=context`、`PS2X_GL_FAIL_TEST=shaders`（将由下一轮 `gs_gl_shaders` 读取 `device.ShouldFailShadersTest()`）以及 `PS2X_GL_DEBUG=1` 的完整回退链路需在所有子模块落盘后统一编译实测。
WebChannel 会话已建立并关闭 (SID=n9yP4P...Jryg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_45b9056b70a3d7ff responseId=rc_71a83b7af9da4675
生成遥测: 出 14.9K tok · 解码 170.0 t/s (峰值 403) · 端到端 100.6 t/s · 首字 50.2s · 总 144.0s

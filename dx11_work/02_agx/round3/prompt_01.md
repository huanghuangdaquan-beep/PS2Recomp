# 背景（已逐字核实，禁止臆造类型/字段/函数/环境变量）

你是资深 PS2 模拟器 / 图形后端工程师。目标仓库：`C:\Users\nb\Desktop\ps2recomp`，分支 `feat/dx11-gs-backend`，HEAD=ad1f68c。PS2 游戏重编译运行时，渲染前端是 raylib 5.5（FetchContent）。当前 GS 光栅后端只有 `GSCpuBackend`（软件光栅，支持多线程光栅、异步 GS 线程）；另有一套上一轮新增、默认 OFF 的实验性 DX11 后端（`ps2xRuntime/src/lib/gs/dx11/`）。

## A. 后端抽象接口（逐字，禁止改纯虚方法签名；16 个纯虚方法 + 1 个虚析构）

文件：`ps2xRuntime/include/runtime/gs/gs_backend.h`

```cpp
#pragma once

#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <vector>

class GSRasterBackend
{
public:
    virtual ~GSRasterBackend() = default;

    virtual void Initialize(uint8_t *vram, uint32_t vramSize) = 0;
    virtual void Reset() = 0;

    virtual void Submit(const GSPrimitiveBatch &batch) = 0;
    virtual void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) = 0;

    virtual void BeginTransfer(const GSTransferCommand &command) = 0;
    virtual void UploadImage(const uint8_t *data, uint32_t sizeBytes) = 0;

    virtual void Flush() = 0;
    virtual void TextureFlush() = 0;
    virtual void Sync(GSSyncReason reason) = 0;
    virtual PresentationFrame Present(const GSPresentationRequest &request) = 0;

    virtual bool ClearFramebuffer(const GSContext &context, uint32_t rgba) = 0;
    virtual uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) = 0;

    virtual uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const = 0;
    virtual void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) = 0;
    virtual void SnapshotVram(std::vector<uint8_t> &out) const = 0;
    virtual GSTransferSnapshot GetTransferSnapshot() const = 0;
};
```

## B. 相关数据结构（逐字，字段名/枚举值以此为准；不要臆造新字段）

文件：`ps2xRuntime/include/runtime/gs/gs_types.h`（节选）

```cpp
enum GSPrimType : uint8_t
{
    GS_PRIM_POINT = 0, GS_PRIM_LINE = 1, GS_PRIM_LINESTRIP = 2,
    GS_PRIM_TRIANGLE = 3, GS_PRIM_TRISTRIP = 4, GS_PRIM_TRIFAN = 5, GS_PRIM_SPRITE = 6,
};

enum GSPsm : uint8_t
{
    GS_PSM_CT32 = 0, GS_PSM_CT24 = 1, GS_PSM_CT16 = 2, GS_PSM_CT16S = 10,
    GS_PSM_T8 = 19, GS_PSM_T4 = 20, GS_PSM_T8H = 27, GS_PSM_T4HL = 36, GS_PSM_T4HH = 44,
    GS_PSM_Z32 = 48, GS_PSM_Z24 = 49, GS_PSM_Z16 = 50, GS_PSM_Z16S = 58,
};

struct GSVertex
{
    float x = 0.0f; float y = 0.0f; double z = 0.0;
    uint8_t r = 0; uint8_t g = 0; uint8_t b = 0; uint8_t a = 0;
    float q = 1.0f; float s = 0.0f; float t = 0.0f;
    uint16_t u = 0; uint16_t v = 0; uint8_t fog = 0;
};

struct GSFrameReg { uint32_t fbp = 0; uint32_t fbw = 0; uint8_t psm = 0; uint32_t fbmsk = 0; };
struct GSZbufReg { uint32_t zbp = 0; uint8_t psm = 0; bool zmask = false; };
struct GSScissorReg { uint16_t x0 = 0; uint16_t y0 = 0; uint16_t x1 = 0; uint16_t y1 = 0; };

struct GSTex0Reg
{
    uint32_t tbp0 = 0; uint8_t tbw = 0; uint8_t psm = 0; uint8_t tw = 0; uint8_t th = 0;
    uint8_t tcc = 0; uint8_t tfx = 0; uint32_t cbp = 0; uint8_t cpsm = 0; uint8_t csm = 0;
    uint8_t csa = 0; uint8_t cld = 0;
};

struct GSXYOffsetReg { uint16_t ofx = 0; uint16_t ofy = 0; };
struct GSTexaReg { uint8_t ta0 = 0; bool aem = false; uint8_t ta1 = 0; };
struct GSTexClutReg { uint8_t cbw = 0; uint8_t cou = 0; uint16_t cov = 0; };

struct GSContext
{
    GSFrameReg frame; GSScissorReg scissor; GSTex0Reg tex0; GSXYOffsetReg xyoffset; GSZbufReg zbuf;
    uint64_t tex1 = 0; uint64_t miptbp1 = 0; uint64_t miptbp2 = 0; uint64_t clamp = 0;
    uint64_t alpha = 0; uint64_t test = 0; uint64_t fba = 0;
};

struct GSPrimReg
{
    GSPrimType type = GS_PRIM_POINT; bool iip = false; bool tme = false; bool fge = false;
    bool abe = false; bool aa1 = false; bool fst = false; bool ctxt = false; bool fix = false;
};

struct GSBitBltBuf { uint32_t sbp = 0; uint8_t sbw = 0; uint8_t spsm = 0; uint32_t dbp = 0; uint8_t dbw = 0; uint8_t dpsm = 0; };
struct GSTrxPos { uint16_t ssax = 0; uint16_t ssay = 0; uint16_t dsax = 0; uint16_t dsay = 0; uint8_t dir = 0; };
struct GSTrxReg { uint16_t rrw = 0; uint16_t rrh = 0; };

struct GSDrawState
{
    GSContext context{}; GSPrimReg prim{}; GSTexaReg texa{}; GSTexClutReg texclut{};
    bool pabe = false; uint64_t scanmsk = 0; uint64_t dimx = 0; uint64_t dthe = 0; uint64_t colclamp = 0;
    uint8_t fogR = 0; uint8_t fogG = 0; uint8_t fogB = 0;
    uint16_t textureWidth = 1; uint16_t textureHeight = 1; bool linearFilter = false;
};

struct GSPrimitiveBatch
{
    std::array<GSVertex, 3> vertices{}; uint8_t vertexCount = 0; GSDrawState state{};
};

struct GSTransferCommand
{
    GSBitBltBuf bitbltbuf{}; GSTrxPos trxpos{}; GSTrxReg trxreg{}; uint32_t direction = 3;
};

struct GSTransferSnapshot
{
    uint32_t x = 0; uint32_t y = 0; uint32_t totalPixels = 0; uint32_t copiedPixels = 0;
    uint32_t direction = 3; size_t localToHostPendingBytes = 0;
};

struct GSPresentationRequest
{
    uint64_t pmode = 0; uint64_t smode2 = 0; uint64_t dispfb1 = 0; uint64_t display1 = 0;
    uint64_t dispfb2 = 0; uint64_t display2 = 0; uint64_t bgcolor = 0; uint64_t vsyncTick = 0;
    GSFrameReg contextFrames[2]{}; GSFrameReg preferredSource{}; uint32_t preferredDestFbp = 0; bool hasPreferredSource = false;
};

struct PresentationFrame
{
    std::vector<uint8_t> pixels; uint32_t width = 0; uint32_t height = 0;
    uint32_t displayFbp = 0; uint32_t sourceFbp = 0; bool usedPreferred = false;
    explicit operator bool() const { return !pixels.empty() && width != 0u && height != 0u; }
};

enum class GSSyncReason : uint8_t
{
    Finish, LocalToHost, Presentation, DebugReadback, Reset,
};
```

## C. 现有 DX11 后端结构（现状参照；本轮修复/新增不得破坏 DX11 ON/OFF 双配置构建）

- 目录：`ps2xRuntime/src/lib/gs/dx11/`，公有头：`ps2xRuntime/include/runtime/gs/dx11/`。
- 类：`GSDx11Backend final : public GSRasterBackend`，内部持有一个 `std::unique_ptr<GSCpuBackend> cpu_` 作为完整回退；设备 `GSDx11Device`、VRAM 簿记 `GSDx11Vram`、动态缓冲环 `GSDx11RingBuffer`、着色器/状态缓存 `GSDx11Shaders`、准入谓词 `hwEvaluate`（`GSDx11EvalContext/EvalResult/Bbox/BlendMapping`、拒绝理由枚举 `GSDx11RejectReason`）、寄存器解码 `GSDecodedTestReg/GSDecodedAlphaReg/...`、8KB 页集 `GSDx11PageSet`、配置 `GSDx11Config`。
- 前端工厂：`ps2xRuntime/src/lib/gs/gs_frontend.cpp` 内匿名命名空间 `CreateDefaultRasterBackend(regs)` / `BindDisplayRegistersIfSupported(...)`；`CreateGSRasterBackendFromEnv(displayRegs)` 在 `gs_dx11_backend.cpp` 末尾；env `PS2X_GS_BACKEND=cpu|dx11`（别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1`）。
- 构建：`ps2xRuntime/CMakeLists.txt`，`option(PS2X_ENABLE_DX11 ...)`，WIN32 下把 dx11 七个 .cpp 加入静态库目标 `ps2_runtime`，链接 `d3d11 dxgi d3dcompiler dxguid`；HLSL 经 POST_BUILD 拷贝到 exe 旁 `shaders/`。`ps2xRuntime/cmake/ReleaseMode.cmake` 有 FAST_MATH/AVX2/CPU_BASELINE 选项。
- 默认行为约定：env 未设时走 `GSCpuBackend`；新路径默认 OFF；初始化失败（无可用上下文 / 只有软件渲染 1.1 / 无扩展）必须干净回退 `GSCpuBackend`，全部委托 `cpu_`，不得崩；不破坏 DX11 ON/OFF 双配置构建。

## D. 输出硬性约定（必须遵守）

- 只输出可直接落盘的完整文件；每个文件以 `=== FILE: <相对 ps2xRuntime/ 的路径> ===` 开头；代码块内不要省略，不要写 `...`、`TODO`、`此处略`、`【实现待定】`占位（确实无法实现的点，在文件外的说明段落里如实标注，不要留在代码里）。
- C++20 / MSVC；不依赖外部图形库（不引入 glad/GLEW；需要的 GL 函数用 GL 1.1 经 `wglGetProcAddress` 手写函数指针）。
- 不得发明新的纯虚接口；实现类自己的公有辅助方法可以加。不得按单个游戏硬编码 hack；不改存档/输入/渲染 ABI；不删除已有功能。
- 不确定的实现细节、未实测的路径、风险点，单列在「未验证 / 风险」小节，标注需要实测的条件。
- 本轮只给代码包与设计结论；不要修改 `ps2xRuntime/` 源码、不要 git commit。


# 本轮交付：OpenGL 3.3 Core GS 光栅后端 —— 总体架构 / 文件清单 / 接口映射 / 环境变量 / 设计取舍

后续轮次我会按文件追要完整源码；本轮先把架构、类关系、16 个纯虚方法职责映射、环境变量与边界取舍定下来。设计中涉及的类名、方法签名、成员变量、常量、环境变量名必须与第 A/B 节真实接口一致，不得臆造。

## 1. 目标与硬约束（用户原话落点，请逐条落实）

面向**统一内存架构（核显 / 无独显）**：尽量共享系统内存带宽，不要每图元上传/回拷；顶点与常量累积进一块可增长的 VBO / 持久映射缓冲（`glBufferData` 一次，或 persistent coherent mapping），按状态（fbp/fbw/psm/scissor/zbuf/blend/tex）分组，一帧内把大量图元合并成极少 draw call（合批，尽量减少驱动提交次数）；避免 `glFinish` / `glReadPixels` 同步点。

- Present 只读回被显示的矩形（由 fbp/fbw/psm/display 尺寸算出的显示区），用 **PBO 异步 readback**（双 PBO 轮换 + fence sync，延迟取上一帧），不要每帧整块 4 MiB 回拷。
- VRAM 用一份 GL buffer/texture（或 `GL_TEXTURE_BUFFER` + `texelFetch`）承载；纹理采样与写入（FBO / image load-store 或 shader 内写）不要冲突。`ARB_shader_image_load_store`（GL 4.2+ 核心等价物）可用则用 `imageStore`，否则用离屏 FBO 光栅化 + blit 回纹理；3.3 Core 基线要给出可行降级路径。
- 必须严格适配真实 `gs_backend.h` 的 16 个纯虚方法；可加实现类自己的公有方法，但接口由 `GSRasterBackend` 派生。
- 初始化失败（无 GL3.3 上下文 / 只有 Microsoft GDI Generic OpenGL 1.1 / 无 WGL 扩展）必须干净回退 `GSCpuBackend`：全部委托 `cpu_`，不得崩。
- 与 DX11 一样默认 OFF：env `PS2X_GS_BACKEND=gl` 才启用；支持 `PS2X_GL_*` 诊断 env。
- C++20，Windows 下 WGL 上下文（若不能直接复用 raylib 已创建的 GL 上下文，给出离屏隐藏窗口 + `wglCreateContextAttribsARB` 的可行方案并标注未验证）；单文件 ≤ 约 800 行，可拆多文件；不依赖外部库（GL 1.1 经 `wglGetProcAddress` 手写必要函数指针）。

## 2. 请给出的设计内容

1. **完整文件清单**：建议路径 `ps2xRuntime/include/runtime/gs/gl/...` 与 `ps2xRuntime/src/lib/gs/gl/...`，每个文件职责、相互依赖；列出 CMake 补丁（`PS2X_ENABLE_OPENGL` 选项、WIN32 链接 `opengl32`、GLSL 拷贝或内嵌字符串）与 `gs_frontend.cpp` 工厂接线补丁，env 取值 `PS2X_GS_BACKEND=cpu|dx11|gl` 的解析与回退顺序。
2. **总体架构**：类关系（`GSGlBackend final : public GSRasterBackend`，包装一个 `GSCpuBackend` 做回退；GL 设备/上下文、VRAM 簿记、合批缓冲环、着色器/状态缓存、CLUT 槽组织）；与 DX11 后端的异同；与 `GS` 前端接线方式（`setRasterBackend` 分支、环境变量选择、失败回退）。
3. **16 个纯虚方法逐个职责映射**：每个方法在 GL 后端内的职责、调用顺序、先 flush 待批还是先判准入、回退条件（哪些直接转 `cpu_->...`）、与 CPU 路径的顺序语义保证。
4. **合批与提交设计**：状态分组键（哪些寄存器位域进入同态键）、顶点/常量缓冲累积方式（持久映射 vs DISCARD 重传）、批满/状态切换/VRAM 影响调用时的冲刷边界、bbox 相交与 scissor 掩码剔除、draw call 合并粒度（批量顶点 / instanced），以及在 HD4400 这类 Gen7.5 核显上的可行性与降级。
5. **VRAM 承载与纹理读写设计**：一份 buffer/texture 如何同时供光栅写入与纹理采样；imageStore 路径与 FBO+blit 路径各自的适用条件；CLUT 与 CT32/CT24/CT16/CT16S/T8/T4 的采样口径；写入与采样冲突的规避（读上一帧 / 分离副本 / 屏障）。
6. **Present 与异步 readback 设计**：双 PBO 轮换 + `GL_SYNC_FENCE` 的帧延迟模型；显示矩形如何从 `GSPresentationRequest`（dispfb1/display1、preferredSource、contextFrames）算出；何时才需要整块 VRAM 回拷（CPU 回退图元 / ReadVram / Snapshot 时）；一期是否仍由被包裹 CPU 后端产出 `PresentationFrame` RGBA 交回 raylib。
7. **环境变量 / 诊断开关完整清单**：名称、默认值、clamp 范围、解析时机、诊断输出前缀；明确哪些未验路径默认 OFF；`PS2X_GL_FAIL_TEST=context|shaders` 一类探测钩子的行为。
8. **对接点与差距清单**：哪些方法直接实现 16 个纯虚；任何需要的接口扩展（优先非虚辅助方法 / 工厂返回值 / 后端能力探测，不动纯虚签名）；列出真实接口与本设计之间的差距。

## 3. 硬性约束（复述确认）

- 完整可编译落地；本轮设计中的签名/常量/环境变量必须能落到第 A/B 节真实接口。
- GL 编译默认 OFF（CMake option `PS2X_ENABLE_OPENGL` 默认 OFF，仅 WIN32 编 GL 源）；未验证路径默认 OFF。
- 上下文/扩展/着色器编译失败 → 自动完整回退 `GSCpuBackend`，不静默错渲染；设备丢失粘性标记并回退 CPU。
- 禁止按单个游戏硬编码 hack；不改纯虚方法签名；不破坏现有 CPU 路径；存档/输入/渲染/ABI 不变。
- 不确定的实现细节单列「未验证 / 风险」小节，标注需要实测的条件；不要编造实测结果、FPS 或文件变更。

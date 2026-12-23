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

## E. 已核实经验纪要硬约束（来自 round2_incremental_digest.md R2-1..82 + checklist；与本轮设计直接相关，必须遵守）

1. **GL 能力分级降级**：上下文从 GL 4.6 → 4.3 逐级尝试，着色器用 GLSL 430；`glTextureBarrierNV` / `glBufferStorage` 为可选项；拿不到硬件渲染器必须降级软件光栅兜底。禁止假设 4.3+ 一定可用（参考机 HD4400 实际只报 GL 3.3）。
2. **合批状态键必须完整**：同一次 Draw 只能有一套 OM/深度/混合状态。状态键除 fbp/fbw/fpsm/scissor 外，必须纳入 zbp/zpsm、zte/ztst/zmask、ate/atst/afail、abe/alphaKind、csel/asel/bsel/dsel/fix、fge/colclamp/dthe/fbmsk/date/pabe/fba、纹理配置；任一变化先 flush 再开新批；不支持就整批回退安全路径，不在一个 Draw 里塞两套 OM 状态。
3. **硬件光栅不必因 bbox 重叠拆批**：HW_RT 路径由 ROP / Early-Z 保证同一 Draw 内图元严格有序，无需按 bbox 冲突拆批；仅 UAV 软路径保留冲突拆批。目标 avgBatch 从 1.044 提到 15~50+。
4. **同一资源禁止同时绑 SRV 与 UAV**：只读采样走 SRV，可写走 UAV；HW 渲染目标读回必须经 fence/事件做 RTV→staging→host 的 resolve/copy，禁止只靠 `hostNewer_` 页集推断 RTV 脏页。
5. **脏页按真实 bbox/页交集求交**：不按整行、整帧宽标脏；初始化/回写只派发 `activePages` 个实例/线程组，禁止空转 512 实例或 32,768 线程。
6. **减少双向拷贝**：Present 路径避免每帧 4MiB 量级 readback + pixels 副本；读回优先 PBO/FenceSync 异步收割；上传走环形 NO_OVERWRITE 缓冲，避免每帧/每 Draw `UpdateSubresource` 与频繁 MAP_WRITE_DISCARD。
7. **环形缓冲安全论证前置**：范围、对齐（2 的幂，顶点 16B）、回绕、GPU 未完成读取覆盖、WRITE_NO_OVERWRITE、设备丢失/失败路径逐项过；`DYNAMIC_RING` 类实测负收益方案不得翻默认。
8. **状态去重只做参数级**：prelude/绑定在参数没变时跳过重复调用；不要做"整条管线状态缓存 + 跳过 setter"（实测负收益，53–55→37–40、gs_ms 翻倍）。
9. **被证伪实验不重做**：不要把 std140 UBO 替代约 35 个 glUniform、调色板图集跨 CLUT 合批、把 TEXFLUSH 当 no-op、"3D alpha-blend 一刀切过滤"跳过混合、简单复用 TexSubImage2D 当优化。
10. **诊断开关默认关**：关闭时热路径只留一次 bool 读 + 预测分支，不得常驻字符串扫描；探针互斥判定（`s_vuAnyProbe`）不得混入独立事件环开关；正式运行不得常开诊断。
11. **VIF1 线程纪律（红线）**：异步 VIF1 worker 路径下，禁止在 VIF 解释循环内自旋忙等；所有等待/排空走既有 worker 队列与 `g_waitTicks` 口径；fence 守卫在 `t_onVif1Worker` 时 early-return，票据归属 EE 线程。IMAGE 欠账 `m_vif1PendingPath2ImageQwc` 只在 DIRECT/DIRECTHL 分支内记账与兑现；不得凭"下一条不是 DIRECT"就把后续 qword 当像素吞掉；两次 DIRECT 之间的 UNPACK/MSCAL/FLUSH/NOP 照常执行。FLUSH 三命令不可混用：FLUSHE 不等 PATH，FLUSH 不等 PATH3（E-bit XGKICK 除外），FLUSHA 等 PATH3。
12. **VU1 回退纪律（红线）**：结构不支持的 block 必须留在精确引擎，记 `State::failed`，不得强推 native；入口守卫（`xgkick.active/branchPending/ebit/stopRequested/haltAfterDelaySlot`）任一成立即 decline(0)；失败走 UndoLog 全量回滚已改写 qword 后 `return false` 退解释器；快照必须在第一次 VU 写之前；确认 run 期间无其他线程写同一 16KB。
13. **未证明安全的状态一律保序回退**；覆盖率不达标禁止通过禁止回退强行达标；禁止 `DepthEnable=TRUE` 时用常数 z=0 冒充深度测试。
14. **ZMSK 位口径以当前仓库源码为准**：当前 `gs_dx11_eval.cpp` 是 `if (!gs.zbuf.zmask || test.ztst != 1u) reject`；上游证据文件位约定与此相反，落地前不得照搬任一口径。
15. **便携基线**：`-march=x86-64-v2`（SSE4.2/POPCNT）；AVX2 显式 opt-in 并查 CPUID.7 EBX bit5；发布编译禁止 `-march=native`；AVX2 对 VU1 实测 0% 收益，不做宽度堆砌。
16. **帧率口径**：验收看 guest 帧（`vid::Flip` / `guest_flip_hz`）p95/p99 与最长慢帧，不看平均 FPS；guest_flip_hz 与 host_hz 分开统计，不得把 host 呈现次数当游戏帧率。
17. **证据纪律**：资料中找不到原文依据的点，明确写"资料中未见，需自行验证"，不编造实测结果、FPS 或文件变更；失败数字与成功数字同样保留。


# 本轮交付：OpenGL 后端公有头文件 `ps2xRuntime/include/runtime/gs/gl/gs_gl_backend.h`

沿用上一轮设计结论。本轮只产出这个头文件（完整可落盘），不要给 .cpp 实现。

## 要求

1. 命名空间/类：`class GSGlBackend final : public GSRasterBackend`（与 DX11 后端同名风格，放在 `ps2xRuntime/include/runtime/gs/gl/`）。`#include` 只引 `runtime/gs/gs_types.h` 与必要的 GL 头（若不引 GL 头，用前向声明/句柄类型）。
2. **完整复现 16 个纯虚方法签名**（与第 A 节逐字一致）：`Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`；方法体在头文件里只写 `= 0` 或声明（派生类覆盖）。
3. 实现类自己的公有辅助方法可以加（如状态查询、诊断计数、设备就绪探测），但**不得新增纯虚接口**。
4. 私有成员按职责分组并给注释：
   - 被包裹的 CPU 回退后端：`std::unique_ptr<GSCpuBackend> cpu_`（初始化失败/设备丢失时全部委托它）；
   - GL 设备/上下文、VRAM 簿记、合批缓冲环、着色器/状态缓存、CLUT 槽（命名与第 C 节 DX11 结构对应即可）；
   - 粘性状态：`bool glReady_`、设备丢失标记、诊断 env 解析结果；
   - 诊断计数：GPU 接收图元数、回退图元数、按拒绝理由的计数容器（具体类型在下一轮确定，头文件先给声明）。
5. 头文件内加 `// 能力分级：GL 4.6→4.3 逐级尝试；GLSL 430；无硬件渲染器回退 CPU` 等注释；标注哪些成员对应"未验证路径"。
6. 防护宏：`#pragma once`；Windows 下不暴露 `wglCreateContextAttribsARB` 等外部符号到头文件；不依赖 glad/GLEW。
7. 同目录可附一个极简 `gs_gl_config.h`（env 解析结果结构 + 诊断开关默认关），若给出则一并按 `=== FILE:` 分块。

## 约束复述

- 不发明新的纯虚方法；不修改既有接口签名；C++20；新后端默认 OFF（env `PS2X_GS_BACKEND=gl` 才启用）；诊断开关默认关；未编译/未运行验证的点在头文件注释或文件外说明里标"待实测"，不要编造实测结果。
- 不要写 `...`/`TODO`/占位实现；本轮只交付头文件，.cpp 留给后续轮次。

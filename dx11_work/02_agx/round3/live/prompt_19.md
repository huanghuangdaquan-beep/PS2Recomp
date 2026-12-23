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


## F. 目标硬件与通用性约束（本轮必须遵守）

### F.1 目标硬件（性能取舍以此为准）
- CPU：Intel Core i3-4170（Haswell，2 核 4 线程，3.70GHz）；内存 12GB DDR3-1333（4+4+2+2），理论共享带宽约 20.8GB/s，统一内存架构（UMA），无独立显存。
- 核显：Intel HD Graphics 4400（Haswell Gen7.5，驱动 20.19.15.4531，实测 GL 4.3，DX11.1）。
- 所有性能取舍（合批粒度、上传/回拷次数、驱动提交次数、CPU 光栅与 Present 优化、带宽占用、线程模型）必须以这套低带宽 UMA + 2C4T 配置为准：优先减少双向拷贝与驱动提交、避免每图元上传/回拷；不假设独显带宽、不假设高核心数；GL 能力分级不得假设 4.3+ 一定可用（HD4400 仅 4.3，部分扩展可能缺失，缺失即保守降级 CPU 路径）。

### F.2 通用性（禁止游戏特化）
- 后端与优化必须**游戏无关、通用**：禁止按游戏名（如《捉猴啦3》/ zhz3 / Ape Escape 系列）、特定 EE/GS 地址、特定图元序列、特定贴图/CLUT 组合写死捷径或分支；禁止为单一游戏调硬编码参数。
- 只允许基于寄存器/图元状态/能力探测的通用判定；保留能力探测与完整 CPU 回退路径；覆盖率不足时保序回退，不靠特化 hack 提帧率。
- 若某优化只在特定游戏场景成立，必须写成可关闭的通用通用策略 + 保守默认，不得内嵌游戏特征匹配。
- 回复中若出现游戏特化捷径/硬编码（游戏名、写死地址、写死图元/序列分支），该部分视为不合格，标注丢弃。


# 本轮交付：P2 排查结论 —— VIF1 DMA 卡死根因假设与补丁建议（结合当前仓库源码）

请先阅读以下当前仓库文件，再给结论（不要只凭经验清单）：
- `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`
- `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_detail.h`
- `ps2xRuntime/src/lib/Kernel/Stubs/DMA.cpp`
- `ps2xRuntime/src/lib/Kernel/Stubs/EeScheduler.cpp`
- `ps2xRuntime/src/lib/ps2_runtime.cpp`

## 已核实经验条目（作为排查输入，结论需对照源码复核）

### 已钉死根因：pending-image 误吞指令流（R2-36..42）
- `processVIF1Data` 主循环顶部 pending-image 块：在 `m_vif1PendingPath2ImageQwc≠0` 且下一条 opcode 非 DIRECT/DIRECTHL 时，把后续 `chunkQw` 个 qword 当图像数据拼成合成 PATH2 IMAGE 包发出并 `pos += chunkQw*16` 跳过；peek 只判是否 DIRECT，不校验 opcode 合法性。错误假设"DIRECT 之后紧跟的字节就是图像续传数据"。实测每帧 7520 字节块在 pos=2584（pending=128）吞 2048 字节、pos=4752（pending=4）吞 64 字节；被吞段含维系指令流的关键内容，peek=00000000 实为合法 NOP。
- 仅 `PS2X_VIF1_ASYNC=1` 异步 worker 路径命中；同步路径不触发。
- 故障链：VIF1 指令流错位 → 误读 UNPACK 把像素写进 VU1 作业表 q28/q29/q30 → 快引擎在垃圾表上全部 fallback（taken 卡 321/322，fallback 191→639→1087→1535 暴涨）→ EE 卡死在 GS/VIF1 同步（`eePc≈0x27BC60`，sceGsSyncPath 一带），vsyncTick 停涨、FPS→0、黑屏。
- 关键判据：`PS2X_VU1_FUNC=0` 关掉快引擎走纯解释器仍卡死（vsyncTick=534、eePc=0x27BC60、stall fns 0x3b2c00/0x3b2ef8/0x3b2ce8/0x3ac9d8/0x3b14f0）——fallback 是下游第一个有计数器的报警器，快引擎只是受害者；根因在上游 VIF1 数据入口。
- 正确修法（R15 语义）：删除该误吞块；GIF IMAGE 欠账 `m_vif1PendingPath2ImageQwc` 只在 DIRECT 分支内记账与兑现（`chunkQw=min(pending,qwCount)` 切合成包）；两次 DIRECT 之间的 UNPACK/MSCAL/FLUSH/NOP 照常执行。消融：`PS2X_VIF1_NO_R16D=1` 下 FPS 9–11、vsyncTick 911、taken 1,576,320、fallback=0、标题画面正常；修复后默认环境 60s：FPS 9–10、vsyncTick 912、taken 1,567,488、fallback=0、presents=630、gpuPrims=8,975,280、gpuDraws=307,672、avgBatch=29.172、cpuPrims=0。
- 探针互斥坑：`PS2X_PROBE_VU3D=1` 置 `s_vuAnyProbe=true` → `s_vu1FuncCfgOk=false` → 快引擎整条旁路；要在快引擎开着时记录事件环，必须用独立开关 `PS2X_VIF1_TRACE_RING`（`g_epRingAlways`），且不纳入 `s_vuAnyProbe` 判定。
- 已知噪音：8 条 `[gs:warn] IMAGE packet truncated`（avail=0 expected=2048/64）在基线/消融/fix1/fix2 都存在；严禁为消警告在缺证据情况下改 GS 解包逻辑。

### 线程归属 / 等待纪律（R2-43..49）
- EE 主线程在 VIF1 fence/enqueue、GS fence/反压阻塞；`vif1_fence`/`vif1_sync_lag` 守卫在 `t_onVif1Worker` 时 early-return，票据标 "EE thread only"；`gs_fence` 先 `gsFlushPending()` 再等 `st.q.empty() && !st.busy`；`gs_backpressure` 生产者混合（EE PATH3 提交侧 + Vif1Worker GIF 回调）；`vif1_worker_busy/idle` 属 Vif1Worker。
- 等待/排空必须走既有 worker 队列与 `g_waitTicks` 口径；**不得在 VIF 解释循环内自旋忙等**。FLUSH 三命令不可混用：FLUSHE 不等 PATH，FLUSH 不等 PATH3（E-bit XGKICK 除外），FLUSHA 等 PATH3。
- 停机顺序：封提交入口（EE/game requestStop）→ 排空消费者（vif1/copier→arbiter GS→vpExec/vpExec2）→ 探针（RPC/probe_ae/probe_prof/AN1）→ 日志 daemon 最后；全部 join 完成后才释放池/状态/缓冲；禁止持锁 join、禁止 join 后再投递。
- arbiter 死锁：join 不持锁——句柄锁内 `std::move` 到局部 `toJoin`，释放 `st.m` 后才 join；排空谓词 `q.empty && !busy` 满足才移交线程；`cvWork` 唤醒消费者、`cvIdle` 唤醒背压/排空生产者；stop 仅锁内读写，worker 句柄只锁内移交；reset 先 shutdown 再加锁清状态。
- EE 自旋等待要退化为有界睡眠：`func_17A2A0` 的 `while(*0x29C7D0==1)` 空转抢核；改 100µs 步长睡眠并按 294.912MHz 补计周期（28–31→51–60 fps，VU1 18→9ms/帧）。信号量忙循环案例：`0x282148` stub 返回 0 触发信号量清理删除，改返回 1 后 thread2 正确阻塞。
- 调度器优先级反转：真实 EEOS 规则 0 最低、127 最高、大数赢；旧调度器从 0 向上扫、小数号可抢占，致启动线程 prio0 垄断 CPU、游戏线程 prio1 永不调度；patch 47 改 `selectReady/requestPreemptionIfHigher/hasReadyAtOrAbovePriority/changePriority` 扫描方向。
- 其他已记录死循环/卡死根因（排查对照）：空队列 NULL 链表（`sub_0023B9D0`，队空 count=−1，链表头读 scratchpad[0x38] 永不相等）；heap free list 损坏（0x13DD20）；RB-tree NULL 对象（0x29DA60）；`0x171008/0x15F1E8` 列表自旋用 bounded hook（256 节点 + 范围检查）；IPU stub 曾调美版地址 0x00126428，选难度时跑绘制循环卡死 EE。

### 已排除项（R2-50，避免重复排查）
- `s_vuImmFlags`/`s_vuImmWrites`（`PS2X_VU_IMMF/IMM`）默认 OFF，`=1+=1` 组合无效；`PS2X_VU1_FAST=1` 复测同样卡死；missing-target 旧 `std::abort` 改 `MissingFunctionPolicy(SkipCallDebug)` + 日志；GS 三处副本隔行门控只影响画面合成，不碰 EE/VIF1 指令流；CPU/VK 后端改动与该卡死无关。次要嫌疑待核：`dispatchGuestBranch` 跳转语义（嵌套调用 vs `ctx->pc=targetPc; return false` 回中央调度）；`UploadFrame` `smode2_bq` 偏移错（读 0x40=SYNCH1，SMODE2 在 0x20，只影响显示裁剪）；STC 清除时机。

## 请输出

1. **源码定位核对**：在上述文件里逐条核对 R2-36 误吞块、IMAGE 欠账记账、FLUSH 三命令、fence 守卫/票据归属、排空谓词、停机/join 顺序、调度器优先级方向是否与当前代码一致；一致/不一致分别指出文件与函数（行号可附）。
2. **根因假设排序**：结合 EE 卡死在 VIF1 DMA / GS 同步的症状，给出候选根因假设（含"上游 VIF1 入口误吞"为主，其余为对照），每条给证据、反证、如何最小复现。
3. **补丁建议**：对可落地项给函数级 diff 或完整函数；不可落地项说明原因与边界；红线（第 E.11）：禁止解释循环自旋忙等；IMAGE 欠账只在 DIRECT/DIRECTHL 记账；FLUSH 语义不混用；停机顺序与持锁 join 禁令保持。
4. **待核清单**：列出资料中未见、需在本仓库实测确认的点（对照 R2-50 次要嫌疑）；不编造实测结果、FPS 或修复后数字。

## 约束复述

- 不改 `ps2xRuntime/` 既有源码做结论依据；新改动默认开关为 0/关；未编译/未运行验证标「待实测」。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不确定项单列「未验证 / 风险」。

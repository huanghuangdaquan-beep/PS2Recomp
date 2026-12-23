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


# Q6 · Q2 留档补丁分阶段合入 + 其他残留

## 背景与约束

目标机 i3-4170（2C4T）+ HD4400 + 12GB UMA；每阶段独立默认 0 开关；关时与现状逐项一致；失败可回退；禁止游戏名/特定地址/图元/纹理尺寸特化。

参考件（可读，不要修改）：
- round8 `dx11_work/02_agx/round8/code_q4/`（S1 地基 / S2 EE 快分派 / S3 VU1 块级 native + headless 脚手架）；
- round7 `dx11_work/02_agx/round7/code_q2/patches/q_01..q_08`（function_emitter 去逐指令 PC 回写、EeScheduler 安全点/闭合循环、VU1 core native 槽接线、selfcheck 熔断）；
- round8 `dx11_work/02_agx/round8/code_q6/`（batcher 离屏对照夹具、present helper、冷构建+sccache 采样、`PS2X_FAST_ITER` cmake）。

## 要交付的内容

### ① S1 → S2 → S3 精确合入步骤

按依赖最少的独立阶段拆分，每阶段给：改动 file:line / 完整函数体补丁 / 单独默认 0 开关名 / 关时与现状逐项一致的保证 / 必须通过的 VU 位级快照·EE 调度自检断言 / 失败回退动作。
- **S1 地基**：配置/安全点控制/全局自检与熔断骨架；无执行路径变更；先落自检断言再谈快路径。
- **S2 EE 快分派**：去直线 PC 回写 + 安全点 + 闭合循环；调度检查点非指令中间；中断/异常/COP0 变更/SMC 脏标记/强制回退立即退出交还调度器。
- **S3 VU1 块级 native**：O1→O2/O4 + 精确 UndoLog 闭环；守卫覆盖活跃管线/XGKICK/分支/E-bit/停机延迟槽；FMAC sticky/红旗/CLIP 24-bit/上下校碰撞/vi 回绕须显式复现；块描述按 VU1 下校存储真实编码计算 16KB qword 索引。
- 特别说明 S1 自检熔断地基所需最小接线；`function_emitter.cpp`（离线工具链）在本机如何单独编译验证（不依赖运行时 lib 的最小构建方式）。

### ② 残留补齐

- **V2 batcher 离屏对照夹具对接**：按现有 `gs_dx11_batcher.h` 实际类名/接口，把 round8 夹具接到真实 batcher 三绘制路径；合成序列对照基线，比对颜色/顶点/合批/回退计数；无窗口可跑。
- **D9 present helper 落地**：`gs_dx11_present_helper.{h,cpp}` 与 `GSDx11Backend::Present` 接入落点；呈现路径分流与防重复拷贝口径（staging/回拷/直传；整帧 alpha==0xFF 才直传；宽度收缩清残余列；尾部清行）。
- **release `PS2X_FAST_ITER`**：已落 round8；核对是否需增量实测补充（关 LTO/IPO、保留 /O2 /Ob2 /fp:precise、默认 OFF 不影响发布基线）；给冷构建 + sccache T0–T3 采样口径与通过/失败判据。

## 嵌入源码（核对用，禁止照抄）


----- FILE: ps2xRuntime/include/runtime/ee_recomp_config.h -----
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::ee
{

// EE 重编译快路径运行期/发射期统一配置（全部默认关闭，零热路径 getenv）
struct EeRecompConfig
{
    bool fastDispatch = false;   // PS2X_RECOMP_FAST_DISPATCH=1：去逐指令 ctx->pc 写回与快速直跳
    bool nativeState = false;    // PS2X_RECOMP_NATIVE_STATE=1：启用原生热状态缓存
    bool closedLoop = false;     // PS2X_RECOMP_CLOSED_LOOP=1：启用块内/调度闭合循环
    bool safepoints = false;     // PS2X_RECOMP_SAFEPOINTS=1：启用回边与边界安全点检查
    uint32_t sliceCycles = 0u;   // PS2X_RECOMP_SLICE_CYCLES=<N>：0 表示使用默认切片周期 4096

    static constexpr uint32_t kDefaultSliceCycles = 4096u;

    uint32_t effectiveSliceCycles() const noexcept
    {
        return sliceCycles != 0u ? sliceCycles : kDefaultSliceCycles;
    }

    bool anyFastPathEnabled() const noexcept
    {
        return fastDispatch || nativeState || closedLoop || safepoints;
    }
};

namespace detail
{
inline bool parseEnvBool(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr)
        return false;
    return std::strcmp(raw, "1") == 0 ||
           std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 ||
           std::strcmp(raw, "on") == 0;
}

inline uint32_t parseEnvUint32(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0')
        return 0u;
    char *endPtr = nullptr;
    unsigned long val = std::strtoul(raw, &endPtr, 10);
    if (endPtr == raw || val > 0xFFFFFFFFul)
        return 0u;
    return static_cast<uint32_t>(val);
}
} // namespace detail

// 进程级单次解析，热路径直接读取常引用，避免重复 getenv 开销
inline const EeRecompConfig &GetEeRecompConfigOnce() noexcept
{
    static const EeRecompConfig kConfig = []() noexcept {
        EeRecompConfig cfg{};
        cfg.fastDispatch = detail::parseEnvBool("PS2X_RECOMP_FAST_DISPATCH");
        cfg.nativeState = detail::parseEnvBool("PS2X_RECOMP_NATIVE_STATE");
        cfg.closedLoop = detail::parseEnvBool("PS2X_RECOMP_CLOSED_LOOP");
        cfg.safepoints = detail::parseEnvBool("PS2X_RECOMP_SAFEPOINTS");
        cfg.sliceCycles = detail::parseEnvUint32("PS2X_RECOMP_SLICE_CYCLES");
        return cfg;
    }();
    return kConfig;
}

} // namespace ps2x::ee
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/ee_native_state.h -----
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

struct R5900Context;

namespace ps2x::ee
{

// 安全点中断/回退原因位掩码（允许同拍合并多个事件）
enum EeSafepointReason : uint32_t
{
    kSafepointNone           = 0u,
    kSafepointSliceExpired   = 1u << 0, // 周期预算耗尽，需交还 EeScheduler
    kSafepointIrqPending     = 1u << 1, // INT0/INT1/Timer 中断挂起
    kSafepointException      = 1u << 2, // 异常地址/陷阱/SYSCALL/BREAK
    kSafepointCopUnusable    = 1u << 3, // COP0/COP1/COP2 未实现或被禁用
    kSafepointCop0StateWrite = 1u << 4, // MTC0/EI/DI/ERET 改变特权或中断屏蔽状态
    kSafepointSmcDirty       = 1u << 5, // 自修改代码或 I-Cache 失效，需重查分派表
    kSafepointMissingFunc    = 1u << 6, // 目标 PC 未静态重编译，回退解释器
    kSafepointForceFallback  = 1u << 7, // 自检或 kill-switch 强制回退
};

// 原生热状态布局（64B cache line 对齐，适配 Haswell L1D 32KB 8-way）
// 约定：
// - 必须跨函数/安全点持久同步的状态：gprLo[32]（64位标量热路径）、fpu[32]、fpuAcc、fcr31、hiLo、pc、cop0Status
// - 可在基本块内提升为 C++ 局部变量的状态：pcLocal、cycleBudgetLocal、高频标量 GPR（$v0-$v1/$a0-$a3/$t0-$t9/$s0-$s7）
// - 128-bit MMI 高 64 位与非热 COP0 寄存器直接留在 R5900Context，避免无谓拷贝带宽（DDR3-1333 珍贵）
struct alignas(64) EeNativeHotState
{
    // Cache line 0..3: 32 个 GPR 的低 64 位（R5900 绝大多数整数/指针/分支仅触及低 64 位）
    std::array<uint64_t, 32> gprLo{};

    // Cache line 4..5: 32 个单精度 FPU 寄存器
    std::array<float, 32> fpr{};

    // Cache line 6: 累加器、乘除高低位、控制标志与周期账本
    float fpuAcc = 0.0f;
    uint32_t fcr31 = 0u;
    uint64_t lo = 0ull;
    uint64_t hi = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t pendingCycles = 0u;
    uint32_t sliceLimit = 4096u;
    uint32_t dirtyMask = 0u;     // bit0=gprLo脏, bit1=fpr脏, bit2=hilo脏
    uint32_t lastSafepoint = kSafepointNone;
};

// 安全点共享原子状态（由 PS2Runtime 持有，供生成代码回边无锁快速轮询）
struct alignas(64) EeSafepointControl
{
    std::atomic<uint32_t> pendingFlags{kSafepointNone}; // 中断/SMC/强制回退的合并标志
    std::atomic<uint64_t> smcEpoch{0ull};               // 代码页写入/SYNCI 时递增，用于失效检测
    std::atomic<uint64_t> safepointHits{0ull};          // 调度回归计数
    std::atomic<uint64_t> fallbackCount{0ull};          // 回退到旧分派/解释器次数

    inline bool hasUrgentEvent() const noexcept
    {
        return pendingFlags.load(std::memory_order_acquire) != kSafepointNone;
    }

    inline void raiseFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_or(static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void clearFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_and(~static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void notifyCodeModified() noexcept
    {
        smcEpoch.fetch_add(1ull, std::memory_order_acq_rel);
        raiseFlag(kSafepointSmcDirty);
    }
};

// 通用桥接模板：通过编译期适配访问 R5900Context，不强绑具体字段命名细节
// 使用前提：调用方翻译单元已包含完整 R5900Context 定义
template <typename ContextT>
inline void SyncHotStateFromContext(EeNativeHotState &hot, const ContextT &ctx) noexcept
{
    // 仅在函数入口/安全点恢复后执行；保证 r0 恒为 0
    hot.gprLo[0] = 0ull;
    for (size_t i = 1; i < 32; ++i)
    {
        // R5900Context::r[i] 通常为 128-bit union/struct，取低 64 位
        std::memcpy(&hot.gprLo[i], &ctx.r[i], sizeof(uint64_t));
    }
    std::memcpy(hot.fpr.data(), &ctx.f[0], sizeof(float) * 32u);
    hot.fpuAcc = ctx.fpu_acc;
    hot.fcr31 = ctx.fcr31;
    hot.lo = ctx.lo;
    hot.hi = ctx.hi;
    hot.pc = ctx.pc;
    hot.dirtyMask = 0u;
}

template <typename ContextT>
inline void FlushHotStateToContext(const EeNativeHotState &hot, ContextT &ctx) noexcept
{
    // 函数出口/MMIO/异常/安全点前调用，把热镜像精确写回规范上下文
    if ((hot.dirtyMask & 1u) != 0u)
    {
        for (size_t i = 1; i < 32; ++i)
        {
            std::memcpy(&ctx.r[i], &hot.gprLo[i], sizeof(uint64_t));
        }
    }
    if ((hot.dirtyMask & 2u) != 0u)
    {
        std::memcpy(&ctx.f[0], hot.fpr.data(), sizeof(float) * 32u);
        ctx.fpu_acc = hot.fpuAcc;
        ctx.fcr31 = hot.fcr31;
    }
    if ((hot.dirtyMask & 4u) != 0u)
    {
        ctx.lo = hot.lo;
        ctx.hi = hot.hi;
    }
    ctx.pc = hot.pc;
}

// 轻量级 RAII 作用域：确保异常/提前 return 时热状态不丢失
template <typename ContextT>
class EeNativeStateScope
{
public:
    EeNativeStateScope(EeNativeHotState &hot, ContextT &ctx, bool enabled) noexcept
        : m_hot(hot), m_ctx(ctx), m_enabled(enabled)
    {
        if (m_enabled)
            SyncHotStateFromContext(m_hot, m_ctx);
    }

    ~EeNativeStateScope() noexcept
    {
        if (m_enabled)
            FlushHotStateToContext(m_hot, m_ctx);
    }

    EeNativeStateScope(const EeNativeStateScope &) = delete;
    EeNativeStateScope &operator=(const EeNativeStateScope &) = delete;

private:
    EeNativeHotState &m_hot;
    ContextT &m_ctx;
    bool m_enabled = false;
};

} // namespace ps2x::ee
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/recomp_fastpath_proto.h -----
#pragma once

#include <cstdint>

namespace ps2x::fastpath
{

enum class FastPathDomain : uint8_t
{
    Ee = 0u,
    Vu1 = 1u,
};

enum class FastPathStatus : uint8_t
{
    Committed = 0u,          // 快路径完整提交
    DeclinedByGuard = 1u,    // 入口守卫拒绝，未修改任何状态
    YieldSafepoint = 2u,     // 命中安全点/切片预算，正常交还调度器
    RolledBackFallback = 3u, // 执行期发现违例，已无损回滚并要求回退精确路径
};

// 通用最小原型块描述符（EE 基本块/函数 与 VU1 微码块统一抽象，禁止硬编码地址或游戏特化）
struct FastPathBlockDesc
{
    FastPathDomain domain = FastPathDomain::Ee;
    uint32_t entryPc = 0u;
    uint32_t endPc = 0u;
    uint32_t estimatedCycles = 0u;
    uint64_t codeEpoch = 0ull; // 与 SMC/微码代数对齐，变化即自动失效
    uint8_t tier = 0u;         // 0=基线, 1=O1/去PC回写, 2=O2/直线批发射, 4=O4/静态延迟块
};

struct FastPathExecResult
{
    FastPathStatus status = FastPathStatus::DeclinedByGuard;
    uint32_t nextPc = 0u;
    uint32_t cyclesConsumed = 0u;
    uint32_t rejectCode = 0u;
};

// 统一回退钩子签名：快路径拒绝或回滚时调用，确保 100% 回到精确基线
using FallbackExecutorFn = void (*)(void *opaqueContext, uint32_t startPc, uint32_t maxCycles);

// 最小原型分发器骨架：能力探测 -> 尝试快路径 -> 失败自动回退基线
class FastPathDispatcherProto
{
public:
    struct CpuCapabilities
    {
        bool hasSse42 = false; // x86-64-v2 基线
        bool hasAvx2 = false;  // CPUID.7 EBX bit5（仅作 opt-in，Haswell i3-4170 支持）
    };

    static CpuCapabilities probeCpuOnce() noexcept
    {
        static const CpuCapabilities kCaps = []() noexcept {
            CpuCapabilities c{};
            c.hasSse42 = true; // 目标平台基线保证 x86-64-v2
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
            int regs[4] = {0, 0, 0, 0};
            __cpuid(regs, 0);
            if (regs[0] >= 7)
            {
                __cpuidex(regs, 7, 0);
                c.hasAvx2 = (regs[1] & (1 << 5)) != 0; // EBX bit 5
            }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
            unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
            __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u));
            if (eax >= 7u)
            {
                __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7u), "c"(0u));
                c.hasAvx2 = (ebx & (1u << 5)) != 0u;
            }
#endif
            return c;
        }();
        return kCaps;
    }

    template <typename FastFn>
    static FastPathExecResult runWithFallback(const FastPathBlockDesc &desc,
                                              void *opaqueContext,
                                              FastFn &&tryFast,
                                              FallbackExecutorFn fallbackFn,
                                              uint32_t budgetCycles)
    {
        FastPathExecResult res = tryFast(desc, opaqueContext, budgetCycles);
        if (res.status == FastPathStatus::Committed || res.status == FastPathStatus::YieldSafepoint)
        {
            return res;
        }
        // 守卫拒绝或已回滚：无条件交回精确基线执行器
        if (fallbackFn != nullptr)
        {
            fallbackFn(opaqueContext, desc.entryPc, budgetCycles);
        }
        return res;
    }
};

} // namespace ps2x::fastpath
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/recomp_selfcheck.h -----
#pragma once

#include "runtime/ps2_vu1.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace ps2x::selfcheck
{

enum class DiffSeverity : uint8_t
{
    ExactMatch = 0u,       // 逐比特完全一致
    AcceptableApprox = 1u, // 仅在显式允许 ULP 容差范围内的浮点尾数近似
    MustRollbackBug = 2u,  // 任何整数/标志/PC/内存/周期/超界浮点差异，必须回退并熔断
    WatchdogTimeout = 3u,  // 超过步数或墙钟超时，疑似死循环或安全点缺失
};

struct SelfCheckConfig
{
    bool enabled = false;        // PS2X_RECOMP_SELFCHECK=1
    uint64_t seed = 0x9E3779B97F4A7C15ull; // PS2X_RECOMP_SELFCHECK_SEED
    uint32_t maxFloatUlp = 0u;   // 默认 0：严格逐比特比对
    uint32_t maxSteps = 100000u; // 单样本最大执行步数
    uint32_t maxWallMs = 2000u;  // 单样本墙钟超时（毫秒）
    bool autoTripKillSwitch = true;
};

inline SelfCheckConfig LoadSelfCheckConfigOnce() noexcept
{
    SelfCheckConfig cfg{};
    if (const char *en = std::getenv("PS2X_RECOMP_SELFCHECK"))
    {
        cfg.enabled = (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0);
    }
    if (const char *s = std::getenv("PS2X_RECOMP_SELFCHECK_SEED"))
    {
        char *end = nullptr;
        unsigned long long v = std::strtoull(s, &end, 0);
        if (end != s && v != 0ull)
            cfg.seed = static_cast<uint64_t>(v);
    }
    return cfg;
}

// 确定性 PRNG（xorshift64*），保证任意机器、任意次运行生成完全相同的合成测试序列
class DeterministicRng
{
public:
    explicit DeterministicRng(uint64_t seed) noexcept
        : m_state(seed != 0ull ? seed : 0x9E3779B97F4A7C15ull) {}

    uint64_t nextU64() noexcept
    {
        uint64_t x = m_state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        m_state = x;
        return x * 2685821657736338717ull;
    }

    uint32_t nextU32() noexcept { return static_cast<uint32_t>(nextU64() >> 32); }

private:
    uint64_t m_state;
};

// EE 可序列化精确快照（用于 A/B 块前、块后、回退点比对）
struct EeStateSnapshot
{
    std::array<std::array<uint64_t, 2>, 32> gpr{}; // 32 x 128-bit GPR
    std::array<uint32_t, 32> fprBits{};            // IEEE-754 位表示
    uint32_t fpuAccBits = 0u;
    uint32_t fcr31 = 0u;
    uint64_t hi = 0ull;
    uint64_t lo = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t cop0Cause = 0u;
    uint32_t cop0Epc = 0u;
    uint64_t cycles = 0ull;
};

// VU1 可序列化精确快照（含 16KB 数据区哈希与全状态）
struct Vu1StateSnapshot
{
    VU1State state{};
    std::array<uint8_t, 16u * 1024u> vuData{};
    bool hasVuData = false;
};

// 调度与周期回归指标
struct ScheduleRegressionMetrics
{
    uint32_t sliceBudgetCycles = 0u;
    uint64_t safepointTriggers = 0ull;
    uint64_t interruptsInjected = 0ull;
    uint64_t fallbackCount = 0ull;
    uint64_t undoRollbackCount = 0ull;
    uint64_t elapsedWallUs = 0ull;
};

struct DiffReport
{
    DiffSeverity severity = DiffSeverity::ExactMatch;
    std::string firstMismatchField{};
    uint64_t baselineBits = 0ull;
    uint64_t fastPathBits = 0ull;
    uint32_t mismatchCount = 0u;
    ScheduleRegressionMetrics metrics{};
};

// 按有序整数空间计算两个 IEEE-754 float 之间的 ULP 距离
inline uint32_t FloatUlpDistance(uint32_t aBits, uint32_t bBits) noexcept
{
    if (aBits == bBits)
        return 0u;
    auto toOrdered = [](uint32_t bits) noexcept -> uint32_t {
        return (bits & 0x80000000u) != 0u ? (~bits + 1u) : (bits | 0x80000000u);
    };
    const uint32_t oa = toOrdered(aBits);
    const uint32_t ob = toOrdered(bBits);
    return oa >= ob ? (oa - ob) : (ob - oa);
}

inline void RecordMismatch(DiffReport &rep,
                           DiffSeverity sev,
                           const char *field,
                           uint64_t baseVal,
                           uint64_t fastVal)
{
    ++rep.mismatchCount;
    if (static_cast<uint8_t>(sev) > static_cast<uint8_t>(rep.severity))
    {
        rep.severity = sev;
        rep.firstMismatchField = field;
        rep.baselineBits = baseVal;
        rep.fastPathBits = fastVal;
    }
}

// 逐比特比对 EE 快照
inline DiffReport CompareEeSnapshots(const EeStateSnapshot &base,
                                     const EeStateSnapshot &fast,
                                     uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    if (base.pc != fast.pc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.pc", base.pc, fast.pc);
    if (base.hi != fast.hi)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.hi", base.hi, fast.hi);
    if (base.lo != fast.lo)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.lo", base.lo, fast.lo);
    if (base.fcr31 != fast.fcr31)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.fcr31", base.fcr31, fast.fcr31);
    if (base.cop0Status != fast.cop0Status)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.status", base.cop0Status, fast.cop0Status);
    if (base.cop0Cause != fast.cop0Cause)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.cause", base.cop0Cause, fast.cop0Cause);
    if (base.cop0Epc != fast.cop0Epc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.epc", base.cop0Epc, fast.cop0Epc);

    for (size_t i = 0; i < 32; ++i)
    {
        if (base.gpr[i][0] != fast.gpr[i][0] || base.gpr[i][1] != fast.gpr[i][1])
        {
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.gpr", base.gpr[i][0], fast.gpr[i][0]);
        }
        const uint32_t ulp = FloatUlpDistance(base.fprBits[i], fast.fprBits[i]);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, "ee.fpr", base.fprBits[i], fast.fprBits[i]);
        }
    }

    const uint32_t accUlp = FloatUlpDistance(base.fpuAccBits, fast.fpuAccBits);
    if (accUlp > 0u)
    {
        const DiffSeverity sev = (accUlp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                         : DiffSeverity::MustRollbackBug;
        RecordMismatch(rep, sev, "ee.fpu_acc", base.fpuAccBits, fast.fpuAccBits);
    }
    return rep;
}

// 逐比特比对 VU1 快照（含 FMAC/CLIP/Status/VI/PC/Cycles 与 16KB 数据区）
inline DiffReport CompareVu1Snapshots(const Vu1StateSnapshot &base,
                                      const Vu1StateSnapshot &fast,
                                      uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    const VU1State &b = base.state;
    const VU1State &f = fast.state;

    // 1) 精确整型、标志与控制状态（0 容差）
    if (b.pc != f.pc) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.pc", b.pc, f.pc);
    if (b.mac != f.mac) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.mac", b.mac, f.mac);
    if (b.clip != f.clip) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.clip", b.clip, f.clip);
    if (b.status != f.status) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.status", b.status, f.status);
    if (b.r != f.r) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.r", b.r, f.r);
    if (b.cycles != f.cycles) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.cycles", b.cycles, f.cycles);
    if (b.ebit != f.ebit) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.ebit", b.ebit, f.ebit);
    if (b.branchPending != f.branchPending || b.branchTarget != f.branchTarget)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.branch", b.branchTarget, f.branchTarget);

    for (size_t i = 0; i < 16; ++i)
    {
        if (b.vi[i] != f.vi[i])
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.vi",
                           static_cast<uint32_t>(b.vi[i]), static_cast<uint32_t>(f.vi[i]));
    }

    // 2) 向量寄存器 VF[32][4]、ACC[4] 与标量 Q/P/I 位级比对
    auto checkFloat = [&](const char *name, float bf, float ff) {
        const uint32_t bb = std::bit_cast<uint32_t>(bf);
        const uint32_t fb = std::bit_cast<uint32_t>(ff);
        const uint32_t ulp = FloatUlpDistance(bb, fb);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, name, bb, fb);
        }
    };

    for (size_t r = 0; r < 32; ++r)
        for (size_t lane = 0; lane < 4; ++lane)
            checkFloat("vu1.vf", b.vf[r][lane], f.vf[r][lane]);

    for (size_t lane = 0; lane < 4; ++lane)
        checkFloat("vu1.acc", b.acc[lane], f.acc[lane]);

    checkFloat("vu1.q", b.q, f.q);
    checkFloat("vu1.p", b.p, f.p);
    checkFloat("vu1.i", b.i, f.i);

    // 3) 16KB VU1 数据内存逐字节比对（0 容差）
    if (base.hasVuData && fast.hasVuData &&
        std::memcmp(base.vuData.data(), fast.vuData.data(), base.vuData.size()) != 0)
    {
        for (size_t i = 0; i < base.vuData.size(); ++i)
        {
            if (base.vuData[i] != fast.vuData[i])
            {
                RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.data16kb",
                               base.vuData[i], fast.vuData[i]);
                break;
            }
        }
    }
    return rep;
}

// 运行期自动熔断器：任一 MustRollbackBug 或 WatchdogTimeout 立刻关闭快路径
class SelfCheckKillSwitch
{
public:
    bool isTripped() const noexcept { return m_tripped.load(std::memory_order_acquire); }
    void trip() noexcept { m_tripped.store(true, std::memory_order_release); }
    void reset() noexcept { m_tripped.store(false, std::memory_order_release); }

private:
    std::atomic<bool> m_tripped{false};
};

// 通用 A/B 双跑驱动器（带墙钟看门狗与自动熔断）
template <typename SnapshotT, typename RunBaselineFn, typename RunFastFn, typename CompareFn>
inline DiffReport RunAbSelfCheck(const SelfCheckConfig &cfg,
                                 SelfCheckKillSwitch &killSwitch,
                                 RunBaselineFn &&runBaseline,
                                 RunFastFn &&runFast,
                                 CompareFn &&compareFn)
{
    const auto t0 = std::chrono::steady_clock::now();
    const SnapshotT baseSnap = runBaseline();
    const SnapshotT fastSnap = runFast();
    const auto t1 = std::chrono::steady_clock::now();

    const uint64_t elapsedUs =
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

    if (elapsedUs > static_cast<uint64_t>(cfg.maxWallMs) * 1000ull)
    {
        DiffReport timeoutRep{};
        timeoutRep.severity = DiffSeverity::WatchdogTimeout;
        timeoutRep.firstMismatchField = "watchdog.wall_ms";
        timeoutRep.metrics.elapsedWallUs = elapsedUs;
        if (cfg.autoTripKillSwitch)
            killSwitch.trip();
        return timeoutRep;
    }

    DiffReport rep = compareFn(baseSnap, fastSnap, cfg.maxFloatUlp);
    rep.metrics.elapsedWallUs = elapsedUs;

    if (rep.severity == DiffSeverity::MustRollbackBug && cfg.autoTripKillSwitch)
    {
        killSwitch.trip();
    }
    return rep;
}

} // namespace ps2x::selfcheck
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h -----
#pragma once

#include "ps2_vu1_safety_guards.h"
#include "runtime/ps2_vu1.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::vu1
{

enum class Vu1NativeTier : uint8_t
{
    Off = 0u,
    O1  = 1u, // 消除逐拍空管线检查与冗余解码分发
    O2  = 2u, // 无冲突、无停顿直线对组批量发射
    O4  = 4u, // 可静态判定依赖/延迟与尾分支的基本块原生执行
};

struct Vu1NativeConfig
{
    bool enabled = false;                   // PS2X_VU1_NATIVE=1
    Vu1NativeTier tier = Vu1NativeTier::O1; // PS2X_VU1_NATIVE_TIER=O1|O2|O4
    Vu1SafetyDebugConfig safety{};          // PS2X_VU1_FORCE_FALLBACK_REPLAY / PS2X_VU1_UNDO_CHECK
};

inline const Vu1NativeConfig &GetVu1NativeConfigOnce() noexcept
{
    static const Vu1NativeConfig kCfg = []() noexcept {
        Vu1NativeConfig cfg{};
        const char *en = std::getenv("PS2X_VU1_NATIVE");
        cfg.enabled = en != nullptr &&
                      (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0 ||
                       std::strcmp(en, "TRUE") == 0 || std::strcmp(en, "on") == 0);

        const char *tierRaw = std::getenv("PS2X_VU1_NATIVE_TIER");
        if (tierRaw != nullptr)
        {
            if (std::strcmp(tierRaw, "O4") == 0 || std::strcmp(tierRaw, "o4") == 0 || std::strcmp(tierRaw, "4") == 0)
                cfg.tier = Vu1NativeTier::O4;
            else if (std::strcmp(tierRaw, "O2") == 0 || std::strcmp(tierRaw, "o2") == 0 || std::strcmp(tierRaw, "2") == 0)
                cfg.tier = Vu1NativeTier::O2;
            else
                cfg.tier = Vu1NativeTier::O1;
        }
        cfg.safety = LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }();
    return kCfg;
}

// 单个基本块内单条指令对的静态预编译描述
struct Vu1CompiledPairDesc
{
    uint32_t pc = 0u;
    uint32_t lower = 0u;
    uint32_t upper = 0u;
    uint8_t upperDstVf = 0u;
    uint8_t upperDestMask4 = 0u;
    uint8_t lowerDstVf = 0u;
    uint8_t effectiveLowerVfMask4 = 0u; // 经 ComputeLowerVfWriteMaskAfterUpper 计算后的有效写掩码
    uint8_t staticStallCycles = 0u;     // O4 静态依赖分析得到的停顿拍数
    bool iBit = false;
    bool eBit = false;
    bool dBit = false;
    bool tBit = false;
    bool isBranch = false;
    bool writesDataMem = false;
};

// 静态预编译块结构（固定上限 64 对，避免堆分配抖动，控制 12GB UMA 内存占用）
struct Vu1CompiledBlock
{
    static constexpr uint32_t kMaxPairsPerBlock = 64u;

    uint32_t startPc = 0u;
    uint32_t pairCount = 0u;
    uint32_t totalCycles = 0u;
    uint64_t codeGeneration = 0ull;
    uint64_t reqCleanLaneMask = 0ull;   // O4 推测依赖的 clean lane 掩码
    uint64_t knownCleanLaneMask = 0ull; // 块入口验证通过的 clean lane 掩码
    Vu1NativeTier compiledTier = Vu1NativeTier::Off;
    Vu1TranslateRejectReason rejectReason = Vu1TranslateRejectReason::Supported;
    bool valid = false;
    bool endsWithBranch = false;
    std::array<Vu1CompiledPairDesc, kMaxPairsPerBlock> pairs{};
};

// 快路径执行统计（供自检 harness 与回归比对读取）
struct Vu1NativeRunStats
{
    uint64_t entryAttempts = 0ull;
    uint64_t entryDeclinedByGuard = 0ull;
    uint64_t entryDeclinedByConcurrency = 0ull;
    uint64_t blocksCompiled = 0ull;
    uint64_t blocksRejected = 0ull;
    uint64_t blocksCommitted = 0ull;
    uint64_t rollbacksTriggered = 0ull;
    uint64_t forceReplayRollbacks = 0ull;
    uint64_t pairsExecutedNative = 0ull;
};

// 轻量块缓存（直映 256 槽，按 startPc >> 3 索引，总内存约 ~512KB，远低于 UMA 预算上限）
class Vu1CompiledBlockCache
{
public:
    static constexpr size_t kSlotCount = 256u;

    Vu1CompiledBlock *lookup(uint32_t startPc, uint64_t codeGen, Vu1NativeTier maxTier) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        if (slot.valid &&
            slot.startPc == startPc &&
            slot.codeGeneration == codeGen &&
            static_cast<uint8_t>(slot.compiledTier) <= static_cast<uint8_t>(maxTier))
        {
            return &slot;
        }
        return nullptr;
    }

    Vu1CompiledBlock &allocateSlot(uint32_t startPc) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        slot = Vu1CompiledBlock{};
        slot.startPc = startPc;
        return slot;
    }

    void invalidateAll() noexcept
    {
        for (auto &slot : m_slots)
            slot.valid = false;
    }

private:
    std::array<Vu1CompiledBlock, kSlotCount> m_slots{};
};

// 记录 16KB VU1 数据区写入前的 UndoLog 辅助函数（供 O2/O4 内存写路径统一调用）
inline void WriteVu1DataQwordWithUndo(uint8_t *vuData,
                                      uint32_t dataSize,
                                      uint32_t qwordIndex,
                                      const uint32_t words[4],
                                      uint8_t laneMask,
                                      Vu1QwordUndoLog &undoLog) noexcept
{
    if (!vuData || dataSize < kVu1DataMemBytes || laneMask == 0u)
        return;
    const uint32_t wrappedIdx = qwordIndex & (kVu1DataMemQwords - 1u);
    // 严格在覆盖前记录原始 16 字节，保证任意失败可无损回滚
    undoLog.RecordBeforeWrite(vuData, wrappedIdx);
    uint32_t *dst = reinterpret_cast<uint32_t *>(vuData + static_cast<size_t>(wrappedIdx) * 16u);
    for (uint32_t lane = 0u; lane < 4u; ++lane)
    {
        if ((laneMask & (1u << lane)) != 0u)
            dst[lane] = words[lane];
    }
}

} // namespace ps2x::vu1
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp -----
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 检测单条下校指令是否写 16KB VU1 数据内存（SQ/SQI/SQD/ISW/FSAND 等中的存储类）
bool isLowerDataMemStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false; // I-bit 置位时下校 32-bit 为立即数 I，不执行下校指令
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // 0x40=LQ, 0x41=SQ, 0x44=ILW, 0x45=ISW；0x40 扩展组中的 SQI/SQD 由低 6 位功能码区分
    if (op == 0x41u || op == 0x45u)
        return true;
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        // 0x35=SQI, 0x37=SQD
        if (lo6 == 0x35u || lo6 == 0x37u)
            return true;
    }
    return false;
}

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝）
bool isLowerFcset(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    return ((lower >> 25u) & 0x7Fu) == 0x1Cu; // FCSET opcode
}

// 检测下校指令是否为分支/跳转类
bool isLowerBranch(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ(0x2C), IBGTZ(0x2D), IBLEZ(0x2E), IBGEZ(0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

} // namespace

// 供 VU1Interpreter 内部调用的块级静态结构验证封装
Vu1TranslateRejectReason ValidateBlockPairsForTier(Vu1CompiledBlock &block,
                                                   const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
                                                   Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        // O2 只允许纯直线段（不含分支）；O4 允许标准倒数第二对分支 + 合法延迟槽
        if (targetTier == Vu1NativeTier::O2 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    // O4 额外验证 lane 推测守卫：未满足则必须拒绝并回退精确解释器
    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

// 辅助：构建单对的 Vu1PairFlags 与内存写标记
Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   bool &outWritesDataMem) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    outWritesDataMem = isLowerDataMemStore(lower, iBit);
    (void)upper;
    return pf;
}

} // namespace ps2x::vu1
----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <cstddef>
#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

// 48B 严格 16B 对齐顶点（与 gs_v2_common.hlsl VsV2Input 逐字节对齐）
struct alignas(16) GSDx11BatchVertexV2
{
    float pos[2];
    float zDs[2];
    uint32_t colorRgba;
    float fog;
    float st[2];
    float q;
    uint32_t primFlags;
    float uv[2];
};
static_assert(sizeof(GSDx11BatchVertexV2) == 48u, "GSDx11BatchVertexV2 must be 48B");

// 80B 严格 16B 对齐批常量（register(b0)）
struct alignas(16) GSDx11BatchCbV2
{
    uint32_t fbInfo[4];     // x=fbp<<5(块号, R6-1), y=fbw, z=fbPsm, w=fbmsk
    uint32_t zInfo[4];      // x=zbp<<5(块号, R6-1), y=zPsm, z=ztst, w=zmask
    uint32_t scissor[4];    // x0, y0, x1, y1
    uint32_t alphaState[4]; // x=abcd, y=fix, z=ta0|ta1<<8, w=tcc|(tfx<<8)
    uint32_t flags[4];      // x=V2_FLAG_*, y=clutSlot, z=V2_CLUT_*, w=baseInstanceOffset
};
static_assert(sizeof(GSDx11BatchCbV2) == 80u, "GSDx11BatchCbV2 must be 80B");

// 64B 严格 16B 对齐纹理常量（register(b1)）
struct alignas(16) GSDx11TexSampleCbV2
{
    uint32_t texInfo[4];    // x=tbp0Blocks, y=tbw, z=texPsm, w=texFlags
    uint32_t texSize[4];    // x=texW, y=texH, z=tw, w=th
    uint32_t texClut[4];    // x=cbp, y=cpsm, z=cou, w=csa
    uint32_t texClamp[4];   // x=wms|wmt<<2, y=minu|maxu<<16, z=minv|maxv<<16, w=tex1.mmin
};
static_assert(sizeof(GSDx11TexSampleCbV2) == 64u, "GSDx11TexSampleCbV2 must be 64B");

// 208B 严格 16B 对齐 UAV 实例化盒元素（register(t3)）
struct alignas(16) GSDx11UavInstanceV2
{
    uint32_t bbox[4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    float vZDs[3][4];
};
static_assert(sizeof(GSDx11UavInstanceV2) == 208u, "GSDx11UavInstanceV2 must be 208B");

struct GSDx11BatchKey
{
    uint32_t fbp = 0u, fbw = 0u, fbmsk = 0u, zbp = 0u;
    uint16_t scX0 = 0u, scY0 = 0u, scX1 = 0u, scY1 = 0u;
    uint16_t xyOffX = 0u, xyOffY = 0u;
    uint8_t fpsm = 0u, zpsm = 0u, zte = 0u, ztst = 0u, zmask = 0u;
    uint8_t ate = 0u, atst = 0u, aref = 0u, afail = 0u, date = 0u, datm = 0u;
    uint8_t pabe = 0u, fba = 0u, dthe = 0u, colclamp = 0u, scanmsk = 0u;
    uint8_t abe = 0u, alphaKind = 0u, ta0 = 0u, ta1 = 0u, aem = 0u, primFlags = 0u;
    uint32_t alphaWord = 0u, fogPack = 0u;
    uint64_t dimx = 0ull;

    uint32_t tbp0 = 0u, tbw = 0u, cbp = 0u, cbw = 0u, cou = 0u, cov = 0u;
    uint16_t texW = 0u, texH = 0u;
    uint8_t tpsm = 0u, tw = 0u, th = 0u, tcc = 0u, tfx = 0u;
    uint8_t cpsm = 0u, csm = 0u, csa = 0u, cld = 0u, tex1Mmin = 0u;
    uint32_t tex1Pack = 0u;
    uint64_t clampPack = 0ull;
    uint32_t clutSlot = 0u;       // 锁定 CLUT 槽号，严禁跨 CLUT 合批
    uint32_t clutEpoch = 0u;      // drawClutEpoch
    uint64_t vramWriteEpoch = 0ull;
    uint8_t keyComplete = 0u;     // 0=缺字段，强制保守拆批

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
    uint64_t Hash() const noexcept;
};

struct GSDx11BatchV2Stats
{
    uint64_t totalPrims = 0ull;
    uint64_t totalDraws = 0ull;
    uint64_t stateSplits = 0ull;
    uint64_t uavOverlapSplits = 0ull;
    uint64_t incompleteKeySplits = 0ull;
    uint64_t spillUploads = 0ull;
    uint64_t instancedDraws = 0ull;
    uint64_t spriteIbDraws = 0ull;
};

struct GSDx11BatchV2Submission
{
    GSDx11BatchKey key{};
    GSDx11BlendMapping blend{};
    GSPrimitiveBatch representative{};
    uint32_t primCount = 0u;
    uint32_t vertexCount = 0u;
    uint32_t startVertex = 0u;
    uint32_t baseInstance = 0u;
    bool indexedSprite = false;
    bool uavInstanced = false;
    ID3D11Buffer *vb = nullptr;
    ID3D11Buffer *ib = nullptr;
    ID3D11Buffer *batchCb = nullptr;
    ID3D11Buffer *texCb = nullptr;
    ID3D11ShaderResourceView *instSrv = nullptr;
};

class GSDx11BatcherV2
{
public:
    GSDx11BatcherV2() noexcept = default;
    ~GSDx11BatcherV2() { Shutdown(); }

    GSDx11BatcherV2(const GSDx11BatcherV2 &) = delete;
    GSDx11BatcherV2 &operator=(const GSDx11BatcherV2 &) = delete;

    bool Initialize(GSDx11Device &device, const GSDx11Config &config) noexcept;
    void Shutdown() noexcept;
    void EndFrame() noexcept;

    bool Ready() const noexcept { return ready_; }
    bool SupportsInstancing() const noexcept { return supportsInstancing_; }
    bool Empty() const noexcept { return primCount_ == 0u; }
    const GSDx11BatchV2Stats &Stats() const noexcept { return stats_; }
    const std::vector<GSPrimitiveBatch> &PendingSources() const noexcept { return pendingSources_; }

    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        const GSDx11BlendMapping &bm,
                                        uint32_t clutSlot,
                                        uint32_t clutEpoch,
                                        uint64_t vramWriteEpoch) noexcept;

    bool CanMerge(const GSPrimitiveBatch &batch,
                  const GSDx11BatchKey &key,
                  const GSDx11Bbox &box,
                  bool allowUavOverlap) noexcept;

    void Append(const GSPrimitiveBatch &batch,
                const GSDx11BatchKey &key,
                const GSDx11BlendMapping &bm,
                const GSDx11Bbox &box) noexcept;

    bool BuildAndUpload(GSDx11Device &device,
                        const GSDx11Config &config,
                        bool useIdxTex,
                        GSDx11BatchV2Submission &outSub) noexcept;

    void ClearPending() noexcept;

private:
    static void SplitDoubleToDs(double val, float &hi, float &lo) noexcept;
    static uint32_t PackColorRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept;
    static GSDx11BatchVertexV2 MakeVertex(const GSVertex &v, uint32_t overrideColorRgba,
                                          bool useOverrideColor, double overrideZ,
                                          bool useOverrideZ) noexcept;
    bool HasUavBoxConflict(const GSDx11Bbox &box) const noexcept;
    bool UploadVertices(ID3D11DeviceContext *ctx, ID3D11Buffer *&outVb, uint32_t &outStartVertex) noexcept;
    bool UploadUavInstances(ID3D11DeviceContext *ctx, uint32_t &outBaseInstance) noexcept;

    GSDx11Config config_{};
    bool ready_ = false;
    bool supportsInstancing_ = false;
    uint32_t maxPrims_ = 256u;
    uint32_t maxRingVerts_ = 16384u;
    uint32_t ringVertCursor_ = 0u;
    uint32_t maxRingInsts_ = 4096u;
    uint32_t ringInstCursor_ = 0u;

    GSDx11BatchKey activeKey_{};
    GSDx11BlendMapping activeBlend_{};
    GSPrimitiveBatch representative_{};
    uint32_t primCount_ = 0u;
    bool indexedSpriteMode_ = false;
    GSDx11Bbox unionBox_{};
    std::vector<GSDx11Bbox> primBoxes_;
    std::vector<GSDx11BatchVertexV2> vertices_;
    std::vector<GSDx11UavInstanceV2> uavInstances_;
    std::vector<GSPrimitiveBatch> pendingSources_;

    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> spillVb_;
    uint32_t spillVbCapVerts_ = 0u;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> texCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticSpriteIb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticUavQuadIb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> uavInstBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> uavInstSrv_;

    GSDx11BatchV2Stats stats_{};
};

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp
#include "gs_dx11_batcher.h"

#include "runtime/gs/dx11/gs_dx11_regs.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr uint32_t kMaxStaticSprites = 4096u;

inline uint64_t Fnv1aMix(uint64_t h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
    return h;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    if (keyComplete == 0u || o.keyComplete == 0u) return false; // 缺字段强制拆批
    return fbp == o.fbp && fbw == o.fbw && fbmsk == o.fbmsk && zbp == o.zbp &&
           scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fpsm == o.fpsm && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe && fba == o.fba &&
           dthe == o.dthe && colclamp == o.colclamp && scanmsk == o.scanmsk &&
           abe == o.abe && alphaKind == o.alphaKind && ta0 == o.ta0 && ta1 == o.ta1 &&
           aem == o.aem && primFlags == o.primFlags &&
           alphaWord == o.alphaWord && fogPack == o.fogPack && dimx == o.dimx &&
           tbp0 == o.tbp0 && tbw == o.tbw && cbp == o.cbp && cbw == o.cbw &&
           cou == o.cou && cov == o.cov && texW == o.texW && texH == o.texH &&
           tpsm == o.tpsm && tw == o.tw && th == o.th && tcc == o.tcc && tfx == o.tfx &&
           cpsm == o.cpsm && csm == o.csm && csa == o.csa && cld == o.cld &&
           tex1Mmin == o.tex1Mmin && tex1Pack == o.tex1Pack && clampPack == o.clampPack &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && vramWriteEpoch == o.vramWriteEpoch;
}

uint64_t GSDx11BatchKey::Hash() const noexcept
{
    uint64_t h = 14695981039346656037ull;
    h = Fnv1aMix(h, (static_cast<uint64_t>(fbp) << 32u) | fbw);
    h = Fnv1aMix(h, (static_cast<uint64_t>(fbmsk) << 32u) | zbp);
    h = Fnv1aMix(h, (static_cast<uint64_t>(scX0) << 48u) | (static_cast<uint64_t>(scY0) << 32u) |
                        (static_cast<uint64_t>(scX1) << 16u) | scY1);
    h = Fnv1aMix(h, (static_cast<uint64_t>(alphaWord) << 32u) | fogPack);
    h = Fnv1aMix(h, dimx);
    h = Fnv1aMix(h, (static_cast<uint64_t>(tbp0) << 32u) | tbw);
    h = Fnv1aMix(h, clampPack);
    h = Fnv1aMix(h, (static_cast<uint64_t>(clutSlot) << 32u) | clutEpoch);
    h = Fnv1aMix(h, vramWriteEpoch);
    h = Fnv1aMix(h, (static_cast<uint64_t>(primFlags) << 16u) | (static_cast<uint64_t>(fpsm) << 8u) | keyComplete);
    return h;
}

GSDx11BatchKey GSDx11BatcherV2::BuildBatchKey(const GSPrimitiveBatch &batch,
                                              const GSDx11BlendMapping &bm,
                                              uint32_t clutSlot,
                                              uint32_t clutEpoch,
                                              uint64_t vramWriteEpoch) noexcept
{
    const auto &st = batch.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    GSDx11BatchKey k{};
    k.fbp = gs.frame.fbp; k.fbw = gs.frame.fbw; k.fpsm = gs.frame.psm; k.fbmsk = gs.frame.fbmsk;
    k.zbp = gs.zbuf.zbp; k.zpsm = gs.zbuf.psm;
    k.zte = static_cast<uint8_t>((gs.test >> 16u) & 1ull);
    k.ztst = test.ztst;
    k.zmask = gs.zbuf.zmask ? 1u : 0u;

    k.scX0 = gs.scissor.x0; k.scY0 = gs.scissor.y0; k.scX1 = gs.scissor.x1; k.scY1 = gs.scissor.y1;
    k.xyOffX = gs.xyoffset.ofx; k.xyOffY = gs.xyoffset.ofy;

    k.ate = test.ate ? 1u : 0u; k.atst = test.atst; k.aref = test.aref; k.afail = test.afail;
    k.date = test.date ? 1u : 0u; k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;
    k.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    k.dthe = DecodeDtheReg(st.dthe) ? 1u : 0u;
    k.colclamp = DecodeColclampReg(st.colclamp) ? 1u : 0u;
    k.scanmsk = DecodeScanmskReg(st.scanmsk);

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = static_cast<uint8_t>((bm.supported ? 1u : 0u) |
                                       ((static_cast<uint32_t>(bm.blendOp) & 0x3u) << 1u) |
                                       (bm.dualSource ? 0x08u : 0u));
    k.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) |
                                        (alpha.d << 6u) | (alpha.fix << 8u));
    k.ta0 = st.texa.ta0; k.ta1 = st.texa.ta1; k.aem = st.texa.aem ? 1u : 0u;
    k.primFlags = static_cast<uint8_t>((st.prim.iip ? 1u : 0u) | ((st.prim.tme ? 1u : 0u) << 1u) |
                                       ((st.prim.fge ? 1u : 0u) << 2u) | ((st.prim.fst ? 1u : 0u) << 3u) |
                                       ((st.prim.aa1 ? 1u : 0u) << 4u) | ((st.prim.ctxt ? 1u : 0u) << 5u) |
                                       ((st.linearFilter ? 1u : 0u) << 6u));
    k.fogPack = static_cast<uint32_t>(st.fogR) | (static_cast<uint32_t>(st.fogG) << 8u) |
                (static_cast<uint32_t>(st.fogB) << 16u);
    k.dimx = st.dimx;

    bool complete = (k.fbw != 0u) && (k.scX0 <= k.scX1) && (k.scY0 <= k.scY1);
    if (st.prim.tme)
    {
        k.tbp0 = gs.tex0.tbp0; k.tbw = gs.tex0.tbw; k.tpsm = gs.tex0.psm;
        k.tw = gs.tex0.tw; k.th = gs.tex0.th;
        k.texW = st.textureWidth; k.texH = st.textureHeight;
        k.tcc = gs.tex0.tcc; k.tfx = gs.tex0.tfx;
        k.cbp = gs.tex0.cbp; k.cpsm = gs.tex0.cpsm; k.csm = gs.tex0.csm;
        k.csa = gs.tex0.csa; k.cld = gs.tex0.cld;
        k.cbw = st.texclut.cbw; k.cou = st.texclut.cou; k.cov = st.texclut.cov;
        k.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                      (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                      (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
        k.tex1Mmin = t1.mmin;
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
        k.clutSlot = clutSlot;
        k.clutEpoch = clutEpoch;
        k.vramWriteEpoch = vramWriteEpoch;
        if (k.tbw == 0u || k.texW == 0u || k.texH == 0u) complete = false;
    }
    k.keyComplete = complete ? 1u : 0u;
    return k;
}

bool GSDx11BatcherV2::Initialize(GSDx11Device &device, const GSDx11Config &config) noexcept
{
    Shutdown();
    config_ = config;
    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    maxPrims_ = std::clamp(config.useBatcherV2MaxPrims, 1u, 1024u);
    supportsInstancing_ = (device.Caps().featureLevel >= D3D_FEATURE_LEVEL_10_0);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = maxRingVerts_ * static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2));
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&vbDesc, nullptr, ringVb_.GetAddressOf()))) return false;

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<uint32_t>(sizeof(GSDx11BatchCbV2));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbDesc, nullptr, batchCb_.GetAddressOf()))) return false;

    cbDesc.ByteWidth = static_cast<uint32_t>(sizeof(GSDx11TexSampleCbV2));
    if (FAILED(dev->CreateBuffer(&cbDesc, nullptr, texCb_.GetAddressOf()))) return false;

    if (config.useBatcherV2SpriteIb)
    {
        std::vector<uint16_t> idx(kMaxStaticSprites * 6u);
        for (uint32_t i = 0u; i < kMaxStaticSprites; ++i)
        {
            const uint16_t b = static_cast<uint16_t>(i * 4u);
            idx[i * 6u + 0u] = b + 0u; idx[i * 6u + 1u] = b + 1u; idx[i * 6u + 2u] = b + 2u;
            idx[i * 6u + 3u] = b + 0u; idx[i * 6u + 4u] = b + 2u; idx[i * 6u + 5u] = b + 3u;
        }
        D3D11_BUFFER_DESC ibDesc{static_cast<UINT>(idx.size() * sizeof(uint16_t)),
                                 D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
        D3D11_SUBRESOURCE_DATA init{idx.data(), 0u, 0u};
        if (FAILED(dev->CreateBuffer(&ibDesc, &init, staticSpriteIb_.GetAddressOf())))
            staticSpriteIb_.Reset();
    }

    if (config.useBatcherV2UavInst && supportsInstancing_)
    {
        const uint16_t quadIdx[6] = {0u, 1u, 2u, 2u, 1u, 3u};
        D3D11_BUFFER_DESC qibDesc{sizeof(quadIdx), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
        D3D11_SUBRESOURCE_DATA qInit{quadIdx, 0u, 0u};

        D3D11_BUFFER_DESC instDesc{};
        instDesc.ByteWidth = maxRingInsts_ * static_cast<uint32_t>(sizeof(GSDx11UavInstanceV2));
        instDesc.Usage = D3D11_USAGE_DYNAMIC;
        instDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        instDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        instDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        instDesc.StructureByteStride = static_cast<uint32_t>(sizeof(GSDx11UavInstanceV2));

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_UNKNOWN;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvDesc.Buffer.FirstElement = 0u;
        srvDesc.Buffer.NumElements = maxRingInsts_;

        if (FAILED(dev->CreateBuffer(&qibDesc, &qInit, staticUavQuadIb_.GetAddressOf())) ||
            FAILED(dev->CreateBuffer(&instDesc, nullptr, uavInstBuf_.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(uavInstBuf_.Get(), &srvDesc, uavInstSrv_.GetAddressOf())))
        {
            staticUavQuadIb_.Reset(); uavInstBuf_.Reset(); uavInstSrv_.Reset();
            supportsInstancing_ = false;
        }
    }

    primBoxes_.reserve(maxPrims_);
    vertices_.reserve(maxPrims_ * 6u);
    uavInstances_.reserve(maxPrims_);
    pendingSources_.reserve(maxPrims_);
    ready_ = true;
    return true;
}

void GSDx11BatcherV2::Shutdown() noexcept
{
    ClearPending();
    uavInstSrv_.Reset(); uavInstBuf_.Reset(); staticUavQuadIb_.Reset();
    staticSpriteIb_.Reset(); texCb_.Reset(); batchCb_.Reset();
    spillVb_.Reset(); ringVb_.Reset();
    spillVbCapVerts_ = 0u; ringVertCursor_ = 0u; ringInstCursor_ = 0u;
    ready_ = false;
}

void GSDx11BatcherV2::EndFrame() noexcept
{
    ringVertCursor_ = 0u;
    ringInstCursor_ = 0u;
}

void GSDx11BatcherV2::ClearPending() noexcept
{
    primCount_ = 0u;
    indexedSpriteMode_ = false;
    unionBox_ = GSDx11Bbox{};
    primBoxes_.clear();
    vertices_.clear();
    uavInstances_.clear();
    pendingSources_.clear();
}

void GSDx11BatcherV2::SplitDoubleToDs(double val, float &hi, float &lo) noexcept
{
    hi = static_cast<float>(val);
    lo = static_cast<float>(val - static_cast<double>(hi));
}

uint32_t GSDx11BatcherV2::PackColorRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertexV2 GSDx11BatcherV2::MakeVertex(const GSVertex &v, uint32_t overrideColorRgba,
                                                bool useOverrideColor, double overrideZ,
                                                bool useOverrideZ) noexcept
{
    GSDx11BatchVertexV2 out{};
    out.pos[0] = v.x; out.pos[1] = v.y;
    SplitDoubleToDs(useOverrideZ ? overrideZ : v.z, out.zDs[0], out.zDs[1]);
    out.colorRgba = useOverrideColor ? overrideColorRgba : PackColorRgba(v.r, v.g, v.b, v.a);
    out.fog = static_cast<float>(v.fog);
    out.st[0] = v.s; out.st[1] = v.t; out.q = v.q;
    out.primFlags = 0u;
    out.uv[0] = static_cast<float>(v.u); out.uv[1] = static_cast<float>(v.v);
    return out;
}

bool GSDx11BatcherV2::HasUavBoxConflict(const GSDx11Bbox &box) const noexcept
{
    if (!unionBox_.valid || !box.valid) return false;
    if (!bboxIntersects(unionBox_, box)) return false; // O(1) Union AABB 快筛
    for (const auto &existing : primBoxes_)
    {
        if (bboxIntersects(existing, box)) return true;
    }
    return false;
}

bool GSDx11BatcherV2::CanMerge(const GSPrimitiveBatch &batch,
                               const GSDx11BatchKey &key,
                               const GSDx11Bbox &box,
                               bool allowUavOverlap) noexcept
{
    if (primCount_ == 0u) return true;
    if (key.keyComplete == 0u || activeKey_.keyComplete == 0u) { ++stats_.incompleteKeySplits; return false; }
    if (key != activeKey_) { ++stats_.stateSplits; return false; }
    if (primCount_ >= maxPrims_) return false;

    const bool wantSpriteIb = config_.useBatcherV2SpriteIb && (staticSpriteIb_ != nullptr) &&
                              (batch.state.prim.type == GS_PRIM_SPRITE) && (batch.vertexCount == 2u);
    if (wantSpriteIb != indexedSpriteMode_) { ++stats_.stateSplits; return false; }
    if (indexedSpriteMode_ && primCount_ >= kMaxStaticSprites) return false;
    if (!allowUavOverlap && HasUavBoxConflict(box)) { ++stats_.uavOverlapSplits; return false; }
    return true;
}

void GSDx11BatcherV2::Append(const GSPrimitiveBatch &batch,
                             const GSDx11BatchKey &key,
                             const GSDx11BlendMapping &bm,
                             const GSDx11Bbox &box) noexcept
{
    if (primCount_ == 0u)
    {
        activeKey_ = key; activeBlend_ = bm; representative_ = batch; unionBox_ = box;
        indexedSpriteMode_ = config_.useBatcherV2SpriteIb && (staticSpriteIb_ != nullptr) &&
                             (batch.state.prim.type == GS_PRIM_SPRITE) && (batch.vertexCount == 2u);
    }
    else if (box.valid)
    {
        if (!unionBox_.valid) unionBox_ = box;
        else
        {
            unionBox_.minX = std::min(unionBox_.minX, box.minX);
            unionBox_.minY = std::min(unionBox_.minY, box.minY);
            unionBox_.maxX = std::max(unionBox_.maxX, box.maxX);
            unionBox_.maxY = std::max(unionBox_.maxY, box.maxY);
        }
    }

    primBoxes_.push_back(box);
    pendingSources_.push_back(batch);

    const bool flat = !batch.state.prim.iip;
    const uint8_t ptype = batch.state.prim.type;

    auto emitTri = [&](const GSVertex &a, const GSVertex &b, const GSVertex &c,
                       uint32_t flatCol, bool useFlat) {
        vertices_.push_back(MakeVertex(a, flatCol, useFlat, 0.0, false));
        vertices_.push_back(MakeVertex(b, flatCol, useFlat, 0.0, false));
        vertices_.push_back(MakeVertex(c, flatCol, useFlat, 0.0, false));

        if (config_.useBatcherV2UavInst && supportsInstancing_ && uavInstBuf_ != nullptr)
        {
            GSDx11UavInstanceV2 inst{};
            inst.bbox[0] = static_cast<uint32_t>(box.minX); inst.bbox[1] = static_cast<uint32_t>(box.minY);
            inst.bbox[2] = static_cast<uint32_t>(box.maxX); inst.bbox[3] = static_cast<uint32_t>(box.maxY);
            const GSVertex *vs[3] = {&a, &b, &c};
            for (uint32_t k = 0u; k < 3u; ++k)
            {
                inst.vPos[k][0] = vs[k]->x; inst.vPos[k][1] = vs[k]->y;
                inst.vPos[k][2] = vs[k]->q; inst.vPos[k][3] = static_cast<float>(vs[k]->fog);
                inst.vCol[k][0] = static_cast<float>(vs[k]->r); inst.vCol[k][1] = static_cast<float>(vs[k]->g);
                inst.vCol[k][2] = static_cast<float>(vs[k]->b); inst.vCol[k][3] = static_cast<float>(vs[k]->a);
                inst.vTex[k][0] = vs[k]->s; inst.vTex[k][1] = vs[k]->t;
                inst.vTex[k][2] = static_cast<float>(vs[k]->u); inst.vTex[k][3] = static_cast<float>(vs[k]->v);
                SplitDoubleToDs(vs[k]->z, inst.vZDs[k][0], inst.vZDs[k][1]);
            }
            uavInstances_.push_back(inst);
        }
    };

    if (ptype == GS_PRIM_SPRITE && batch.vertexCount >= 2u)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const uint32_t col1 = PackColorRgba(v1.r, v1.g, v1.b, v1.a);
        GSVertex tl = v0, tr = v1, br = v1, bl = v0;
        tr.x = v1.x; tr.y = v0.y; tr.s = v1.s; tr.t = v0.t; tr.u = v1.u; tr.v = v0.v;
        bl.x = v0.x; bl.y = v1.y; bl.s = v0.s; bl.t = v1.t; bl.u = v0.u; bl.v = v1.v;
        if (indexedSpriteMode_)
        {
            vertices_.push_back(MakeVertex(tl, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(tr, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(br, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(bl, col1, true, v1.z, true));
        }
        else
        {
            tl.z = tr.z = bl.z = v1.z;
            tl.r = tr.r = bl.r = v1.r; tl.g = tr.g = bl.g = v1.g;
            tl.b = tr.b = bl.b = v1.b; tl.a = tr.a = bl.a = v1.a;
            emitTri(tl, tr, br, col1, true);
            emitTri(tl, br, bl, col1, true);
        }
    }
    else if (ptype == GS_PRIM_TRISTRIP && batch.vertexCount >= 3u)
    {
        for (uint32_t k = 0u; k + 2u < batch.vertexCount; ++k)
        {
            const GSVertex &prov = batch.vertices[k + 2u];
            const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
            if ((k & 1u) == 0u) emitTri(batch.vertices[k], batch.vertices[k + 1u], prov, flatCol, flat);
            else emitTri(batch.vertices[k + 1u], batch.vertices[k], prov, flatCol, flat);
        }
    }
    else if (ptype == GS_PRIM_TRIFAN && batch.vertexCount >= 3u)
    {
        for (uint32_t k = 0u; k + 2u < batch.vertexCount; ++k)
        {
            const GSVertex &prov = batch.vertices[k + 2u];
            const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
            emitTri(batch.vertices[0], batch.vertices[k + 1u], prov, flatCol, flat);
        }
    }
    else if (batch.vertexCount >= 3u)
    {
        const GSVertex &prov = batch.vertices[2];
        const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
        emitTri(batch.vertices[0], batch.vertices[1], prov, flatCol, flat);
    }

    ++primCount_;
}

bool GSDx11BatcherV2::UploadVertices(ID3D11DeviceContext *ctx, ID3D11Buffer *&outVb, uint32_t &outStartVertex) noexcept
{
    const uint32_t count = static_cast<uint32_t>(vertices_.size());
    if (count == 0u) return false;

    if (count > maxRingVerts_)
    {
        if (count > spillVbCapVerts_)
        {
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            ctx->GetDevice(dev.GetAddressOf());
            const uint32_t needBytes = ((count * static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2)) + 65535u) & ~65535u);
            D3D11_BUFFER_DESC desc{needBytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0u, 0u};
            spillVb_.Reset();
            if (FAILED(dev->CreateBuffer(&desc, nullptr, spillVb_.GetAddressOf()))) return false;
            spillVbCapVerts_ = needBytes / static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2));
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(spillVb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
        std::memcpy(mapped.pData, vertices_.data(), count * sizeof(GSDx11BatchVertexV2));
        ctx->Unmap(spillVb_.Get(), 0u);
        outVb = spillVb_.Get();
        outStartVertex = 0u;
        ++stats_.spillUploads;
        return true;
    }

    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (ringVertCursor_ + count > maxRingVerts_)
    {
        ringVertCursor_ = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(ringVb_.Get(), 0u, mapType, 0u, &mapped))) return false;
    std::memcpy(static_cast<GSDx11BatchVertexV2 *>(mapped.pData) + ringVertCursor_,
                vertices_.data(), count * sizeof(GSDx11BatchVertexV2));
    ctx->Unmap(ringVb_.Get(), 0u);

    outVb = ringVb_.Get();
    outStartVertex = ringVertCursor_;
    ringVertCursor_ += count;
    return true;
}

bool GSDx11BatcherV2::UploadUavInstances(ID3D11DeviceContext *ctx, uint32_t &outBaseInstance) noexcept
{
    const uint32_t count = static_cast<uint32_t>(uavInstances_.size());
    if (count == 0u || count > maxRingInsts_ || uavInstBuf_ == nullptr) return false;

    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (ringInstCursor_ + count > maxRingInsts_)
    {
        ringInstCursor_ = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(uavInstBuf_.Get(), 0u, mapType, 0u, &mapped))) return false;
    std::memcpy(static_cast<GSDx11UavInstanceV2 *>(mapped.pData) + ringInstCursor_,
                uavInstances_.data(), count * sizeof(GSDx11UavInstanceV2));
    ctx->Unmap(uavInstBuf_.Get(), 0u);

    outBaseInstance = ringInstCursor_;
    ringInstCursor_ += count;
    return true;
}

bool GSDx11BatcherV2::BuildAndUpload(GSDx11Device &device,
                                     const GSDx11Config &config,
                                     bool useIdxTex,
                                     GSDx11BatchV2Submission &outSub) noexcept
{
    if (!ready_ || primCount_ == 0u) return false;
    ID3D11DeviceContext *ctx = device.Context();
    if (ctx == nullptr) return false;

    const bool wantUavInst = config.useBatcherV2UavInst && supportsInstancing_ &&
                             !indexedSpriteMode_ && (uavInstBuf_ != nullptr) &&
                             !uavInstances_.empty() && (uavInstances_.size() <= maxRingInsts_);

    uint32_t baseInst = 0u;
    ID3D11Buffer *vb = nullptr;
    uint32_t startVert = 0u;
    if (wantUavInst) { if (!UploadUavInstances(ctx, baseInst)) return false; }
    else             { if (!UploadVertices(ctx, vb, startVert)) return false; }

    // R6-1：fbp/zbp 显式 <<5 转块单位
    GSDx11BatchCbV2 cb{};
    cb.fbInfo[0] = activeKey_.fbp << 5u; cb.fbInfo[1] = activeKey_.fbw;
    cb.fbInfo[2] = activeKey_.fpsm;      cb.fbInfo[3] = activeKey_.fbmsk;
    cb.zInfo[0] = activeKey_.zbp << 5u;  cb.zInfo[1] = activeKey_.zpsm;
    cb.zInfo[2] = activeKey_.ztst;       cb.zInfo[3] = activeKey_.zmask;
    cb.scissor[0] = activeKey_.scX0;     cb.scissor[1] = activeKey_.scY0;
    cb.scissor[2] = activeKey_.scX1;     cb.scissor[3] = activeKey_.scY1;
    cb.alphaState[0] = activeKey_.alphaWord & 0xFFu;
    cb.alphaState[1] = (activeKey_.alphaWord >> 8u) & 0xFFu;
    cb.alphaState[2] = static_cast<uint32_t>(activeKey_.ta0) | (static_cast<uint32_t>(activeKey_.ta1) << 8u);
    cb.alphaState[3] = static_cast<uint32_t>(activeKey_.tcc) | (static_cast<uint32_t>(activeKey_.tfx) << 8u);
    cb.flags[0] = (activeKey_.abe ? 1u : 0u) |
                  ((activeKey_.primFlags & 1u) ? 2u : 0u) |
                  ((activeKey_.primFlags & 2u) ? 4u : 0u) |
                  ((activeKey_.primFlags & 4u) ? 8u : 0u) |
                  (activeKey_.aem ? 16u : 0u) |
                  ((activeKey_.primFlags & 64u) ? 32u : 0u) |
                  ((activeKey_.primFlags & 8u) ? 64u : 0u) |
                  (config.enableEdgeCoverage ? 128u : 0u) |
                  (config.useBatcherV2Swizzle ? (1u << 8u) : 0u) |
                  (config.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (config.enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = activeKey_.clutSlot;
    cb.flags[2] = (activeKey_.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = baseInst; // 替代 StartInstanceLocation，供 vsV2InstMain 叠加

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(batchCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    ctx->Unmap(batchCb_.Get(), 0u);

    if ((activeKey_.primFlags & 2u) != 0u)
    {
        GSDx11TexSampleCbV2 tcb{};
        tcb.texInfo[0] = activeKey_.tbp0; tcb.texInfo[1] = activeKey_.tbw;
        tcb.texInfo[2] = activeKey_.tpsm;
        tcb.texInfo[3] = (config.useBatcherV2Swizzle ? 1u : 0u) | (activeKey_.aem ? 2u : 0u);
        tcb.texSize[0] = activeKey_.texW; tcb.texSize[1] = activeKey_.texH;
        tcb.texSize[2] = activeKey_.tw;   tcb.texSize[3] = activeKey_.th;
        tcb.texClut[0] = activeKey_.cbp;  tcb.texClut[1] = activeKey_.cpsm;
        tcb.texClut[2] = activeKey_.cou;  tcb.texClut[3] = activeKey_.csa;
        tcb.texClamp[0] = static_cast<uint32_t>(activeKey_.clampPack & 0xFu);
        tcb.texClamp[1] = static_cast<uint32_t>(((activeKey_.clampPack >> 8u) & 0xFFFFu) |
                                                (((activeKey_.clampPack >> 24u) & 0xFFFFu) << 16u));
        tcb.texClamp[2] = static_cast<uint32_t>(((activeKey_.clampPack >> 40u) & 0xFFFFu) |
                                                (((activeKey_.clampPack >> 56u) & 0xFFFFu) << 16u));
        tcb.texClamp[3] = activeKey_.tex1Mmin;

        if (FAILED(ctx->Map(texCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
        std::memcpy(mapped.pData, &tcb, sizeof(tcb));
        ctx->Unmap(texCb_.Get(), 0u);
    }

    outSub.key = activeKey_; outSub.blend = activeBlend_; outSub.representative = representative_;
    outSub.primCount = wantUavInst ? static_cast<uint32_t>(uavInstances_.size()) : primCount_;
    outSub.vertexCount = static_cast<uint32_t>(vertices_.size());
    outSub.startVertex = startVert; outSub.baseInstance = baseInst;
    outSub.indexedSprite = indexedSpriteMode_; outSub.uavInstanced = wantUavInst;
    outSub.vb = vb;
    outSub.ib = wantUavInst ? staticUavQuadIb_.Get() : (indexedSpriteMode_ ? staticSpriteIb_.Get() : nullptr);
    outSub.batchCb = batchCb_.Get(); outSub.texCb = texCb_.Get();
    outSub.instSrv = wantUavInst ? uavInstSrv_.Get() : nullptr;

    stats_.totalPrims += primCount_;
    ++stats_.totalDraws;
    if (wantUavInst) ++stats_.instancedDraws;
    else if (indexedSpriteMode_) ++stats_.spriteIbDraws;
    return true;
}

----- END FILE -----


----- FILE: ps2xRuntime/cmake/ReleaseMode.cmake -----
include(CheckIPOSupported)

# 从环境变量读取 PS2X_FAST_ITER 默认值（显式 -DPS2X_FAST_ITER=... 优先于环境变量）
set(_ps2x_fast_iter_default OFF)
if(DEFINED ENV{PS2X_FAST_ITER})
    string(TOUPPER "$ENV{PS2X_FAST_ITER}" _ps2x_fast_iter_env)
    if(_ps2x_fast_iter_env STREQUAL "1" OR _ps2x_fast_iter_env STREQUAL "ON" OR
       _ps2x_fast_iter_env STREQUAL "TRUE" OR _ps2x_fast_iter_env STREQUAL "YES")
        set(_ps2x_fast_iter_default ON)
    endif()
endif()

# 默认 OFF，发布基线不受影响；ON 时关闭 /GL、/LTCG 与 IPO，保留 /O2、/Ob2、/fp:precise 与 CPU 基线
option(PS2X_FAST_ITER "Disable LTO (/GL, /LTCG, IPO) in Release builds for fast iteration and sccache" ${_ps2x_fast_iter_default})
option(PS2X_ENABLE_LTO "Link Release targets with interprocedural optimization" ON)

# Fast math: OFF keeps /fp:precise so VU1/EE FP results stay bit-exact (FMA fusion can
# diverge after ~80 boots). ON switches to /fp:fast for graphics-friendly but less precise math.
# NOTE: MSVC /fp:precise already disables cross-expression FMA contraction; if the Release build
# is ever switched to clang-cl, append `-ffp-contract=off` to keep the same precision guarantee.
option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)

# CPU baseline:
#   sse2  -> 不传 /arch，保持 x64 默认 SSE2 基线（最老机器可跑，无 AVX 要求）
#   avx   -> /arch:AVX（AVX1；不含 AVX2，Sandy Bridge/AVX1 机器可跑）
#   avx2  -> /arch:AVX2（x86-64-v3，Haswell 及以后；老 CPU 会 SIGILL）
# PS2X_AVX2=ON 是历史兼容开关，等价于 PS2X_CPU_BASELINE=avx2。
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)
set(PS2X_CPU_BASELINE "avx" CACHE STRING "Release CPU baseline: sse2 | avx | avx2")
set_property(CACHE PS2X_CPU_BASELINE PROPERTY STRINGS sse2 avx avx2)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

function(EnableFastReleaseMode TargetName)
    # 统一门控 LTO：PS2X_FAST_ITER=ON 或 PS2X_ENABLE_LTO=OFF 均彻底移除 /GL + /LTCG + IPO
    set(_ps2x_use_lto OFF)
    if(PS2X_ENABLE_LTO AND NOT PS2X_FAST_ITER)
        set(_ps2x_use_lto ON)
    endif()

    message("> Enabling optimization for: ${TargetName} (LTO=${_ps2x_use_lto}, FAST_ITER=${PS2X_FAST_ITER})")
    if(MSVC)
        if(PS2X_FAST_MATH)
            set(_ps2x_fp_flag "/fp:fast")
        else()
            set(_ps2x_fp_flag "/fp:precise")
        endif()

        if(PS2X_AVX2 OR PS2X_CPU_BASELINE STREQUAL "avx2")
            set(_ps2x_arch_flag "/arch:AVX2")
        elseif(PS2X_CPU_BASELINE STREQUAL "avx")
            set(_ps2x_arch_flag "/arch:AVX")
        else()
            set(_ps2x_arch_flag "")
        endif()

        set(_ps2x_rel_opts
            /O2 # speed
            /Ob2 # inline aggressively
            /Oi # intrinsics
            /Gy # function-level linking
            /Gw # global data in COMDAT
            /GF # string pooling
            /Zc:inline # remove unreferenced inline
            /DNDEBUG
            /GS- # Disable Buffer Security Check (faster)
            ${_ps2x_fp_flag}
        )
        # 仅在启用 LTO 时附加 /GL，避免阻断 sccache
        if(_ps2x_use_lto)
            list(APPEND _ps2x_rel_opts /GL)
        endif()
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()
        if(MSVC)
            list(APPEND _ps2x_rel_opts /Qspectre-) # Disable Spectre mitigations (faster), cl.exe only
        endif()

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            set(_ps2x_link_opts
                /OPT:REF # remove unreferenced
                /OPT:ICF # fold identical COMDAT
            )
            if(_ps2x_use_lto)
                list(APPEND _ps2x_link_opts /LTCG)
            endif()
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:${_ps2x_link_opts}>
            )
        endif()
    endif()

    # ThinLTO over thousands of generated functions needs many GB per link; iteration builds turn it off.
    if(NOT _ps2x_use_lto)
        return()
    endif()

    if(IPO_SUPPORTED)
        set_property(TARGET ${TargetName} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(WARNING "Interprocedural optimization not supported: ${IPO_ERROR}")
    endif()
endfunction()

----- END FILE -----


----- FILE: dx11_work/03_impl/dev_build_ninja.ps1 -----
# 建议落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 日常迭代构建脚本（方案 A：独立 ninja_build 目录 + sccache，不改动 baseline_build，不删除任何缓存文件）
# 来源：round6 Q3 回执 reply_03_03r.md ②6；仅做落盘，未在本轮执行冷 configure。
param(
    [switch]$Reconfigure,          # 强制重新执行 cmake configure
    [switch]$ZeroStats,            # 构建前仅清零 sccache 内存统计计数器（不删磁盘缓存）
    [switch]$ReleaseLto,           # 默认迭代关闭 LTO(/GL+/LTCG)；加此开关按发布基线开启 LTO
    [switch]$KeepPch,              # 默认 sccache 迭代关闭 runner PCH 以消除 /Fp Non-cacheable；加此开关保留 PCH
    [switch]$DisableUnity,         # 频繁改 src/runner/*.cpp 时关闭 Unity Build 细化缓存粒度
    [int]$UnityBatchSize = 32,     # Unity 批大小（默认 32；改 runner 时可传 4）
    [switch]$DisableSccache,       # Kill-switch：置为 true 时不挂 launcher，直连 cl.exe
    [string]$Dx11        = "ON",   # PS2X_ENABLE_DX11
    [string]$OpenGL      = "ON",   # PS2X_ENABLE_OPENGL
    [int]$Jobs           = 4       # 2C4T(i3-4170) 建议 4；内存吃紧或开 LTO 时可降为 3
)

$ErrorActionPreference = "Stop"

$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = "$root\dx11_work\ninja_build"
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

# 1) 导入 VS2022 x64 编译环境（保证 cl.exe / link.exe / Windows SDK 在当前进程 PATH）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found at $vswhere"
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) {
    throw "Visual Studio 2022 x64 C++ toolset not found."
}
$vsDevCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
cmd /c "`"$vsDevCmd`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

# 2) 探测 Ninja 与 sccache.exe（按 -DisableSccache 决定是否启用 launcher）
$ninjaCmd   = Get-Command ninja.exe -ErrorAction Stop
$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-not $DisableSccache) -and ($null -ne $sccacheCmd)

# 延长 sccache 守护进程空闲超时至 1 小时，避免两次构建间隔 >10 分钟导致 --show-stats 归零
if ($useSccache) {
    $env:SCCACHE_IDLE_TIMEOUT = "3600"
}

"=== dev_build_ninja ($ts) useSccache=$useSccache DX11=$Dx11 OPENGL=$OpenGL LTO=$($ReleaseLto.IsPresent) Jobs=$Jobs ===" |
    Tee-Object -FilePath $log -Append

# 可选：构建前仅清零统计计数器（不触碰本地磁盘缓存目录）
if ($useSccache -and $ZeroStats) {
    & $sccacheCmd.Source --zero-stats 2>&1 | Tee-Object -FilePath $log -Append
}

# 3) 首次或显式 -Reconfigure 时在独立 ninja_build 目录执行 CMake Configure
if ($Reconfigure -or -not (Test-Path "$build\build.ninja")) {
    $ltoFlag   = if ($ReleaseLto)   { "ON" }  else { "OFF" }
    $pchFlag   = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag    = if ($useSccache)   { "ON" }  else { "OFF" }

    $cfgArgs = @(
        "-S", $root,
        "-B", $build,
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe",
        "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11",
        "-DPS2X_ENABLE_OPENGL=$OpenGL",
        # 日常迭代仅构建运行时与执行器，跳过无关子工程以缩短配置与依赖图开销
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF",
        "-DPS2X_BUILD_STUDIO=OFF"
    )

    if ($useSccache) {
        # 显式传入全局 launcher，覆盖 ps2xIOP / raylib / ps2_runtime / ps2EntryRunner 全目标
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=$($sccacheCmd.Source)",
            "-DCMAKE_CXX_COMPILER_LAUNCHER=$($sccacheCmd.Source)"
        )
    } else {
        # kill-switch：清空已有缓存变量，确保切回 cl.exe 直连
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=",
            "-DCMAKE_CXX_COMPILER_LAUNCHER="
        )
    }

    "--- cmake configure ---" | Tee-Object -FilePath $log -Append
    & cmake @cfgArgs 2>&1 | Tee-Object -FilePath $log -Append
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }
}

# 4) 只构建目标 ps2EntryRunner，按与 build_four_r5_fix.ps1 一致的 Stopwatch 口径计时
"--- cmake build --target ps2EntryRunner -j $Jobs ---" | Tee-Object -FilePath $log -Append
$sw = [System.Diagnostics.Stopwatch]::StartNew()
& cmake --build $build --target ps2EntryRunner -j $Jobs 2>&1 | Tee-Object -FilePath $log -Append
$buildExit = $LASTEXITCODE
$sw.Stop()

"RESULT EXIT=$buildExit ELAPSED_SEC={0:N2} BUILD_DIR=$build LOG=$log" -f $sw.Elapsed.TotalSeconds |
    Tee-Object -FilePath $log -Append

# 5) 采样 sccache 统计（只读 --show-stats，不删缓存）
if ($useSccache) {
    "--- sccache --show-stats ---" | Tee-Object -FilePath $log -Append
    & $sccacheCmd.Source --show-stats 2>&1 | Tee-Object -FilePath $log -Append
}

exit $buildExit

----- END FILE -----


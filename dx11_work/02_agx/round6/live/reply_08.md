生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 优化深度同步、纹理上传与 GPU 混合机制
[Agent 状态] 配置 FBO 深度附件与 host Z 跟踪
[思考] 分析技术文档中的图形渲染补丁细节
模型输出:
## 总览结论与落地顺序建议

### 核心裁决
五段补丁针对 `HEAD` 中 `glhw` 的 5 类独立瓶颈与正确性缺口，全部通过 `GSGlConfig` 独立开关控制且**默认关闭（0）**，旧路径行为零改动：
1. **段 d（隐藏窗口 HGLRC + 互斥，`PS2X_GL_HIDDEN_RC=0`）风险最低、应最先落地**：解决多线程（EE / GS / Vif1Worker / raylib 主线程）并发 `wglMakeCurrent` 失败误触设备丢失、每帧上下文切换抖动及跨线程 `DestroyWindow` 句柄泄漏，为其余四段提供稳定上下文底座。
2. **段 c（非阻塞 PBO 双槽流水，`PS2X_GL_PBO_NONBLOCKING=0`）第二落地**：改用 `glGetSynciv(GL_SYNC_STATUS)` 零阻塞探测，修复非阻塞首帧/未就绪槽回退 `cpu_->Present` 出黑帧的缺陷，并为回放比对路径强制 `glWaitSync` + `glClientWaitSync` 同步。
3. **段 b（纹理增量上传，`PS2X_GL_TEX_INCREMENTAL=0`）第三落地**：引入逐页写序号表 `pageWriteEpoch_[512]` 与独立 `texFlushEpoch_`，消除无关页写入触发全量 `glTexImage2D` 的抖动，Direct/Paletted 走合并脏行带 `glTexSubImage2D`，TBO 走合并连续页块 `glBufferSubData`，且不清 `hostNewer_` 以保护现有非索引镜像路径。
4. **段 e（GPU ABE 混合，`PS2X_GL_GPU_ABE=0`）第四落地**：补齐 13 组精确 `(A,B,C,D)` 硬件映射，修补 `fix > 0x80` 静默截断（改为 `UnsupportedAlphaBlend` 回退 CPU），并通过能力探针提供可选双源混合 `o_blendAlpha`（`PS2X_GL_DUAL_SRC_BLEND=0`）根治单源混合污染 FBO Alpha 的问题。
5. **段 a（FBO 深度附件 / host Z 跟踪，`PS2X_GL_FBO_DEPTH=0`）风险最高、最后落地**：将深度脏页 `gpuDepthNewer_` 与颜色 `gpuNewer_` 分离，补齐双向 `SetDepthState`、槽复用/换帧/扩容/淘汰前的 Z 回读（走 `GSMem::WriteZ*`），并在整数 Z 归一化与反深度完成前严格维持 `GEQUAL/GREATER/NEVER` 拒绝口径。

### 五段依赖关系
- **d → a / b / c / e**：d 固化 `GSGlHwBackend::mtx_` → `GSGlDevice::contextMtx_` 单向锁顺序与上下文归属；其余四段均在其 `GSGlScopedMakeCurrent` 守卫内执行。
- **a 与 b 弱关联**：a 在 `ResolveDepthSlotToHost` 回写 `hostVram_` 时须同步推进 `pageWriteEpoch_`，防止后续把深度缓冲重解释为纹理采样时命中陈旧缓存。
- **a 与 c 弱关联**：Present 路径的 PBO 读回仅读 `GL_COLOR_ATTACHMENT0`，须确保在读回/切换 FBO 前按序解绑临时深度附件。
- **e 完全独立**：仅影响 `GSGlStateTracker`、`EvaluateGlBatch` 与 Fragment Shader 混合输出，可与 a/b/c 任意正交组合。

## 公共配置项增补（全部新段默认 0，旧路径零改动）

| 配置字段 | 环境变量名（兼容旧别名） | 默认值 | 所属段 / 用途 |
| :--- | :--- | :---: | :--- |
| `enableDepthTest` | `PS2X_GL_FBO_DEPTH`（兼容 `PS2X_GL_ENABLE_DEPTH`） | `false` | 段 a：FBO 深度附件与 host Z 回读总开关 |
| `enableIncrementalTexUpload` | `PS2X_GL_TEX_INCREMENTAL` | `false` | 段 b：纹理脏行带 `glTexSubImage2D` / TBO 脏块 `glBufferSubData` |
| `pboNonBlocking` | `PS2X_GL_PBO_NONBLOCKING`（兼容 `PS2X_GL_PBO_NONBLOCK`） | `false` | 段 c：非阻塞 PBO 双槽流水 |
| `replayCompareMode` | `PS2X_GL_REPLAY_COMPARE` | `false` | 段 c：回放比对模式，强制同步收割禁止复帧 |
| `enableHiddenRcReuse` | `PS2X_GL_HIDDEN_RC` | `false` | 段 d：隐藏窗口 HGLRC 同线程复用 + 互斥守卫 |
| `strictOwnerThread` | `PS2X_GL_STRICT_OWNER_THREAD` | `false` | 段 d：跨线程访问自建 HGLRC 时立即粘性降级 |
| `forceGl33Context` | `PS2X_GL_FORCE_GL33` | `false` | 段 d：强制上下文探测上限为 GL 3.3 Core |
| `enableGpuAbe` | `PS2X_GL_GPU_ABE` | `false` | 段 e：启用扩展 13 组 ABE 映射与严格 `fix>0x80` 回退 |
| `enableDualSourceBlend` | `PS2X_GL_DUAL_SRC_BLEND` | `false` | 段 e：启用双源 `o_blendAlpha`（需探针通过且 `PS2X_GL_GPU_ABE=1`） |
| `forceCpuAbe` | `PS2X_GL_ABE_FORCE_CPU` | `false` | 段 e：kill-switch，强制全部 `abe=1` 回退 CPU |

=== FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h ===
```h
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

    // 既有开关：双 PBO 显示矩形读回（默认 ON；PS2X_GL_PBO_READBACK=0 退回同步读回）
    bool enablePboReadback = true;
    // 段 c：非阻塞 PBO 双槽流水（默认 OFF；PS2X_GL_PBO_NONBLOCKING=1 开启）
    bool pboNonBlocking = false;
    // 段 c：回放比对模式（默认 OFF；PS2X_GL_REPLAY_COMPARE=1 强制所有 Present 同步收割）
    bool replayCompareMode = false;

    // 既有开关：持久化环形缓冲（默认 OFF；PS2X_GL_PERSISTENT_RING=1 开启）
    bool enablePersistentRing = false;

    // 段 a：FBO 深度附件与 host Z 同步总开关（默认 OFF；PS2X_GL_FBO_DEPTH=1 开启）
    bool enableDepthTest = false;

    // 段 b：纹理脏行带 / TBO 脏块增量上传开关（默认 OFF；PS2X_GL_TEX_INCREMENTAL=1 开启）
    bool enableIncrementalTexUpload = false;

    // 段 d：隐藏窗口 HGLRC 复用与互斥防抖开关（默认 OFF；PS2X_GL_HIDDEN_RC=1 开启）
    bool enableHiddenRcReuse = false;
    // 段 d：严格单线程归属检测（默认 OFF；PS2X_GL_STRICT_OWNER_THREAD=1 跨线程即粘性降级）
    bool strictOwnerThread = false;
    // 段 d：强制上下文上限为 GL 3.3 Core（默认 OFF；PS2X_GL_FORCE_GL33=1 跳过 4.6..4.2）
    bool forceGl33Context = false;

    // 段 e：扩展 GPU ABE 混合（13 组映射 + fix>0x80 严格回退，默认 OFF；PS2X_GL_GPU_ABE=1 开启）
    bool enableGpuAbe = false;
    // 段 e：双源混合保留未放大 FBO Alpha（默认 OFF；PS2X_GL_DUAL_SRC_BLEND=1 开启）
    bool enableDualSourceBlend = false;
    // 段 e：A/B 排障 kill-switch，强制全部 abe=1 回退 CPU（默认 OFF；PS2X_GL_ABE_FORCE_CPU=1 开启）
    bool forceCpuAbe = false;

    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;
    GSGlFailTest failTest = GSGlFailTest::None;
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp ===
```cpp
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

// 优先读取主环境变量，未设置时再读取兼容别名，保证新旧 env 均可控且默认值为 defaultVal
bool GetEnvBoolWithAlias(const char *primaryName, const char *aliasName, bool defaultVal)
{
    std::string s;
    if (GetEnvStr(primaryName, s))
    {
        return GetEnvBool(primaryName, defaultVal);
    }
    if (aliasName != nullptr)
    {
        return GetEnvBool(aliasName, defaultVal);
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
    cfg.pboNonBlocking = GetEnvBoolWithAlias("PS2X_GL_PBO_NONBLOCKING", "PS2X_GL_PBO_NONBLOCK", false);
    cfg.replayCompareMode = GetEnvBool("PS2X_GL_REPLAY_COMPARE", false);
    cfg.enablePersistentRing = GetEnvBool("PS2X_GL_PERSISTENT_RING", false);

    // 五段新增能力默认全部关闭（false），保持旧路径零改动
    cfg.enableDepthTest = GetEnvBoolWithAlias("PS2X_GL_FBO_DEPTH", "PS2X_GL_ENABLE_DEPTH", false);
    cfg.enableIncrementalTexUpload = GetEnvBool("PS2X_GL_TEX_INCREMENTAL", false);
    cfg.enableHiddenRcReuse = GetEnvBool("PS2X_GL_HIDDEN_RC", false);
    cfg.strictOwnerThread = GetEnvBool("PS2X_GL_STRICT_OWNER_THREAD", false);
    cfg.forceGl33Context = GetEnvBool("PS2X_GL_FORCE_GL33", false);
    cfg.enableGpuAbe = GetEnvBool("PS2X_GL_GPU_ABE", false);
    cfg.enableDualSourceBlend = GetEnvBool("PS2X_GL_DUAL_SRC_BLEND", false);
    cfg.forceCpuAbe = GetEnvBool("PS2X_GL_ABE_FORCE_CPU", false);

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
```

## 段 a) FBO 深度附件 / host Z 跟踪（`PS2X_GL_FBO_DEPTH=0`）

### 结论与失败点定位
- **失败点**：
  1. `GSGlDepthSlot` 缺少独立于颜色的 `zDirtyPages` 与脏矩形，深度槽 LRU 淘汰、RT 扩容/淘汰、`PullGpuPagesToHost` / `PullAllGpuDirtyToHost` 均未将深度纹理回写 `hostVram_`。
  2. `GSGlStateTracker` 只有单向 `SetDepthDisabled`，从无深度批次切回有深度批次时不会重新 `glEnable(GL_DEPTH_TEST)` / `glDepthFunc` / `glDepthMask`。
  3. 附件解绑顺序未在状态切换、回读、Present、设备丢失四条路径闭环，可能把残留深度附件带入无深度渲染或 PBO 读回。
- **裁决口径**：
  - **深度/颜色脏页分离**：`GSGlDepthSlot` 维护 `zDirtyPages` + `dirtyMin/Max`，`GSGlVram` 维护与颜色 `gpuNewer_` 独立的 `gpuDepthNewer_`；`HasGpuDirtyOverlap` 同时检查 `gpuNewer_ || gpuDepthNewer_`。
  - **四条路径附件解绑顺序**：
    1. **状态切换（有深度 → 无深度）**：`SetDepthState(gl, false, kAlways, false)` → `FramebufferTexture2D(kFramebuffer, kGlDepthAttachment, kTexture2D, 0, 0)` → `rt.activeDepthSlot = 0xFFFFFFFFu`。
    2. **深度回读（`ResolveDepthSlotToHost`）**：`BindFramebuffer(kReadFramebuffer, rt.fbo)` → 临时挂接目标槽 `slot.depthTex` → PBO/同步 `ReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)` + `GSMem::WriteZ*` → 恢复 `rt.activeDepthSlot` 原深度纹理（或 0） → `BindFramebuffer(kReadFramebuffer, 0)`。
    3. **Present 路径**：`SubmitAsyncPresentReadback` 仅绑定 `kReadFramebuffer` + `ReadBuffer(GL_COLOR_ATTACHMENT0)`，不改写 `kDrawFramebuffer` 深度槽；若触发 `PullGpuPagesToHost(dispPages)` 则按路径 2 回读并恢复。
    4. **设备丢失（`OnDeviceLostLocked` / `DestroyRenderTarget`）**：若 `device_->IsDeviceLost()`，严禁再调用 `glFramebufferTexture2D`/`glDeleteTextures`，仅清零主机侧句柄与 `gpuDepthNewer_`；正常 `Shutdown` 时先解绑 `kFramebuffer = 0` 与 `kDepthAttachment = 0`，再删深度纹理与 FBO。
  - **维持拒绝口径（当前仍回退 CPU 的深度组合）**：

| 深度状态组合 | 判定结果 | 原因 |
| :--- | :--- | :--- |
| `zbuf.zmask == 0`（仓库极性：0=禁用/拒，1=允许） | **回退 CPU** | 对齐仓库 DX11 eval 极性 `if (!gs.zbuf.zmask \|\| test.ztst != 1u) reject` |
| `test.zte == 1 && test.ztst == 0 (NEVER)` | **回退 CPU** | 整数 Z 归一化未完成，保守拒绝 |
| `test.zte == 1 && test.ztst == 2 (GEQUAL)` | **回退 CPU** | 反深度归一化未完成，禁止提前套用 |
| `test.zte == 1 && test.ztst == 3 (GREATER)` | **回退 CPU** | 反深度归一化未完成，禁止提前套用 |
| `zpsm` 非 `Z32 / Z24 / Z16 / Z16S` | **回退 CPU** | 无对应 `GSMem::WriteZ*` 写回路径 |
| `cfg.enableDepthTest == false`（默认 0） | **旧路径/无深度附件** | 开关关闭时不挂接深度附件、不标脏 `gpuDepthNewer_` |

### 完整函数级补丁

**落点 a-1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 命名空间末尾追加）
```h
inline constexpr GSGlEnum kAlways = 0x0207u;
```

**落点 a-2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h`（`GSGlStateTracker` 替换深度方法与成员）
```h
    void SetDepthState(const GSGlProcs &gl, bool enableTest, GSGlEnum depthFunc, bool writeMask) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    bool depthValid_ = false;
    bool depthTestEnabled_ = false;
    GSGlEnum depthFunc_ = 0x0207u; // GL_ALWAYS
    bool depthWriteMask_ = false;
```

**落点 a-3**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp`（完整替换 `InvalidateAll`、`SetDepthDisabled`，新增 `SetDepthState`）
```cpp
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
    // 双向状态追踪：允许从无深度批次安全切回有深度批次，避免单向禁用后深度永远失效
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

**落点 a-4**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（完整替换 `struct GSGlDepthSlot`，并在 `GSGlVram` public/private 增补深度脏页成员与声明）
```h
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

// 在 GSGlVram public 区新增：
    void MarkRtDepthDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void DetachDepthAttachment(GSGlRenderTarget &rt) noexcept;

// 在 GSGlVram private 区新增：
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

**落点 a-5**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（顶部加 `#include <cmath>`；新增/完整替换以下函数；同时在 `Initialize`/`Shutdown`/`Reset` 调用 `gpuDepthNewer_.Clear()`，在 `AcquireRenderTarget` 扩容重建前与 `EvictOldestRenderTargetIfNeeded` 淘汰前调用 `ResolveAllDirtyDepthSlotsForRt(rt)`）
```cpp
#include <cmath>

void GSGlVram::MarkRtDepthDirtyRect(GSGlRenderTarget &rt,
                                    uint32_t x0,
                                    uint32_t y0,
                                    uint32_t x1,
                                    uint32_t y1) noexcept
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

    // zbp 为页单位，ComputeGsPagesForRect 首参为 block 单位（zbp * 32u）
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

void GSGlVram::DetachDepthAttachment(GSGlRenderTarget &rt) noexcept
{
    if (rt.activeDepthSlot == 0xFFFFFFFFu)
    {
        return;
    }
    // 设备丢失时仅更新主机状态，绝不再发 GL 调用
    if (device_ != nullptr && device_->IsReady() && rt.fbo != 0u)
    {
        const GSGlProcs &gl = device_->Procs();
        gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
    }
    rt.activeDepthSlot = 0xFFFFFFFFu;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 命中已知 (zbp, zpsm) 槽：仅重绑，零分配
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

    // 3) 4 槽已满：LRU 复用前必须先将旧槽 Z 脏页回写 hostVram_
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
            // 回读结束后恢复绘制 FBO 绑定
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

void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (!slot.zDirtyPages.Any() || slot.depthTex == 0u ||
        device_ == nullptr || !device_->IsReady() || hostVram_ == nullptr)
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

    // 步骤 1：绑定 kReadFramebuffer 并挂接目标深度槽
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.PixelStorei(kGlPackAlignment, 4);

    bool readOk = false;
    if (enablePboReadback_ && stagingReadbackPbo_ != 0u)
    {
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

    // 步骤 2：恢复原 activeDepthSlot 附着（若无则解绑为 0），再解绑 kReadFramebuffer
    const GSGlUint restoreTex = (rt.activeDepthSlot < GSGlRenderTarget::kMaxDepthSlots &&
                                 rt.depthSlots[rt.activeDepthSlot].valid)
                                    ? rt.depthSlots[rt.activeDepthSlot].depthTex
                                    : 0u;
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, restoreTex, 0);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // 步骤 3：推进 hostWriteEpoch_ 与逐页写序号，清深度脏页位
    ++hostWriteEpoch_;
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (slot.zDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
    gpuDepthNewer_.Subtract(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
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

**落点 a-6**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（替换 `FlushPendingLocked` 中深度状态段与 `DrawArrays` 后标脏段；`ClearFramebuffer` 末尾追加 Z 标脏）
```cpp
    // FlushPendingLocked 中替换原 if (!cfg_.enableDepthTest || k.zte == 0u) 段：
    const bool depthActive = (cfg_.enableDepthTest && k.zte != 0u);
    if (depthActive)
    {
        // 遵循仓库保守口径：仅 zmask==1 且 ztst==1(ALWAYS) 放行，启用真实深度附件写入
        clut_->stateTracker.SetDepthState(gl, true, gs_gl_const::kAlways, k.zmask != 0u);
    }
    else
    {
        clut_->stateTracker.SetDepthDisabled(gl);
        vram_->DetachDepthAttachment(*rt);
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

    // ClearFramebuffer 末尾紧接 vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1); 之后追加：
    if (zbufPtr != nullptr)
    {
        vram_->MarkRtDepthDirtyRect(*rt, x0, y0, x1, y1);
    }
```

### 段 a 验收、回退与风险
- **最小验收用例**：
  1. `PS2X_GL_FBO_DEPTH=1` 下连续提交 5 个不同 `zbp` 的 `ALWAYS + zmask=1` 图元触发第 5 槽 LRU 淘汰，调用 `ReadVram(GS_PSM_Z24, zbp0 * 32u, fbw, x, y)`，校验读回 Z 与顶点 Z 误差 $\le 1$ LSB。
  2. 提交 `GEQUAL` / `GREATER` / `NEVER` 图元，校验 `diag_.rejectCounts[UnsupportedDepthConfig]` 递增，且回退前已将重叠 `zbp` 脏页拉回 `hostVram_`。
  3. **GL 4.6 vs GL 4.3（HD 4400 驱动 20.19.15.4531）观察点**：两级驱动均无 `GL_INVALID_OPERATION`（`glReadPixels(GL_DEPTH_COMPONENT, GL_FLOAT)` 走 PBO 正常映射），且 `DetachDepthAttachment` 后 FBO 状态保持 `GL_FRAMEBUFFER_COMPLETE`。
- **回退判据**：`PS2X_GL_FBO_DEPTH=0`（默认）完全不创建/绑定深度纹理；开启后任意 `zmask==0`、`ztst != 1`、非 Z32/Z24/Z16/Z16S、或 PBO 映射失败触发同步直读/设备丢失粘性回退 `GSCpuBackend`。
- **风险**：`GL_DEPTH_COMPONENT32F` 仅有 24-bit 尾数，对 `Z32` 低 8 位存在舍入；HD 4400 上深度 PBO 回读延迟尚未实测，若慢于直读可通过 `PS2X_GL_PBO_READBACK=0` 隔离。

## 段 b) 纹理增量上传（`PS2X_GL_TEX_INCREMENTAL=0`）

### 结论与失败点定位
- **失败点**：
  1. 现有 `ResolveAndBindTexture` 用 `entry.uploadedEpoch < hostWriteEpoch_ && hostNewer_.Intersects(texPages)` 判定更新，且 `hostNewer_` 从不清位；任意无关页写入都会把全部缓存纹理打回全量 `glTexImage2D`。
  2. `PushHostDirtyPagesToTbo` 若逐页调 `glBufferSubData`，在 HD 4400 UMA 下会造成大量小驱动调用开销。
  3. `OnTextureFlush()` 若粗暴递增 `hostWriteEpoch_` 并标脏全部页，会把未修改纹理也强制重传。
- **裁决口径**：
  - 维护 `pageWriteEpoch_[512]` 与独立 `texFlushEpoch_`：**绝不清 `hostNewer_`**，保证现有非索引镜像路径与 RT 同步逻辑零破坏。
  - 首次创建纹理全量 `glTexImage2D`；后续仅对 `pageWriteEpoch_[p] > entry.uploadedEpoch` 的页计算合并 Y 行带 `[by0, by1)` 并调 `glTexSubImage2D`（脏行占比 $\ge 75\%$ 或 `enableIncrementalTexUpload == false` 时退回单次全图上传）。
  - TBO 路径（`PushHostDirtyPagesToTbo`）将连续脏页合并为连续块一次 `glBufferSubData`。
  - R2T 屏障：同 RT 自采样保留 `glTextureBarrier` / `selfSampleCopyTex` 隔离；跨 RT 采样在 GL 4.2+ 显式发 `glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT)`。

### 完整函数级补丁

**落点 b-1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（`gs_gl_const` 命名空间末尾追加）
```h
inline constexpr GSGlBitfield kFramebufferBarrierBit = 0x00000400u;
```

**落点 b-2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h`（替换 `DirectTexEntry` / `PaletteTexEntry`，并在 `GSGlVram` private 增补成员与声明）
```h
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

**落点 b-3**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（在 `Initialize` 赋值 `enableIncrementalTexUpload_ = config.enableIncrementalTexUpload; pageWriteEpoch_.fill(1u); texFlushEpoch_ = 1u;`；在 `ResolveRenderTargetToHost` 的 `rt.rtDirtyPages.Clear()` 之前推进对应 `pageWriteEpoch_[p] = hostWriteEpoch_`；完整替换/新增以下函数）
```cpp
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
    // 精确推进受影响页的写序号，不破坏 hostNewer_ 的共享语义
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
    // TEXFLUSH 绝不当 no-op：推进独立 texFlushEpoch_ 触发 R2T 屏障复核，
    // 但不伪造全 512 页 host 写，避免无关纹理全量重传
    ++texFlushEpoch_;
}

void GSGlVram::PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || vramBuf_ == 0u || hostVram_ == nullptr)
    {
        return;
    }
    GSGlPageSet toUpload = hostNewer_;
    toUpload.IntersectWith(neededPages);
    if (!toUpload.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.BindBuffer(gs_gl_const::kTextureBuffer, vramBuf_);

    if (!enableIncrementalTexUpload_)
    {
        // 旧路径默认行为：整块 4 MiB 上传，零改动
        gl.BufferSubData(gs_gl_const::kTextureBuffer, 0, static_cast<GSGlSizeiptr>(kGsVramSizeBytes), hostVram_);
        stats_.hostToGpuBytes += kGsVramSizeBytes;
        gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
        return;
    }

    // 增量路径：合并连续脏页段，以最少次数 glBufferSubData 上传（每页 8 KiB）
    uint32_t p = 0u;
    while (p < kGsTotalPages)
    {
        if (!toUpload.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t startPage = p;
        while (p < kGsTotalPages && toUpload.Test(p))
        {
            ++p;
        }
        const uint32_t byteOffset = startPage * kGsPageSizeBytes;
        const uint32_t byteSize = (p - startPage) * kGsPageSizeBytes;
        gl.BufferSubData(gs_gl_const::kTextureBuffer,
                         static_cast<GSGlIntptr>(byteOffset),
                         static_cast<GSGlSizeiptr>(byteSize),
                         hostVram_ + byteOffset);
        stats_.hostToGpuBytes += byteSize;
    }

    gl.BindBuffer(gs_gl_const::kTextureBuffer, 0u);
}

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
                outBands.back().second = y1;
            }
            else
            {
                outBands.emplace_back(y0, y1);
            }
        }
    }

    // 开关关闭或脏行占比 >= 75% 时合并为单次全图上传，避免碎提交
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
```

**落点 b-4**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（在 `ResolveAndBindTexture` 中：1) 非自采样 R2T 分支追加 `gl.MemoryBarrier(kTextureFetchBarrierBit | kFramebufferBarrierBit)`；2) 调色板与直接色缓存命中分支接入 `CollectDirtyRowBands`）
```cpp
    // 在 exactRtMatch 分支内（非自采样）：
    if (overlappingRt != currentlyBoundDrawRt && gl.MemoryBarrier != nullptr)
    {
        // R2T 屏障：确保前序 FBO 颜色写入对后续采样可见
        gl.MemoryBarrier(gs_gl_const::kTextureFetchBarrierBit | gs_gl_const::kFramebufferBarrierBit);
    }

    // 调色板纹理（R8 索引）上传段：首次全量 glTexImage2D，后续按脏行带 glTexSubImage2D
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

    // 直接色纹理（RGBA8）上传段：首次全量 glTexImage2D，后续按脏行带 glTexSubImage2D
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
```

### 段 b 验收、回退与风险
- **最小验收用例**：
  1. `PS2X_GL_TEX_INCREMENTAL=1`：首次采样任意 `CT32` 纹理后，仅通过 `WriteVram` 改写顶部 1 页高度区域，再次采样，验证 `stats_.hostToGpuBytes` 增量仅为该脏行带字节数而非整张纹理。
  2. 向无关 VRAM 页写入并调用 `TextureFlush()`，再次采样原纹理，验证 `directTexUploads` 不递增。
  3. **GL 4.6 vs GL 4.3 观察点**：GL 4.6 自采样走 `glTextureBarrier`、跨 RT 走 `glMemoryBarrier`；GL 4.3（HD 4400）无 `GL_ARB_texture_barrier` 时自采样走 `selfSampleCopyTex`、跨 RT 走 `glMemoryBarrier`，两级驱动采样结果与 CPU 后端一致。
- **回退判据**：`PS2X_GL_TEX_INCREMENTAL=0`（默认）或脏行占比 $\ge 75\%$ 时自动合并为单次全图上传；跨格式 R2T 自动走 `ResolveRenderTargetToHost` 更新 `pageWriteEpoch_`。
- **风险**：若纹理区域存在多行小范围离散修改（如 4 段以上孤立行带），多次 `glTexSubImage2D` 在 UMA 驱动下可能反不如单次合并上传；当前已设 75% 阈值兜底，后续可按实测微调行带合并数上限。

## 段 c) 非阻塞 PBO 双槽流水（`PS2X_GL_PBO_NONBLOCKING=0`）

### 结论与失败点定位
- **失败点**：
  1. `GSGlProcs` 缺少 `glGetSynciv` 与 `glWaitSync`，非阻塞探测依赖 `glClientWaitSync(0, 0)`。
  2. `GSGlHwBackend::Present()` 在 `pboNonBlocking=true` 且首帧/旧槽未就绪时，跳过 `PullGpuPagesToHost(dispPages)` 直接委托 `cpu_->Present(request)`，导致读到未同步的空白 `hostVram_`（**首帧黑屏**）。
  3. 覆写仍在途 PBO 槽时未 orphan 缓冲，存在与 GPU 异步 DMA 的竞态。
- **配置关系与同步口径**：

| `enablePboReadback` | `pboNonBlocking` | `replayCompareMode` | 行为 |
| :---: | :---: | :---: | :--- |
| `false` | 任意 | 任意 | 走路径 B：`PullGpuPagesToHost(dispPages)` + `cpu_->Present` |
| `true` | `false`（默认） | 任意 | 阻塞模式：提交本帧 PBO → `glWaitSync` + `glClientWaitSync` 强同步收割 |
| `true` | `true` | `true` | 回放比对强制覆盖为阻塞模式，保证 0 帧延迟逐帧比对 |
| `true` | `true` | `false` | 非阻塞双槽：`glGetSynciv(GL_SYNC_STATUS)` 零阻塞探测；未就绪时复用同尺寸有效帧，无有效帧（首帧/换分辨率）回退拉回 CPU，绝不读空/黑屏 |

  > 注：OpenGL 规范中 `glWaitSync` 是 **GPU 服务端等待**，CPU 侧 `glMapBufferRange` 前仍必须配合 `glClientWaitSync(GL_SYNC_FLUSH_COMMANDS_BIT, timeout)` 保证主机内存可见性；补丁在阻塞/回放比对路径同时发出 `glWaitSync`（若已加载）与 `glClientWaitSync`。

### 完整函数级补丁

**落点 c-1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h` 与 `gs_gl_device.cpp`（加载 `glGetSynciv` / `glWaitSync`）
```h
// gs_gl_device.h gs_gl_const 内追加：
inline constexpr GSGlEnum kSyncStatus = 0x9114u;
inline constexpr GSGlEnum kUnsignaled = 0x9118u;
inline constexpr GSGlEnum kSignaled = 0x9119u;
inline constexpr GSGlUint64 kTimeoutIgnored = 0xFFFFFFFFFFFFFFFFull;

// gs_gl_device.h struct GSGlProcs 内 DeleteSync 之后追加：
    void(GS_GL_APIENTRY *GetSynciv)(GSGlSync sync, GSGlEnum pname, GSGlSizei bufSize,
                                    GSGlSizei *length, GSGlInt *values) = nullptr;
    void(GS_GL_APIENTRY *WaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
```
```cpp
// gs_gl_device.cpp LoadGlProcs 中 glDeleteSync 之后追加：
    requiredOk &= AssignProc(*this, "glGetSynciv", procs_.GetSynciv);
    AssignProc(*this, "glWaitSync", procs_.WaitSync);
```

**落点 c-2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp`（完整替换 `SubmitAsyncPresentReadback` 与 `TryHarvestPresentReadback`）
```cpp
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
    // 覆写仍在途槽或容量不足时 orphan 缓冲区，避免与 GPU 异步写入冲突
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
    // 立即推流命令队列，确保驱动推进 fence 信号
    gl.Flush();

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

    auto cleanupAllFencesOnLoss = [&]() noexcept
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
        // 空槽或未在途绝不 Map，杜绝读空 PBO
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
            // 阻塞/回放比对路径：先 GPU 端 glWaitSync 保序，再 CPU 端 glClientWaitSync 保证主机读可见
            if (gl.WaitSync != nullptr)
            {
                gl.WaitSync(slot.fence, 0u, gs_gl_const::kTimeoutIgnored);
            }
            const GSGlEnum waitRes =
                gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                if (waitRes == gs_gl_const::kWaitFailed)
                {
                    cleanupAllFencesOnLoss();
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
            cleanupAllFencesOnLoss();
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

    // 非阻塞双槽：优先收割上一帧旧槽，未就绪再探测本帧槽
    if (harvestSlot(presentPbos_[presentWriteSlot_], false))
    {
        return true;
    }
    return harvestSlot(presentPbos_[presentWriteSlot_ ^ 1u], false);
}
```

**落点 c-3**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`（在 `GSGlClutCache` 增加 `PresentationFrame lastValidPresentFrame{};` 并在 `Reset()` 清零；完整替换 `Present()` 路径 C 至函数末尾）
```cpp
    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GLsync 读回显示矩形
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

    // 非阻塞未就绪：已有同尺寸/同源有效帧则复用；首帧或分辨率切换则同步拉回显示页走 CPU，绝不出黑帧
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

### 段 c 验收、回退与风险
- **最小验收用例**：
  1. `PS2X_GL_PBO_NONBLOCKING=1` 连续提交 10 帧不同颜色 Clear + Present：第 0 帧非黑屏（走 CPU 拉回），第 1–9 帧 `pboSyncWaitCount == 0` 且画面递增。
  2. `PS2X_GL_PBO_NONBLOCKING=1 PS2X_GL_REPLAY_COMPARE=1`：每帧像素与 `GSCpuBackend` 0 帧延迟完全一致。
  3. **GL 4.6 vs GL 4.3 观察点**：两级驱动均成功解析 `glGetSynciv` 与 `glWaitSync`；`PS2X_GL_FAIL_TEST=runtime_loss` 后无 `GLsync` 泄漏。
- **回退判据**：`PS2X_GL_PBO_NONBLOCKING=0`（默认）或 `PS2X_GL_REPLAY_COMPARE=1` 强制同步；`PS2X_GL_PBO_READBACK=0` 退回同步读回；`MapBufferRange == nullptr` 或 `GL_WAIT_FAILED` 清理全部 fence 并粘性降级 CPU。
- **风险**：非阻塞流水天然引入 1 帧显示延迟；HD 4400 驱动 `20.19.15.4531` 若在 `glFlush` 后未能及时推进 `GL_SYNC_STATUS`，会命中有效帧复用而多停 1 帧。

## 段 d) 隐藏窗口 HGLRC + 互斥（`PS2X_GL_HIDDEN_RC=0`）

### 结论与失败点定位
- **失败点**：
  1. `GSGlDevice` 缺少设备级互斥锁 `contextMtx_`：EE / GS / Vif1Worker 与 raylib 主线程若并发进入 `GSGlScopedMakeCurrent`，会对同一 `HGLRC` 并发 `wglMakeCurrent` 导致失败并误触设备丢失。
  2. 每帧每次 `FlushPendingLocked` / `ClearFramebuffer` / `Present` 均进出 `wglMakeCurrent` 与 `RestoreCurrentInternal`，在 Windows WGL 驱动上产生高频上下文切换抖动。
  3. `CleanupPlatformHandles()` 未校验 `DestroyWindow` 线程归属，跨线程析构会静默泄漏 `HWND`。
- **多线程锁顺序与防死锁（R2-46）**：
  - 严格单向锁序：**`GSGlHwBackend::mtx_`（外层） → `GSGlDevice::contextMtx_`（内层）**；`GSGlDevice` 绝不回调 `GSGlHwBackend`，杜绝 AB-BA 死锁。
  - `GSGlHwBackend::~GSGlHwBackend()` 仅清理本地 GL 子系统，**严禁在持有 `mtx_` 或 `contextMtx_` 时 `join()` EE / Vif1Worker 等外部线程**；上层线程停机顺序必须为：先停 Vif1Worker/EE 并完成 `join()`，再销毁 `GSGlHwBackend`。
  - **`PS2X_GL_HIDDEN_RC` 行为分层**：
    - `= 0`（默认）：每次 `GSGlScopedMakeCurrent` 析构均恢复 `prevDc/prevRc`（与旧路径一致），仅补齐 `contextMtx_` 防并发崩溃与句柄去重释放。
    - `= 1`：当非外部复用上下文且调用线程原本无 WGL 上下文（即独立 GS/Vif1Worker 线程，非 raylib 主线程）时，作用域结束**保留当前离屏 `HGLRC` 绑定**以消除每帧 `wglMakeCurrent` 抖动；若调用线程原本持有其他上下文（如 raylib 主线程 `prevRc != nullptr`），退出作用域仍立即恢复 `prevDc/prevRc`；跨线程切入前通过 `ReleaseCurrentIfBoundOnOtherThread` 与 `contextMtx_` 安全交接。

### 完整函数级补丁

**落点 d-1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h`（顶部加 `#include <mutex>`，完整替换 `GSGlScopedMakeCurrent`，在 `GSGlDevice` 增补成员与 `ReleaseCurrentOnThisThread`）
```h
#include <mutex>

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
    bool shouldRestore_ = false;
    bool bound_ = false;
};

// 在 GSGlDevice public 区新增（供线程退出或显式交还上下文前调用）：
    void ReleaseCurrentOnThisThread() noexcept;

// 在 GSGlDevice private 区新增（紧接 ownerThreadId_ 之后）：
    mutable std::recursive_mutex contextMtx_;
    std::thread::id boundThreadId_{};
    uint32_t windowCreatorOsTid_ = 0u;
    bool enableHiddenRcReuse_ = false;
    bool strictOwnerThread_ = false;
    bool forceGl33Context_ = false;
```

**落点 d-2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp`（完整替换 `GSGlScopedMakeCurrent`、`MakeCurrentInternal`、`RestoreCurrentInternal`、`CleanupPlatformHandles`，并在 `Initialize` 解析 3 个开关、在 `CreateOffscreenCoreContext` 接入 `forceGl33Context_` 与 `windowCreatorOsTid_`）
```cpp
GSGlScopedMakeCurrent::GSGlScopedMakeCurrent(GSGlDevice &device) noexcept
    : device_(&device),
      lock_(device.contextMtx_)
{
    bound_ = device_->MakeCurrentInternal(prevDc_, prevRc_, changed_);
    // 旧路径(enableHiddenRcReuse_==false)或调用线程原有其他上下文(如 raylib 主线程)时，退出必恢复；
    // 开启 PS2X_GL_HIDDEN_RC=1 且调用线程原本无上下文(后台 GS/Vif1 线程)时，保留绑定以消除抖动
    shouldRestore_ = changed_ && (!device_->enableHiddenRcReuse_ || prevRc_ != nullptr);
}

GSGlScopedMakeCurrent::~GSGlScopedMakeCurrent() noexcept
{
    if (device_ != nullptr && shouldRestore_)
    {
        device_->RestoreCurrentInternal(prevDc_, prevRc_, true);
    }
    // lock_ 在 RestoreCurrentInternal 之后释放，确保上下文恢复完成后才解锁
}

void GSGlDevice::ReleaseCurrentOnThisThread() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_ && hglrc_ != nullptr && wglGetCurrentContext() == static_cast<HGLRC>(hglrc_))
    {
        wglMakeCurrent(nullptr, nullptr);
        boundThreadId_ = std::thread::id{};
    }
#endif
}

// 在 GSGlDevice::Initialize 中 debugEnabled_ 之后追加：
    enableHiddenRcReuse_ = config.enableHiddenRcReuse || ReadEnvBool("PS2X_GL_HIDDEN_RC", false);
    strictOwnerThread_ = config.strictOwnerThread || ReadEnvBool("PS2X_GL_STRICT_OWNER_THREAD", false);
    forceGl33Context_ = config.forceGl33Context || ReadEnvBool("PS2X_GL_FORCE_GL33", false);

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

    const std::thread::id thisTid = std::this_thread::get_id();
    // 复用外部上下文或显式严格单线程模式：禁止跨线程窃取
    if ((!ownsContext_ || strictOwnerThread_) && thisTid != ownerThreadId_)
    {
        MarkDeviceLost(ownsContext_ ? "owned GL context accessed from non-owner thread (strict mode)"
                                    : "adopted external GL context accessed from non-owner thread");
        return false;
    }

    HDC curDc = wglGetCurrentDC();
    HGLRC curRc = wglGetCurrentContext();
    if (curDc == static_cast<HDC>(hdc_) && curRc == static_cast<HGLRC>(hglrc_))
    {
        boundThreadId_ = thisTid;
        return true;
    }

    // 开启隐藏 RC 复用时，若另一线程仍持久持有该 HGLRC，WGL 跨线程强绑会失败 -> 粘性降级防未定义行为
    if (enableHiddenRcReuse_ && boundThreadId_ != std::thread::id{} && boundThreadId_ != thisTid)
    {
        MarkDeviceLost("hidden GL context still bound on another thread");
        return false;
    }

    outPrevDc = static_cast<void *>(curDc);
    outPrevRc = static_cast<void *>(curRc);
    if (wglMakeCurrent(static_cast<HDC>(hdc_), static_cast<HGLRC>(hglrc_)) == FALSE)
    {
        MarkDeviceLost("wglMakeCurrent failed");
        return false;
    }
    boundThreadId_ = thisTid;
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
    boundThreadId_ = std::thread::id{};
#endif
}

// 在 GSGlDevice::CreateOffscreenCoreContext 版本尝试循环中追加 forceGl33Context_ 判断：
    for (const VersionAttempt &attempt : kAttempts)
    {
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
    // 句柄赋值段追加：
    windowCreatorOsTid_ = static_cast<uint32_t>(GetCurrentThreadId());

void GSGlDevice::CleanupPlatformHandles() noexcept
{
    std::lock_guard<std::recursive_mutex> lock(contextMtx_);
#ifdef _WIN32
    if (ownsContext_)
    {
        // DC / RC 释放去重：先置空并按 RC -> DC -> HWND 逆序单次释放
        HGLRC rc = static_cast<HGLRC>(hglrc_);
        HDC dc = static_cast<HDC>(hdc_);
        HWND wnd = static_cast<HWND>(hwnd_);
        hglrc_ = nullptr;
        hdc_ = nullptr;
        hwnd_ = nullptr;
        ownsContext_ = false;
        boundThreadId_ = std::thread::id{};

        if (rc != nullptr)
        {
            if (wglGetCurrentContext() == rc)
            {
                wglMakeCurrent(nullptr, nullptr);
            }
            wglDeleteContext(rc);
        }
        if (dc != nullptr && wnd != nullptr)
        {
            ReleaseDC(wnd, dc);
        }
        if (wnd != nullptr)
        {
            if (windowCreatorOsTid_ == static_cast<uint32_t>(GetCurrentThreadId()))
            {
                DestroyWindow(wnd);
            }
            else
            {
                // 跨线程 DestroyWindow 会静默失败，改发 WM_CLOSE 避免句柄泄漏
                PostMessageW(wnd, WM_CLOSE, 0, 0);
            }
        }
        windowCreatorOsTid_ = 0u;
    }
    else
    {
        hglrc_ = nullptr;
        hdc_ = nullptr;
        hwnd_ = nullptr;
        windowCreatorOsTid_ = 0u;
        boundThreadId_ = std::thread::id{};
    }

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
    boundThreadId_ = std::thread::id{};
    ownsContext_ = false;
    opengl32Module_ = nullptr;
#endif
}
```

### 段 d 验收、回退与风险
- **最小验收用例**：
  1. raylib 5.5 主线程已绑定主 `HGLRC` 时，连续 100 次 `Initialize()`/`Shutdown()`，每次断言 `wglGetCurrentContext()` 与 raylib 主上下文一致，任务管理器 GDI/USER 句柄计数无增长。
  2. `PS2X_GL_HIDDEN_RC=1` 下在单一 GS 后台线程连续提交 500 批 `FlushPendingLocked`，统计实际 `wglMakeCurrent` 调用次数应为 1 次（非 1000 次）。
  3. **GL 4.6 vs GL 4.3 观察点**：`PS2X_GL_FORCE_GL33=1` 时两级驱动均降级输出 `Caps: GL 3.3`；开启 `PS2X_GL_STRICT_OWNER_THREAD=1` 跨线程调用立即粘性降级 `GSCpuBackend` 且不崩溃。
- **回退判据**：`PS2X_GL_HIDDEN_RC=0`（默认）每次退出作用域恢复上下文；任意 `wglMakeCurrent` 返回 `FALSE` 或检测到跨线程占锁冲突立即 `MarkDeviceLost` 并粘性回退 `GSCpuBackend`。
- **风险**：开启 `PS2X_GL_HIDDEN_RC=1` 后，若同一 `GSGlHwBackend` 在无显式 `ReleaseCurrentOnThisThread()` 的情况下先由 Vif1Worker 线程再由 EE 线程交替访问，会触发跨线程占锁检测并降级 CPU；多工作线程共享时应保持 `PS2X_GL_HIDDEN_RC=0` 或在线程切换点调用 `ReleaseCurrentOnThisThread()`。

## 段 e) GPU ABE 混合（`PS2X_GL_GPU_ABE=0`）

### 结论与失败点定位
- **失败点**：
  1. `fix > 0x80` 被 `clamp(fix / 128.0f, 1.0f)` 静默截断，丢失 PS2 $>1.0$ 增益语义。
  2. 单源混合把 `o_color.a` 放大 2x 供 `GL_SRC_ALPHA` 使用，同时以 `srcAlpha=ONE, dstAlpha=ZERO` 写入 FBO，污染 CT32 帧缓冲 Alpha（`0x80` 变 `0xFF`）。
  3. 仅映射 5 种 `(A,B,C,D)`，漏掉 8 种可精确硬件化的常用组合。
- **GL 4.3 / HD 4400 双源混合可用性说明**：
  - `GL_ARB_blend_func_extended` 自 OpenGL 3.3 Core 起为标准特性，Intel HD Graphics 4400（GL 4.3，驱动 `20.19.15.4531`）硬件支持双源混合；但需同时探测 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS >= 1` 与着色器编译成功，且默认关闭（`PS2X_GL_DUAL_SRC_BLEND=0`），不支持时自动降级回单源。

### 完整 `(A, B, C, D) -> GL` 支持表与回退表
PS2 混合公式：$C_{\text{out}} = \lfloor (A - B) \times C / 128 \rfloor + D$（$A,B,D \in \{0:C_s, 1:C_d, 2:0\}$；$C \in \{0:A_s, 1:A_d, 2:\text{FIX}\}$）

| 类别 | `(A, B, C, D)` | 数学语义 | GL `eqRgb` | `srcRgb`（单源 / 双源） | `dstRgb`（单源 / 双源） | `srcA / dstA` | 附加条件 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **硬件支持 (1)** | `(0, 1, 0, 1)` | $(C_s-C_d)A_s+C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `1-SRC_ALPHA` / `1-SRC1_ALPHA` | `ONE / ZERO` | 常规半透 |
| **硬件支持 (2)** | `(0, 2, 0, 1)` | $C_s A_s + C_d$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 叠加光效 |
| **硬件支持 (3)** | `(2, 0, 0, 1)` | $C_d - C_s A_s$ | `REVERSE_SUBTRACT` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE` | `ONE / ZERO` | 阴影减法 |
| **硬件支持 (4)** | `(1, 0, 0, 0)` | $C_s(1-A_s)+C_d A_s$ | `FUNC_ADD` | `1-SRC_ALPHA` / `1-SRC1_ALPHA` | `SRC_ALPHA` / `SRC1_ALPHA` | `ONE / ZERO` | 反向插值 |
| **硬件支持 (5)** | `(0, 2, 0, 2)` | $C_s A_s$ | `FUNC_ADD` | `SRC_ALPHA` / `SRC1_ALPHA` | `ZERO` | `ONE / ZERO` | 预乘输出 |
| **硬件支持 (6)** | `(0, 1, 2, 1)` | $(C_s-C_d)\text{FIX}+C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE_MINUS_CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **硬件支持 (7)** | `(0, 2, 2, 1)` | $C_s\text{FIX}+C_d$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **硬件支持 (8)** | `(2, 0, 2, 1)` | $C_d - C_s\text{FIX}$ | `REVERSE_SUBTRACT` | `CONSTANT_ALPHA` | `ONE` | `ONE / ZERO` | `fix <= 0x80` |
| **硬件支持 (9)** | `(1, 0, 2, 0)` | $C_s(1-\text{FIX})+C_d\text{FIX}$ | `FUNC_ADD` | `ONE_MINUS_CONSTANT_ALPHA` | `CONSTANT_ALPHA` | `ONE / ZERO` | `fix <= 0x80` |
| **硬件支持 (10)** | `(0, 2, 2, 2)` | $C_s\text{FIX}$ | `FUNC_ADD` | `CONSTANT_ALPHA` | `ZERO` | `ONE / ZERO` | `fix <= 0x80` |
| **硬件支持 (11-13)** | `A == B`（含 `2,2`） | $D$（$C_s / C_d / 0$） | `FUNC_ADD` | `D==0 ? ONE : ZERO` | `D==1 ? ONE : ZERO` | `ONE / ZERO` | 任意 `C` |
| **必须回退 CPU** | 任意 `C == 1` (`Ad`) | 依赖目标 Alpha 2x | — | — | — | — | GL `DST_ALPHA` 缺 2x |
| **必须回退 CPU** | `C == 2 && fix > 0x80` | $> 1.0$ 增益系数 | — | — | — | — | `glBlendColor` 截断到 1.0 |
| **必须回退 CPU** | `(0,1,*,0)` / `(1,2,*,1)` / `(0,2,*,0)` 等 | 含 $2C_s$ 或 $2C_d$ 双倍项 | — | — | — | — | 单次混合无法表达 |
| **必须回退 CPU** | `PABE == 1` 或 `FBA != 0` | 逐像素条件 ABE / Alpha 置顶 | — | — | — | — | `EvaluateGlBatch` 拒绝 |

### 完整函数级补丁

**落点 e-1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h` 与 `gs_gl_device.cpp`（增补双源常量与能力探针）
```h
// gs_gl_device.h gs_gl_const 内追加：
inline constexpr GSGlEnum kSrc1Alpha = 0x8589u;
inline constexpr GSGlEnum kOneMinusSrc1Alpha = 0x88FBu;
inline constexpr GSGlEnum kMaxDualSourceDrawBuffers = 0x88FCu;

// gs_gl_device.h struct GSGlCaps 内追加：
    bool hasDualSourceBlend = false;
```
```cpp
// gs_gl_device.cpp ProbeCapabilities 中在 caps_.hasSync 之后追加：
    GSGlInt maxDualSrc = 0;
    procs_.GetIntegerv(gs_gl_const::kMaxDualSourceDrawBuffers, &maxDualSrc);
    // GL 3.3+ 核心或 GL_ARB_blend_func_extended 且至少支持 1 个双源绘制缓冲
    caps_.hasDualSourceBlend = (caps_.majorVersion > 3u || (caps_.majorVersion == 3u && caps_.minorVersion >= 3u)) &&
                               (maxDualSrc >= 1);
```

**落点 e-2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` 与 `gs_gl_state.cpp`（替换 `GSGlAlphaKind` 与 `MapGsAlphaBlend`，并在 `EvaluateGlBatch` 接入 `PS2X_GL_GPU_ABE` 与 `PS2X_GL_ABE_FORCE_CPU`）
```h
// gs_gl_state.h 完整替换 enum class GSGlAlphaKind 与 MapGsAlphaBlend 声明：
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

GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe = false,
                                 bool useDualSource = false) noexcept;
```
```cpp
// gs_gl_state.cpp 完整替换 MapGsAlphaBlend：
GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // 开关 PS2X_GL_GPU_ABE=0（默认）：严格保持旧路径 5 组单源映射，旧路径零改动
    if (!enableExpandedGpuAbe)
    {
        const float fixLegacy = std::min(1.0f, static_cast<float>(alpha.fix) * (1.0f / 128.0f));
        if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha; m.dstRgb = kGlOneMinusSrcAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::FixAlphaBlend;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOneMinusConstantAlpha;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixLegacy;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveFixAlpha;
            m.eqRgb = kGlFuncAdd; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            m.constAlpha = fixLegacy;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract; m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlSrcAlpha; m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne; m.dstAlpha = kGlZero;
            return m;
        }
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 开关 PS2X_GL_GPU_ABE=1：启用完整 13 组映射 + fix>0x80 严格回退 + 可选双源混合
    // 1) A == B 退化为纯 D（与 C 无关）
    if (alpha.a == alpha.b)
    {
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        if (alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::CopySrc;
            m.srcRgb = kGlOne; m.dstRgb = kGlZero;
            return m;
        }
        if (alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::KeepDst;
            m.srcRgb = kGlZero; m.dstRgb = kGlOne;
            return m;
        }
        if (alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::ZeroOut;
            m.srcRgb = kGlZero; m.dstRgb = kGlZero;
            return m;
        }
    }

    // 2) C == 1 (Ad) 与 C == 2 && fix > 0x80 必须回退 CPU，不再静默截断
    if (alpha.c == 1u || (alpha.c == 2u && alpha.fix > 0x80u))
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    const GSGlEnum srcA = useDualSource ? gs_gl_const::kSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? gs_gl_const::kOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;
    const float fixNorm = static_cast<float>(alpha.fix) * (1.0f / 128.0f);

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
        if (alpha.a == 0u && alpha.b == 2u && alpha
WebChannel 会话已建立并关闭 (SID=5RDjBS...A_kQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_4f7c233525e5dde1 requestId=r_dc53a8b7ffd8bae8 responseId=rc_90549827be2f1b9e
生成遥测: 出 23.4K tok · 解码 85.0 t/s (峰值 517) · 端到端 70.7 t/s · 首字 38.4s · 总 330.0s

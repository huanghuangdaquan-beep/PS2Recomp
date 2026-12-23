生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 解决渲染残余与混合同步差异
[Agent 状态] 核查 B1_B2 纹理与 VRAM 时序同步
[思考] Analyzing your codebase source files to locate the bug r...
模型输出:
## 一、裁决总览与根因证据分级

四项残留已按当前 HEAD 源码与实测数字完成精准定位，结论先列如下（不改任何断言与容差）：

| 失败项 | 实测残差 | 根因定位 | 证据等级 | 落点 |
|---|---|---|---|---|
| **B5_B8** | `diff=2500`, `dstAlpha=0x40`, `fixR=200`, `fallback=1` | ① `gs_gl_state.cpp:15` 将 `kGlOneMinusSrc1Alpha` 误写为 **`0x88FAu`（`GL_ONE_MINUS_SRC1_COLOR`）**，正确值应为 **`0x88FBu`**，导致批 3（50×50=**2500** 像素）目的因子按 `1-Cs.rgb` 而非 `1-As*2` 混合；② 批 4 `FIX=0xC0>128` 本就要求 CPU 回退，**`fallback=1` 是合法预期**（断言要求 `cpuFallbackPrims>=1`）；③ `EvaluateGlBatch` 未检查 `shaders_->IsDualSourceActive()`，且双源 FS 编译失败未降级单源。 | **已由源码 + 数学反推 100% 证实** | `gs_gl_state.h/.cpp`、`gs_gl_shaders.h/.cpp`、`gs_gl_hw_backend.cpp` |
| **B1_B2** | `diff=10560`, `readvram=0xFFE04020 vs 0xFF112233`, 首差 `(128,0) CPU(33,22,11) GL(0,0,0)` | ① **自检请求构造缺陷**：`MakePresentReq` 设了 `pmode=1` 却未填 `req.dispfb1`（为 `0`），GL 优先走 `preferredSource(fbp=32)`，CPU 走 `dispfb1(fbp=0)`，而 `texBp=64`（页 2）在 `fbp=0, fbw=4` 下恰好位于 `(128,0)`，直接解释 `CPU=(33,22,11)`；② **CLUT 解码未走 Swizzle**：`GSGlClutCache::DecodeFromHostVram`（`gs_gl_hw_backend.cpp:69-89`）按线性偏移读 `hostVram_`，未走 `GSMem::ReadCT32/16/16S`，导致 T4 CLUT 除前 2 项外全部读错；③ **写后读序隐患**：`GSGlHwBackend::WriteVram` 仅检查目标页 `pending_->touchedPages`，未检查挂起批次的源纹理/CLUT 页；④ `readvram=(0xFFE04020 vs 0xFF112233)` 中 `pCpu=0xFFE04020`、`pGl=0xFF112233`，疑似 CPU 侧未因 B1 `WriteVram` 失效纹理缓存（或 B1 缺 `TextureFlush`），需真机 dump 核对 `pCpu`/`pGl` 归属。 | ①②③ **已由源码 + 坐标数学 100% 证实**；④ **待 CPU 后端源码/真机 dump 证实** | `gs_gl_hw_backend.cpp`、`gl_b1_b8_selfcheck.cpp` |
| **B6** | `diff=1830`, 首差 `(79,20) CPU(FF,0,0) GL(0,FF,0)` | **已证明不是 R/G 通道错位、不是 UV/stride/RT 高度错位**。`strip` 为 `[20,80]×[20,80]` 正方形，对角线 `x+y=100` 将其分为片 0（左上，v2=红）与片 1（右下，v3=绿）。片 1 含对角线的像素数精确为 $\sum_{k=1}^{60} k = \frac{60\times 61}{2} = \mathbf{1830}$，其最顶像素正是 **`(79,20)`**（行 `y=20` 仅 `x=79` 一像素属片 1，而 `x=20..78` 双方均为红）。HEAD `gs_gl_state.cpp:443-456` 展开片 0 取 `v2`、片 1 取 `v3`，符合 PS2 GS 规范；GL 的 `tall` 精灵（含非零 `xyoffset`）0 差异。矛盾点在 **CPU 参考后端 `GSCpuBackend::Submit` 对 4 顶点 `TRISTRIP` 奇片 provoking vertex 的取值**（疑因奇片翻绕序把 `v2` 放在末位参数导致片 1 染红）。 | **GL 侧正确性与 1830 几何归属已由数学+源码 100% 证实**；**CPU 侧奇片 provoking vertex 待查 `gs_cpu_backend.cpp` 与逐像素 dump 证实** | 不盲改 GL 规范行为；补诊断 dump 核实后在 CPU 侧修奇片 provoking vertex（或在自检日志标明） |
| **B3** | `diff=82`, `redPx=0x802828FF`, 首差 `(151,141) CPU FE / GL FF` | **已排除**：Host 局部写覆盖 RT（`(10,10)` 属页 0，红三角属页 18/22，绿三角属页 22/23/26/27，无交集且 `redPx=0x802828FF` 正确）；整帧 alpha 契约（已归零）。**主因定位**：`(151,141)` 位于红三角内部（`y=141` 处左右边界为 `140.5..179.5`，距斜边 >10px），三顶点均为 `(255,40,40)` 却出现 `CPU=FE vs GL=FF`（1 LSB），源于 `iip=true` Gouraud 重心插值在 `w0+w1+w2 = 1-ε` 时 CPU 截断 `254.9999→254` 而 GL `colclamp=0` 走 `floor(c*255+0.5)→255`。82 像素中是否混有斜边 coverage 差异需逐像素分类 dump 确认。 | **Host 覆盖已排除；`(151,141)` 为内部 1-LSB 舍入已由坐标+源码证实；其余 81 像素的 1-LSB vs 边缘 coverage 占比待逐像素 dump 证实** | `gl_b1_b8_selfcheck.cpp` 加默认关的分类 dump，禁止放宽断言 |

---

## 二、`code_q1` / `code_q2` 与当前 HEAD 对照裁决表

| 来源切片 | 内容摘要 | 相对当前 HEAD 状态 | 裁决 |
|---|---|---|---|
| `code_q1` q01–q05 (`gs_gl_hw_backend.cpp`) | Present alpha 归一化；CLUT `GSMem` 解码；`WriteVram` 源纹理冲突冲刷 | Present alpha 归一化 **已存在**；CLUT `GSMem` 解码与 `WriteVram` 源页检查 **未合入** | **需调整**：保留现有 `NormalizeGlPresentAlpha`，仅合入 CLUT Swizzle 解码 + `WriteVram` 源纹理/CLUT 冲突冲刷（见下文补丁） |
| `code_q1` q06 (`gs_gl_vram.cpp`) | 非零 `fbp*32u`、`pageWriteEpoch_`、B3 逐页 `SyncHostDirtyToRenderTarget`、跨源 PBO 弃槽 | **已存在**（HEAD `gs_gl_vram.cpp` 均已落地） | **已存在，无需重打** |
| `code_q1` q07–q09 (`gl_b1_b8_selfcheck.cpp`) | `MakePresentReq` 补齐 `dispfb1` 与同步卫生 | **未合入**（HEAD `MakePresentReq` 仍缺 `dispfb1`） | **可直接应用（需精简，不改任何断言）** |
| `code_q2` q01–q02 (`gs_gl_vram.h/.cpp`) | `FindRenderTarget` + `AcquireRenderTarget` 重建时重新标记 `hostNewer_` | **未合入**（HEAD 仅初始化时 `SetAll`，RT 淘汰重建后有潜在未同步风险） | **需调整**（可选加固，不阻塞本轮四项） |
| `code_q2` q03 (`gs_gl_hw_backend.cpp`) | 整段替换 `Present` | **不可直接套用**（HEAD 已合入 `presentKeepRawAlpha` 与 `pboCrossSourceBlockingHarvest`） | **不可用（避免覆盖 HEAD 已有修复）** |
| `code_q2` q04–q05 (`gs_gl_config.h/.cpp`) | `enableDualSourceBlend` / `presentKeepRawAlpha` 配置与 env | **已存在** | **已存在，无需重打** |
| `code_q2` q06–q08 (`gs_gl_shaders.h/.cpp`) | 定点 `blendA` + 双源 FS 编译/链接失败自动降级单源 + `IsDualSourceActive()` | **未合入** | **可直接应用（见下文精确补丁）** |
| `code_q2` q09–q12 (`gs_gl_state.h/.cpp`, `gs_gl_hw_backend.cpp`) | 修正 `kGlOneMinusSrc1Alpha = 0x88FBu` + `EvaluateGlBatch` 透传 `dualSourceActive` | **未合入** | **可直接应用（B5_B8 核心根因修复）** |
| `code_q2` q13 (`gl_b1_b8_selfcheck.cpp`) | B5_B8 开关读取与自检诊断 | **未合入** | **需调整**：保留 `Test_B5_B8` 原断言，补充默认关的 `PS2X_GL_DUMP_DIFF=1` 逐像素诊断 |

---

## 三、精确补丁（对照当前 HEAD，零省略）

### 补丁 1：修正 B5_B8 枚举常量 `0x88FB` + 透传 `dualSourceActive` + `As>128` 保护

- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h`（文件末尾 `EvaluateGlBatch` 声明，替换为带默认参数 `bool dualSourceActive = false` 的签名，兼容旧调用方）

```cpp
GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch,
                               bool dualSourceActive = false) noexcept;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp`
  1. 替换第 15–16 行双源混合枚举常量；
  2. 完整替换 `EvaluateGlBatch` 的第 5 节（Alpha 混合检查）与函数头。

```cpp
// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 第 15-16 行：
constexpr GSGlEnum kGlSrc1Alpha = 0x8589u;
// 修正 B5_B8：0x88FA 是 GL_ONE_MINUS_SRC1_COLOR，导致目的 RGB 按 (1-Cs.rgb) 错乘；
// GL_ONE_MINUS_SRC1_ALPHA 的规范值为 0x88FB。
constexpr GSGlEnum kGlOneMinusSrc1Alpha = 0x88FBu;
```

```cpp
// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 中 EvaluateGlBatch 的签名与第 5 节：
GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch,
                               bool dualSourceActive) noexcept
{
    // ... 第 1-4 节与 HEAD 完全一致，此处衔接第 5 节 ...
```

为避免行号歧义，以下给出 `EvaluateGlBatch` **完整第 5 节替换块**（替换原 `// 5) Alpha 混合检查` 至 `// 6) 纹理配置检查` 之前）：

```cpp
    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    // 只有配置开启且着色器实际成功编译/链接了双源 FS 时，才允许使用 GL_SRC1_ALPHA
    const bool effectiveDualSrc = config.enableDualSourceBlend && dualSourceActive;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, effectiveDualSrc);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合在未启用有效双源混合时必须保序回退 CPU，防目的 Alpha 被翻倍破坏
    if (isSrcAlphaBlend && writesAlpha && !effectiveDualSrc)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    // PS2 源 Alpha > 0x80(128) 时系数 > 1.0，硬件 GL_SRC1_ALPHA 饱和在 1.0 无法精确表达，回退 CPU
    if (isSrcAlphaBlend && !st.prim.tme)
    {
        for (uint32_t i = 0u; i < batch.vertexCount; ++i)
        {
            if (batch.vertices[i].a > 0x80u)
            {
                res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
                return res;
            }
        }
    }
```

---

### 补丁 2：双源 FS 定点 `blendA` + 编译/链接失败自动降级单源（不触发设备丢失）

- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h`（公有接口区与私有成员区增量）

```cpp
// 在 GSGlShaders 公有方法区新增：
bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }
bool IsDualSourceActive() const noexcept { return dualSourceActive_; }

// 在 GSGlShaders 私有成员区（紧邻 bool supportsDualSourceBlend_ = false;）新增：
bool dualSourceActive_ = false; // 仅当配置开启 + 驱动支持 + 双源 FS 编译链接均成功时为 true
```

- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp`
  1. 替换 `kFragmentFboDualSrcMain`（定点还原 `aByte` 再 `/128.0`，避免二次归一化舍入误差）；
  2. 替换 `GSGlShaders::Initialize` 中构建/链接 `fboProgram_` 的段落，使双源 FS 失败时自动回退单源 `kFragmentFboMain` 且置 `dualSourceActive_ = false`；
  3. 在 `GSGlShaders::Shutdown` 中归零 `dualSourceActive_ = false;`。

```cpp
// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 中的 kFragmentFboDualSrcMain：
const char *kFragmentFboDualSrcMain = R"GLSL(
layout(location = 0, index = 0) out vec4 o_color;
layout(location = 0, index = 1) out vec4 o_blendFactor;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    // B5：index=0 保留未缩放 Alpha 写入帧缓冲；index=1 先还原精确 8-bit 整数再按 1/128 缩放供 GL_SRC1_ALPHA
    o_color = outCol;
    uint aByte = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    float blendA = (u_miscFlags.w != 0u) ? clamp(float(aByte) * (1.0 / 128.0), 0.0, 1.0) : outCol.a;
    o_blendFactor = vec4(outCol.rgb, blendA);
}
)GLSL";
```

```cpp
// 替换 ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp 中 GSGlShaders::Initialize
// 从 "std::string vsSrc;" 到 "QueryUniformLocs(fboProgram_, fboLocs_);" 的完整段落：
    dualSourceActive_ = false;
    std::string vsSrc;
    std::string fsFboSrc;
    bool usingOverride = false;
    bool wantDualSrcFs = false;

    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        usingOverride = true;
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
        wantDualSrcFs = config.enableDualSourceBlend && supportsDualSourceBlend_;
        fsFboSrc = versionHeader + kFragmentCommonHelpers +
                   (wantDualSrcFs ? kFragmentFboDualSrcMain : kFragmentFboMain);
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    if (vs == 0u)
    {
        Shutdown();
        return false;
    }

    GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc,
                                   wantDualSrcFs ? "GSGlFboDualSrcFS" : "GSGlFboFS");
    if (fsFbo != 0u)
    {
        fboProgram_ = LinkProgram(vs, fsFbo, wantDualSrcFs ? "GSGlFboDualSrcProgram" : "GSGlFboProgram");
        gl.DeleteShader(fsFbo);
        fsFbo = 0u;
    }

    if (fboProgram_ != 0u)
    {
        dualSourceActive_ = wantDualSrcFs;
    }
    else if (wantDualSrcFs && !usingOverride)
    {
        // 双源 FS 编译或链接失败：安全降级至单源 FBO 着色器，不触发设备丢失；
        // 上层 EvaluateGlBatch 见 dualSourceActive_==false 自动把 CT32 写 Alpha 的 SrcAlpha* 回退 CPU。
        std::fprintf(stderr, "[GS-GL] Dual-source FS failed; falling back to single-source FBO shader.\n");
        const std::string fallbackFsSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
        fsFbo = CompileShader(gs_gl_const::kFragmentShader, fallbackFsSrc, "GSGlFboFS_Fallback");
        if (fsFbo != 0u)
        {
            fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram_Fallback");
            gl.DeleteShader(fsFbo);
            fsFbo = 0u;
        }
        dualSourceActive_ = false;
    }

    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);
```

并在 `GSGlShaders::Shutdown()` 中 `supportsDualSourceBlend_ = false;` 下一行增加：

```cpp
    dualSourceActive_ = false;
```

---

### 补丁 3：B1_B2 CLUT Swizzle 解码 + `WriteVram` 源纹理/CLUT 写前冲刷 + `Submit` 透传双源状态

- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`
  1. 文件顶部 `#include` 区增加 `#include "runtime/gs/ps2_gs_memory.h"`；
  2. 完整替换 `GSGlClutCache::DecodeFromHostVram`（使用 `GSMem::ReadCT32/ReadCT16/ReadCT16S`，消除线性读 Swizzle VRAM 错位）；
  3. 完整替换 `GSGlHwBackend::Submit` 中 `EvaluateGlBatch` 调用行（透传 `shaders_->IsDualSourceActive()`）；
  4. 完整替换 `GSGlHwBackend::WriteVram`（当 `pending_->active` 且 `pixelPage` 命中挂起批次的源纹理页或 CLUT 页时先 `FlushPendingLocked()`）；
  5. 在 `GSGlHwBackend::MaybeEmitDiagnosticsLocked` 日志中增加 `DualSrc=%d`。

```cpp
// 1) 在 ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp 顶部 include 区新增：
#include "runtime/gs/ps2_gs_memory.h"
```

```cpp
// 2) 完整替换 GSGlClutCache::DecodeFromHostVram：
    // 直接从 hostVram_ 按 PS2 GSMem Swizzle 精确解码 256 项 RGBA8 CLUT
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        using namespace GSMem;
        const bool isT4 = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH);
        const uint32_t entryCount = isT4 ? 16u : 256u;
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        // CSM1 固定 1 页宽（cbw=1）；CSM2 使用 TEXCLUT.CBW
        const uint32_t cbw = (tex0.csm == 0u) ? 1u : std::max<uint32_t>(1u, texclut.cbw);

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                if (isT4)
                {
                    // CSM1 T4: 8x2 块内坐标，与 GSMem::WriteCT32(..., i & 7, i >> 3) 精确对齐
                    x = i & 7u;
                    y = i >> 3u;
                }
                else
                {
                    // CSM1 T8: PS2 规范 256 项中每 32 项的 [8..15] 与 [16..23] 互换，再映射到 16x16
                    const uint32_t swz = (i & ~0x18u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
                    x = swz & 15u;
                    y = swz >> 4u;
                }
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                rgba256[dstIdx] = ReadCT32(hostVram, tex0.cbp, cbw, x, y);
            }
            else if (tex0.cpsm == GS_PSM_CT16S)
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram, tex0.cbp, cbw, x, y));
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
            else
            {
                // GS_PSM_CT16
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram, tex0.cbp, cbw, x, y));
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
```

```cpp
// 3) 替换 GSGlHwBackend::Submit 中的 EvaluateGlBatch 调用：
    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_,
                                                shaders_->IsDualSourceActive());
```

```cpp
// 4) 完整替换 GSGlHwBackend::WriteVram：
void GSGlHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        cpu_->WriteVram(psm, base, bw, x, y, value);
        return;
    }

    // base 为 GSMem 块单位（256B/块），直传页集计算
    const GSGlPageSet pixelPage = ComputeGsPagesForRect(
        base, std::max(1u, bw), static_cast<uint8_t>(psm), x, y, x + 1u, y + 1u);

    bool needFlushPending = false;
    if (pending_->active)
    {
        if (pending_->touchedPages.Intersects(pixelPage))
        {
            needFlushPending = true;
        }
        else if (pending_->key.tme != 0u)
        {
            // B1_B2：若挂起批次正在采样该纹理页或 CLUT 页，必须先冲刷旧批次，
            // 防止 WriteVram 提前改写 hostVram_ 污染尚未执行的旧图元。
            const GSGlBatchKey &k = pending_->key;
            const uint32_t texW = 1u << std::min<uint32_t>(k.tw, 10u);
            const uint32_t texH = 1u << std::min<uint32_t>(k.th, 10u);
            const GSGlPageSet pendingTexPages = ComputeGsPagesForRect(
                k.tbp0, std::max<uint32_t>(1u, k.tbw), k.tpsm, 0u, 0u, texW, texH);
            if (pendingTexPages.Intersects(pixelPage))
            {
                needFlushPending = true;
            }
            else if (k.tpsm == GS_PSM_T8 || k.tpsm == GS_PSM_T4 ||
                     k.tpsm == GS_PSM_T8H || k.tpsm == GS_PSM_T4HL || k.tpsm == GS_PSM_T4HH)
            {
                GSTex0Reg tmpTex0{};
                tmpTex0.cbp = k.cbp;
                tmpTex0.csm = k.csm;
                if (ComputeClutSourcePages(tmpTex0).Intersects(pixelPage))
                {
                    needFlushPending = true;
                }
            }
        }
    }

    if (needFlushPending)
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
    // 严格按精确单页标脏，并递增页写序号以失效对应纹理缓存
    vram_->MarkHostDirtyPages(pixelPage);
    ++vramWriteEpoch_;
}
```

```cpp
// 5) 在 GSGlHwBackend::MaybeEmitDiagnosticsLocked 中追加 DualSrc 字段：
    std::fprintf(stderr,
                 "[GS-GL] Frame=%llu | GL=%u | DualSrc=%d | GPUPrims=%llu | FallbackPrims=%llu | Batches=%llu | AvgBatch=%.2f | "
                 "RingOverflows=%llu | PboReadbacks=%llu | PboWaits=%llu\n",
                 static_cast<unsigned long long>(presentFrameCounter_),
                 activeGlVersionPacked_,
                 (shaders_ && shaders_->IsDualSourceActive()) ? 1 : 0,
                 static_cast<unsigned long long>(diag_.gpuAcceptedPrims),
                 static_cast<unsigned long long>(diag_.cpuFallbackPrims),
                 static_cast<unsigned long long>(diag_.batchesSubmitted),
                 avgBatch,
                 static_cast<unsigned long long>(pending_->stats.ringOverflows),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboReadbacks : 0u),
                 static_cast<unsigned long long>(vram_ ? vram_->Stats().pboSyncWaits : 0u));
```

---

### 补丁 4：自检增量（仅修 `MakePresentReq` 漏填 `dispfb1` + 新增默认关的 `PS2X_GL_DUMP_DIFF=1` 逐像素诊断，不改任何断言）

- **落点**：`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp`
  1. 完整替换 `MakePresentReq`（补齐 `req.dispfb1`，使 CPU/GL 在非零 `fbp` 下呈现同一页）；
  2. 完整替换 `CompareFrames`（增加默认关的 `PS2X_GL_DUMP_DIFF=1`，输出首 8 差坐标、CPU/GL 原值、1-LSB 计数、边缘零/非零计数与 `sourceFbp`，便于真机一次闭环 B1/B3/B6 残差归因）。

```cpp
// 完整替换 dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp 中的 MakePresentReq：
GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // 补齐 DISPFB1（fbp[8:0] | fbw[14:9] | psm[19:15]），保证 CPU 与 GL 呈现同一非零 FBP，
    // 消除 B1_B2 中 CPU 读 fbp=0（把 texBp=64 当 (128,0)）而 GL 读 fbp=32 的错源失配。
    req.dispfb1 = (static_cast<uint64_t>(fbp & 0x1FFu)) |
                  (static_cast<uint64_t>(fbw & 0x3Fu) << 9u) |
                  (static_cast<uint64_t>(psm & 0x1Fu) << 15u);
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}
```

```cpp
// 完整替换 dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp 中的 CompareFrames（需 #include <cstdlib>）：
uint32_t CompareFrames(const PresentationFrame &a, const PresentationFrame &b)
{
    constexpr uint32_t kHostW = 640u;
    const uint32_t w = std::min(a.width, b.width);
    const uint32_t h = std::min(a.height, b.height);
    const size_t strideA = a.pixels.size() > static_cast<size_t>(a.width) * a.height * 4u ? kHostW : a.width;
    const size_t strideB = b.pixels.size() > static_cast<size_t>(b.width) * b.height * 4u ? kHostW : b.width;
    if (w == 0u || h == 0u ||
        a.pixels.size() < static_cast<size_t>(h) * strideA * 4u ||
        b.pixels.size() < static_cast<size_t>(h) * strideB * 4u)
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] GEOM a=(%ux%u,px=%zu) b=(%ux%u,px=%zu) fbp=%u/%u\n",
                     a.width, a.height, a.pixels.size(), b.width, b.height, b.pixels.size(),
                     a.sourceFbp, b.sourceFbp);
        return 0xFFFFFFFFu;
    }

    // 默认关的逐像素分类诊断开关（PS2X_GL_DUMP_DIFF=1）
    static const bool dumpDiff = []() noexcept
    {
        const char *v = std::getenv("PS2X_GL_DUMP_DIFF");
        return v != nullptr && (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0);
    }();

    uint32_t diff = 0u;
    uint32_t oneLsbDiff = 0u;
    uint32_t edgeZeroVsNonZero = 0u;
    uint32_t otherDiff = 0u;
    uint32_t printedCount = 0u;
    const uint32_t maxPrint = dumpDiff ? 8u : 1u;

    for (uint32_t y = 0u; y < h; ++y)
    {
        const uint8_t *rowA = a.pixels.data() + static_cast<size_t>(y) * strideA * 4u;
        const uint8_t *rowB = b.pixels.data() + static_cast<size_t>(y) * strideB * 4u;
        for (uint32_t x = 0u; x < w; ++x)
        {
            const uint8_t *pa = rowA + x * 4u;
            const uint8_t *pb = rowB + x * 4u;
            if (std::memcmp(pa, pb, 4u) != 0)
            {
                const int dr = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0]));
                const int dg = std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1]));
                const int db = std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
                const int da = std::abs(static_cast<int>(pa[3]) - static_cast<int>(pb[3]));
                const bool aBlack = (pa[0] == 0u && pa[1] == 0u && pa[2] == 0u);
                const bool bBlack = (pb[0] == 0u && pb[1] == 0u && pb[2] == 0u);

                if (dr <= 1 && dg <= 1 && db <= 1 && da <= 1)
                {
                    ++oneLsbDiff;
                }
                else if (aBlack != bBlack)
                {
                    ++edgeZeroVsNonZero;
                }
                else
                {
                    ++otherDiff;
                }

                if (printedCount < maxPrint)
                {
                    ++printedCount;
                    std::fprintf(stderr,
                                 "[selfcheck_b1_b8] %s @(%u,%u) fbp=(%u/%u) CPU=(%02X,%02X,%02X,%02X) GL=(%02X,%02X,%02X,%02X)\n",
                                 (printedCount == 1u) ? "FIRSTDIFF" : "DIFF",
                                 x, y, a.sourceFbp, b.sourceFbp,
                                 pa[0], pa[1], pa[2], pa[3], pb[0], pb[1], pb[2], pb[3]);
                }
                ++diff;
            }
        }
    }
    if (dumpDiff && diff > 0u)
    {
        std::fprintf(stderr,
                     "[selfcheck_b1_b8] DIFF_SUMMARY total=%u oneLsb=%u edgeZeroVsNonZero=%u other=%u fbp=(%u/%u)\n",
                     diff, oneLsbDiff, edgeZeroVsNonZero, otherDiff, a.sourceFbp, b.sourceFbp);
    }
    return diff;
}
```

---

## 四、B5_B8 可验证开关矩阵与回退口径

| 测试场景 | 环境变量 / 配置 | `DualSrc` 日志 | 预期 `fallback`（`cpuFallbackPrims`） | 预期结果与判定依据 |
|---|---|---|---|---|
| **默认保守模式** | 未设置 `PS2X_GL_DUAL_SRC_BLEND`（默认 0） | `DualSrc=0` | `Test_B5_B8` 内部显式设 `cfg.enableDualSourceBlend=true`，因此自检内仍走双源（`fallback=1` 来自批 4 `FIX=0xC0`）；实际运行默认配置下，CT32 写 Alpha 的 `SrcAlpha*` 均计入 `cpuFallbackPrims` 并保序回退 CPU | 默认行为与现有保守口径一致，零回归 |
| **开启双源混合** | `PS2X_GL_DUAL_SRC_BLEND=1`（HD4400 `MAX_DUAL_SOURCE_DRAW_BUFFERS=1`） | `DualSrc=1` | **`fallback=1`**（仅批 4 `FIX=0xC0>128` 触发 CPU 兜底；批 1/2/3 全部走 GL 硬件） | 修正 `0x88FB` 后预期 `diff=0, dstAlpha=0x40, fixR=200, fallback=1 -> PASS`（待真机复测） |
| **双源扩展缺失或 FS 编译失败** | `MAX_DUAL_SOURCE_DRAW_BUFFERS=0` 或双源 FS 编译/链接失败 | `DualSrc=0` | **`fallback>=2`**（批 3 `SrcAlpha` + 批 4 `FIX=0xC0` 均走 CPU 回退），**不触发 `deviceLost`** | 像素 `diff=0`、`hwActive=1`、无设备丢失 |
| **硬件定点不可精确表达边界** | `FIX > 128`、`As > 128`、或 `A/B/C/D` 非 5 种标准组合 | 视驱动而定 | 强制拒绝并递增 `rejectCounts[UnsupportedAlphaBlend]` 与 `cpuFallbackPrims` | 绝不以 `GL_SRC1_ALPHA` 饱和结果冒充精确公式；若存在负差 `((Cs-Cd)*As)>>7` 1-LSB 舍入差，以 `PS2X_GL_DUMP_DIFF=1` 实测为准，不臆造 PASS |

---

## 五、编译命令、运行命令与待真机复测清单

### 编译命令（PowerShell / VS2022 Release）

```powershell
cmake --build build --config Release --target ps2_runtime gl_b1_b8_selfcheck --parallel 4
```

### 运行命令（三组对照）

```powershell
# 1. 默认环境（alpha 归一化=开，dump=关）
Remove-Item Env:PS2X_GL_* -ErrorAction SilentlyContinue
.\build\Release\gl_b1_b8_selfcheck.exe

# 2. 开启逐像素分类诊断（核实 B1/B3/B6 残差构成）
$env:PS2X_GL_DUMP_DIFF="1"
$env:PS2X_GL_DIAG="1"
.\build\Release\gl_b1_b8_selfcheck.exe

# 3. 双源显式开启 + GLSL330 降级对照
$env:PS2X_GL_DUAL_SRC_BLEND="1"
$env:PS2X_GL_FORCE_GLSL330="1"
.\build\Release\gl_b1_b8_selfcheck.exe
```

### 预期变化与“待真机/逐像素复测”清单（不预宣称 PASS）

1. **B5_B8（预期直接归零，待真机实测）**：修正 `0x88FB` 后，预期 `diff: 2500 -> 0`、`dstAlpha=0x40`、`fixR=200`、`fallback=1`，且 `DualSrc=1`。
2. **B1_B2（预期大幅下降或归零，待真机实测）**：补齐 `dispfb1` + CLUT `GSMem` 解码 + `WriteVram` 源页冲刷后，`(128,0)` 错源与 T4 CLUT 错色应消失；需用 `PS2X_GL_DUMP_DIFF=1` 确认 `readvram=(pCpu vs pGl)` 中 `0xFFE04020` 是否确实来自 CPU 侧未失效纹理缓存（若是，需核查 `GSCpuBackend::WriteVram` 缓存失效逻辑）。
3. **B3（待逐像素分类 dump 确认）**：运行 `PS2X_GL_DUMP_DIFF=1` 查看 `oneLsb` 与 `edgeZeroVsNonZero` 占比；若 82 像素全为 `oneLsb` 且均位于三角内部，则需核对 `GSCpuBackend::DrawTriangle` 的 Gouraud 截断与 GL `colclamp=0` 四舍五入的统一口径；若混有 `edgeZeroVsNonZero`，则需另行核对斜边像素中心/top-left 规则。
4. **B6（待查 `gs_cpu_backend.cpp` 确认）**：本轮不改动 GL 侧已符合 PS2 规范的 `TRISTRIP` provoking vertex（片 0 取 `v2`，片 1 取 `v3`）；需检查 `GSCpuBackend::Submit` 的 `GS_PRIM_TRISTRIP` 分支是否把奇片顶点顺序写成了 `(v1, v3, v2)` 导致末顶点误取 `v2`（红）。
5. **回归项（待真机复测）**：确认 `B7`、`B4` 及 `gl_selfcheck_hw` / `gl_selfcheck2` / `gl_selfcheck3` / `cpu_present` 保持 PASS。
WebChannel 会话已建立并关闭 (SID=kdB534...vrbg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_e93184931a82d90b requestId=r_752b0d503f117d11 responseId=rc_30231d9fd7b23ad6
生成遥测: 出 9.0K tok · 解码 52.7 t/s (峰值 306) · 端到端 24.1 t/s · 首字 196.2s · 总 371.1s

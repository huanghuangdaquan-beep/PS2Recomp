生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 落实 CT16 格式 CPU 回退路径及配置同步
[Agent 状态] 闭合 gs_dx11_eval.cpp 围栏并实现 C16 格式 CPU 回退逻辑
[思考] 继续补全文件中断的代码逻辑
模型输出:
接续上一条截断点，以下不重复前文结论与第 1–2 节核查，直接按序给出**函数级完整补丁**与验证口径（本轮裁决：**只做默认关 CPU 回退 + 归因，不新造重复开关，不放宽任何自检阈值**）。

### 1. CT16 / CT16S 拒绝门与默认 CPU 回退（对齐既有 `enableSwizzleC16`）

HEAD 已在 `GSDx11Config` 定义 `bool enableSwizzleC16 = false;`（`gs_dx11_config.cpp:154` 读取 `PS2X_DX11_SWIZZLE_C16`，默认 `false`），不新造重复字段；仅在评估层补齐拒收枚举、上下文透传与 `hwEvaluate` 门控。

#### 补丁 1A：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`
- **落点 1**：`enum class GSDx11RejectReason` 末尾（紧跟 `XyOffset` 后插入）。
- **落点 2**：`struct GSDx11EvalContext` 成员列表（紧跟 `enableZ32Depth` 后插入）。

```cpp
// 落点 1：enum class GSDx11RejectReason 末尾
    XyOffset,
    // 默认关（enableSwizzleC16=false）时显式拒收 CT16/CT16S 帧缓冲，回退 CPU 精确 swizzle 路径
    UnsupportedC16Layout,
};

// 落点 2：struct GSDx11EvalContext 成员列表
    bool enableZ32Depth = false;
    // 透传 GSDx11Config::enableSwizzleC16（默认 false，对应 PS2X_DX11_SWIZZLE_C16 / PS2X_GS_SWIZZLE_C16）
    bool enableSwizzleC16 = false;
```

#### 补丁 1B：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`（函数级完整替换）
- **落点 1**：匿名命名空间 `kReasonNames[]`（第 16–23 行，整段替换，与 `GSDx11RejectReason` 枚举一一对应）。
- **落点 2**：`hwEvaluate`（第 160–272 行，完整函数体替换；仅在第 187 行新增 2 行 `UnsupportedC16Layout` 门控，其余 CT32/CT24/Z32/CLUT/ABE/TEX 判定零改动）。

```cpp
// 落点 1：替换 ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp 第 16-23 行
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
    "UNSUPPORTED_C16_LAYOUT",
};

// 落点 2：替换 ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp 第 160-272 行完整函数体
GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4 / P1-1：纹理与 CLUT 采样开关门控
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    // Round11 Q5：enableSwizzleC16=false（默认）时，HLSL 侧 CT16/CT16S 走线性地址占位，
    // 与 CPU 侧 GSMem swizzle 布局不一致；显式以 UnsupportedC16Layout 拒收并回退 CPU 精确路径。
    if ((gs.frame.psm == GS_PSM_CT16 || gs.frame.psm == GS_PSM_CT16S) && !ctx.enableSwizzleC16)
        return Reject(GSDx11RejectReason::UnsupportedC16Layout);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // Q5-②：统一走 GSDx11DepthTarget::EvaluateDepthGate（ZMSK/ZTST/Z32 口径零改动）
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    GSDx11DepthGateInput depthIn{};
    depthIn.mode = ctx.mode;
    depthIn.enableZ32Depth = ctx.enableZ32Depth;
    depthIn.depthTargetReady = ctx.depthTargetReady;
    depthIn.supportsD24S8 = ctx.supportsD24S8;
    depthIn.zpsm = gs.zbuf.psm;
    depthIn.zte = ((gs.test >> 16u) & 1u) != 0u;
    depthIn.ztst = test.ztst;
    depthIn.zmask = gs.zbuf.zmask;
    depthIn.date = test.date;
    depthIn.datm = test.datm;
    const GSDx11EvalResult depthRes = GSDx11DepthTarget::EvaluateDepthGate(depthIn);
    if (!depthRes.accepted) return depthRes;

    if (test.date) return Reject(GSDx11RejectReason::Date);
    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false;
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }
        else if (ctx.enableTexMirrorLayout)
        {
            if (!ctx.nonIndexedTexReady)
                return Reject(GSDx11RejectReason::CapabilityMissing);
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }

    if (!computePrimBbox(batch).valid) return Reject(GSDx11RejectReason::DegenerateOrCulled);
    if (needDualSource && !ctx.supportsDualSourceBlend) return Reject(GSDx11RejectReason::CapabilityMissing);
    return {true, GSDx11RejectReason::Ok};
}
```

### 2. `gs_dx11_config.cpp`、Backend 与 VRAM 配套补丁

- **`gs_dx11_vram.cpp` 无需修改**：`SetSwizzleFlags(enableSwizzleC16, enableSwizzleZ32)` 已在 HEAD 存在；默认关时 CT16/CT16S 不再进入 GPU，由 `GSDx11Backend` 直接走 `cpu_` 精确路径，VRAM 读写与脏页追踪零污染。
- **`gs_dx11_config.cpp`**（第 154 行替换，默认仍 `false`，优先 `PS2X_DX11_SWIZZLE_C16`，兼容 `PS2X_GS_SWIZZLE_C16` 别名）：

```cpp
    // 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp 第 154 行
    // 默认 0(false)；与既有 enableSwizzleC16 对齐，兼容测试脚本中的 PS2X_GS_SWIZZLE_C16 别名
    cfg.enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16",
                                        ParseBoolEnv("PS2X_GS_SWIZZLE_C16", false));
```

- **`gs_dx11_backend.h` 与 `gs_dx11_backend.cpp`**（上下文透传 + 拒收原因可观测计数）：

```cpp
// 落点 1：ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h（public 诊断只读接口，与 FallbackCount 并列）
    uint64_t RejectCount(GSDx11RejectReason reason) const noexcept
    {
        const size_t idx = static_cast<size_t>(reason);
        return idx < rejectCounts_.size() ? rejectCounts_[idx] : 0ull;
    }

// 落点 2：ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h（private 成员，确保容量覆盖 UnsupportedC16Layout）
    static constexpr size_t kRejectReasonCount =
        static_cast<size_t>(GSDx11RejectReason::UnsupportedC16Layout) + 1u;
    std::array<uint64_t, kRejectReasonCount> rejectCounts_{};

// 落点 3：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 在 Submit() 构造 GSDx11EvalContext evalCtx 处（紧跟 evalCtx.enableZ32Depth = cfg_.enableZ32Depth; 之后）：
    evalCtx.enableZ32Depth = cfg_.enableZ32Depth;
    // 默认 false 时由 hwEvaluate 返回 UnsupportedC16Layout，触发既有 CPU 回退分支
    evalCtx.enableSwizzleC16 = cfg_.enableSwizzleC16;

// 在 Submit() 判定 !evalRes.accepted 的回退分支中（紧跟 ++fallbackCount_; 之后）：
    const size_t rIdx = static_cast<size_t>(evalRes.reason);
    if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
```

### 3. `dx11_compare_selfcheck.cpp` 最小增量与预期日志

- **原则**：不修改 `G_Solid_CT16` / `H_Solid_CT16S` 的期望值、几何或 `passed = (res.diff == 0u) && (!checkZ || res.zDiff == 0u)` 断言；仅新增：
  1. `c16Fallback` 观测计数（来自 `dxBackend.RejectCount(GSDx11RejectReason::UnsupportedC16Layout)`），在日志中打印 `c16Fallback=<N>`，让默认关下的 CPU 回退原因直接可观测；
  2. `diff > 0` 时输出前 8 个差异像素诊断 dump（坐标、帧尺寸、CPU/DX 原始值及 RGBA5551 解码）。

- **落点**：`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`（在 `CompareResult` 加 2 个只读诊断字段，并替换 `CompareCase` 打印段）：

```cpp
// 落点 1：dx11_compare_selfcheck.cpp，在 struct ZPix 之后新增诊断结构，并在 struct CompareResult 末尾追加成员
struct DiffPix
{
    uint32_t x = 0u, y = 0u;
    uint32_t cpuRaw = 0u, dxRaw = 0u;
};

// 在 struct CompareResult 末尾追加：
    uint64_t c16Fallback = 0u;       // UnsupportedC16Layout 显式拒收计数
    std::vector<DiffPix> diffSamples; // 仅 DIFF 时打印前 8 个差异像素，不改任何断言

// 落点 2：CompareCase 中 `res.fallback = dxBackend.FallbackCount();` 后追加：
    res.c16Fallback = dxBackend.RejectCount(GSDx11RejectReason::UnsupportedC16Layout);

// 落点 3：CompareCase 主循环 `if (cpuPx != dxHost)` 内追加：
    if (res.diffSamples.size() < 8u)
        res.diffSamples.push_back(DiffPix{x, y, cpuPx, dxHost});

// 落点 4：CompareCase 末尾替换 `std::printf(" -> %s\n", ...)` 及其后 1 行：
    if (res.c16Fallback > 0u)
        std::printf(" c16Fallback=%llu", static_cast<unsigned long long>(res.c16Fallback));
    std::printf(" -> %s\n", passed ? "PASS" : "DIFF");
    if (!passed && !res.diffSamples.empty())
    {
        std::printf("  [diag] frame=%ux%u psm=0x%02X first %zu diff pixels:\n",
                    kWidth, kHeight, static_cast<unsigned>(fbPsm), res.diffSamples.size());
        for (const DiffPix &d : res.diffSamples)
        {
            if (fbPsm == GS_PSM_CT16 || fbPsm == GS_PSM_CT16S)
            {
                const uint32_t cr = (d.cpuRaw & 0x1Fu) << 3u, cg = ((d.cpuRaw >> 5u) & 0x1Fu) << 3u,
                               cb = ((d.cpuRaw >> 10u) & 0x1Fu) << 3u, ca = (d.cpuRaw >> 15u) & 1u;
                const uint32_t dr = (d.dxRaw & 0x1Fu) << 3u, dg = ((d.dxRaw >> 5u) & 0x1Fu) << 3u,
                               db = ((d.dxRaw >> 10u) & 0x1Fu) << 3u, da = (d.dxRaw >> 15u) & 1u;
                std::printf("    (%u,%u) cpu=0x%04X(R=%u,G=%u,B=%u,A1=%u) dx=0x%04X(R=%u,G=%u,B=%u,A1=%u)\n",
                            d.x, d.y, d.cpuRaw, cr, cg, cb, ca, d.dxRaw, dr, dg, db, da);
            }
            else
            {
                std::printf("    (%u,%u) cpu=0x%08X dx=0x%08X\n", d.x, d.y, d.cpuRaw, d.dxRaw);
            }
        }
    }
    std::fflush(stdout);
```

#### 关键开关组合下的预期日志

1. **默认关基线**（未设任何开关，或显式 `PS2X_DX11_SWIZZLE_C16=0 PS2X_DX11_Z32_DEPTH=0`）：
```text
[dx11-compare] G_Solid_CT16: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=65536 snapMismatch=0 c16Fallback=1 -> PASS
[dx11-compare] H_Solid_CT16S: dxActive=1 lost=0 accepted=0 fallback=1 diff=0/65536 | edgeDiff=0 colorDiff=0 cpuOnly=0 dxOnly=0 bothDiffColor=0 bothSame=800 snapMismatch=0 c16Fallback=1 -> PASS
```
（C/D/E/F/I 维持 `accepted=0 fallback=1 diff=0 -> PASS`；A/B 行为与 round10 完全一致。）

2. **默认关 + 边覆盖/纹理镜像开**（`PS2X_DX11_EDGE_COVERAGE=1 PS2X_DX11_TEX_MIRROR_LAYOUT=1`）：
   - `A_Solid` / `B_Textured_CT32`：`accepted=1 fallback=0 diff=0 -> PASS`；
   - `G_Solid_CT16` / `H_Solid_CT16S`：`accepted=0 fallback=1 diff=0 c16Fallback=1 -> PASS`；
   - 汇总：`[dx11-compare] STATUS: PASS gpuAccepted=2`。

3. **显式开 C16（无边覆盖）**（`PS2X_DX11_SWIZZLE_C16=1`）：
   - `G_Solid_CT16` / `H_Solid_CT16S`：`accepted=1 fallback=0 c16Fallback=0`，线性错位消失，仅剩与 `A_Solid` 相同的 `diff=253`（边覆盖容差，非 swizzle 错位）。

4. **显式全开（C16 + 边覆盖 + Z32 + CLUT）**（`PS2X_DX11_SWIZZLE_C16=1 PS2X_DX11_EDGE_COVERAGE=1 PS2X_DX11_TEX_MIRROR_LAYOUT=1 PS2X_DX11_Z32_DEPTH=1 PS2X_DX11_SWIZZLE_Z32=1 PS2X_DX11_CLUT_SAMPLE=1`）：
   - `G_Solid_CT16` / `H_Solid_CT16S` 预期 `accepted=1 fallback=0 diff=0 -> PASS`（**待 HD 4400 真机实测确认**）；`C_T8_CLUT`/`F_ZWrite`/`I_Z32_WriteTest` 不受影响。

### 4. 编译运行命令、待验证项与 GPU Swizzle 前置条件

#### 编译与运行命令（Windows PowerShell）
```powershell
cmake --build build --config Release --target dx11_compare_selfcheck
# 1) 默认关回归
.\build\Release\dx11_compare_selfcheck.exe

# 2) 默认关 + 边覆盖/纹理镜像（验证整套 PASS 且 G/H 走 c16Fallback=1）
$env:PS2X_DX11_EDGE_COVERAGE="1"; $env:PS2X_DX11_TEX_MIRROR_LAYOUT="1"
.\build\Release\dx11_compare_selfcheck.exe

# 3) 显式开 C16 实验验证（真机采集差异像素 dump；测完清环境变量）
$env:PS2X_DX11_SWIZZLE_C16="1"
.\build\Release\dx11_compare_selfcheck.exe
Remove-Item Env:PS2X_DX11_SWIZZLE_C16, Env:PS2X_DX11_EDGE_COVERAGE, Env:PS2X_DX11_TEX_MIRROR_LAYOUT -ErrorAction SilentlyContinue
```

#### 明确裁决与待验证项
- **本轮只做“默认关 CPU 回退 + 归因”**：当前证据已充分证明残留 diff 来自默认关未在 `hwEvaluate` 拒收 CT16/CT16S 导致 GPU 走 `AddrLinearBytes` 占位；不应在未做真机复核前默认开启 `enableSwizzleC16`。
- **待真机 / PS2 参考数据验证项**：
  1. **HD 4400（驱动 `20.19.15.4531`）16-bit 原子半字写回正确性**：验证 `WriteVram16Atomic`（`InterlockedAnd` + `InterlockedOr`）在相邻偶/奇像素同落一个 32-bit `RWStructuredBuffer<uint>` 字时，高并发光栅下无半字撕裂或驱动编译异常。
  2. **`ClearFramebuffer` 对 CT16 `fbmsk=0x00070707u` 的位口径**：复核 `gs_cpu_backend.cpp::ClearFramebuffer` 为何写出 `0xB000` 而非 `0xB104`，并与 PS2 硬件 `FBMSK`（有效位 `0x80F8F8F8u`）及真机参考帧核对。
- **未来启用 GPU C16 Swizzle 的前置条件**（全部满足前保持默认 `0`）：
  1. 独立开关 `PS2X_DX11_SWIZZLE_C16`（默认 `0`）保留并可随时 kill-switch；
  2. 补齐 CT16/CT16S 逐像素等价测试：覆盖非零 `fbp`（页内块偏移 `bp & 31 != 0`）、奇/偶 `fbw`、跨 64×64 页边界、相邻半字同字竞争写回、`ABE` 读改写与 `FBMSK` 低 3 位无效位；
  3. 在目标机（i3-4170 + HD 4400，驱动 `20.19.15.4531`）通过 0-diff 验证并完成真机/PS2 参考数据复核。
WebChannel 会话已建立并关闭 (SID=pUlCzQ...oQyA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_b43862adff959330 requestId=r_080b11f197a37340 responseId=rc_ed1aabe947cd98ee
生成遥测: 出 5.1K tok · 解码 136.9 t/s (峰值 174) · 端到端 85.9 t/s · 首字 14.2s · 总 59.4s

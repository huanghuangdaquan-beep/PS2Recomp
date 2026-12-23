# 本轮交付：DX11 修复 #3b —— 混合放开 + 深度门按能力合理放行（未证明安全仍回退）

对照当前 `gs_dx11_eval.cpp`、`gs_dx11_backend.cpp`、`gs_dx11_shaders.cpp/.h`，给出可落地补丁。

## 现状（逐字引用，作为修改基线）

- `PrepareEvalContext` 中混合一期默认关（backend.cpp 179）：

```cpp
ctx.enableHwBlend = false; // 一期未验混合风险默认回退 CPU
```

- 深度门（eval.cpp 207）：

```cpp
if (!gs.zbuf.zmask || test.ztst != 1u)
{
    return Reject(GSDx11RejectReason::ZWriteOrTest);
}
```

- 混合准入（eval.cpp 227-238）：`st.prim.abe` 且 `!ctx.enableHwBlend` 即拒 `AbeUnsupported`；`mapBlend` 已给出 PS2 abe/kind 到 D3D11 混合因子的映射；双源混合需 `supportsDualSourceBlend`。
- 注意 ZMSK 位口径以当前源码为准（第 E.14）：上游证据文件位约定与此相反，落地前不得照搬任一口径。

## 修复要求

1. **混合放开走已有 mapBlend/blend state**：把 `enableHwBlend` 接到配置/能力判定，对 `mapBlend` 判为 supported 的混合组合放行到硬件混合；不支持的选择子（C==1/选择子==3/FIX>0x80/As>128 等）仍回退 CPU；双源混合按能力探测，不支持回退安全路径。
2. **深度门合理放宽**：至少放行 `ztst=Always` 与只写/只读深度的合理组合；ATE1/ATST0/AFAIL1 走 `DepthEnable=TRUE` + `DepthWriteMask=ZERO` 一类口径；未证明安全的深度测试组合保序回退，不在 `DepthEnable=TRUE` 时用常数 z=0 冒充深度测试（第 E.13）。
3. **反深度前提标注**：`mapDepthFunc` 强依赖"PS2 Z 已反深度"假设；未反深度时 GEQUAL/GREATER 方向会反转，需在代码注释与「未验证 / 风险」写清；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用深度比较。
4. **回退理由可追溯**：每个仍回退的组合给出拒绝理由枚举（对齐 `kReasonNames`）与计数口径；不能做到的部分明确说明原因，不硬凑。
5. 给文件级补丁；待实测项标「未验证 / 风险」。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

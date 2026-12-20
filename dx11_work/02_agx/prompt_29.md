# 第 29 轮：补齐 device.cpp 尾部 + eval v2 修订

## A. 先补齐 `gs_dx11_device.cpp` 剩余方法（接上一批 `TryRecoverIfNeeded` 之后）
已落盘的上半部到 `TryRecoverIfNeeded` 结束，文件末尾留有 `// TODO(v2 续交...)` 标记。请只补：
1. `bool CheckDeviceRemoved() noexcept`：
   - `IsDxReady()` 已 false 时返回 true；
   - 预算制：`flushesSinceCheck_ < errCheckBudget_` 时返回 false；到预算清零计数；
   - `GetDeviceRemovedReason()`：`SUCCEEDED` 返回 false；失败按 transient 分类（REMOVED/RESET/HUNG/DRIVER_INTERNAL_ERROR/WAS_STILL_DRAWING）调 `MarkLost(false, ...)`，永久失败调 `MarkLost(true, ...)`；返回 true。
2. `void ProbeCaps(const GSDx11Config &cfg) noexcept`：
   - 记 `featureLevel`、`isWarp`；用 DXGI 适配器（`IDXGIDevice::GetAdapter` → `GetDesc`）取 vendorId/deviceId/adapterName（宽字符转 UTF-8，取不到留 0/空串）；
   - `CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS)` → `supportsNoOverwriteStructuredSrv = MapNoOverwriteOnDynamicBufferSRV != FALSE`；
   - 实测 256B `MISC_BUFFER_STRUCTURED` + DYNAMIC 缓冲（StructureByteStride=16）+ SRV（Format=UNKNOWN，NumElements=16）→ `supportsStructuredDynamicBuffer`；
   - 实测 `SRC1_ALPHA/INV_SRC1_ALPHA` blend state → `supportsDualSourceBlend`；
   - `supportsSm5Uav = featureLevel >= D3D_FEATURE_LEVEL_11_0`；
   - 所有探测用临时 ComPtr，失败不阻断、保守置 false。
3. 末尾 `#endif // _WIN32`。
输出时先给这两个方法的完整代码（接在 `TryRecoverIfNeeded` 后），再进入 B 部分。

## B. eval v2 修订（`gs_dx11_eval.cpp`；若头文件字段有变化再附 `gs_dx11_eval.h`）
沿用 v1 类型与函数签名（`hwEvaluate`、`mapBlend`、`mapDepthFunc`、`computePrimBbox`、`bboxIntersects`、`sameTarget`、`EstimateTexPages`、`IsSupported*`）。本轮只改以下三处并整文件重发：

### B1. A5 深度门收窄（M1 UAV 路径）
v1 M1 分支口径过宽：仍允许只读 Z 测试、允许 ztst=0。按补读结论，**M1 一期仅放行 ZMSK=1 且 ZTST=Always(ztst==1)**，其余一律 `Reject(GSDx11RejectReason::ZWriteOrTest)`：
- HW_RT 实验分支保持 `!zmask || ztst!=1 → Reject`；
- M1 分支同样改为 `if (!gs.zbuf.zmask || test.ztst != 1u) Reject(...)`；
- `sameTarget`/`EvalContext.hasZ` 口径：`hasZ = gs.zbuf.zmask && test.ztst == 1u`（与放行条件一致）。

### B2. A6 写 Z 收窄
- M1 UAV 路径不写深度（PS 只写颜色 UAV）；写 Z 仅在二期 HW_RT 路径开放，代码注释标明：HW_RT 二期 PS 必须输出 `SV_Depth = float(zv)/16777216.0`，VS bbox 四边形 z 不得取 0.0（否则整批像素被系统性错拒）。
- eval 注释注明：整数 Z 归一化/反深度翻转在 HW_RT 未完成前，`mapDepthFunc` 不套用深度比较。

### B3. alphaOver128 初值修复
v1 `bool alphaOver128 = st.prim.tme;` 误用 tme 初值。改为 `bool alphaOver128 = false;`，再逐顶点 `if (batch.vertices[i].a > 128u) alphaOver128 = true;`。

### B4. 其余保留
- A2：`st.prim.tme` 早拒 `TextureEnabled` 保留；
- 纹理 PSM/配置/页重叠检查保留为后续放开时判定（一期不可达）；
- `mapBlend` 选择子==3/C==1/FIX>0x80/As>128 回退保留；dual-source 单 RTV 注释（OM 只绑 1 个 RTV，NumViews=1）；
- ATST 整数精确比较，去浮点 eps（注释注明）。

文件头注明 v2 第 29 轮、回执坐标留空、相对 v1 变更点。超上限则标出截断行与续问点。

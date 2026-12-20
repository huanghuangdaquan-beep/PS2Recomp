# 第 28 轮：续交 `gs_dx11_device.cpp` 完整实现（与上一轮 v2 头匹配）

上一轮（第 27 轮）已交付 v2 `gs_dx11_device.h`，本轮只续交匹配的完整 `.cpp`，不要再重发头文件。

## 头文件口径（必须逐字对齐，不得改签名）
- `bool Initialize(const GSDx11Config &cfg);`
- `bool TryRecoverIfNeeded(const GSDx11Config &cfg);`
- `void Shutdown() noexcept;`
- `void MarkLost(bool permanent, const char *reason, long hr = 0) noexcept;`
- `void NoteFlush() noexcept;`
- `bool CheckDeviceRemoved() noexcept;`
- `bool IsDxReady() const noexcept;`
- `void ProbeCaps(const GSDx11Config &cfg) noexcept;`
- `void ReleaseComObjects() noexcept;`
- `static bool IsTransientHr(HRESULT hr) noexcept;`
- 成员：`device_/device1_/context_/context1_` ComPtr；`caps_`；`state_`(Never/Ok/TransientFail/PermanentFail)；`retryCount_`；`callsSinceFail_`；`errCheckBudget_=64`；`flushesSinceCheck_`；`lastErrorHr_`。
- 常量：`kMaxInitRetries=10`、`kRetryBackoffCalls=120`（~2s@60Hz）。

## 实现要求
1. **FL 门槛**：`D3D_FEATURE_LEVEL_11_1`、`D3D_FEATURE_LEVEL_11_0` 两档；`actualLevel < 11_0` 直接判 PermanentFail（FL10.x 能建设备但建不成 SM5/UAV shader，不可用）。`D3D11CreateDevice` 先用 11_1/11_0；`E_INVALIDARG` 回退仅 11_0 重试一次。Warp 由 `cfg.useWarpAdapter` 选 `D3D_DRIVER_TYPE_WARP`，否则 `D3D_DRIVER_TYPE_HARDWARE`；flags `D3D11_CREATE_DEVICE_SINGLETHREADED`。
2. **状态机**：
   - `Initialize`：从 Never 起步；成功 → Ok；失败按 `IsTransientHr` 分 TransientFail（可重试，`retryCount_ < kMaxInitRetries`，`callsSinceFail_` 退避计数到 `kRetryBackoffCalls` 内不重建设备）或 PermanentFail（不再重试）。
   - `TryRecoverIfNeeded`：仅 TransientFail 且退避计数满足后尝试重建；达到 `kMaxInitRetries` 转 PermanentFail；永久失败直接返回 false。
   - `MarkLost(permanent, reason, hr)`：permanent=true → PermanentFail；false → TransientFail（有界重建窗口内可恢复）；记录 `lastErrorHr_`，释放 device1/context1/context/device。
   - `IsDxReady()`：仅当 `state_==Ok` 且 `device_/context_` 非空才 true；不读环境变量。
3. **ProbeCaps**：
   - 记 `featureLevel`、`isWarp`、vendorId/deviceId/adapterName（DXGI 适配器描述，取不到留 0/空串）；
   - `CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS)` 取 `MapNoOverwriteOnDynamicBufferSRV`；
   - 实测创建 256B `MISC_BUFFER_STRUCTURED` + DYNAMIC 缓冲与 SRV（Format=UNKNOWN，StructureByteStride=16），置 `supportsStructuredDynamicBuffer`；
   - 实测双源混合 `SRC1_ALPHA/INV_SRC1_ALPHA` blend state，置 `supportsDualSourceBlend`；
   - `supportsSm5Uav`：FL≥11_0 即 true（SM5/UAV 是 11_0 基线能力）；探测失败不阻断，保守置 false 并在注释标明。
4. **预算制设备移除检查**：`CheckDeviceRemoved()` 沿用 v1 口径——`errCheckBudget_`（`cfg.errCheckBudget>0 ? cfg.errCheckBudget : 64`）次 flush 才轮询一次 `GetDeviceRemovedReason()`；`SUCCEEDED` 返回 false；失败按 `DXGI_ERROR_DEVICE_REMOVED/HUNG/RESET/DRIVER_INTERNAL_ERROR` 分类 transient/permanent，`MarkLost` 后返回 true。
5. **NoteFlush**：`++flushesSinceCheck_`；TransientFail 态下 `++callsSinceFail_`。
6. **Shutdown/ReleaseComObjects**：释放四个 ComPtr，重置 `caps_`、计数、`state_=Never`。
7. 保留 v1 的 HResult 名称辅助（S_OK/E_INVALIDARG/E_OUTOFMEMORY/E_FAIL/DXGI_ERROR_DEVICE_REMOVED 等）。
8. 日志：诊断日志默认全关；仅在失败路径 `std::snprintf` 记录到 lastError（不每帧打日志）。
9. 文件头注明 v2 来源第 28 轮、回执坐标留空待填、相对 v1 变更点。

## 输出
整文件重发 `gs_dx11_device.cpp`（含必要 include、匿名辅助命名空间）。若超单次上限，明确标出截断行与续问点，不要省略代码。

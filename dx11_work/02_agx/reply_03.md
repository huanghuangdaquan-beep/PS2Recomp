生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 整理 DX11 后端实现细节与接口规范
[Agent 状态] 补全 17 个虚方法职责映射表格
[思考] 检查网关响应截断情况
模型输出:
接续上一轮 §3 第 15 行 `SnapshotVram` 截断处，补全 **§3 剩余行、§4、§5、§6、§7**。

*(注：经逐字核对 `gs_backend.h`，`GSRasterBackend` 共 17 个虚函数 = 1 个虚析构 `~GSRasterBackend()` + 16 个纯虚方法 `Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`；后续 `gs_dx11_backend.h` 注释统一写作「17 个虚方法（含虚析构）」，不改动任何签名。)*

---

## 3. 17 个虚方法逐个职责映射（续）

| # | 虚方法 | DX11 内部职责与执行顺序 | 先 Flush / Pull 还是先判准入 / 回退与保序保证 |
|---|---|---|---|
| 15 | `SnapshotVram(std::vector<uint8_t> &out) const` | 1. 若 `dxReady_ && !deviceLost_`，通过 `mutable` 同步通道先 `flushPending()`，再 `pullGpu(gpuColor_ \| gpuZ_)` 将全部 GPU 脏页回拷至 `hostVram_`；<br>2. 转调 `cpu_.SnapshotVram(out)`。 | 无准入判定；`const` 签名不变，内部 `mutable` 同步保证存档/后端切换/调试快照拿到最新完整 4 MiB VRAM。`deviceLost_` 时直接转 `cpu_.SnapshotVram(out)`。 |
| 16 | `GetTransferSnapshot() const` | 直接返回 `cpu_.GetTransferSnapshot()`。 | 无 GPU 状态依赖；所有传输均由 `cpu_` 权威执行，零开销透传。 |
| 17 | `Present(const GSPresentationRequest &request)` | 1. 若 `dxReady_ && !deviceLost_`：先 `flushPending()` → 再 `pullGpu(displayPagesOrAllDirtyColor)`（确保显示 FBP 页与 `hostVram_` 逐字节一致）→ 触发动态缓冲环每帧 `BeginFrameDiscard()`；<br>2. 调用 `PresentationFrame frame = cpu_.Present(request)` 产出最终帧；<br>3. 若 `PS2X_GS_COMPARE=1`，调用 `refCpu_->Present(request)` 逐像素比对并打印 `[dx11cmp]`；<br>4. 按 `diagIntervalFrames` 聚合输出诊断探针，在安全点更新工作点阶梯（若开启）；<br>5. 返回 `frame`。 | `deviceLost_` 或 `!dxReady_` 时跳过步骤 1，直接返回 `cpu_.Present(request)`；顺序语义由 `Flush()` → `Sync(Presentation)` → `Present()` 链严格保证。 |

---

## 4. 环境变量 / 配置开关完整清单

所有开关在构造 `GSDx11Backend` / 调用 `CreateGSRasterBackendFromEnv()` 时**一次性解析并 clamp**，热路径零 `std::getenv` 调用。主选择开关最终统一采用 **`PS2X_GS_BACKEND`**（不另设 `PS2X_GS_DX11`，便于后续扩展其他后端），默认 `"cpu"`。

| 变量名 | 默认值 | Clamp / 合法值 | 解析时机 | 作用与诊断前缀 |
|---|---|---|---|---|
| `PS2X_GS_BACKEND` | `"cpu"` | `"cpu"` \| `"dx11"` | 工厂创建时 | 选择后端；CMake `PS2X_ENABLE_DX11=OFF` 时强制 `"cpu"`。 |
| `PS2X_GS_COMPARE` | `0` | `0`..`1` | Backend 构造时 | 挂第二个 `GSCpuBackend`（独立 4 MiB VRAM）逐 Present 像素比对，零新增不一致帧为 PASS；前缀 `[dx11cmp]`。 |
| `PS2X_GS_COMPARE_TOLERANCE` | `0` | `0`..`255` | Backend 构造时 | 逐通道差值阈值（严格验证闸门默认 `0`）。 |
| `PS2X_GS_FAIL_TEST` | `""` | `""` \| `"context"` \| `"shaders"` | 设备/Shader 初始化时 | 故障注入：`context` 强制设备创建失败、`shaders` 强制着色器编译失败，均触发 `dxReady_=false` 完整回退 `cpu_`。 |
| `PS2X_GS_DX11_HW_RT` | `0` | `0`..`1` | Backend 构造时 | **【未验路径，默认 OFF】** 启用实验性原生 RTV/DSV + 硬件混合/深度路径。 |
| `PS2X_GS_DX11_BATCH` | `0` | `0`..`1` | Backend 构造时 | **【未验路径，默认 OFF】** 启用同状态合批（强制保留 bbox 相交检查）。 |
| `PS2X_GS_DX11_RING_REUSE` | `0` | `0`..`1` | Backend 构造时 | **【未验路径，默认 OFF】** 允许同帧 `MAP_NO_OVERWRITE` 复用；默认 `0` 每帧 `DISCARD` 不跨帧复用。 |
| `PS2X_GS_DX11_D1D2` | `0` | `0`..`1` | Backend 构造时 | **【未验路径，默认 OFF】** 启用 D1/D2 扩展路径。 |
| `PS2X_GS_DX11_GPU_TIMING` | `0` | `0`..`1` | Backend 构造时 | **【未验路径，默认 OFF】** 启用 GPU 时间戳查询与重叠历史。 |
| `PS2X_GS_DX11_CLUT_SLOTS` | `64` | `8`..`256`（向上取 2 的幂） | Ring 初始化时 | GPU CLUT 槽环容量（每槽 256×4B = 1 KB）；环满先 `flushPending()` 再复用。 |
| `PS2X_GS_DX11_PERF_PROBE` | `0` | `0`..`1` | Backend 构造时 | 性能与诊断探针总开关（Release 默认 OFF）；开启后按 `DIAG_INTERVAL` 帧聚合输出 `[gsq2]`/`[wait]`/`[prof]`。 |
| `PS2X_GS_DX11_DIAG_INTERVAL` | `60` | `1`..`3600` | Backend 构造时 | 探针时钟与计数聚合周期（帧），避免每帧读时钟和刷日志。 |
| `PS2X_GS_DX11_ERR_CHECK_BUDGET` | `64` | `1`..`4096` | Device 初始化时 | 错误检查预算：每 N 次 flush 调用一次 `GetDeviceRemovedReason()`。 |
| `PS2X_GS_DX11_PERF_LADDER` | `0` | `0`..`1` | Backend 构造时 | 可选工作点阶梯 `{0.35, 0.45, 0.55, 0.70, 0.85, 1.00}`（默认 OFF）。 |
| `PS2X_GS_DX11_TARGET_FPS` | `60` | `15`..`240` | Backend 构造时 | 阶梯目标帧率（降档 `<target-2`、升档 `>target+1`）。 |
| `PS2X_GS_DX11_CPU_ASYNC` | `0` | `0`..`1` | `Initialize` 时 | 控制内部包装 `cpu_.SetAsync(bool)`；默认 `0` 减少老 CPU 线程同步开销。 |
| `PS2X_GS_DX11_WARP` | `0` | `0`..`1` | Device 创建时 | 强制 `D3D_DRIVER_TYPE_WARP` 软件设备（用于无核显 CI 验证）。 |

**诊断输出格式**：
- `[gsq2] frame=<N> sub=<t> uav=<u> hwrt=<h> fb=<c> top_rej=<name>:<cnt> clut_skip=<cnt>`
- `[wait] frame=<N> flush=<f> push_pg=<p> pull_pg=<q> pull_us=<avg>`
- `[dx11cmp] frame=<N> size=<w>x<h> diff_px=<d> max_delta=<m> status=<PASS|FAIL>`
- `[prof] frame=<N> fps=<f> scale=<s> dev_lost=<0|1> zero_contrib=<z>`

---

## 5. 呈现边界明确取舍

1. **一期 / 二期边界**：
   - **一期**：DX11 仅做 **GS 光栅化与 GPU 4 MiB VRAM 簿记**。`Present(request)` 完成 `flushPending()` + `pullGpu()` 后，交由内部 `cpu_.Present(request)` 生成 `PresentationFrame`（RGBA），再由 `ps2_runtime.cpp` 现有链路 `UpdateTexture` + `DrawTexturePro` 渲染到 raylib 5.5 窗口。
   - **二期**：引入独立 `IDXGISwapChain1`（`CreateSwapChainForHwnd`），在 GPU 端直接合成 `DISPFB`/`DISPLAY`/`PMODE` 并交换链呈现，消除显示帧回读与 raylib 纹理上传【待二期设计】。
2. **为什么不照搬上游 SDL / Vulkan 交换链**：
   - 项目仅有 raylib 5.5（GL 后端）接管窗口、音频与呈现，**没有 SDL、没有 Vulkan、没有 D3D 交换链代码**；
   - 目标机 Intel HD 4400 无 Vulkan ICD，仅原生 DX11.1；
   - 一期不动窗口/输入/呈现 ABI，能先用 `PS2X_GS_COMPARE=1` 零风险闭环光栅语义正确性。
3. **Present 前 `pullGpu()` 一致性保证与 `PresentationFrame` 产出**：
   - `gs_frontend.cpp` 的 `latchHostPresentationFrame()` 先后调用 `Flush()` → `Sync(GSSyncReason::Presentation)` → `Present(request)`；
   - `Present` 入口先确认挂起批已 `flushPending()`，再计算显示关联页（覆盖 `request.dispfb1`/`dispfb2`/`preferredSource`/`contextFrames[2]`，异常时拉取全部 `gpuColor_`），解绑 `vramBuf` UAV → 脏页区间 `CopySubresourceRegion` 至 Staging → `Map(READ)` 写回 `hostVram_` → 清除已同步 `gpuColor_` 位（不拉 `gpuZ_`）；
   - 随后 `cpu_.Present(request)` 直接读取已同步的 `hostVram_`，按 `request.pmode / smode2 / dispfb1 / display1 / dispfb2 / display2 / bgcolor / contextFrames[2] / preferredSource / preferredDestFbp / hasPreferredSource` 完成 PS2 像素格式解包、场合并与裁切，权威填充 `PresentationFrame` 的全部 6 个字段：`pixels`（RGBA8 字节）、`width`、`height`、`displayFbp`、`sourceFbp`、`usedPreferred`。
4. **设备丢失时 Present 的 CPU 回退**：
   - 一旦 `GetDeviceRemovedReason()` 非 `S_OK` 或 `Map` 失败，立即置粘性 `deviceLost_ = true`、`dxReady_ = false`，丢弃挂起 GPU 批，不再执行任何 D3D11/Staging 操作，清空 `gpuColor_`/`gpuZ_`；
   - `Present(request)` 及后续全部虚函数直接路由至 `cpu_`，`cpu_.Present(request)` 持续输出有效 `PresentationFrame`，窗口不黑屏、不冻结。

---

## 6. 准入谓词 `hwEvaluate` 与状态映射设计

### 6.1 `HW_R_*` 完整清单与短路判定顺序（基于 `gs_types.h` 真实字段）

| 顺序 | 拒绝码 | 真实字段 / 位域条件 |
|---|---|---|
| 1 | `HW_R_DEVICE_UNREADY` | `!dxReady \|\| deviceLost` |
| 2 | `HW_R_PRIM_TYPE` | `batch.vertexCount != 3` 或 `state.prim.type` 非 `{GS_PRIM_TRIANGLE, GS_PRIM_TRISTRIP, GS_PRIM_TRIFAN}`（点/线/精灵在 M1 漏斗一律回退） |
| 3 | `HW_R_SCISSOR_INVALID` | `context.scissor.x0 > x1 \|\| y0 > y1` 或越 2048 边界 |
| 4 | `HW_R_FB_PSM` | `context.frame.fbw == 0` 或 `frame.psm` 非受支持格式（M1 允许 `CT32(0)/CT24(1)/CT16(2)/CT16S(10)`；HW_RT 仅 `CT32(0)`） |
| 5 | `HW_R_FBMSK_NONZERO` | `context.frame.fbmsk != 0`（按 PSM 有效位屏蔽后仍非零） |
| 6 | `HW_R_SCANMSK_ACTIVE` | `(state.scanmsk & 0x3ull) != 0` |
| 7 | `HW_R_Z_PSM` | `context.zbuf.psm` 不属于 `{GS_PSM_Z32(48), GS_PSM_Z24(49)}` |
| 8 | `HW_R_Z_WRITE_OR_TEST` | HW_RT 下 `!context.zbuf.zmask`（`ZMSK=0`）或 `ZTST` 非常规；M1 UAV 下非常规 `ZTST`（`test >> 17 & 3`） |
| 9 | `HW_R_DATE` | `((context.test >> 14) & 1ull) != 0` |
| 10 | `HW_R_ATE` | `(context.test & 1ull) != 0` |
| 11 | `HW_R_
WebChannel 会话已建立并关闭 (SID=6VQqnC...E2_Q)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_8fcd1ffcb26b5506 responseId=rc_c108fdec1e1e3862
生成遥测: 出 2.8K tok · 解码 140.1 t/s (峰值 206) · 端到端 52.3 t/s · 首字 27.0s · 总 49.0s

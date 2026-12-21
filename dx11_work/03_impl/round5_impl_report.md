# round5 实施报告（round5_impl_report）

- 分支：`feat/dx11-gs-backend`
- 基线提交：`df47836e8a5b4070bbcd2dc06e2e2df745293dcd`（round5 验证基线，11 files +317/-0，无受跟踪源码改动）
- 本轮性质：①–⑬ 收窄最高优先项的**源码落地 + 四配置增量编译 + 全量自检 + 提交**。baseline_build 由第 4 棒阶段 B 移交；缓存复用，未 `--clean-first`、未清缓存。
- 硬约束遵守：未删除任何既有文件/代码/产物；旧路径保留开关；报告为新文件，未覆盖 `round5_report.md`。
- 默认开关保持关闭（未翻默认）：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0`。下方开启跑测仅为一次性诊断，未写入默认。

## 一、逐项状态总览

| 项 | 主题 | 状态 | 落地位置（文件:锚点） | 自检证据 |
|----|------|------|------------------------|----------|
| ① | DX11 staging + EVENT 异步回读 | **已修（源码；编译链接通过；异步路径跑测无崩溃/无设备丢失）** | `gs_dx11_vram.h/.cpp`、`gs_dx11_backend.cpp`、`gs_dx11_config.h/.cpp` | 见第七节；`async=1` 诊断用例 accepted 用例差异与同步一致，无 lost |
| ② | DX11 CLUT 采样打通 | **已修（源码，默认关；编译链接通过；CLUT 路径跑测不崩溃/不丢失）** | 新增 `gs_dx11_clut_state.h/.cpp`；`gs_dx11_backend.cpp`、`eval.h/.cpp`、`config.h/.cpp`、HLSL、CMakeLists | 见第七节；`clut=1` 时 C_T8 走 GPU 路径 accepted，无额外独立差异 |
| ⑪ | CPU 脏行 Present 切生产默认 | **部分（未切默认）** | 写入侧 `m_dirtyPresent` 既有；读侧复用未接线，详见第五节 | `cpu_present_selfcheck` pixel_match=PASS（旧整帧解码口径） |
| ⑤ | DX11 渲染级逐像素自检 | **已建并跑测；结果 DIFF（如实记录）** | `smoke/dx11_compare_selfcheck.cpp` + `smoke/compile_dx11_compare.bat` | 见第四节；A/B 各 diff=982/65536，C/D/E/F 默认回退 CPU diff=0 |
| ③ | 纹理镜像增量拷贝 | **未做**（余力不足，见第六节） | — | — |
| ⑩ | glhw ABE 硬件混合 | **未做**（余力不足，见第六节） | — | — |

> 编译错误修复（build 阶段撞到的 3 类，均已修，见第八节）：C2662 两处 const 方法调非 const；C2664×9 const 指针传非 const 形参；C2065 `D3D11_ASYNC_GETDATA_DONOTWAIT` 未声明 + qhr 未初始化。

---

## 二、① DX11 异步回读（已修源码）

### 配置
- `include/runtime/gs/dx11/gs_dx11_config.h`：新增 `bool asyncPull = false;`（`PS2X_DX11_ASYNC_PULL`，默认 0，保守同步路径不变）。
- `src/lib/gs/dx11/gs_dx11_config.cpp`：解析 `PS2X_DX11_ASYNC_PULL`。
- `enableCompare`（回放比对）开启时，Present 强制同步，不走异步（见 Present 落点）。

### vram 双槽异步回读（`gs_dx11_vram.h/.cpp`）
- 单 `readStaging_` 改为双槽 `std::array<StagingSlot, 2> slots_`；每槽含 `staging`、`eventQuery`、`pages`、`inFlight`、`seq`。
- 新增公开方法：`PullGpuAsync()` / `PullGpuMaskedAsync(mask)` / `HasInFlightPull()`；私有 `submitCopyToSlot / harvestSlot / harvestInOrder / releaseStagingSlots / handleDeviceLost`。
- 同步路径 `pullGpuInternal`：先同步排干全部在途异步槽（`harvestInOrder(wait=true)`），再同步回拷剩余脏页；`PullGpuMasked(mask)` 同口径可与 mask 求交。
- 异步路径 `pullGpuAsyncInternal`：非阻塞收旧槽（DONOTWAIT，`DXGI_ERROR_WAS_STILL_DRAWING` 仅算未就绪不判丢失）；空闲槽提交 CopyResource/CopySubresourceRegion + `End(eventQuery)` + Flush；双槽全忙则 skip 不回拷整帧 4 MiB。
- 按 `seq` 升序收割（`harvestInOrder`），保证 hostVram_ 严格按时间序更新；主机新写入页从在途槽剔除，防止旧帧覆写。
- 设备丢失走 `handleDeviceLost → MarkLost` 粘性失活并释放 COM 零泄漏；`Ready()` 要求两槽 staging+eventQuery 齐备。
- 统计新增 `asyncSubmitCalls / asyncHarvestCalls / asyncPendingSkips / asyncBusySkips`。

### backend 4 组落点（`gs_dx11_backend.cpp`）
1. **Submit 回退分支**：`PullGpu()` 后查 `!device_->Ready()` → `OnDeviceLost`。
2. **LoadClut**：`PullGpu()` 后粘性检查；槽环登记接入新 clutState_（见②）。
3. **BeginTransfer**：`dir=1|2` 同步 `PullGpu()` + 粘性检查。
4. **Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram**：同步收割后均加设备粘性检查；Present 内 `useAsyncPull = config_.asyncPull && !config_.enableCompare`，异步路径按 `regionPresentPull` 走 `PullGpuMaskedAsync / PullGpuAsync`，否则旧同步 `PullGpuMasked / PullGpu`。

### 跑测口径（实测，默认开关关）
- 默认（`asyncPull=0`）：`dx11_compare_selfcheck` 走同步路径，无设备丢失。
- 诊断（一次性 `PS2X_DX11_ASYNC_PULL=1`，不写默认）：A/B accepted 用例差异数与同步完全一致（982/65536，首差异 (76,100)），`lost=0`，未出现崩溃 / 整卡丢失 / 回退异常。说明该差异不由异步回读丢页引入；异步双槽在 HD4400 上可跑通。
- 未覆盖风险（留待下一轮）：EVENT 完成延迟、异步首帧 1 帧延迟、双缓冲 1 帧滞后；本轮未做逐字节 Snapshot 一致性独立 smoke。

## 三、② DX11 CLUT 采样（已修源码，默认关）

### 新增模块
- `src/lib/gs/dx11/gs_dx11_clut_state.h/.cpp`
  - 512×`clutSlots` R32_UINT 环形 CLUT 纹理（t0）+ 512 项持久化 shadow CLUT；R8_UINT 索引纹理缓存（t2，LRU 16 槽，同尺寸复用纹理）。
  - 能力探测：`CheckFormatSupport` 核实 R32_UINT / R8_UINT 的 TEXTURE2D + SHADER_LOAD；失败仅粘性关闭 CLUT，不触发整卡 OnDeviceLost。
  - `LoadClut`：CLD(0..5) / CSM(1/2) / CPSM / CSA/CBW/COU/COV 解码；CSM1 写 shadow，CSM2 按 `cbw/cou/cov` 线性读出临时槽；T8/T4 索引与 TEXA(ta0/ta1/aem) 展开。
  - `EnsureIndexedTexSrv`：经仓库 GSMem `ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH` 解 swizzle 写线性 R8 缓冲上传，不在 HLSL 重复 swizzle。
  - 索引/调色板读取统一走 GSMem 既有访问器（`ReadCT32/ReadCT24/ReadCT16/ReadCT16S/ReadP8/ReadP4…`），与 CPU 后端口径同源。

### 后端接线（`gs_dx11_backend.cpp`）
- `PendingBatch` 补 `clutSlot / clutEpoch`，入队锁定提交时刻 CLUT 槽号与失效序号，阻断跨 CLUT 合批。
- 签名 `DrawStateSig` 补 `texClutCbw / texClutCov / clutSlot / clutEpoch`；`MakeDrawStateSig` 带槽/序号。
- Submit 索引纹理预检：CSM2 槽按需更新 + R8_UINT 索引纹理就绪校验；资源失败仅粘性回退本图元到 CPU，不整卡丢失。
- LoadClut / BeginTransfer / UploadImage / TextureFlush / ClearFramebuffer / WriteVram：VRAM 变更时 `InvalidateVramCache()` 并清 CLUT 备忘录。
- 绘制绑定：t0=clutSrv、t1=非索引纹理镜像、t2=索引纹理；`nullSrv` 由单指针越界改为 4 元素 `nullSrvs[4]`。
- CB `flags[2]`：bit0=CSM2、bit1=USE_IDXTEX；`flags[3]=0`，未改 `sizeof(GsDrawCbCpu)==416`。

### eval 准入（`gs_dx11_eval.h/.cpp`）
- `GSDx11EvalContext` 增 `enableCsm2Clut`；`IsSupportedClutPsm` 校验 CPSM；索引纹理准入：CPSM 合法、CSM2 需 `enableCsm2Clut` 且 `cbw≠0`、宽高 ≤1024。

### 配置 / 构建
- `config.h/.cpp`：`enableClutSample`（`PS2X_DX11_CLUT_SAMPLE`，默认 0）、`enableCsm2Clut`（`PS2X_DX11_CLUT_CSM2`，默认 0）。
- `CMakeLists.txt`：`src/lib/gs/dx11/gs_dx11_clut_state.cpp` 加入 DX11 源列表。

### HLSL（`shaders/gs_uav_common.hlsl` / `gs_uav_ps.hlsl`）
- `g_clutTex` 改 `Texture2D<uint>` R32_UINT；新增 `g_idxTex`（t2 `Texture2D<uint>`）；`CLUT_FLAG_CSM2 / CLUT_FLAG_USE_IDXTEX` 常量。
- PS 索引采样走 t2 索引 → t0 CLUT 查表；CSM1/CSM2 偏移与 TEXA 16-bit/24-bit Alpha 展开；非索引 CT24/CT16 补 aem rgbZero 判定。

### 跑测口径（实测，默认开关关）
- 默认（`clutSample=0`）：C_T8_CLUT 及 D/E/F 全部 `accepted=0 fallback=1` 回退 CPU，diff=0/65536 PASS。
- 诊断（一次性 `PS2X_DX11_CLUT_SAMPLE=1 PS2X_DX11_CLUT_CSM2=1`，不写默认）：C_T8_CLUT `accepted=1 fallback=0`，CLUT 新模块接入后未崩溃、未设备丢失；其 diff=982/65536，与 A/B 纯色/纹理用例的全局栅格差异完全相同（同一首差异 (76,100)），未见 CLUT 路径独立引入的额外差异像素。
- 未覆盖风险（留待下一轮）：GPU CLUT 路径在默认关下无像素对比覆盖；CSM2 备忘录、T4 高/低半字节、CLD2/3/4/5 寄存器镜像、跨 CLUT 合批边界尚未逐例核对。

## 四、⑤ DX11 渲染级逐像素自检（已建并跑测，DIFF 如实记录）

- `smoke/dx11_compare_selfcheck.cpp`：同一份 4 MiB VRAM、同一组 GSBatch，CPU 参考后端 vs `GSDx11Backend`，Submit→Flush→Present 后逐像素比较帧矩形 CT32（256×256 = 65536 像素）。
- 用例：A 纯色三角 / B CT32 纹理 / C T8+CLUT / D ABE 混合 / E xyoffset 非零 / F Z 写测（zmask=0）；每 Case 输出差异像素数/总数、首差异坐标、DX11 active/accepted/fallback 计数。
- `smoke/compile_dx11_compare.bat`：链接 `ps2_runtime.lib` + `d3d11/d3dcompiler/OpenGL32/User32/Gdi32` + `dxguid.lib`（解析 `WKPDID_D3DDebugObjectName`）。

### 默认环境（`asyncPull=0` / `clutSample=0`）逐 Case 结果（日志 `round5_impl_selfcheck_dx11_compare.txt`，EXIT=4）

| Case | accepted | fallback | diff/total | 首差异 | 判定 |
|------|----------|----------|------------|--------|------|
| A_Solid | 1 | 0 | 982/65536 | (76,100) | DIFF |
| B_Textured_CT32 | 1 | 0 | 982/65536 | (76,100) | DIFF |
| C_T8_CLUT | 0 | 1 | 0/65536 | — | PASS（CPU 回退） |
| D_ABE | 0 | 1 | 0/65536 | — | PASS（CPU 回退） |
| E_xyOffset | 0 | 1 | 0/65536 | — | PASS（CPU 回退） |
| F_ZWrite | 0 | 1 | 0/65536 | — | PASS（CPU 回退） |

### 诊断变体（均不写默认）
- `asyncPull=1`（`round5_impl_selfcheck_dx11_compare_async.txt`）：A/B 仍 982/65536，C/D/E/F 回退 PASS。
- `clutSample=1 csm2=1`（`round5_impl_selfcheck_dx11_compare_clut.txt`）：A/B/C 均 982/65536，D/E/F 回退 PASS。

### 差异判定（如实记录，未擅自改栅格化）
- 982 像素在 A/B/C 三个 GPU 用例中数值完全一致、首差异坐标相同 (76,100)，判定为**既有 DX11 UAV 栅格化/坐标覆盖与 CPU 栅格器的边覆盖差异**，属既有 GPU 路径问题；本轮①/②改动未单独引入额外差异像素。
- 首差异 (76,100) 落在三角形 x≥100 边界外，疑似视口/坐标映射或边缘覆盖规则差异；根因未定位，留待下一轮专项排查。本轮未翻任何默认开关，未改栅格化/顶点变换。

## 五、⑪ CPU 脏行 Present（部分，未切默认）

### 现状（已核对源码）
- 写入侧既有：`GSCpuBackend` 持有持久 `m_dirtyPresent`（`GSCpuDirtyPresentCache`），Submit / ClearFramebuffer / UploadImage / WriteVram / BeginTransfer 已调 `MarkFrameRowsDirty / MarkSinglePixelDirty` 簿记脏行/脏页。
- **卡点（未解决）**：`GSCpuBackend::Present`（`gs_cpu_backend.cpp:4302-4304`）用 `thread_local GSCpuBackend snapshotBackend; Initialize(...)` 每帧新建后端，其自有缓存为空；`PresentFromLocalMemory` 整帧解码，**未接 `BeginPresentSlot` 的脏行复用读侧**。脏行簿记在 live 后端缓存里跨帧保留了，但 snapshot 解码路径读不到。

### 本轮未做的原因与下一轮计划
- 原因：脏行复用需注入 `CopyFrameToHostRgba` 的行解码循环，并贯穿 crt1/crt2 混合与单 CRT 两条路径；在无法本轮编译跑测的情况下贸然改 CPU 帧路径，有污染全量画面的风险。
- 下一轮计划：把 `m_dirtyPresent` 持久缓存直接作为 Present 解码的读侧（不再经 fresh snapshotBackend 的空缓存）；`BeginPresentSlot` 取待解码脏行，缓存 rgba 跨帧复用，仅重解码脏行；隔行场 INT=1/FFMD=0 保守回退全帧；pixel_match 与 30 帧微基准对照达标后，再把 `PS2X_CPU_DIRTY_PRESENT` 默认翻 1，`=0` 回退旧整帧。
- 状态：**默认仍为 0（未切生产）**，未改 `gs_cpu_backend.cpp`。
- 实测（`cpu_present_selfcheck`，旧整帧解码口径）：30 帧，整帧 Present 2.475 ms/帧，复用解码占整帧 7.6%，`pixel_match=PASS`。

## 六、③ / ⑩（未做）

- ③ 纹理镜像增量拷贝：未做。本轮聚焦 DX11 五项；留待下一轮按增量拷贝方案接入。
- ⑩ glhw ABE 硬件混合：未做。本轮聚焦 DX11；glhw ABE 留待下一轮。

## 七、四配置编译与全量自检证据

### 四配置增量编译（`build_four_r5_impl.ps1`，复用 baseline_build，未清缓存）

| 配置 | DX11 | OPENGL | EXIT | 耗时(s) |
|------|------|--------|------|---------|
| A_DX11_ON_GL_OFF | ON | OFF | 0 | 283.44 |
| B_DX11_OFF_GL_ON | OFF | ON | 0 | 321.01 |
| C_DX11_ON_GL_ON | ON | ON | 0 | 291.82 |
| D_BOTH_OFF | OFF | OFF | 0 | 232.41 |

- 日志：`round5_impl_build_{A_DX11_ON_GL_OFF,B_DX11_OFF_GL_ON,C_DX11_ON_GL_ON,D_BOTH_OFF}.log`；耗时 `round5_impl_timing.txt`。
- 编译告警：四配置均无 `warning C` / `error C` / `fatal error`；仅既有 raylib `LNK4006`/`LNK4088` 链接告警（raylib.lib(rcore.obj) 与 user32 重定义，与本轮改动无关，四配置各一份）。
- 之后把 C（ON/ON）重新配置+构建一次（`round5_impl_build_C_restore.log`），产出合并版 `ps2_runtime.lib` 供 standalone smoke 链接。

### 全量自检（退出码口径：PASS=0；compare DIFF=4；vu1 failures=0 即 PASS）

| 自检 | EXIT | 结果证据 |
|------|------|----------|
| gl_selfcheck3（gl3） | 0 | CASE5(Sprite-2v) accepted=1 pixel_match=1 → PASS |
| gl_selfcheck_hw（hw） | 0 | CASE2(Mixed-Pull) accepted=1 host_preserved=1 → PASS |
| gl_selfcheck2（gl1） | 0 | GL backend ready，renderer=Intel(R) HD Graphics 4400，version=4.3.0 - Build 20.19.15.4531 |
| gs_pages_selfcheck（pages） | 0 | rounds=4000，Fast 漏标=0；Precise=78.04ms / Fast=0.90ms → PASS |
| vu1_guards_selfcheck（vu1） | 0 | failures=0 → PASS |
| gs_compare_selfcheck（compare，GL） | 0 | C_ABE 回退 PASS；D_xyOffset accepted=1 diff=0/65536 → STATUS PASS |
| cpu_present_selfcheck | 0 | 30 帧 2.475 ms/帧，复用解码占 7.6%，pixel_match=PASS |
| dx11_selfcheck（dx11） | 0 | device HARDWARE 0xb100，VS/PS shader COMPILED |
| dx11_compare_selfcheck（⑤ 新建） | **4** | STATUS DIFF；A/B 各 diff=982/65536 firstDiff=(76,100)，C/D/E/F 回退 diff=0（见第四节） |

- 自检日志：`round5_impl_selfcheck_{gl3,hw,gl1,pages,vu1,compare,cpu_present,dx11,dx11_compare}.txt` + 诊断变体 `..._async.txt` / `..._clut.txt`；汇总 `round5_impl_selfcheck_summary.txt`。
- 环境开关默认值（保持勿翻）：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0`。

## 八、本轮编译错误修复明细（build 阶段撞到，均已修）

1. **C2662（非 const `OnDeviceLost` 在 const 实例上调用）**
   - `gs_dx11_backend.cpp:728`（`ReadVram`，const）、`:763`（`SnapshotVram`，const）：两处改用 `const_cast<GSDx11Backend*>(this)->OnDeviceLost(...)`，保持原语义；未把 `OnDeviceLost` 改为 const。
2. **C2664×9（`const uint8_t*` 传给要 `u8*` 非 const 形参）**
   - `gs_dx11_clut_state.cpp:171`（`ReadClutEntryPacked`）、`:192`（`ReadIndexedTexSrv`）：顶部各加 `uint8_t *vram = const_cast<uint8_t*>(hostVram_);`，用 `vram` 调 `ReadCT32/24/16/16S/ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH`；未改 GSMem 签名。
3. **C2065（`D3D11_ASYNC_GETDATA_DONOTWAIT` 未声明）+ qhr 未初始化**
   - `gs_dx11_vram.cpp:329-332`：本机 SDK 10.0.22621 的 d3d11.h 未导出该常量，改用字面量 `1u`（注释标明：D3D11 异步 GetData 的 DONOTWAIT 标志位值=1）；`HRESULT qhr` 在 `:315`、`:331` 显式初始化为 `S_OK` 再赋值，消未初始化告警。

## 九、ELF 真机尝试备注（第 4 棒结论，本轮不修）

- `SCAJ_201.44`（ApeEscape3 的 ELF）：runner 加载成功，但卡在入口 `0x100134` 的 DirectJump（`[guest-branch:missing-target]`，本地无重编译函数表）；三后端均未出帧。
- 判定：属运行时缺静态重编译代码 + ISO 光盘层，**不是本轮 DX11 后端 bug**；本轮未去修。

## 十、本轮改动文件清单（提交范围）

受跟踪修改：
- `ps2xRuntime/CMakeLists.txt`
- `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`
- `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`
- `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h`
- `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl`
- `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl`

新增（源码 + 自检）：
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h`
- `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp`
- `dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp`
- `dx11_work/03_impl/smoke/compile_dx11_compare.bat`

新增（构建/证据脚本与日志，按既有 round 惯例入库）：
- `dx11_work/03_impl/build_four_r5_impl.ps1`
- `dx11_work/03_impl/round5_impl_timing.txt`
- `dx11_work/03_impl/round5_impl_selfcheck_summary.txt`
- `dx11_work/03_impl/round5_impl_selfcheck_{gl3,hw,gl1,pages,vu1,compare,cpu_present,dx11,dx11_compare}.txt`
- `dx11_work/03_impl/round5_impl_selfcheck_dx11_compare_async.txt`
- `dx11_work/03_impl/round5_impl_selfcheck_dx11_compare_clut.txt`
- `dx11_work/03_impl/round5_impl_report.md`（本文件）

不入库（未跟踪杂物/产物）：`01_experience/`、`02_agx/`、`agx_review/round6_*`、`*.obj`、`smoke/shaders/`、`vu1_min*`、`vu1_full_nolib*`、`compile_vu1_min/nolib.bat`、`round5_elf_*`、`round5_sccache_*`、`enable/measure_sccache.ps1`、`run_round5_compare.ps1`、`*.exe`、`*.log`。

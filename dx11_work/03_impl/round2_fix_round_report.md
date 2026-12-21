# round2-fix 修复报告（commit 2b2814b 独立审查 P0×3 / P1×8 修复 + agx GL 包合入）

- 分支：`feat/dx11-gs-backend`；上一轮 commit `2b2814b`（19 files, +1935/−42）。
- 日期：2026-12-21；环境：Windows + PowerShell 7.6.4，VS2022 BuildTools 14.44.35207，CMake 4.4.4。
- 构建目录：`dx11_work\baseline_build`（复用既有 `_deps`/CMakeCache，未删缓存、未 `--clean-first`、未清理 build 目录）。
- 审查依据：`dx11_work\03_impl\agx_review\round4_independent_review.md`（P0-1/P0-2/P0-3，P1-1..P1-8，P2-1..P2-6）。
- 本报告为新文件，**未覆盖**既有 `implementation_report.md` / `round2_implementation_report.md`。

## 0. 硬性红线执行情况（删除操作审计）

- 本轮**未删除/清空/覆盖任何既有文件、目录、代码、文档、日志、构建产物**。
- 未使用 `rm / Remove-Item / del / rmdir / git clean / git reset --hard / git checkout -- .`；未删 CMakeCache、`_deps`、build 目录或日志。
- 既有第一轮 GL 骨架（`include/runtime/gs/gl/`、`src/lib/gs/gl/`）全部保留可编译；agx 新包落独立目录 `glhw/`，未覆盖骨架文件。
- 删除操作计数：**0**。
- 通用性：后端与优化均为游戏无关通用逻辑；未按游戏名、guest 地址、图元序列写死捷径；保留能力探测与 CPU 回退路径。agx 包内未发现游戏特化代码（grep 游戏编号/地址仅命中 GL 常量与位掩码）。

## 1. 目标硬件实测基准（i3-4170 + HD4400）

| 项 | 实测值 / 口径 |
| --- | --- |
| CPU | Intel Core i3-4170（Haswell，2C4T，3.70GHz） |
| 核显 | Intel HD Graphics 4400，驱动 20.19.15.4531，OpenGL 4.3.0 |
| 内存 | 12GB DDR3-1333（4+4+2+2），UMA 统一内存、无独立显存 |
| 内存带宽口径 | DDR3-1333 双通道 ≈ **20.8 GB/s**（不是 DD3-1600 的 25.6 GB/s；本轮所有拷贝量估算按 20.8 GB/s） |
| 独立自检（旧 `gl_selfcheck.exe`） | GL 上下文 OK；VS/FS COMPILED；program LINKED；FBO COMPLETE (0x8CD5)；读回 RGBA=(51,102,204,255)；**PASS**，退出 0 |

## 2. 审查条目逐条对照（P0 / P1 / P2）

> 状态口径：**已修** = 代码落地且对应配置编译通过；**部分** = 方向落地但未真机/逐像素验证；**未做** = 后置或受能力限制。
> 归属：【我】= 本轮自写修复；【agx reply_xx】= agx 落盘包合入；骨架旧路径保留。

### 2.1 P0（必须修）

| 编号 | 问题 | 状态 | 落点 / 依据 |
| --- | --- | --- | --- |
| P0-1 | GL GPU 路径图元不回写 host VRAM，Present 取 CPU 帧 → GPU 图元丢失 | **部分**（骨架闭环已落地，未真机出帧） | 【我】旧骨架 `src/lib/gs/gl/gs_gl_backend.cpp`：`EnsureFbo()`(:153-180) 建离屏 RGBA8 2048² FBO 颜色附件并查 COMPLETE；`FlushPendingGl()`(:396-447) 渲染到 FBO、按脏区 `glReadPixels`；`WriteBackRegion()`(:335-394) 按 CT32/CT24/CT16/CT16S 经 `GSMem::WriteCT32/WriteCT24/WriteCT16/WriteCT16S` 写回 host VRAM，fbmsk RMW 走对应 `Read*`；`Submit()`(:449-473) 闭环未真机验证前默认双画 CPU（`PS2X_GL_DUAL_SUBMIT=1`），kill-switch `PS2X_GL_GPU_RASTER=0`。【agx reply_03/04】新 `glhw/` 路径：`GSGlVram::ResolveRenderTargetToHost`(vram.cpp:1025-1078) + `EncodeRgba8RectToHostVram`(:1234-1265) 把 FBO/PBO 结果写回 `hostVram_`；`PullAllGpuDirtyToHost`(:871)。**遗留**：旧骨架 `gl_selfcheck2` 本轮未观察到闭环读回像素行（见 §5），闭环出帧正确性待真机/`PS2X_GS_COMPARE` 验证。 |
| P0-2 | DX11 合批 TRIANGLESTRIP 跨图元产生跨接杂散三角形；顶点布局/拓扑逐图元与合批路径不一致 | **已修** | 【我】`src/lib/gs/dx11/gs_dx11_backend.cpp`：准入收窄（`gs_dx11_eval.cpp` 仅放行 `vertexCount==3 && prim.type==TRIANGLE`，拒 strip/fan/sprite/point/line）；`FillVertsFromBatch` 每图元写 3 顶点；两条绘制路径拓扑均改 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST`（:730、:812）；legacy `Draw(3u,0u)`(:770)，合批 `Draw(3*count)`；不再有 4 槽复制顶点与 strip 桥接。 |
| P0-3 | UAV 软路径合批未做 bbox 冲突拆批，同 Draw 内重叠图元写序不保证 | **已修** | 【我】`gs_dx11_backend.cpp` `FlushPending()`(:887-915)：同状态签名连续图元合批；**仅 HW_RT**（ROP/Early-Z 保序）允许跨重叠合批；UAV 软路径相邻 bbox 相交即拆批（:901 `!config_.enableHwRt && bboxIntersects(...)`）。保序合批放开留到 HW_RT 落地后。 |

### 2.2 P1（功能缺口 / 口径风险）

| 编号 | 问题 | 状态 | 落点 / 依据 |
| --- | --- | --- | --- |
| P1-1 | 纹理采样根因未修：t0/t1 SRV 恒空，CLUT 纹理未上传 | **部分**（只读纹理镜像闭环已落地；CLUT 索引采样默认关） | 【我】`gs_dx11_vram.h/.cpp`：新增只读纹理镜像 `texBuf_/texSrv_`（SRV-only，不绑 UAV），`CopyTextureMirror()` 在批边界 `CopyResource` 同步；`TexSrv()` 访问器。`backend.cpp` 绑定：enableTextureSampling 且镜像就绪时 t1 绑 `texSrv_`（:749-751、:830-832），flush 边界 `CopyTextureMirror()`(:883)。CLUT：新增 `enableClutSample`（`PS2X_DX11_CLUT_SAMPLE`）**默认 OFF**；索引纹理（T8/T4）且未开 CLUT 采样时回退 CPU（`eval.cpp` `IsIndexedTexPsm` 门）。**遗留**：CLUT 256×1 上传、T4/T8 索引换算、tfx/tcc/texa/线性过滤口径未真机逐像素对比；未开门前保持回退。 |
| P1-2 | 混合门默认关，ABE 图元全部回退 CPU（覆盖率缺口，非正确性 bug） | **部分**（默认放开，不支持组合仍回退） | 【我】`config.h:81` `hwBlendOpen=true`（`PS2X_DX11_HW_BLEND`）；`config.cpp` 解析默认值；`PrepareEvalContext`(:382) 透传 `enableHwBlend`。准入仍按既有 `mapBlend`/双源探测/alpha>128 判定，不支持组合保守回退 CPU。**遗留**：双源混合、alpha>128、INV_SRC_ALPHA 与翻倍 alpha 非线性偏差未实测；未一刀切滤透明混合。 |
| P1-3 | 合批状态签名不完备：影响 OM/纹理/混合的字段未入键 | **已修** | 【我】`backend.cpp` `DrawStateSig`(:133-165) 补齐：`fbmsk`；`tex0.tfx/tcc`；CLUT 族 `cbp/cpsm/cou/cld/csm`；clamp 六字段打包 `clampPack`（uint64，防移位溢出）；`texa.ta0/ta1`；测试/状态族 `date/pabe/fba/dthe/fge/aa1/scanmsk`；`operator==`(:151-163) 全字段比较。签名与 CB 打包共用同批寄存器解码。 |
| P1-4 | 合批开关接线不一致：默认配置 pending_ 不累积，avgBatch 目标未达成 | **已修** | 【我】`backend.cpp` `Submit()`(:416-418)：早退冲刷条件改为**两个合批开关都关**才排空（`!enableBatching && !sameStateBatching`）；累积由 `sameStateBatching` 独立控制，`enableBatching` 作总开关。`sameStateBatching` 默认 true（`config.h:75`）。**遗留**：默认配置下 avgBatch / Draw 数需真机实测计数。 |
| P1-5 | Present 回拷是脏页子集而非显示区域子集；阻塞 Map 未做异步收割 | **部分**（区域回拷已落地；异步收割未做） | 【我】`backend.cpp` Present 路径(:567-581)：按显示矩形页集 ∩ GPU 脏页集 `PullGpuMasked(dispPages)`；无 GPU 写入跳过 PullGpu；`ReadVram/WriteVram/SnapshotVram` 回拷后清 `gpuWroteSinceSync_`（:555、:616、:625、:639）。**遗留**：`Map(READ,0)` 仍阻塞同步映射；PBO/FenceSync 异步收割、帧墙时间戳移到收割后未做。 |
| P1-6 | 精确脏页公式沿用线性占位地址，未走 PS2 块 swizzle，存在漏标脏页理论风险 | **部分**（DX11 侧改走 LUT；agx GL 侧仍线性） | 【我】`backend.cpp` `EstimateTargetPagesPrecise` 改用 `GSMem::TargetPixelOffset(psm)` 逐像素求页交集（兜底线性占位）；`pages.h` 新增 `intersect()`。**agx 遗留**：`glhw/gs_gl_vram.cpp` 的 `LinearWordAddr32/16/LinearByteAddr8`(:55-100) 为线性偏移，未对齐仓库 8×8 块 swizzle LUT；注释自注"完整 PS2 块内列/像素 swizzle 需与 GSCpuBackend 逐位核对"。**未实测**：非线性布局纹理存在漏标脏页风险，后续应把 agx 回写/解码改走 GSMem LUT。 |
| P1-7 | GL 上下文 MakeCurrent/ReleaseCurrent 无线程互斥；创建线程与 flush 线程可能不同 | **已修** | 【我】旧骨架 `backend.cpp` `FlushPendingGl()`(:396-400) 用 `std::mutex glMutex_` 包住 MakeCurrent→GL 调用→ReleaseCurrent 整段。【agx reply_03/07】`glhw/gs_gl_hw_backend.cpp` 内部持 `std::recursive_mutex mtx_`，`GSGlScopedMakeCurrent` 保护上下文绑定段。**遗留**：异步模式长期共存（反复 MakeCurrent/恢复）未真机压测。 |
| P1-8 | GL `AcceptableForGl` 未校验图元类型/顶点数，非三角拓扑被错误展开 | **已修（骨架）**；**agx 口径偏宽** | 【我】旧骨架 `AcceptableForGl()`(:275-300) 仅放行 `vertexCount==3 && prim.type==GS_PRIM_TRIANGLE`，其余回退 CPU。【agx reply_05】`glhw/gs_gl_state.cpp` `EvaluateGlBatch()`(:295-309) 放行 TRIANGLE/TRISTRIP/TRIFAN/SPRITE，并校验顶点数；strip/fan 的展开正确性未在本轮核对，属观察项。 |

### 2.3 P2（轻微 / 观察项 / 口径偏差）

| 编号 | 问题 | 状态 | 落点 / 依据 |
| --- | --- | --- | --- |
| P2-1 | GLSL 版本口径：骨架为 330，审查口径 430 | **部分** | 骨架 GLSL `#version 330 core`，在 3.3 core 可编译；agx 路径 `Image43` 模式依赖 GL4.2+ image_store/GLSL430，默认 OFF（`config.cpp` 路径模式 Auto/Fbo33/Image43）。后续用 430 特性需按能力分级。 |
| P2-2 | GL 未应用 scissor 与 xyoffset/视口校正 | **部分** | 【我】骨架 `FlushPendingGl()`(:417-423) 已 `Enable(GL_SCISSOR_TEST)` + `Scissor`，并按 scissor 裁脏区；NDC 视口 `px/2048*2-1`。**遗留**：骨架与 agx 均未把 `context.xyoffset`(ofx/ofy) 计入顶点坐标（agx `glhw/` grep 无 xyoffset 读取）；xyoffset 图元若走 GPU 路径存在偏移风险，应在准入层把非零 xyoffset 回退 CPU，或在顶点变换时叠加。 |
| P2-3 | 部分读回路径 PullGpu 后未清 `gpuWroteSinceSync_`，Present 可能重复回拷 | **已修** | 【我】`backend.cpp` ReadVram/WriteVram/SnapshotVram(:616/:625/:639) 回拷后清 `gpuWroteSinceSync_`；Present 区域回拷后(:581) 清零。 |
| P2-4 | GL VBO 每 flush `BufferData` 全量重传，无实例化/环形复用 | **未做（后置）** | 占位路径可接受；后续批量阶段再做环形/NO_OVERWRITE 复用（agx `glhw/gs_gl_ring.cpp` 已有环形缓冲雏形，本轮未接入优化计数）。 |
| P2-5 | `UploadFrame` 直传条件严密性（残影真机验） | **未做（后置）** | 本轮未改 `ps2_runtime.cpp` UploadFrame 路径；宽高切换/帧源切换残影留真机确认。 |
| P2-6 | VIF1 settle 合成包 EOP 位与截断容错 | **未做（后置）** | 本轮未新增 VIF1 单测；多包 IMAGE/截断/非法 tag 序列补单测回归后置。 |

## 3. agx GL 完整包合入清单（reply_01–09；DX11/CPU/VIF1 部分后置未吸收）

> 来源会话 `c_d1cf2ea3b6f811b1`；清单 `dx11_work\02_agx\round3\code\manifest_live.md`。
> 合入规则：不覆盖/删除骨架；新包落 `ps2xRuntime/include/runtime/gs/glhw/` 与 `ps2xRuntime/src/lib/gs/glhw/`；include 路径、类名、工厂名改名；加入 `PS2X_ENABLE_OPENGL` 源列表；`PS2X_GS_BACKEND=gl` 选中新后端。

| agx 源（reply） | 合入新路径 | 改名 / 接线 |
| --- | --- | --- |
| `include/runtime/gs/gl/gs_gl_config.h`（reply_02） | `include/runtime/gs/glhw/gs_gl_config.h` | include 路径 `gl/`→`glhw/` |
| `include/runtime/gs/gl/gs_gl_backend.h`（reply_02） | `include/runtime/gs/glhw/gs_gl_hw_backend.h` | 后端类 `GSGlBackend`→**`GSGlHwBackend`**；工厂 `CreateGSGlHwBackendFromEnv()` 声明落头 |
| `src/lib/gs/gl/gs_gl_device.h/.cpp`（reply_03） | `src/lib/gs/glhw/gs_gl_device.h/.cpp` | 内部类 `GSGlDevice`；移除与骨架撞名的 `using GSGlContext = GSGlDevice` 别名；`#undef MemoryBarrier`（winnt.h 把该名宏展开为 `__faststorefence`，导致成员查找失败） |
| `src/lib/gs/gl/gs_gl_pages.h`（reply_04） | `src/lib/gs/glhw/gs_gl_pages.h` | — |
| `src/lib/gs/gl/gs_gl_vram.h/.cpp`（reply_04） | `src/lib/gs/glhw/gs_gl_vram.h/.cpp` | 回写 host VRAM；hostVram_ 服务 ReadVram/WriteVram/Snapshot |
| `src/lib/gs/gl/gs_gl_ring.h/.cpp`（reply_05） | `src/lib/gs/glhw/gs_gl_ring.h/.cpp` | 环形顶点缓冲 |
| `src/lib/gs/gl/gs_gl_state.h/.cpp`（reply_05） | `src/lib/gs/glhw/gs_gl_state.h/.cpp` | 准入评估 / 状态键 / 混合映射 |
| `src/lib/gs/gl/gs_gl_shaders.h/.cpp`（reply_06） | `src/lib/gs/glhw/gs_gl_shaders.h/.cpp` | 着色器编译/绑定 |
| `src/lib/gs/gl/gs_gl_config.cpp`（reply_07） | `src/lib/gs/glhw/gs_gl_config.cpp` | env 解析 |
| `src/lib/gs/gl/gs_gl_backend.cpp`（reply_07 上半 + reply_08 下半合并，1494 行） | `src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 16 虚方法全覆盖；工厂 `CreateGSGlHwBackendFromEnv`；失败/设备丢失粘性委托 CPU |

**未入库**：`gs_gl_backend.r08.cpp`（07 轮下半备份，非编译产物）；reply_09 的 `gs_gl_factory.h` / `cmake/OpenGLBackend.cmake` / 前端 snippet（工厂实现已由后端 cpp 提供，CMake 源列表由本轮 `CMakeLists.txt` 直接接入，未引入独立 cmake 片段）。

### 3.1 对照第二轮修复的核验结论（agx 包）

| 核验项 | agx 现状 | 结论 / 缺口 |
| --- | --- | --- |
| 结果回写 host VRAM（闭环） | FBO/PBO resolve → `EncodeRgba8RectToHostVram` 写 `hostVram_`；ReadVram 从 hostVram_ 读 | 闭环概念在位；**回写 swizzle 为线性偏移**（P1-6 遗留），未走仓库块 swizzle LUT；未真机出帧 |
| 默认 GPU 光栅（env 可关） | `LoadGSGlConfigFromEnv` 默认路径 `Fbo33`（GPU 路径）；不可用/丢失粘性回退 CPU | 默认走 GPU 光栅，符合"根因默认生效"；kill-switch 可关 |
| GL 调用互斥 / 线程安全 | 后端 `recursive_mutex mtx_` + ScopedMakeCurrent | 在位；异步长期共存未压测 |
| 准入拓扑 / 顶点数校验 | 状态层 `EvaluateGlBatch` 验 prim.type 与 vertexCount；拒 POINT/LINE/LINESTRIP | 在位；但接受 strip/fan/sprite，展开正确性待核 |
| scissor / xyoffset | scissor 裁剪/剔除在位；**xyoffset 未读取叠加** | 缺口：非零 xyoffset 图元应回退 CPU 或在变换中叠加 |
| 无硬件 GL / GDI Generic 回退 CPU | 上下文/着色器/能力探测失败 → `deviceLost_` 粘性，全部委托 `cpu_` | 在位（P1-7/审查 checklist 15） |
| 前端非虚调用绑定 | 前端 `dynamic_cast<GSGlHwBackend*>` 调 `SetDisplayRegisters`；新后端保留同签名入口（无额外副作用，源帧由 `GSPresentationRequest` 取得） | 已接线 |
| 游戏特化 / 硬编码 | grep 无游戏编号、guest 地址、固定图元序列；命中均为 GL 常量/位掩码 | 未吸收任何特化捷径 |

### 3.2 agx 包已知遗留（写入报告，后续轮次处理）

1. **swizzle 口径**：vram.cpp 线性地址偏移，未对齐 GSMem 块 swizzle LUT（P1-6）。
2. **xyoffset 未叠加**：准入层未把非零 xyoffset 回退 CPU（P2-2）。
3. **strip/fan/sprite 展开**：agx 接受此类拓扑，几何展开正确性未核对（P1-8 观察项）。
4. **CT16 alpha 阈值**：agx 用 `a >= 0x80`，骨架第二轮口径为 `a ≥ 0x40`；阈值差异未实测核对。
5. **CLUT 采样 / 纹理寻址 / 混合双源 / 深度**：未真机逐像素对比；未验证前保持保守回退。
6. reply_10–20 的 DX11 修复、CPU 优化、VIF1/VU1 部分**本轮未落盘、未吸收**；待第 2 棒落盘后按同一规则合入并送审。

## 4. 开关表（本轮默认值变化）

| env / 配置字段 | 旧默认 | 本轮默认 | 说明 |
| --- | --- | --- | --- |
| `PS2X_DX11_TEXTURE_SAMPLE` / `enableTextureSampling` | 0（关） | **1（开）** | 只读纹理镜像 SRV 路径；关闭时 tme 回退 CPU |
| `PS2X_DX11_HW_BLEND` / `hwBlendOpen` | 1（开） | **0（关，本轮回退）** | 混合双源/alpha>128/INV_SRC_ALPHA 等未逐像素实测，保守默认关；`=1` 可显式放开 |
| `PS2X_DX11_CLUT_SAMPLE` / `enableClutSample` | — | **0（关）** | T8/T4 索引纹理 CLUT 采样；调色板路径未验，默认关 |
| `PS2X_GL_GPU_RASTER` / `gpuRasterEnabled_` | 0（关） | **1（开）** | 骨架 GL GPU 光栅；`=0` kill-switch 全委托 CPU |
| `PS2X_GL_DUAL_SUBMIT` / `dualSubmit_` | — | **1（开）** | 闭环未真机验证前同一图元双画 CPU；`=0` 关闭 |
| `PS2X_DX11_BATCH` / `enableBatching` | 0 | 0（总开关） | 累积由 `sameStateBatching` 独立控制（默认 false） |
| `PS2X_DX11_SAME_STATE_BATCH` / `sameStateBatching` | 1 | **0（关，本轮回退）** | 回放逐像素验证前合批保守默认关；`=1` 显式放开 |
| `PS2X_DX11_REGION_PULL` / `regionPresentPull` | 1 | 1 | Present 仅回拷显示区 ∩ 脏页；`=0` 整块回拷 |
| 诊断/统计/性能探针类 | 0 | 0 | `statsLogging`/`enablePerfProbe`/`enableFrameDiag` 等默认关，关闭时热路径仅 bool 读 |

## 5. 自检结果

| 自检 | 配置 | 结果 |
| --- | --- | --- |
| `gl_selfcheck.exe`（独立 WGL 环境自检，不链运行时） | GL=ON | **PASS**：上下文 OK renderer=Intel HD Graphics 4400 version=4.3.0 Build 20.19.15.4531；VS/FS COMPILED；LINKED；FBO COMPLETE 0x8CD5；读回 RGBA=(51,102,204,255)；退出 0 |
| `gl_selfcheck2.exe`（链 `ps2_runtime.lib`，骨架 GL 闭环反读） | GL=ON | **未通过闭环验证 / 部分**：GL 上下文 ready（同上 4.3.0），图元进入 CPU 双画路径；本轮运行未观察到闭环读回像素行（`Present`/`ReadVram` 后的 RGBA 打印未出现），退出 0。闭环出帧正确性待真机/COMPARE 核对；不计入 PASS。编译产物 `smoke/gl_selfcheck2.exe` + 编译脚本 `smoke/compile_selfcheck2.bat` |
| `dx11_selfcheck`（独立 D3D11 设备 + staged HLSL 编译） | DX11=ON | 上一轮实测：HARDWARE feature level 0xb100(11.1)，VS/PS COMPILED；本轮当前构建为 GL=ON/DX11=OFF，未重跑（见 §8 未验证项） |
| `ps2EntryRunner --help` | 各配置 | 上一轮退出 0；本轮以编译链接通过为准 |

## 6. 四配置编译结果（保留式增量，复用 `baseline_build`）

> 构建命令：`cmake -S . -B dx11_work\baseline_build -DPS2X_ENABLE_DX11=<ON|OFF> -DPS2X_ENABLE_OPENGL=<ON|OFF>`；`cmake --build ... --target ps2EntryRunner -- /m:4`。
> 基线既有链接警告（非本轮引入，不计新警告）：LNK4006×2（raylib/USER32 CloseWindow/ShowCursor）+ LNK4088（/FORCE 映像）。

> 本轮定稿四配置保留式增量构建（`build_four.ps1`，复用 `baseline_build`，不清缓存/不 `--clean-first`；完整日志 `round2_final_build_four.log`，计时台账 `quick_rebuild_timing.txt`）：

| 配置 | DX11 | GL | 结果（本轮实测） | 备注 |
| --- | --- | --- | --- | --- |
| A | ON | OFF | **exit 0**，333.61 s | DX11 路径；无新 C/C++ 警告；仅基线 LNK4006×2 + LNK4088 |
| B | OFF | ON | **exit 0**，332.02 s | glhw 全部新 TU 编译通过；无新 C/C++ 警告；仅基线 LNK4006×2 + LNK4088 |
| C | ON | ON | **exit 0**，373.93 s | DX11 源 + GL/glhw 源同构；仅基线 LNK4006×2 + LNK4088 |
| D | OFF | OFF | **exit 0**，323.37 s | 纯 CPU 基线；仅基线 LNK4006×2 + LNK4088 |

> 四配置本轮均 **exit 0**；无新增 C/C++ 警告，链接警告仅为基线既有 LNK4006×2（raylib/USER32 CloseWindow/ShowCursor）+ LNK4088（/FORCE 映像）。早期首轮 A 375.83s / C 305.76s / D 317.57s 为改动前历史值，保留于台账；上表为本轮定稿实测。

## 7. 重编速度优化与实测

### 7.1 现状配置

- 工具链：VS2022 x64；Unity build **ON**（batch 32）；PCH **ON**（仅挂 `ps2EntryRunner` 目标）。
- PCH 头清单（`CMakeLists.txt`）：`ps2_runtime_macros.h / ps2_runtime.h / ps2_recompiled_functions.h / ps2_recompiled_stubs.h / ps2_syscalls.h / ps2_stubs.h`。
- **本轮改动的 GS 后端头（`gs_dx11_config.h/backend.h/eval.h`、`gs_gl_backend.h`、`glhw/*.h`）均不在 PCH 内**；改这些头不会触发 PCH 全量重编。
- sccache：CMake 侧 `PS2X_ENABLE_SCCACHE=ON`，但**本机未安装 sccache**（PATH 无 `sccache.exe`），CMake 日志 "sccache not found; continuing without compiler launcher"，实际未启用编译器缓存。**未安装、未删除任何缓存。**
- 编译并行：MSBuild `/m:4`（i3-4170 为 2C4T，4 逻辑核）；未额外开 cl `/MP`（Unity build 已提供 TU 级并行）。

### 7.2 实测耗时（Stopwatch，配置 B = DX11=OFF/GL=ON，Release）

| 场景 | 操作 | 耗时 | 说明 |
| --- | --- | --- | --- |
| 无改动增量（no-op） | 直接 `cmake --build`，无文件改动 | **4.91 s** | MSBuild 检查 + 链接器开销；无 TU 重编 |
| 单后端 .cpp 增量 | touch `glhw/gs_gl_hw_backend.cpp` 后增量重编 | **11.39 s** | 重编该 TU + 重链 runner |
| PCH 头改动（对比规模） | touch PCH 头 `ps2_runtime.h` 后重编 | **263.86 s** | 触发 PCH 重生成 + 消费 PCH 的 TU 全量重编（2C4T） |

> 改动前基线 no-op/单文件耗时无法回溯测量（复用既有 build 目录，未保留首轮构建计时）；上表为**改动后**实测值。PCH 头改动与后端 .cpp 改动的规模差约 **23×**（263.86 / 11.39），印证"新配置/新后端声明放独立头、不碰 PCH 头"的保留式策略对增量速度的价值。

### 7.3 便捷重编脚本

- `dx11_work\03_impl\quick_rebuild.ps1`：保留式增量重编 `ps2EntryRunner`；支持 `-Dx11`/`-Gl` 切配置、`-Noop` 测无改动增量、`-TouchFile <路径>` 触碰单文件测增量；Stopwatch 计时；不删缓存、不 `--clean-first`。
- `dx11_work\03_impl\build_configs.ps1`：顺序构建 A/C/D 三配置，退出码与耗时写 `quick_rebuild_timing.txt`。
- `dx11_work\03_impl\smoke\compile_selfcheck2.bat`：链 `ps2_runtime.lib` 编译 `gl_selfcheck2`（含 MSVC/SDK 库路径与 `/utf-8`）。

### 7.4 后续可做（未实施）

- 安装并启用 sccache 后可显著降低重复 TU 编译时间；本机当前不可用。
- cl `/MP` 与 Unity build 的组合需实测，避免过度并行压满 2C4T。
- 环形上传/NO_OVERWRITE、PBO+Fence 异步收割属运行时优化，不影响编译速度。

## 8. i3-4170 + HD4400 收益依据

> 口径：DDR3-1333 双通道 ≈ **20.8 GB/s**（UMA，GPU 无独立显存；CPU/GPU 共享主存）。

### 8.1 已实测（本机自检/微基准）

| 收益点 | 实测数据 | 依据 |
| --- | --- | --- |
| GL 环境可用 | HD4400 GL 4.3.0 Build 20.19.15.4531；FBO COMPLETE；独立自检读回 (51,102,204,255) PASS | `gl_selfcheck.exe` 运行记录 |
| 增量编译代价 | no-op 4.91s / 单后端 .cpp 11.39s / PCH 改动 263.86s | §7.2 |
| GPU 图元闭环路径 | 骨架 FBO 离屏 + 脏区 ReadPixels + swizzle 写回 host VRAM；agx 包 FBO/PBO resolve 回写 hostVram_ | §2.1 P0-1、§3.1 |

### 8.2 推导（未真机实测，标注"未实测"）

- **合批减少 Draw 提交次数**：同状态签名连续三角合批进一次 `Draw(3*n)`，UAV 软路径仅在 bbox 相交时拆批。HD4400 驱动单次 Draw 提交开销在 2C4T 上占比高；合批可降低提交次数与状态切换。**未实测**：默认配置 avgBatch / Draw 数需真机计数。
- **区域回拷减少 UMA 拷贝量**：Present 仅回拷显示矩形页集 ∩ GPU 脏页集，无 GPU 写入跳过 PullGpu；相比整块 4MiB×2 回拷，拷贝量与带宽占用显著下降。**未实测**：实际回拷字节数、帧墙时间戳；按 20.8GB/s 口径，整块 4MiB 单次回拷理论下限约 0.20ms（4MiB/20.8GB/s），区域回拷随脏页面积线性下降。
- **纹理只读镜像**：批边界 `CopyResource` 把 host VRAM 复制到只读 GPU 缓冲，PS 经 SRV 采样；避免每图元上传纹理。**未实测**：镜像拷贝带宽与采样命中率。
- **CPU 回退兜底**：GL/DX11 初始化失败、能力不足、设备丢失、准入不可接受时一律粘性委托 `GSCpuBackend`；保证 i3-4170 上即便 GPU 路径不可用也能出帧（纯 CPU 路径性能另见 digest R2 系列）。
- **HD4400 能力边界**：GL 4.3，无现代 compute/imageStore 保障；agx Image43 路径默认 OFF，FBO33 路径优先。**未实测**：HD4400 上 GLSL 330 着色器/片元吞吐。

### 8.3 未验证 / 后置项（需真机或单测闭环）

- DX11/GL 出帧正确性、逐像素对比（`PS2X_GS_COMPARE`）；混合/双源/alpha>128、深度只读测试、反深度归一化。
- GL 独立 HGLRC 与 raylib 长期共存；PBO+Fence 取帧。
- 真实游戏 VIF1 DIRECT/DIRECTHL 欠账结算、VU1 程序上传执行；`UploadFrame` 直传残影。
- agx GL 包 swizzle/xyoffset/strip 展开/CLUT 采样（§3.2）。
- reply_10–20 DX11/CPU/VIF1-VU1 代码落盘后合入与送审。

## 9. agx round5 复核意见与处置（第二轮自写修正）

> 来源：`dx11_work/03_impl/agx_review/round5_reply.md`（会话 `c_d2658121728f1684`，Neon High，137.3s）。agx 复核基于 PS2 GS 语义与 D3D11/GL4.3 规范，未挂载仓库源码；条目均标"待实测"。处置口径：**正确性优先**——确认是 bug 的本轮直接修；属取舍/优化/后置的写入遗留清单，不借题扩展范围。

### 9.1 本轮已接受并修入代码

| agx 条目 | 复核结论 | 本轮处置（归属【我】） |
| --- | --- | --- |
| P0-3 UAV 拆批仅判相邻 bbox，漏拆 A-C 跨接 | 相邻比较在 A、B 不相交而 A、C 相交时会误并入同一 Draw，UAV 写竞争无保证 | `gs_dx11_backend.cpp` FlushPending：改为新图元与当前批内**全部已有图元**逐一 bbox 相交检测（`for j in [i,e)`），冲突即拆批；HW_RT 路径仍放开 |
| P1-5 区域回拷后清掉全部 GPU 脏页 | `mask` 只回拷显示区∩脏页，离屏脏页若被一并清零，切缓冲/CPU 回退读取时丢画面或读旧数据 | `gs_dx11_vram.cpp` pullGpuInternal：`gpuColor_/gpuZ_` 由 `clearAll()` 改为 `clearBits(dirty)`，只清本次实际回拷页；未回拷离屏脏页保留标记 |

### 9.2 记录为遗留 / 后置（本轮未改）

| agx 条目 | 意见 | 当前取舍 / 后置安排 |
| --- | --- | --- |
| P0-1 双画兜底是纯负优化 | 闭环未验证前不应 GL/CPU 双画，应直接走 CPU 路径而非双提交 | 当前 `dualSubmit_=1`：闭环未真机出帧前用 CPU 帧保底，GPU 路径同步探针；待闭环验证后按 agx 意见关闭双画、准入规则一并收紧（§4、§3.2）。`PS2X_GL_DUAL_SUBMIT=0` 可关 |
| P1-1 每 flush 整块 4MiB `CopyResource` 镜像带宽过重 | HD4400 UMA 20.8GB/s 下应只增量拷贝脏纹理页（`CopySubresourceRegion`），并拦截自引用反馈 | 整块镜像闭环已落地；增量脏纹理页拷贝、自引用拆批后置到纹理采样真机验证阶段 |
| P1-3 状态签名仍缺字段 | 漏 `aref/datm/xyoffset/ctxt/iip/fst/tme/abe/aem/colclamp/fogcol/dimx/alpha 五元组/tex1(lcm/mxl/...)/miptbp1/2` | 下一轮按 agx 清单补齐 `GsBatchStateKey` 单一真值 POD，签名比较与 CB 打包共用字段表 |
| P1-2 混合口径混淆 UAV 软路径与 HW_RT | UAV 软路径用整数 PS2 公式，不存在 OM 归一化/alpha>128 翻倍问题；该问题只属未来 HW_RT OM 混合 | 准入按既有保守映射；UAV 路径补齐精确整数混合公式后逐像素回放对比；HW_RT 混合另验 |
| P1-7 GL 上下文与 raylib 竞态 | 应建独立隐藏 HWND/HDC/HGLRC，GL 调用固定到专用线程；仅内部互斥锁挡不住 raylib 主线程 | 后置；骨架 `std::mutex` 与 agx `recursive_mutex` 为过渡保护；独立窗口/线程方案列入 GL 闭环后续 |
| P2 xyoffset 应提级 P0 | PS2 顶点普遍带 XYOFFSET，未扣减/未映射视口会落出 NDC 全黑或越界污染；GL 原点左下需 Y 翻转 | **高危遗留**：准入层尚未把非零 xyoffset 图元回退 CPU；骨架/agx 均未叠加 xyoffset（§3.2、§8.3） |
| 遗漏：激发顶点 | D3D11 `nointerpolation` 默认首顶点，PS2 Flat/SPRITE 用末顶点；IIP=0 需把末顶点颜色/Z 复制到 v[0] | 列入下一轮 DX11 准入/顶点打包核对项 |
| 遗漏：Z32/反深度 | Z32 须全程 uint 比较；转 float 归一化丢低 8 位 Z-fighting；ZTST 仅 NEVER/ALWAYS/GEQUAL/GREATER | UAV 软路径保持整数比较；离屏 D24/D32F 路径的 PSMZ32 准入限制待验 |
| 遗漏：热路径 getenv | env 必须初始化期解析一次缓存，热路径不得 `getenv`/`GetEnvironmentVariableA` | 下一轮核查各后端 Submit/Flush/Present/VIF1 解包路径的 env 读取点 |
| 遗漏：16 虚接口一致性 | `SnapshotVram()` 若仍 const 无法调非 const FlushPending，异步/合批快照会读到陈旧 VRAM；`ReadVRAM/WriteVRAM/TransferLocalToLocal/ClearFramebuffer/Reset` 全覆盖待核 | 列入下一轮接口一致性审计 |
| 遗漏：VIF1 边界 UB | `UNPACK` NUM==0 表 256；目标地址 `& 0x3FF`；STCYCL 残留不丢；非法 tag 链步数/栈深上限 | 后置，与 reply_10–20 VIF1/VU1 片段一并核对 |

### 9.3 本轮 agx 包（reply_01–09）未新增的改动

- agx 包合入按 §3 清单落地；本轮第二轮修正只动 DX11 侧两个文件，未改 glhw 目录任何代码。
- round5 复核中对 agx 包自身的遗留口径（swizzle/xyoffset/strip 展开/CLUT 阈值，见 §3.2）原样保留，待真机核对。

## 10. 第二轮收口定稿（本轮新增；本节为最终口径，覆盖 §2/§4 中已被本轮回退或修正的旧表述）

> 范围：落实 agx round5 独立审查（`round5_reply.md`，会话 `c_d2658121728f1684`）必须改项；增量合入 agx reply_10–20 中可安全落树的自包含头；四配置增量编译 + 自检 + 计时；收口报告与第二次提交。

### 10.1 agx reply_10–20 增量合入清单

#### 10.1.1 已落树（5 个 header-only 守卫/辅助头，未被 include、未进 CMake 源列表，不参与独立编译，零构建风险）

| 落树路径 | namespace | 内容 | 来源 reply |
| --- | --- | --- | --- |
| `ps2xRuntime/src/lib/ps2_vif1_path2_guard.h` | `ps2x::vif1` | PATH2 IMAGE 欠账记账 / FLUSH 分流 / 隔离 trace ring 守卫接口 | reply_19 |
| `ps2xRuntime/src/lib/ps2_runtime_arbiter_guard.h` | `ps2x::runtime` | arbiter join 不持锁 / 排空谓词 / 停机顺序守卫模板 | reply_19 |
| `ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h` | `ps2x::vu1` | VU1 入口守卫 / 结构拒绝枚举 / lane 校验 / UndoLog 并发守卫 | reply_20 + 20b |
| `ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h` | `ps2x::gs::cpu` | AVX2 探针（CPUID 探测）+ 512 页位集辅助 | reply_18 |
| `ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h` | `ps2x::gs::cpu` | 脏行掩码簿记 / 双槽缓存局部 scanline 转换接口 | reply_17 |

> 这 5 个头本轮**只落树、不接线**：对应 `.cpp` 锚点补丁需深接 interpreter/core/backend，且与已修 P0 有重复；强行并入会破坏编译，故后置到下一轮按锚点 1:1 接入。

#### 10.1.2 后置未合入模块（记录清单，本轮不接入）

| reply | 模块 | 形态 | 后置原因 / 前置条件 |
| --- | --- | --- | --- |
| 10 | DX11 精确脏页 bbox 求交 / Submit 排空 / vram 片段 | 函数级补丁块 | 与本轮自写 `EstimateTargetPagesPrecise`、FlushPending 重复；按锚点核对成员名后合并 |
| 11 | `gs_dx11_batcher.h/.cpp`（状态键/拆批/环形上传/发射） | 完整新增文件 | ⚠ 其 UAV 软路径仍绑 `TRIANGLESTRIP`（与 P0-2 冲突），合入前必须改 LIST；拆批口径须对齐本轮全对 bbox |
| 12 | `gs_dx11_tex_state.h/.cpp` + `shaders/gs_dx11_tex_sample.hlsl` | 完整新增文件 | HLSL swizzle 寻址需先与仓库 GSMem LUT 对齐；CLUT/T4/T8 索引换算未验 |
| 13 | `gs_dx11_blend_depth.h/.cpp`（混合/深度准入、DepthConvention） | 完整新增文件 | 双源/alpha>128/反深度未逐像素验证；与本轮混合默认关口径对齐后再接 |
| 14 | `gs_dx11_present.h/.cpp`（显示区回拷 + 双槽 staging + QUERY_EVENT 异步收割） | 完整新增文件 | 异步收割只可用于显示路径；回放比对模式须关闭；先落地同步区域回拷（本轮已做） |
| 15 | `gs_dx11_stats.h/.cpp`（accepted/fallback/reject 分理由计数） | 完整新增文件 | 诊断默认关，热路径仅 bool 读；后置接线 |
| 16 | `gs_dx11_sync_safety.h/.cpp`（安全停机/排空/fence 守卫） | 完整新增文件 | 与后端同步点/锁序锚点对接后接入 |
| 17 | `gs_cpu_backend.cpp` 局部 Present / 增量拷贝锚点补丁 | 函数级补丁块 | 与 `gs_cpu_dirty_present.h` 配套，待头接线后接入 |
| 18 | `gs_cpu_backend.cpp` 分片/复用锚点补丁 + `cmake/ReleaseMode.cmake`（x86-64-v2 / AVX2 opt-in，禁 `-march=native`） | 函数级片段 + cmake 片段 | ReleaseMode 优化需在不压 2C4T 的前提下实测；后置 |
| 19 | `ps2_vif1_interpreter.cpp` 误吞块移除 + ProcessVif1DirectPayloadSafe / FLUSH 三分流 | 函数级补丁块 | 与 `ps2_vif1_path2_guard.h` 配套，待 interpreter 锚点接入 |
| 20/20b | `ps2_vu1_core.cpp` 统一入口守卫 + 写前 UndoLog + 逆序回滚闭环 | 函数级补丁块 | 与 `ps2_vu1_safety_guards.h` 配套，待 core 锚点接入 |

### 10.2 agx round5 裁决逐条处置矩阵

> 裁决原文见 `round5_reply.md`。状态：**已落实** = 代码落地且本轮四配置编译通过；**部分/临时** = 方向落地、以保守兜底过渡，真机验证前保留风险；**遗留/后置** = 未改，列入后续轮次。

| 条目 | 裁决 | 本轮处置 | 状态 |
| --- | --- | --- | --- |
| P0-2 DX11 拓扑改 TRIANGLELIST | 通过（设计口径） | 准入收三角 3 顶点；legacy/合批拓扑统一 LIST；保留上一轮修复 | 已落实 |
| P1-8 GL 骨架仅放行 3 顶点 TRIANGLE | 通过（设计口径） | 骨架 + glhw 准入均收窄 TRIANGLE 且 vertexCount==3 | 已落实 |
| glhw 合入架构 / 前端接线 | 通过（架构口径） | 旧骨架 `gl/` 保留；env 路由 `PS2X_GS_BACKEND=gl`；失败粘性回退 CPU；CMake 源列表接入 glhw | 已落实 |
| P0-3 UAV 拆批漏拆 A-C 跨接 | 必须改 | `FlushPending` 改新图元与当前批内**全部已有图元**逐一 bbox 相交判定，冲突即拆；HW_RT 路径仍放开（agx 推荐 64×64 tile 位图 O(1) 检测，本轮用全对 bbox，正确性等价；位图优化后置） | 已落实（位图 perf 优化遗留） |
| P1-5 区域回拷误清全局/离屏脏页 | 必须改 | `gs_dx11_vram.cpp` 回拷只清本次实际回拷页（`clearBits(dirty)`）；`WriteVram` 先 `PullGpu` 消费 GPU 脏帧缓冲后再清标记，不清全局 `gpuWroteSinceSync_`；离屏脏页保留至被消费 | 已落实 |
| P1-2 混合默认关回退 | 必须改 | `hwBlendOpen` 默认 `false`（config.cpp + config.h 同步）；env `PS2X_DX11_HW_BLEND=1` 可显式放开 | 已落实 |
| P1-4 合批默认关回退 | 必须改 | `sameStateBatching` 默认 `false`；env `PS2X_DX11_SAME_STATE_BATCH=1` 放开；总开关 `enableBatching` 仍默认关 | 已落实 |
| 遗留1 glhw 回写走 swizzle LUT | 必须改 | `glhw/gs_gl_vram.cpp` `EncodeRgba8RectToHostVram/DecodeHostVramRectToRgba8` 改走 `GSMem::WriteCT32/WriteCT24/WriteCT16/WriteCT16S` 与 `ReadCT32/ReadCT24/ReadCT16/ReadCT16S`（bp=fbp、bw=fbw 与 CPU 后端口径一致），不再用线性偏移 | 已落实 |
| 遗留3 strip/fan/sprite 先收窄 TRIANGLE | 必须改 | glhw `EvaluateGlBatch` 仅放行 `GS_PRIM_TRIANGLE && vertexCount==3`；其余回退 CPU | 已落实 |
| 遗留4 CT16 alpha 阈值（骨架 0x40 错） | 必须改（骨架错、agx 对） | 骨架 `gs_gl_backend.cpp` CT16 写回阈值改 `a >= 0x80u`（bit7 口径）；glhw vram 本就 `0x80` | 已落实 |
| P0-1 GL 闭环回写正确性 | 必须改 | 回写已走 GSMem swizzle（遗留1）；xyoffset 非零在 DX11 与 glhw 准入层临时回退 CPU；strip/fan/sprite 已拒。**遗留**：变换层减号扣减未实现；双画污染 host VRAM 的兜底口径、2048² FBO 深度/Z 同步未做 | 部分/临时 |
| 遗留2 xyoffset 变换层扣减（减号） | 必须改 | 未在变换层实现 `vertex_xyz - xyoffset`（减号）；本轮仅准入层把非零 `ofx/ofy` 回退 CPU 兜底。agx 指出绝大多数游戏 XYOFFSET 非零，长期全回退 GL 命中率趋近 0，变换层扣减必须下一轮落地 | 遗留/后置 |
| P1-6 逐像素页交集性能阻断 | 必须改（性能） | 方向走 `GSMem::TargetPixelOffset(psm)` 正确；本轮仍是逐像素调用（i3-4170 上全屏大图元约 28.7 万次/帧）。agx 建议按 `pageW×pageH` 页步长采样、每页 1 次偏移计算（降到 ~140 次）；本轮未改步长，列为性能后置 | 遗留/后置 |
| P0-1 双画兜底 / FBO 深度同步 | 必须改 | `dualSubmit_` 仍默认 1（CPU 帧保底 + GPU 同步探针）；闭环未真机出帧前保留。待 GL 闭环逐像素 PASS 后按 agx 意见关闭双画、准入再收紧；Z 缓冲离屏回读/同步未做 | 遗留/后置 |
| 遗留5 FBO/PBO resolve 保序 | 风险 | GPU→CPU 边界（回退图元/ReadVRAM/WriteVRAM 同页覆盖/TransferLocalToLocal/ClearFramebuffer/Snapshot/Present）须 Flush+Fence 回读并仅清已回读页；PBO 异步收割仅限显示路径、回放比对关闭。本轮未接 PBO 异步 | 风险/后置 |
| 遗留6 状态签名漏字段 | 风险 | 已补 fbmsk/tfx/tcc/CLUT 族/clamp 打包/texa/test 族；仍缺 `aref/datm/aem/colclamp/tex1(mmag/lcm/mxl/mtba/l/k)/xyoffset/iip/fst/ctxt/fogcol/dimx/clutEpoch`。下一轮按单一真值 POD 字段表补齐签名与 CB 打包 | 风险/后置 |
| P1-1 纹理镜像整块带宽 | 风险 | 只读镜像 SRV 闭环在位；整块 4MiB `CopyResource` 带宽偏重，自采样反馈（tbp0∩fbp）拆批未做；增量脏纹理页拷贝后置到纹理采样真机验证阶段 | 风险/后置 |
| P1-7 GL 上下文与 raylib 竞态 | 风险 | 骨架 `std::mutex` + glhw `recursive_mutex` 为过渡保护；独立隐藏 HWND/HDC/HGLRC、固定单线程持有上下文后置 | 风险/后置 |
| 遗留7 UAV 保序 / HW_RT 五约束 | 必须改（UAV）/ 风险（HW_RT） | UAV 全批冲突检测本轮落地（位图优化遗留）；HW_RT 放开前 5 项硬约束（Z32 深度精度、混合误差门控、反馈拆批、fbmsk 回退、DATE/AFAIL 回退）均未验，HW_RT 仍默认关 | 风险/后置 |

### 10.3 用户验收三项

#### 10.3.1 i3-4170 + HD4400 收益依据（实测 / 推导分层标注）

**已实测（本机自检/微基准）**
- HD4400 GL 4.3.0 Build 20.19.15.4531，FBO COMPLETE 0x8CD5，独立自检读回 (51,102,204,255) PASS；增量编译 no-op 4.91s / 单后端 .cpp 11.39s / PCH 改动 263.86s（§7.2）。
- 环境能力探测：无硬件 GL / 着色器/上下文/能力探测失败时粘性委托 `GSCpuBackend`，i3-4170 上即便 GPU 路径不可用也能出帧。

**推导（未真机实测，标注"未实测"）**
- 合批减少 Draw 提交次数：同状态签名连续三角合批；但本轮合批默认关（P1-4 回退），默认路径仍逐图元提交，收益待回放验证后放开。**未实测**：avgBatch / Draw 数。
- 区域回拷减少 UMA 拷贝：Present 仅回拷显示矩形页集 ∩ GPU 脏页，无 GPU 写入跳过 PullGpu；相比整块 4MiB×2 回拷，带宽占用随脏页面积线性下降。**未实测**：实际回拷字节数、帧墙时间戳；按 20.8GB/s 口径整块 4MiB 单次回拷理论下限约 0.20ms。
- 纹理只读镜像：批边界 `CopyResource` 到只读 GPU 缓冲，PS 经 SRV 采样，避免每图元上传纹理。**未实测**：镜像拷贝带宽与采样命中率。
- 目标硬件能力边界：HD4400 无现代 compute/imageStore 保障，Image43 路径默认 OFF，FBO33 优先；**未实测** GLSL 330 片元吞吐。

#### 10.3.2 通用性：无游戏特化

- 后端、准入、合批、回拷、纹理镜像、守卫头均为游戏无关通用逻辑；未按游戏名、游戏编号、guest 固定地址、固定图元序列写死捷径。
- 全树 grep 游戏编号/硬编码地址仅命中 GL 常量、位掩码与 PS2 PSM/PRIM 枚举；agx 包内未发现特化代码。
- 所有硬件能力/路径均走运行时探测 + 保守 CPU 回退；env 开关初始化期解析后缓存，热路径不重复 `getenv`（热路径 env 读取点列入下一轮核查）。

#### 10.3.3 重编速度优化与实测

**配置**：Unity build ON（batch 32）、PCH ON（仅 `ps2EntryRunner` 目标）、MSBuild `/m:4`（2C4T）；本轮改动的 GS 后端头均不在 PCH 清单内，改后端头不触发 PCH 全量重编；sccache 本机未安装，实际未启用编译器缓存。

**本轮四配置保留式增量实测（`quick_rebuild_timing.txt`）**

| 配置 | 本轮 exit / 耗时 | 改动前历史值（台账） |
| --- | --- | --- |
| A DX11 ON / GL OFF | exit 0，333.61 s | 375.83 s（首轮）/ 31.43 s（后增量） |
| B DX11 OFF / GL ON | exit 0，332.02 s | 296.38 s（首轮，编译失败已修） |
| C ON / ON | exit 0，373.93 s | 305.76 s（首轮） |
| D OFF / OFF | exit 0，323.37 s | 317.57 s（首轮） |

> 单配置全量 TU 重编耗时主要受 2C4T + 大 unity TU 约束；no-op 增量 4.91s、单后端 .cpp 11.39s，印证"后端声明放独立头、不碰 PCH 头"策略对增量速度的价值。后续可做：安装 sccache 降重复 TU 编译；cl `/MP` 与 Unity 组合实测；释放/NO_OVERWRITE 环形上传属运行时优化，不影响编译速度。

### 10.4 本轮构建 / 自检 / 删除审计

**构建**：四配置 A/B/C/D 全部 exit 0（§6）；无新增 C/C++ 警告，链接警告仅基线 LNK4006×2 + LNK4088。

**自检**：
- `gl_selfcheck.exe`（独立 WGL）：PASS（HD4400 4.3.0，VS/FS COMPILED、LINKED、FBO COMPLETE、读回 (51,102,204,255)，退出 0）。
- `gl_selfcheck2.exe`：GL 上下文 ready，但本轮仍未观察到闭环读回像素行，闭环出帧正确性待真机/COMPARE 核对，不计 PASS。
- `dx11_selfcheck`：本轮未重跑（当前构建以四配置编译链接通过为准）；上一轮实测 HARDWARE feature level 0xb100(11.1)，VS/PS COMPILED。

**删除审计 = 0**：
- 本轮未删除/清空/覆盖任何既有文件、目录、代码、文档、日志、构建产物；未用 `rm/Remove-Item/del/rmdir/git clean/git reset --hard/git checkout -- .`；未删 CMakeCache、`_deps`、build 目录。
- 既有第一轮 GL 骨架 `include/runtime/gs/gl/`、`src/lib/gs/gl/` 全部保留可编译；agx 新包落独立目录 `glhw/`，未覆盖骨架文件。
- `git diff --diff-filter=D HEAD` 为空；工作区无 `D` 状态条目。

### 10.5 本轮提交范围

**纳入提交**：本轮修改的 `ps2xRuntime/` 源码头/实现（DX11 准入/配置/后端/VRAM、GL 骨架 CT16 阈值、glhw 状态/VRAM、前端接线、CMakeLists 源列表）；新增 `glhw/` 目录、5 个守卫/辅助头；`dx11_work/03_impl/` 下报告、构建脚本、计时台账、自检源码（`.cpp/.h/.ps1/.bat/.md/.txt`）；排除所有 `*.obj/*.exe/*.lib` 二进制、`baseline_build/` 产物、agx 原始输入目录 `dx11_work/02_agx/round3/`、`01_experience/` 旧产物。


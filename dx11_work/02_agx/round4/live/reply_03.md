生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 查找缺失的代码文件以获取批处理对象
模型输出:
### 结论与前置缺失项说明

**前置阻塞（缺失源码）**：你贴出的 `r3code` 目录下 3 个拟合入源文件均为 `[MISSING FILE]`：
- `r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h`
- `r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp`
- `r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.r11.cpp`

因缺少上述 3 份源码（以及 `gs_dx11_backend.h` / `gs_dx11_config.cpp`），**不能捏造其内部类成员、状态键字段或函数签名**，故无法直接产出 `gs_dx11_batcher.{h,cpp}` 的逐行替换补丁。下面先基于已贴出的 `gs_dx11_backend.cpp`、`gs_dx11_config.h` 及 **i3-4170 / HD 4400 / DDR3-1333 UMA** 硬约束给出完整工程裁决、带宽账本与保序复核，并交付当前可零省略落地的 `gs_dx11_config.h` 完整文件；补贴上述 3 份文件后即可直接产出完整可编译的 `gs_dx11_batcher.{h,cpp}` 与 `gs_dx11_backend.cpp` 合入补丁。

**三项核心裁决**：
1. **STRIP → LIST 与 VB/IB 取舍**：UAV 软路径必须统一改为 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST`。
   - **独立三角形路径**（每图元 `GSPrimitiveBatch` 含 3 个独立顶点，`VsInputCpu = 56B`）：直接 **VB 展开 + `Draw(3 * N, 0)`**，不加 IB（无共享顶点，加 IB 反而多 6B/图元带宽与状态绑定）。
   - **UAV 包围盒实例化路径**（`UavInstanceBox` 每图元 4 角点）：改用 **12B 静态不可变 `R16_UINT` IB `{0,1,2, 2,1,3}` + `DrawIndexedInstanced(6, N, 0, 0, 0)`**（比 `DrawInstanced(6, N, 0, 0)` 少 33% VS 调用，零逐帧上传带宽）；若是非实例化 4 顶点 Quad VB，则用静态 Quad IB + `DrawIndexed(6 * N, 0, 0)`，可省 33.3% UMA 写入带宽（224B vs 336B/图元）。
2. **合入方案选型**：明确选 **② 共存方案**（新增 `GSDx11Config::useBatcherV2 = false`，env `PS2X_DX11_BATCHER_V2`，默认继续走现有 `FlushPending / BindAndDrawGroup`）。不选 ① 完全替换（违背旧路径 kill-switch 与保守默认口径），也不选 ③ 立即抽公共层（在 `batcher` 状态键与 `round3 B4` 48 字段 `DrawStateSig` 对齐前，不应扰动已封板的现有路径）。
3. **保序口径**：改 LIST 只解决跨图元几何桥接（P0-2），**不解决** UAV 同 Draw 内并发像素写竞争；UAV 软路径下**全对 bbox 相交拆批依然必须保留**（可加 `groupBbox` 并集做 $O(1)$ 快筛降 CPU 开销）。HW_RT 跨重叠合批仅在严格满足 OM 独占写、无 RT 读回反馈、且遵守当前仓库 ZMSK/反深度门控前提下成立。

## 1. batcher 改 LIST：展开口径、VB vs IB 取舍与常量换算

### 1.1 STRIP 退化/桥接去除口径
- **旧 STRIP 失败点**：在 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP` 下，相邻图元若直接拼顶点会生成跨图元的错误桥接三角形；即使插 2 个退化桥接顶点，每图元也多占 2 顶点（且奇数索引需额外处理绕序翻转）。
- **LIST 展开口径**：
  - 独立三角形（`GSPrimitiveBatch` 3 顶点）：每图元连续写入 `(v0, v1, v2)` 共 **3 顶点**，彻底删除任何首尾重复桥接顶点；绕序天然固定。
  - UAV 实例化盒（每图元 screen-space bbox 四角点 `0:TL, 1:TR, 2:BL, 3:BR`）：拆为 2 个独立三角形 `(0,1,2)` 与 `(2,1,3)`，绕序一致，无退化三角形。

### 1.2 VB 直接展开 vs IB `DrawIndexed` 硬件取舍（i3-4170 + HD 4400 + DDR3-1333 UMA）

| 子路径形态 | 直接 VB / 无 IB 方案 | 静态不可变 IB 方案 | DDR3-1333 UMA 与 HD 4400 裁决 |
| :--- | :--- | :--- | :--- |
| 独立三角形（`VsInputCpu = 56B`） | `Draw(3*N, 0)`，上传 `168B/图元` | `DrawIndexed(3*N, 0, 0)`，上传 `168B` + IA 读 `6B` IB | **选直接 VB**：3 顶点无复用，IB 纯增带宽与 `IASetIndexBuffer` 开销 |
| 实例化盒（`UavInstanceBox` + SRV/VB 实例流） | `DrawInstanced(6, N, 0, 0)`，VS 跑 6 次/盒，0 VB 增量 | 12B 静态 IB `{0,1,2,2,1,3}` + `DrawIndexedInstanced(6, N, 0, 0, 0)`，VS 跑 4 次/盒 | **选静态 IB + `DrawIndexedInstanced`**：12B 常驻 HD 4400 L1/L3，零逐帧上传，省 33% VS 调用 |
| 非实例化 Quad VB（每盒传 4 个 `VsInputCpu`） | `Draw(6*N, 0)`，上传 `336B/盒` | 静态 Quad IB（256 盒仅 `3072B`，初始化建一次）+ `DrawIndexed(6*N, 0, 0)`，上传 `224B/盒` | **选静态 IB + `DrawIndexed`**：省 33.3%（112B/盒）CPU→UMA 写带宽，且 `256*4=1024 < 65535` 适配 `R16_UINT` |

静态不可变 Quad IB 布局（初始化期一次性创建 `D3D11_USAGE_IMMUTABLE`、`DXGI_FORMAT_R16_UINT`，无需每帧 Map）：
- 实例化盒用单盒 IB：`static constexpr uint16_t kBoxIndices[6] = { 0, 1, 2, 2, 1, 3 };`
- 非实例化 Quad VB 用批次 IB：第 `p` 个图元（`0 <= p < batchMaxPrims`）对应 6 个索引 `{ 4*p+0, 4*p+1, 4*p+2, 4*p+2, 4*p+1, 4*p+3 }`。

### 1.3 LIST 下受影响的常量与换算公式

| 维度 | 旧 STRIP 口径 | 新 LIST 口径 | 备注 / 仓库现状核对 |
| :--- | :--- | :--- | :--- |
| 单三角形顶点数 | `3`（或含桥接 `5`） | `kVertsPerTri = 3u` | 与现有 `FillVertsFromBatch` 一致 |
| 实例化盒每实例顶点/索引数 | `DrawInstanced(4, primCount, 0, 0)` | `DrawIndexedInstanced(6, primCount, 0, 0, 0)`（或无 IB `DrawInstanced(6, primCount, 0, 0)`） | `primCount` 含义不变 |
| 非实例化 Quad 顶点数 / 索引数 | `4*primCount`（或 `6*primCount - 2`） | VB `4*primCount` + IB `6*primCount`（无 IB 则 VB `6*primCount`） | `DrawIndexed(6 * primCount, 0, 0)` |
| 单批图元上限 | `batchMaxPrims`（`[1, 256]`） | `batchMaxPrims`（`[1, 256]`） | `256 * 3 = 768` 顶点（43,008B）；**注意**：当前 `gs_dx11_backend.cpp` 中 `vertexRing_` 初始容量仅 `256u` 顶点（仅够 85 个三角形），批大小超过 85 时会触发环形缓冲不足/失败，合入时需确保容量按 `max(256u, 3u * config_.batchMaxPrims)` 或按 `ringBytes` 预留 |
| Spill 溢出判定条件 | `count >= maxPrims` 或 `ringRemVerts < 4`（或 `< 6`） | `count >= maxPrims` 或 `ringRemVerts < vertsPerPrim`（三角形 `< 3u`，索引 Quad `< 4u`，直展 Quad `< 6u`） | 溢出时先 flush 当前批，再追加新图元，严禁半截拆图元 |

## 2. 与现有 `FlushPending / BindAndDrawGroup` 的评估与共存合入方案

### 2.1 重叠评估与待核对清单
基于已贴出的 `gs_dx11_backend.cpp`，现有路径已经具备以下能力：
- **状态键**：`DrawStateSig` 已在 round2-fix P1-3 与 round3 B4 补齐至 **48 字段**（帧/深目标、TEX0 全族、CLAMP 打包、TEXA、TEX1 全族、ALPHA、PRIM/FLAGS、SCISSOR、TEST 全族含 `aref/datm`、`date/pabe/fba/dthe/fge/aa1/scanmsk/colclamp/xyoffset/fog/dimx/ctxt`）。`LoadClut` 入口直接调用 `FlushPending()`，已满足“禁止跨 CLUT 合批”。
- **拆批规则**：同状态签名连续合批；`!enableHwRt` 时对批内全部已入队图元做全对 `bboxIntersects` 冲突检测；`enableHwRt` 时不按重叠拆批。
- **批边界排空**：`batchFlushDrain`（默认 ON）在 `FlushPending()` 入口一次性完成 `cpu_->Flush() + Sync(Finish) + vram_->PushGpu() + CopyTextureMirror()`。
- **现有路径两处需关注点**（实测前应一并排查）：
  1. `BindAndDrawGroup()` 调 `FillCbFromBatch(cb, first.batch, first.bbox, clutSlotCursor_)`，仅写入 `first.bbox`；若 `gs_uav_ps.hlsl` 使用 `cb.bbox` 做像素裁剪，合批中第 2..N 个图元会被错误裁掉（若已改用每图元/VS 属性则无此问题，合入 V2 时需与 HLSL 对照确认）。
  2. `Submit()` 在 `enableBatching == true && sameStateBatch
WebChannel 会话已建立并关闭 (SID=pwKjSl...AugA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_45ea3629a803de26 requestId=r_e2ef5fe7b76a64f6 responseId=rc_4a05bb488cf7baae
生成遥测: 出 2.2K tok · 解码 19.3 t/s (峰值 89) · 端到端 9.3 t/s · 首字 84.8s · 总 242.4s

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 审查 DX11 后端修复及 AGX GL 后端集成
[Agent 状态] 评估 P0 及 P1 修复方案及合规性
[Agent 状态] 核查 AGX GL 后端集成架构
[Agent 状态] 分析遗留问题并提供修改建议
[思考] 检查您的代码库等待源码验证实现细节
WebChannel 会话已建立并关闭 (SID=VJyiwU...axQQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d2658121728f1684 requestId=r_7bcbb054395283a4 responseId=rc_fc4aa58e437e765b
模型输出:
**审查前提说明**：当前会话未挂载本轮源码或 `git diff`，以下逐条裁决（**通过 / 风险 / 必须改**）严格基于你提供的改动说明、PS2 GS 硬件规范、D3D11 / OpenGL 4.3 规范及目标硬件（i3-4170 + HD 4400 GL 4.3 + DDR3-1333 UMA 20.8 GB/s）约束给出；所有具体行号标为**「待源码核验」**，不编造行号或实测指标。

---

### 一、本轮自写修复逐条裁决（P0 / P1）

#### P0 项

1. **P0-1（GL 闭环 + 默认双画）→ 必须改**
   - **位置**：`src/lib/gs/gl/gs_gl_backend.cpp`（`Submit` / `FlushPendingGl` / `Present` / FBO 回写函数，行号待源码核验）
   - **问题**：
     1. **双画与回写冲突**：在 `xyoffset` 未修（遗留 2）且 `CT16` alpha 阈值写错（遗留 4）的前提下，若 `PS2X_GL_DUAL_SUBMIT=1` 同时执行 `cpu_->Submit` 和 GL FBO 读回写 `host VRAM`，**GL 的错位/错 alpha 写回会直接覆盖掉 CPU 算对的像素**，起不到兜底作用。
     2. **2048² FBO 显存与深度缺口**：单张 RGBA8 2048² 占 16 MB UMA 内存；若只回写颜色不回写/同步 Z 缓冲，非 `ALWAYS` 深度测试图元会与 CPU 深度失步。
   - **修复建议**：默认关闭 GL 光栅（`PS2X_GL_GPU_RASTER=0`），或将 `PS2X_GL_DUAL_SUBMIT=1` 改为「GL 写入影子缓冲仅做逐像素比对，不写回 `host VRAM`」；所有 GPU→CPU 边界（回退图元/`ReadVRAM`/`ClearFramebuffer`/`Present`）统一触发脏区回读，且 `glReadPixels` 严格裁剪到脏区而非整张 2048²。

2. **P0-2（DX11 拓扑改 `TRIANGLELIST`）→ 通过（设计口径，行号待源码核验）**
   - **位置**：DX11 准入与绘制函数（`gs_dx11_backend.cpp`，行号待源码核验）
   - **结论**：收窄到 `vertexCount == 3 && TRIANGLE`、3 顶点/图元、legacy `Draw(3)` 与合批 `Draw(3*n)` 统一 `TRIANGLELIST`，已根治 `TRIANGLESTRIP` 跨接三角形。
   - **补充核验点**：确认 `IIP=0`（Flat Shading）时是否已将 PS2 末顶点 `v[2]` 颜色复制到 `v[0]`（DX11 `nointerpolation` 默认取首顶点）。

3. **P0-3（UAV 软路径相邻 bbox 相交拆批）→ 必须改**
   - **位置**：DX11 合批入队/拆批逻辑（`gs_dx11_backend.cpp` `Submit`/`FlushPending`，行号待源码核验）
   - **问题**：**仅比较「相邻 bbox」存在必现漏拆 bug**。若图元 A、C 重叠而中间夹了不重叠的图元 B（`A∩B=∅`、`B∩C=∅`、`A∩C≠∅`），A 与 C 会被并入同一次 `Draw()`；HD 4400（Haswell Gen7.5）不支持 D3D11.3 ROV，UAV 像素着色器对重叠像素无写序保证，必现竞争花屏。
   - **修复建议**：改为判断**当前图元 bbox（加 ±1px 亚像素保护边）与批内所有已有图元是否重叠**。推荐用 64×64 tile 位图（如覆盖 1024×512 仅 2 个 `uint64_t`）做 $O(1)$ 位与冲突检测，避免遍历开销且零漏拆。

#### P1 项

4. **P1-1（纹理镜像 `texBuf_/texSrv_`）→ 风险**
   - **位置**：DX11 VRAM 与绘制绑定（`vram` / `gs_dx11_backend.cpp` `CopyTextureMirror`，行号待源码核验）
   - **问题**：若批边界无条件调用 `CopyTextureMirror()` 整块拷贝 4 MB VRAM，每次批边界吃掉 8 MB UMA 带宽（20.8 GB/s 下每帧 50 批即打满总线）；且未提及 `tbp0 ∩ fbp`（渲染目标自采样反馈）拆批。
   - **修复建议**：仅在批次含 `tme == 1` 且纹理页/CLUT 页自上次镜像同步后有写入时，用 `CopySubresourceRegion` 增量同步脏纹理页；`tbp0` 与当前 `fbp` 页集相交时强制拆批刷新镜像；`enableClutSample` 默认 OFF 保持不变。

5. **P1-2（`hwBlendOpen` 默认 ON）→ 必须改**
   - **位置**：DX11 配置默认值（`config` / `gs_dx11_backend.cpp`，行号待源码核验）
   - **问题**：直接违反「默认值保守」硬约束——你们自检口径已明确「混合/双源未逐像素验证」，此时把混合门默认打开会引入未验证的混合色偏（`alpha > 0x80`、`INV_SRC_ALPHA`、`PABE`、`FBA`、`COLCLAMP`）。
   - **修复建议**：`hwBlendOpen` 默认值改回 **`false`（OFF）**，经 fallback+replay 逐像素验证通过后再通过开关放开。

6. **P1-3（`DrawStateSig` 补齐）→ 风险**
   - **位置**：DX11 状态签名与 CB 打包（`regs` / `gs_dx11_backend.cpp`，行号待源码核验）
   - **结论**：补齐 `fbmsk`/`tfx`/`tcc`/CLUT 族/`uint64_t` clamp 等方向正确，但仍有漏项（详见第三节遗留 6）。

7. **P1-4（合批接线，`sameStateBatching` 默认 true）→ 风险**
   - **位置**：DX11 `config` / `Submit`（行号待源码核验）
   - **问题**：改为「两个开关都关才排空」且 `sameStateBatching` 默认 `true`，导致**默认即开启合批**；在 P0-3（相邻 bbox 漏拆）未修复且未真机验证前，默认路径存在 UAV 乱序风险。
   - **修复建议**：在 P0-3 修复并过回放验证前，合批总开关默认 **`false`**；并将两开关收敛为单一枚举（如 `Off` / `SameState`）消除语义歧义。

8. **P1-5（区域回拷与清 `gpuWroteSinceSync_`）→ 必须改**
   - **位置**：DX11 `Present` / `ReadVram` / `WriteVram` / `Snapshot`（`gs_dx11_backend.cpp`、`vram`，行号待源码核验）
   - **问题**：
     1. **`WriteVram` 后清 `gpuWroteSinceSync_` 是严重逻辑错**：`WriteVram` 往往只写宿主纹理区（`tbp0`），并未回读 GPU 脏帧缓冲（`fbp`）。若直接清零全局 `gpuWroteSinceSync_`，后续 `Present` 会误判无 GPU 写入而跳过回拷，导致整帧丢画。
     2. **`Present` 交集回拷若清全量脏位同样丢离屏 RT**：只回拷 `displayPages ∩ gpuDirty` 时，只能清**交集页**的 `gpuDirty`；离屏渲染目标的脏页必须保留，直至被 `PullGpu()` 或后续 `Present` 消费。
   - **修复建议**：`WriteVram` 仅清除**被写入页**的 `gpuDirty`（并标 `HostNewer`），绝不清全局 `gpuWroteSinceSync_`；`PullGpuMasked` 仅清除实际回读页的 `gpuDirty`，只有当所有 `gpuDirty` 位归零时才清 `gpuWroteSinceSync_`。

9. **P1-6（`EstimateTargetPagesPrecise` 逐像素求页交集）→ 必须改（性能阻断）**
   - **位置**：DX11 页映射模块（`pages` `EstimateTargetPagesPrecise`，行号待源码核验）
   - **问题**：用 `GSMem::TargetPixelOffset(psm)` 走 swizzle 方向完全正确，但**「逐像素」遍历在 i3-4170 上是性能灾难**——一个 640×448 全屏图元要调用约 **28.7 万次**偏移计算，每帧几十个大图元就能把双核 CPU 打满。
   - **修复建议**：PS2 GS 页在像素空间是规整矩形（`CT32/CT24/Z32/Z24` 为 **64×32**，`CT16/CT16S/Z16/Z16S` 为 **64×64**，`T8` 为 **128×64**，`T4` 为 **128×128**）。将循环步长改为按 `pageW` / `pageH` 跳跃（外加右边界 `xMax`、下边界 `yMax` 补采样一次），每页只调用 1 次 `TargetPixelOffset`：640×448 从 28.7 万次降到 **~140 次**，提速约 2000 倍且页集合 100% 等价。

10. **P1-7（GL `glMutex_` 包住 MakeCurrent→GL→ReleaseCurrent）→ 风险**
    - **位置**：`src/lib/gs/gl/gs_gl_backend.cpp`（行号待源码核验）
    - **问题**：若 GL 后端与 raylib 共用窗口 `HDC`，主线程 raylib 不会拿 `glMutex_`，仍存在 WGL 上下文竞态；即便用了独立隐藏窗口，Intel `ig75icd64.dll` 每次 flush 反复 `wglMakeCurrent`/`ReleaseCurrent` 开销也很大。
    - **修复建议**：核实是否使用完全独立的隐藏 `HWND`/`HDC`/`HGLRC`；若热路径频繁切换上下文，建议固定单线程持有上下文。

11. **P1-8（GL 骨架仅放行 3 顶点 TRIANGLE）→ 通过（设计口径，行号待源码核验）**
    - **位置**：`src/lib/gs/gl/gs_gl_backend.cpp` 准入判断（行号待源码核验）
    - **结论**：有效封堵 `POINT`/`LINE`/`SPRITE` 越界读 UB。

---

### 二、agx GL 包合入（`glhw/`）与 7 项已知遗留逐条裁决

- **合入结构与前端接线**（`gs_frontend.cpp`、`include/runtime/gs/glhw/`、`src/lib/gs/glhw/`）→ **通过（架构口径，行号待源码核验）**
  - 保留旧骨架 `gl/`、env 路由 `PS2X_GS_BACKEND=gl`、失败粘性回退 `GSCpuBackend` 均符合约束；需注意 CMake `ON/ON` 构建下确认 `gl/` 与 `glhw/` 无同名全局符号/宏冲突。

- **遗留 1（agx GL 回写 swizzle：`gs_gl_vram.cpp` 线性偏移）→ 必须改**
  - **结论**：**必须改走 `GSMem::TargetPixelOffset`**。PS2 VRAM 非线性布局，线性偏移会错写像素且漏标脏页。
  - **修复建议**：`src/lib/gs/glhw/gs_gl_vram.cpp`（回写与标脏函数）——像素回写走 `GSMem::TargetPixelOffset(psm)`（或 `GSMem::WriteCT32/...`），脏页计算按 P1-6 的页步长（`pageW × pageH`）采样 `TargetPixelOffset`。

- **遗留 2（`xyoffset` 未叠加）→ 必须改**
  - **结论**：**必须在变换层正确扣减 `xyoffset`，不能仅靠「非零 xyoffset 回退 CPU」**。绝大多数 PS2 游戏都将 `XYOFFSET` 设为非零（典型为 `(2048 - W/2) << 4`），若非零全回退则 GL 命中率几乎为 0%。
  - **特别注意符号**：PS2 屏幕坐标是 **`vertex_xyz - xyoffset`**（减去而非加上！请核对你们入队前的顶点是否已减过 `xyoffset`）。
  - **修复建议**：`gs_gl_backend.cpp` 与 `src/lib/gs/glhw/` 顶点打包/VS 变换处统一按 `GSCpuBackend` 口径扣减 `context.xyoffset`；未完成前才在准入层临时回退。

- **遗留 3（agx `EvaluateGlBatch` 的 strip/fan/sprite 展开）→ 必须改（先收窄）**
  - **结论**：在真机逐像素验证闭环前，**应收窄到仅放行 `TRIANGLE`（`vertexCount == 3`）**。
  - **原因**：`TRISTRIP` 有奇偶缠绕翻转与 Flat 末顶点语义；`TRIFAN` 各子三角形 Flat 取各自末顶点 `v[i]`；`SPRITE`（2 顶点）展开为 2 三角形时，颜色、Z、雾化值必须全部取第 2 顶点 `v[1]` 且不受背面剔除影响。待基础 `TRIANGLE` 逐像素 PASS 后，再在 CPU 端按上述精确规则展开为 `TRIANGLELIST` 逐步放开。

- **遗留 4（CT16 alpha 阈值：agx `a>=0x80` vs 骨架 `a>=0x40`）→ 必须改（骨架错、agx 对）**
  - **结论**：**agx 的 `a >= 0x80` 与 PS2 硬件一致；骨架的 `a >= 0x40` 必须改掉**。
  - **依据**：PS2 GS 写入 `PSMCT16`/`PSMCT16S`（RGBA5551）时，bit 15 直接取 8-bit Alpha 的 **bit 7**（`(a >> 7) & 1`，即 `a >= 0x80`），`FBA.FBA == 1` 时强制置 1。`0x40` 是把 `0x80`（100%）折半当 50% 的常见误写。
  - **修复建议**：`src/lib/gs/gl/gs_gl_backend.cpp` CT16 写回处改为 `a >= 0x80`（并尊重 `FBA`）。

- **遗留 5（闭环验证与 agx FBO/PBO resolve 保序）→ 风险**
  - **结论**：凡触发 GPU→CPU 边界（帧内 CPU 回退图元、`ReadVRAM`、`WriteVRAM` 同页覆盖、`TransferLocalToLocal`、`ClearFramebuffer`、`SnapshotVram`、`Present`），必须同步 `Flush` + `Fence`/回读 + 按 `GSMem` swizzle 写回 host VRAM，并**仅清除已回读页的 `gpuDirty`**。PBO 异步延迟收割只可用于可容忍帧延迟的显示路径（且在回放比对模式下必须关闭），严禁用于帧内 CPU 回退同步。

- **遗留 6（DX11 `DrawStateSig` 仍漏字段）→ 风险**
  - **结论**：**确实仍有漏项**。对照你的清单，仍需补齐：
    - `test.aref`（Alpha 测试阈值）与 `test.datm`（目标 Alpha 测试模式）；
    - `texa.aem`（透明扩张模式）；
    - `colclamp`（饱和 vs 回绕）；
    - `tex1` 其余位（`mmag`/`lcm`/`mxl`/`mtba`/`l`/`k`）；
    - `xyoffset`（若走 CB）、`prim.iip`/`fst`/`ctxt`、`fogcol`、`dimx`；
    - **`clutEpoch`（CLUT 失效序号）**：当 `TEX0.CLD != 0` 或 `WriteVRAM` 命中 `cbp` 区域时递增并入键，防止同 `cbp` 不同 CLUT 内容被误并批。

- **遗留 7（UAV 保序 & HW_RT 放开约束）→ 必须改（UAV）/ 风险（HW_RT）**
  - **UAV 软路径**：相邻 bbox 拆批不足以保序（见 P0-3），必须升级为全批冲突检测（tile 位图）。
  - **HW_RT 放开前必须满足的 5 项硬约束**：
    1. **深度精度与语义**：PS2 反深度（`GEQUAL`/`GREATER`）下 `PSMZ32` 不可无损塞入 `D32F`（仅 24 位尾数），`Z32` 需门控回退或走软深度；
    2. **混合误差门控**：双源混合、`alpha > 0x80`、`PABE`、`FBA`、`ALPHA.FIX`、`COLCLAMP` 逐像素对比通过；
    3. **反馈拆批**：`tbp0` 与 `fbp` 页集重叠时强制拆批并 Resolve；
    4. **按位 `fbmsk` 回退**：DX11 OM 仅支持 4-bit 通道掩码，非整通道位掩码必须回退 UAV/CPU；
    5. **`DATE` 与 `AFAIL` 回退**：如 `AFAIL=RGB_ONLY`/`ZB_ONLY` 等 OM 无法原生表达的组合必须回退。

---

### 三、编译/自检口径与优先级建议

- **四配置编译 + HD 4400 FBO 读回 PASS**：仅证明环境与接口可编可跑，**不构成渲染正确性放行**；后续所有逐像素对比必须以 **CPU fallback + 确定性 replay** 为真值基线（严禁拿 Fast VU 当基线）。
- **本轮合入前必须先修的 6 项（阻断级）**：
  1. `P0-3`：DX11 UAV 拆批改全批 tile 位图冲突检测；
  2. `P1-6`：DX11 `EstimateTargetPagesPrecise` 改按页步长 `pageW × pageH` 采样，消除 i3-4170 逐像素 CPU 灾难；
  3. `P1-5`：修复 `WriteVram` 误清全局 `gpuWroteSinceSync_` 及 `PullGpuMasked` 仅清交集脏页；
  4. `P1-2` + `P1-4`：`hwBlendOpen` 与合批总开关恢复默认 `false`（保守默认）；
  5. `P0-1` + `遗留 2/4`：GL 骨架修正 `CT16` 为 `a >= 0x80`、正确扣减 `xyoffset`、关闭会污染 host VRAM 的默认双画回写；
  6. `遗留 1/3`：`glhw/gs_gl_vram.cpp` 改走 `GSMem::TargetPixelOffset`，`EvaluateGlBatch` 暂收窄至 `TRIANGLE`。

如需我把上述条目升级为带确切 `file:line` 的逐行终审，贴出对应文件改动片段即可直接核验。
生成遥测: 出 3.9K tok · 端到端 5.6 t/s · 首字 698.2s · 总 686.8s

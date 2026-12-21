生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 复核 PS2 代码变更与审查报告结论
[Agent 状态] 逐条复核 P0 与 P1 审查结论
[思考] 审查针对本地独立审查报告的代码提交
模型输出:
**审查前提声明**：当前会话未挂载仓库或 `git show 2b2814b` 源码，因此所有涉及代码实态的条目均标为**「待实测 / 未验证（当前会话无源码）」**，不编造行号、实测数据或 FPS，亦不对任何条目标记「通过」。以下复核基于 PS2 GS 硬件语义、D3D11 / OpenGL 4.3 规范及目标平台（i3-4170 + HD 4400 GL 4.3 + DDR3-1333 UMA 20.8 GB/s）约束，对本地独立审查报告的**结论逻辑、定级合理性与修法可行性**逐条核验，并补充其遗漏项。

### 一、逐条复核（P0 / P1 / P2）

#### P0 项

1. **P0-1：GL GPU 图元不回写 host VRAM，Present 取 CPU 帧 → GPU 图元丢失**
   - **复核结论**：状态 **「待实测 / 未验证」**；问题定性**确认**，但**反驳/修正独立报告的三条修法候选**。
   - **反驳与修正**：
     - **反驳「`imageStore` 直写 host 映射 buffer」**：OpenGL 4.3 核心规范中 `imageStore` 只能写纹理/缓冲纹理（`GL_TEXTURE_BUFFER`），不能直接等价于 host 映射指针零同步落盘；持久映射 `GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT`（`ARB_buffer_storage`）是 **OpenGL 4.4 核心**（4.3 下仅扩展，HD 4400 驱动 20.19.15.4531 必须运行时能力探测，不可硬依赖）。更重要的是，`imageStore` 绕过固定管线 ROP，会失去硬件深度测试与混合，反而把 DX11 UAV 的无序写竞争（P0-3）复制到 GL 端。
     - **修正「FBO 离屏纹理读回」**：仅在 `Present` 做 `glReadPixels`/PBO 回写不够。只要帧内出现回退 CPU 的图元（如 `tme=1`/`abe=1`）、`ReadVRAM`、`ClearFramebuffer` 或本地传输，就必须在 GPU→CPU 切换点同步回写脏页，否则会与 CPU 写入互相覆盖；且 HD 4400 UMA 带宽仅 20.8 GB/s，整帧同步 `glReadPixels` + raylib 上传会造成双倍带宽拷贝。
     - **反驳「闭环前双画兜底」**：GL 画一遍、`cpu_->Submit` 再画一遍属于纯负优化（多花驱动与核显带宽却无画面收益）。闭环未完成前，默认 OFF 且未启用回写时应直接走 CPU 路径，而非双画。
   - **修改建议**：`src/lib/gs/gl/gs_gl_backend.cpp`（`Submit` / `FlushPendingGl` / `Present` / `PullGpu`）——建立与 DX11 同构的离屏 FBO + 脏页回读（`PullGpu`）并在所有 GPU→CPU 边界触发；在 FBO 回写与脏页一致性闭环前，禁止 GL 准入放行图元。

2. **P0-2：DX11 合批 `TRIANGLESTRIP` 跨图元跨接三角形**
   - **复核结论**：状态 **「待实测 / 未验证」**；机理**确认**，**修正修法优先级**。
   - **机理补充**：若每三角形塞 4 槽 `(v0, v1, v2, v2)` 并绑定 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP`，跨图元边界生成的 `(v2, v2, next_v0)` 虽退化，但紧随其后的 **`(v2, next_v0, next_v1)` 是非退化杂散跨接三角形**。`TRIANGLESTRIP` 真正断带需要插 2 个退化点（重复上尾 + 重复下头，并注意缠绕奇偶翻转），既浪费顶点带宽又易引入背面剔除/缠绕 bug。
   - **修改建议**：DX11 后端批处理与绘制函数（如 `BindAndDrawBatch` / `AppendPrim` 及顶点打包结构）——统一改用 `D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST`，每个独立三角形严格 3 顶点（比 4 槽省 25% 顶点缓冲流量），`TRISTRIP`/`TRIFAN` 在 CPU 端展开为 3 顶点三角形序列，合批与 legacy 路径共用同一顶点布局与拓扑口径。

3. **P0-3：UAV 软路径合批未做 bbox 冲突拆批**
   - **复核结论**：状态 **「待实测 / 未验证」**；根因**确认**，但**反驳独立报告修法中的「相邻 bbox 相交即拆批」**。
   - **反驳与硬件证据**：
     - Intel Haswell HD 4400（Gen7.5）**不支持 D3D11.3 ROV（Rasterizer Ordered Views）**（ROV 需 Gen8+ / Skylake 起），因此 UAV 像素着色器写 `RWByteAddressBuffer` 在同一次 `Draw` 内对重叠像素完全无写序保证，重叠图元必须拆批。
     - **「仅判相邻 bbox」存在漏拆 bug**：若批内有图元 A、B、C，A 与 B 不相交、B 与 C 不相交、但 A 与 C 相交，仅比相邻项会把 A 与 C 误并进同一 `Draw`，造成 UAV 写竞争。
   - **修改建议**：DX11 合批入队/拆批函数（`Submit` / `FlushPending`）——改为判断**当前图元 bbox（含 `XYOFFSET`、scissor 裁剪后并加 ±1px 亚像素保护边）与当前批内全部已有图元是否冲突**；实现上可用轻量 64×64 tile 位图（如覆盖 1024×512 仅需 2 个 `uint64_t`）做 $O(1)$ 位与冲突检测，既精确无漏拆又适合 i3-4170 缓存。

#### P1 项

4. **P1-1：纹理采样根因未修（`t0`/`t1` SRV 恒空、CLUT 未上传）**
   - **复核结论**：状态 **「待实测 / 未验证」**；缺口**确认**，**修正最小闭环中的带宽方案**。
   - **修正**：在 HD 4400（20.8 GB/s DDR3-1333 UMA）上，每次 flush 前对整块 4 MB VRAM 做 `CopyResource` 到 SRV 镜像，单次 flush 就消耗 8 MB 带宽，每帧 50 次 flush 即打满内存总线。
   - **修改建议**：DX11 VRAM 管理与绘制绑定（`vram` / `BindAndDrawBatch` / `gs_uav_ps.hlsl`）——仅在纹理页（`tbp0/tbw/tw/th/psm` 与 `cbp`）自上次镜像同步后被写脏时，用 `CopySubresourceRegion` 增量拷贝**脏纹理页**到只读 `StructuredBuffer<uint>` SRV 镜像；同时拦截自引用反馈（`tbp0` 页集与当前 `fbp` 页集相交时强制拆批并同步镜像）；CLUT 单独上传并核对 `CSM1/CSM2`、`TFX`、`TCC`、`TEXA(TA0/AEM/TA1)`、`FST(STQ vs UV)` 与双线性 `-0.5` 半纹素偏移。

5. **P1-2：混合门默认关**
   - **复核结论**：状态 **「待实测 / 未验证」**；保守默认关**确认**，但**修正独立报告对路径的混淆**。
   - **修正**：独立报告把 `mapBlend` / 双源混合 / `alpha > 128` / `INV_SRC_ALPHA` 非线性偏差直接套在当前后端上，**混淆了 UAV 软路径与 HW_RT OM 混合路径**。在 UAV 软路径的 HLSL 中，混合是直接读取目标像素并用整数执行 PS2 公式 $((A - B) \times C) \gg 7 + D$，不存在 DX11 OM 归一化 `[0,1]` 截断或 `alpha > 128` 翻倍非线性问题；该问题仅存在于未来或并存的 **HW_RT 固定管线 OM 混合路径**。
   - **修改建议**：DX11 准入函数与 PS 着色器——明确区分 UAV 软路径与 HW_RT 路径的混合开关；UAV 路径补齐精确整数混合公式（含 `PABE`、`FBA`、`ALPHA.FIX`、`COLCLAMP`）后通过逐像素回放对比再开门；HW_RT 路径才需单独验证双源混合与 `alpha > 128` 误差边界。

6. **P1-3：合批状态签名不完备**
   - **复核结论**：状态 **「待实测 / 未验证」**；风险**确认**，并**补充报告漏列的关键状态位**。
   - **补充遗漏字段**：除独立报告已列的 `frame.fbmsk`、`tfx/tcc`、CLUT 族、`clamp`、`texa.ta0/ta1`、`date/pabe/fba/dthe/fge/aa1/scanmsk` 外，报告还漏掉了以下会直接改变光栅结果的寄存器字段：
     - `test.aref`（报告列了 `ate/atst/afail` 却漏了阈值 `aref`）与 `test.datm`（与 `date` 成对）；
     - `xyoffset`（`ofx/ofy`，若未在 CPU 入队前扣减而由 CB 传入）；
     - `prim.ctxt`（Context 1/2）、`prim.iip`（Gouraud vs Flat）、`prim.fst`（STQ vs UV）、`prim.tme`、`prim.abe`；
     - `texa.aem`、`colclamp`、`fogcol`、`dimx`（抖动矩阵）、`alpha` 五元组 `(a, b, c, d, fix)` 及 `tex1` 的 `lcm/mxl/mmag/mtba/l/k`、`miptbp1/2`。
   - **修改建议**：DX11 寄存器/批状态头（`regs` / `gs_dx11_backend`）——定义单一真值 POD 结构体 `GsBatchStateKey`（零初始化并加 `static_assert(std::has_unique_object_representations_v<...>)`），合批签名比较与 Constant Buffer 打包共用同一字段表，防止放宽准入门时遗漏。

7. **P1-4：合批开关接线不一致**
   - **复核结论**：状态 **「待实测 / 未验证」**；逻辑风险**确认**。
   - **修改建议**：DX11 配置加载与 `Submit`（`config` / `gs_dx11_backend.cpp`）——保留默认关闭的保守策略，将 `enableBatching` 与 `sameStateBatching` 收敛为单一层级（如 `PS2X_GS_DX11_BATCH_MODE=off|same_state`，或明确 `enableBatching` 为总闸、总闸关闭时不误导性开启子开关），初始化时打一条生效配置日志并暴露 `avgBatch` / `drawCalls` 统计。

8. **P1-5：Present 回拷是脏页子集而非显示区域子集**
   - **复核结论**：状态 **「待实测 / 未验证」**；性能瓶颈**确认**，但**反驳盲目按显示矩形裁剪后清脏位**。
   - **反驳与风险**：若游戏渲染到了离屏 Render Target（或双缓冲的另一帧 `fbp`），其 GPU 脏页不在当前 `display1/display2` 矩形内。如果 `Present` 只回拷 `gpuDirty ∩ displayPages` 却清除了全部 `gpuDirty` 位，下一帧切显示缓冲或 CPU 回退读取该离屏缓冲时就会**丢画面/读到旧数据**。
   - **修改建议**：DX11 `Present` / `vram` 回读函数——只回拷 `gpuDirty ∩ displayPages` 时，**必须只清除实际被回拷页的 `gpuDirty` 标记**，保留离屏脏页直至 `PullGpu()` 或后续 `Present` 消费；同步 `Map(READ, 0)` 在 UMA 上可做可选的 2-slot Staging + `D3D11_QUERY_EVENT` 异步收割（默认在回放校验模式下关闭以保证帧严格对齐），帧墙时间戳固定记录在收割完成之后。

9. **P1-6：脏页公式沿用线性占位地址，未走 PS2 块 swizzle**
   - **复核结论**：状态 **「待实测 / 未验证」**；**高危根因确认**（应视为 P0/P1 边界项，只要启用页级增量回拷，漏标即花屏）。
   - **修改建议**：DX11 页映射模块（`pages`）——移除线性占位估算，直接复用或同构实现 `GSCpuBackend` 的 PS2 页级地址映射（按 `PSM` 确定页像素尺寸：`CT32/CT24/Z32/Z24` 为 64×32，`CT16/CT16S/Z16/Z16S` 为 64×64，`T8` 为 128×64，`T4` 为 128×128），按 bbox 覆盖的 `(page_x, page_y)` 遍历标脏并对 4 MB VRAM 做 `& 0x1FF` 回绕；颜色缓冲与 Z 缓冲分别按各自的 `fbp/fbw/psm`、`zbp/fbw/zpsm` 计算。

10. **P1-7：GL `MakeCurrent`/`ReleaseCurrent` 无线程互斥**
    - **复核结论**：状态 **「待实测 / 未验证」**；并发隐患**确认**，且**比独立报告所述更严重**。
    - **补充根因**：Windows WGL 下即使在 `gs_gl_backend.cpp` 内部加互斥锁，**raylib 主线程调用 OpenGL 时并不会拿这把锁**。若 GL 后端复用了 raylib 的窗口 `HDC` 或在异步线程切换上下文，会与主线程 `EndDrawing`/`SwapBuffers` 竞态，在 Intel `ig75icd64.dll` 上极易触发静默 GL 错误或直接崩溃；此外，Intel WGL 驱动每次 flush 频繁 `wglMakeCurrent` 开销极大。
    - **修改建议**：`src/lib/gs/gl/gs_gl_backend.cpp`（上下文初始化与绘制入口）——为 GL 后端创建**完全独立的隐藏窗口（独立 `HWND`/`HDC`/`HGLRC`）**，与 raylib 上下文彻底隔离；并将所有 GL 调用固定到单一专用线程（或由单线程持有上下文+互斥锁保护），消除跨线程 `wglMakeCurrent` 抢占。

11. **P1-8：GL 准入未校验图元类型/顶点数**
    - **复核结论**：状态 **「待实测 / 未验证」**；**确认**（含越界读 UB 风险）。
    - **修改建议**：`src/lib/gs/gl/gs_gl_backend.cpp`（准入判断函数）——改为显式白名单：先校验 `prim.type` 与 `vertexCount`（例如仅放行 `TRIANGLE` 且 `vertexCount == 3`）；若后续支持 `SPRITE`（`vertexCount == 2`），需按 PS2 语义展开为 2 个三角形并取第 2 顶点（`v[1]`）的颜色与 Z 值。

#### P2 项复核

- **GL 未应用 scissor / xyoffset / 视口校正**：**反驳定级——不应归为 P2，应提级为 P0！** PS2 GS 顶点为 12.4 定点坐标且普遍带有 `XYOFFSET`（典型值 `2048 << 4`），若 GL 不扣减 `XYOFFSET` 且未正确映射视口与 `SCISSOR`，三角形会整体落出 NDC `[-1, 1]` 导致全黑/严重偏移，或越界污染相邻帧缓冲区域。需在 `gs_gl_backend.cpp`（顶点打包与状态设置）中强制应用 `XYOFFSET`、视口变换与 `glScissor`（注意 OpenGL 原点在左下角，需做 Y 轴翻转）。
- **GLSL 330 与 checklist 430 口径偏差**：**待实测 / 未验证**。若当前 GL 仅用基础 VS+FS，`#version 330 core` 在 HD 4400（GL 4.3）上完全合法且兼容性更好；若计划引入 SSBO/compute，再升 `#version 430 core`。修改建议：统一文档 checklist 与着色器版本声明，按实际特性需求定口径。
- **部分读回路径未清 `gpuWroteSinceSync_`** ：**待实测 / 未验证**。若命中 `Present`/`ReadVRAM`/回退热路径，会触发重复 GPU→CPU 回拷，拖垮 UMA 带宽；建议提级为 P1，在所有完整 `PullGpu()` 成功后统一清零对应标志。
- **GL VBO 每 flush `glBufferData` 全量重传**：**待实测 / 未验证**。Intel WGL 下每帧高频 `glBufferData` 重新分配会引发驱动同步卡顿；建议改为预分配固定容量环形 VBO，采用 `glBufferSubData` 或 `glMapBufferRange(GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT)` + 回绕时 orphaning（`glBufferData(target, cap, nullptr, GL_STREAM_DRAW)`）。
- **UploadFrame 宽高切换残影**：**待实测 / 未验证**。分辨率或 `DISPFB` 尺寸切换（如 512×448 ↔ 640×448）时，若 `UpdateTextureRec` 未重建或未清空旧边缘像素会留残影；建议在宽高变化时重建纹理或清零旧区域并在真机回放验证。
- **VIF1 多包截断/非法 tag 序列缺单测**：**待实测 / 未验证**。确认需补单测（见下方遗漏项补充）。

---

### 二、独立报告遗漏的关键问题

1. **PS2 硬件口径矛盾（DX11 / GL 均需核对）**
   - **Provoking Vertex（激发顶点）差异（高危）**：PS2 GS 的 Flat Shading（`IIP=0`）与 `SPRITE` 使用**最后一个顶点**的颜色与 Z 值；OpenGL 默认 `GL_LAST_VERTEX_CONVENTION` 与 PS2 一致，但 **D3D11 `nointerpolation` 默认使用第一个顶点**。若 DX11 后端未在 `IIP=0` 时把末顶点颜色复制到 `v[0]`（或全 3 顶点），Flat 图元颜色会系统性错误。
   - **Z-Buffer 反深度与 32 位整数精度**：PS2 GS 普遍使用反深度且 `ZTST` 仅支持 `NEVER(0)/ALWAYS(1)/GEQUAL(2)/GREATER(3)`（无 `LESS`/`LEQUAL`），且 `PSMZ32` 为 32 位无符号整数。若 GL/DX11 将 `Z32` 转成 `float` 归一化到 `[0, 1]`，24 位尾数会丢失低 8 位引发 Z-fighting；UAV 软路径必须全程用 `uint` 比较，GL 离屏路径若用 `D24`/`D32F` 需明确 `PSMZ32` 准入限制或回退 CPU。
   - **Y 轴翻转与 Top-Left 填充规则**：OpenGL 默认左下原点，翻转 Y 轴时会改变共享边的 tie-breaking 方向，导致相邻三角形接缝 1px 裂纹或重复绘制；同时 `PSMCT24` 写回必须保留 VRAM 像素高 8 位（不可直接覆盖为 `0xFF`）。

2. **保序与跨接口状态一致性**
   - **16 个 `gs_backend.h` 纯虚接口的全覆盖一致性**：独立报告只盯住了 `Submit` 和 `Present`，未核查 `ReadVRAM`、`WriteVRAM`、`TransferLocalToLocal`、`ClearFramebuffer`、`Reset` 及 `const SnapshotVram()`。特别是若 `SnapshotVram()` 仍为 `const` 而无法调用非 `const` 的 `FlushPending()`，在异步或合批模式下截帧/快照会读到未刷出的陈旧 VRAM。
   - **纯 CPU 上传减少拷贝（变更 ③）的并发生命周期风险**：若减少拷贝的方式是直接把 CPU 帧缓冲指针交给 raylib 上传，需核查异步 GS 线程是否可能在主线程 `UpdateTexture` 期间并发改写同一块内存，或分辨率切换时释放旧缓冲导致悬垂指针/撕裂。

3. **UB / 越界 / 悬垂与热路径性能陷阱**
   - **热路径反复 `getenv`**：所有新增 env 开关必须在后端/运行时初始化阶段解析一次并缓存到配置结构体；若在 `Submit`、`Flush`、`Present` 或 VIF1 解包热路径中直接调用 `std::getenv` / `GetEnvironmentVariableA`，在 i3-4170 上会带来显著 CRT 锁与线性扫描开销。
   - **VIF1 DMA 修复（变更 ④）的经典边界 UB**：审查提交 `2b2814b` 时务必重点核查：`UNPACK` 的 `NUM == 0` 在 PS2 硬件上表示 **256** 而非 0；`UNPACK` 目标地址必须对 VU1 16 KB（1024 qword，`& 0x3FF`）取模防越界；DMA `QWC` 跨包截断时 `STCYCL(WL/CL)` 残留状态不能丢失；非法/环形 DMA tag 链（`NEXT`/`CALL`/`RET`）必须有步数或栈深上限防死循环。
   - **Device Lost / GL 初始化失败后的回退安全**：需核查 `Shutdown()` 幂等性、`deviceLost_`/`glFailed_` 标志粘性（`Reset()` 不复活已失活设备），以及回退 `GSCpuBackend` 后是否存在对已释放上下文/资源指针的二次访问。

---

### 三、下一步验证与基线要求

- **基线纪律**：Fast VU 属于语义近似而非逐比特等价，所有 DX11 / GL / CPU 上传的正确性验证，必须以 **CPU fallback + 确定性 replay** 作为唯一真值基线，禁止拿 Fast VU 跑出的帧做像素对比。
- **补全代码级逐行复核**：如需我对 `2b2814b` 逐行给出确切的 `file:line` 证据与「通过/不通过」裁决，可直接附上 `git show 2b2814b --stat` 及核心改动文件（`gs_gl_backend.cpp`、`gs_dx11_backend.cpp`、`pages`、`vram`、VIF1 与 CPU 上传改动段）的 diff。
WebChannel 会话已建立并关闭 (SID=ENbq9D...eQ3Q)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d2658121728f1684 requestId=r_556b35db7af89029 responseId=rc_facf5f570e0f2c42
生成遥测: 出 4.7K tok · 解码 107.9 t/s (峰值 327) · 端到端 34.0 t/s · 首字 86.8s · 总 137.3s

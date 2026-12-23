# round4 agx 会话记录

基线：第 3 棒收口 commit `83bb8bf`；本目录为新目录，不覆盖 round3 任何文件。
调用模板：`agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -`；续问 `-r <conversationId>`。

| 轮次 | 问题 | conversationId | requestId | responseId | 模型核对 | 围栏闭合 | 截断 | 回执文件 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 01 | GL 闭环读回失效定位（骨架 + glhw） | c_c85ef1f3c44f5147 | r_3d4e9d246e435e2b | rc_42c85003f4a28ce0 | 配置 Neon(pro) / 实际 Neon High，无 Hydrogen/Flash-Lite | 10 围栏闭合 | 否（遥测在） | live/reply_01.md（30464B） |
| 02 | glhw 正确性/性能七项（首段截断，02r 续问补齐） | c_381e115ad69f1ca0 | 首段 r_60608f5af613de98 / 续问 r_dba591216e827469 | rc_78a3096b96ba4a0b / rc_96b513065132d3df | Neon High，无坏模型 | 续问 22 围栏闭合 | 首段截断（5186B/3 围栏开），续问 57163B 补齐 | live/reply_02.md、reply_02_02r.md |
| 03 | DX11 batcher 改 LIST + 合入方案（首跑路径解析缺失作废；新会话 03b 截断，03r 续问补齐） | c_d8560f8d22d1c323 | 03b r_500cc37efaeafd1f / 03r r_7501b1ec1ef110cb | rc_2c250e1ff2e89a8e / rc_aa2eefb374ba3d47 | Neon High，无坏模型 | 03r 14 围栏闭合 | 03b 截断（32240B/5 围栏开），03r 40258B 补齐；作废会话 c_45ea3629a803de26（r_e2ef5fe7b76a64f6 / rc_4a05bb488cf7baae，文件缺失未取码） | live/reply_03.md、reply_03_03b.md、reply_03_03r.md |
| 04 | DX11 tex_state + HLSL swizzle 对齐（3 轮：prose 裁决 → 截断 → 续问补齐） | c_3ed0aeba61407775 | r_66f5644c12327f3d / r_6ca9e1615296d0aa / r_aec36480539061c5 | rc_3ff2cea160cbbb1d / rc_13b31cab034fa295 / rc_1c460bc55d0dcc66 | Neon High，无坏模型 | 末轮 6 围栏闭合 | 第 1 轮纯 prose 无围栏；第 2 轮 HLSL 截断；第 3 轮 29286B 补齐 HLSL 续 + tex_state.h/.cpp + 自检清单 | live/reply_04.md、reply_04_04r.md、reply_04_04r2.md |
| 05 | DX11 精确脏页快速求法 | c_d018c81baab80d42 | r_baa3ea0a88f9f668 | rc_bf5a459e76570f2f | Neon High，无坏模型 | 10 围栏闭合 | 否（遥测在，17931B）；补丁用 prose 落点 + 代码围栏，未用 `=== FILE:` 标记 | live/reply_05.md |
| 06 | DX11 异步读回 staging + EVENT 查询双槽 | c_8d80e91c77139907 | r_2154ac1c051da52b | rc_7e711534fd224efc | Neon High，无坏模型 | 10 围栏闭合 | 否（75446B，遥测在）；vram.h/vram.cpp/backend.cpp 三块 FILE | live/reply_06.md |
| 07 | VU1 守卫 / CPU 脏 Present+AVX2 / VIF1 接线裁决（首节截断，07r 续问补齐） | c_0a0bcd3d0dd2e87a | 首段 r_50667b99314c3e46 / 续问 r_6584c78f87cdca74 | rc_928a953e48d05ad6 / rc_c32c3232394eccce | Neon High，无坏模型 | 续问 0 围栏（纯文字裁决） | 首段第 3 节截断；续问 4451B 补齐 VIF1/守卫头裁决，无代码补丁 | live/reply_07.md、reply_07_07r.md |

## 轮次要点
### Q1（reply_01）
- **主因裁决**：① 自检测错后端——include/实例化老骨架 `GSGlBackend`，env 实际选中的是 glhw `GSGlHwBackend`；② 老骨架准入 bug：ztst 用 `(test>>4)&3` 实际读到 AREF 位，PS2 正确口径为 bits 17..18（`(test>>17)&3`，与 glhw `gs_gl_state.cpp` 一致）；zmask 极性也写反；③ 自检参数非法：fbw=1（64px 宽）装不下 x=100..140；全零 PresentationRequest；无 fflush；④ 骨架 VS 未翻 Y 但 ReadPixels 按 `kFboSize-1-maxY` 翻转读取，坐标错位必黑。
- **交付**：独立自检 `gl_selfcheck_hw.cpp`（直构 `GSGlHwBackend` + 保守 GSGlConfig；Case1 纯 GPU/PBO 路径，Case2 混合 PullGpuPagesToHost 路径；ReadVram 与 GSMem::ReadCT32 交叉核对；诊断快照）。
- **glhw 最小修正**：
  1. `ReadVram/WriteVram` 漏乘 `*32u`（page→block 口径），fbp!=0 时漏拉脏页；补 OnDeviceLostLocked 一致性。
  2. `Present` 尾部阻塞模式 PBO 收割失败回退 cpu_ 前，漏 PullGpuPagesToHost(dispPages)。
  3. `gs_gl_state.cpp` 深度门：反深度归一化完成前，即使开 enableDepthTest 也禁放 GEQUAL(2)/GREATER(3)。
  4. `GSGlClutCache::DecodeFromHostVram` 改走 GSMem swizzle 解码（CSM1 16×16 / CSM2 线性）。
- **待核项（agx 标注，未盲改）**：BITBLTBUF sbp/dbp 存值单位（block 还是页号）需对照 `gs_types.h`；CLUT `clutBasePage = cbp>>5` 口径待与 gs_types CLUT 定义复核；`gs_gl_vram.cpp` 回写 swizzle/Y 方向需跑自检 Case1/Case2 真机验证。

### Q2（reply_02 + reply_02_02r）
- **a) xyoffset**：需修正。state.cpp 已扣减 bbox/存键，但 uniform 写死 0；补 `DecodeGsXyOffsetPx()`（12.4 除 16 精确口径，`PS2X_GL_XYOFFSET_TRUNC=1` 对齐整型截断）；扣减在 NDC 换算前；scissor 闭区间转 GL 半开区间 +1 并夹紧 RT；超 0xFFFF / 扣减后 |px|>4096 回退 CPU。落点 `gs_gl_hw_backend.cpp`（类名 GSGlHwBackend）。
- **b) strip/fan/SPRITE**：待真机验证。新增 `enableExpandedPrims=false`（env `PS2X_GL_ENABLE_EXPANDED_PRIMS`），开启后在 `GSGlBatchQueue::Append()` 展开为 GL_TRIANGLES 顶点流；provoking vertex 规则、退化处理按补丁；未开时一律回退 CPU。
- **c) GLSL 分级**：需修正。补 Core/Compat 扩展探测、纹理/image uniform 限额检查、430 编译失败自动降级 330、`PS2X_GL_FORCE_GLSL330` 开关；探测流程与选择表见补丁（device.cpp / shaders.cpp）。
- **d) 深度附件**：需修正。RT/ZBP 4 槽框架与 enableDepthTest=false 默认值已正确；缺深度脏页追踪、槽复用前回写、false 时显式解绑。
- **e) PBO+Fence**：需修正。双槽轮换、0ns 非阻塞探测 + 首帧/默认阻塞兜底；`replayCompareMode` 强制同步；设备丢失回退顺序（解绑 PBO/FBO→删 GLsync→MarkDeviceLost→粘性回退 CPU）。
- **f) 纹理增量**：需修正。TBO 8KiB 连续脏页合并 `glBufferSubData`；2D 纹理按页高对齐脏行带增量上传（`PS2X_GL_INCREMENTAL_TEX_UPLOAD=0` 退回整张）；R2T 写后读屏障/隔离副本；TextureFlush 递增 epoch（禁 no-op）；CLUT 仅刷 1KiB 槽。
- **g) 线程安全**：需修正。推荐独立隐藏窗口 HGLRC + `mtx_` 互斥 + 离开作用域释放（非专属工作线程）；补跨线程竞争检测与 wglMakeCurrent 失败粘性降级。

### Q3（reply_03_03b + reply_03_03r）
- **LIST 改造**：UAV 软路径 STRIP→LIST；独立三角直接 VB `Draw(3*N)` 不加 IB；实例化盒用静态 12B R16 IB `{0,1,2,2,1,3}` + `DrawIndexedInstanced`；纯 Sprite 批可选静态 16-bit IB（省约 29% UMA 带宽）；spill 溢出按每图元顶点数判定，禁半截拆图元。
- **合入方案**：选②共存。新开关 `useBatcherV2=false`（env `PS2X_DX11_BATCHER_V2`）、`useBatcherV2SpriteIb`、`useBatcherV2UavInst`；默认走现有 `FlushPending/BindAndDrawGroup`；V2 在 Submit/FlushPending/Sync/Reset/Present 与 `pending_` 严格互斥分流，设备丢失按原始顺序回退 CPU；旧路径行为零变化。
- **保序**：LIST 只解决几何桥接，不解决 UAV 同 Draw 内像素写竞争；UAV 全对 bbox 拆批保留；HW_RT 跨重叠合批前提（OM 独占写、无 RT 读回、ZMSK/反深度门控）。
- **注意**：首跑会话因占位符路径双拼 `ps2xRuntime/ps2xRuntime` 导致三文件 MISSING，已修解析器；该会话回执作废不计入取码。

### Q4（reply_04 + reply_04_04r + reply_04_04r2）
- **定位**：HLSL 线性 pitch 寻址与仓库三级 swizzle 不符；tbw 被 `max(1,...)` 篡改；CLUT 解码绕过 swizzle 且 TEXA 硬编码；T8/T4、CSM2、深度图采样缺默认关闭开关。
- **架构裁决**：镜像保持原生 swizzled 4MiB（按 8KiB 脏页 `CopySubresourceRegion`），HLSL 纯整数闭式位分解复刻 GSMem 寻址；CLUT 升 512×1 R32_UINT，C++ 走 `PixelStorageTraits::Read`，TEXA 不硬编码；未验证路径默认 OFF 回退 CPU。
- **补丁落点**：HLSL `FetchTexelRaw` 各 PSM 闭式寻址（CT32/CT24/Z32/Z24、CT16/CT16S、T8、T4 word/半字节移位）；`tex_state.h/.cpp` 常量/CLUT 解码/ClutPages 精确掩码/新 TexConfig 开关；镜像脏页∩neededPages 合并连续区间增量同步。
- **待核**：CSM 极性（0=CSM1/1=CSM2）须以仓库 tex0 解码源码复核；Z32/Z24 块交换异或 0x18 口径待真机自检；T8/T4 页宽页高与 `rowStridePages` 口径（`bw>>1` vs `max(1,...)`）以 `ps2_gs_memory.h::PageId` 为准。

### Q5（reply_05）
- **裁决**：页号仅由 `(x>>6, y>>k, block>>5)` 决定，swizzle 只在页内重排；闭式页网格采样可与逐像素法等价，只允许多标脏不漏标。
- **补丁落点**：config 增 `legacyPixelDirtyPages=false`（env `PS2X_DX11_DIRTY_PAGES_LEGACY`，默认快速法）；`gs_dx11_pages_estimate.h` 替换 `EstimateTargetPagesPrecise`（页步长采样 + 不漏标证明）；CT32/CT24/Z32/Z24 页高 32、CT16/CT16S 页高 64，T8/T4 另列；等价性自检 LCG 特征码 + 块/页边界坐标。
- **待核**：bbox 闭/半开区间口径（补丁已注明两处换算）；Z32/Z24 页几何以仓库 `PixelStorageTraits` 为准。

### Q6（reply_06）
- **裁决**：双 staging + 双 `D3D11_QUERY_EVENT` 槽轮换；Present 显示路径非阻塞收割（query 未就绪跳过本槽，保留旧 host 数据）；Sync/ReadVram/WriteVram/SnapshotVram/回放比对必须同步收割全部在途槽。
- **回拷范围**：只回拷 显示区∩脏页（gpuColor_∪gpuZ_∩mask），按区间 `CopySubresourceRegion`；未回拷脏页保留标记（沿用 P1-5）。
- **资源/开关**：设备丢失/Reset/Shutdown 释放 query/staging；UAV 解绑顺序；异步路径 config/env 开关默认 OFF，驱动 EVENT 不稳回退现状同步 Map；补丁落点 `gs_dx11_vram.h/.cpp`、`gs_dx11_backend.cpp`。

### Q7（reply_07 + reply_07_07r）
- **VU1 guards**：纯解释器现状仅在 `run` 入口接 `ShouldDeclineNativeEntry` 门控钩子 + 配置一次解析；结构校验/lane 推测/UndoLog/按 lane 掩码抑制均预留将来 native 路径，现状不启用 UndoLog。开关 `PS2X_VU1_NATIVE`/`PS2X_VU1_FORCE_FALLBACK_REPLAY`/`PS2X_VU1_UNDO_CHECK` 默认 OFF。补丁落点 `ps2_vu1_core.cpp`、`gs_cpu_backend.h/.cpp`。
- **CPU 后端**：脏行缓存 `GSCpuDirtyPresentCache` 接 SubmitNow 标脏、PresentFromLocalMemory/CaptureFrameNow 取脏行带；AVX2 探针 CPUID.7 EBX bit5 + OSXSAVE/AVX/XCR0，`enableAvx2SpanFill` opt-in，i3-4170 之外回退标量；2C4T 默认 2 光栅参与者；新开关默认 OFF。
- **VIF1 / 两枚守卫头**：`ProcessVif1DirectPayloadSafe`、`ExecuteVif1FlushCommandSafe`、`ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h` 全部不接线、落树预留；无异步 worker 下 FLUSH 系列 no-op 即精确同步语义，严禁自旋忙等；将来 `PS2X_VIF1_ASYNC=1` 时按条件变量/栅栏等待接入。本节无代码补丁。

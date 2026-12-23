# round2 增量经验纪要（面向本轮开发主题）

- 生成时间：2026-12-21（Asia/Shanghai）
- 资料范围：`C:\Users\nb\Desktop\新建文件夹 (2)` 下 665 个 `.md`（覆盖核对见 `round2_coverage_check.md`，0 缺失 / 0 未读）
- 本轮开发主题：① 无独显（纯 CPU / 核显）可流畅游玩；② 新增 OpenGL GS 光栅后端；③ 面向统一内存带宽与"少拷贝、少 draw call、少上传"设计；④ 不得出现 EE 线程卡死在 VIF1 DMA、不得出现 VU1 bug；⑤ 修 DX11 后端根因。
- 编号约定：每条结论 `[R2-x]`；来源给 md 相对文件名（可多条）。**凡资料中找不到原文依据的条目，明确写"资料中未见，需自行验证"**，不编造。
- 与上一轮摘要（`experience_digest*.md`）关系：本轮为增量；两者冲突时以 665 份原文为准，冲突点在 §8 标注。
- 关键词族原始命中规模（宽泛词，含误命中，仅作覆盖面参考）：F1 性能/核显 488 文件；F2 OpenGL 111；F3 内存/拷贝/读回 619；F4 draw call/合批/flush 564；F5 VIF1/DMA/线程 651；F6 VU1/微码 257；F7 DX11/UAV/SRV/Present 311。

---

## 1. 无独显 / 纯 CPU / 核显可玩（F1）

[R2-1] **瓶颈先分类，再谈优化方向**：VU1 worker 忙（`vu_ms` 接近/超过 4500/5000 每 5s）是 CPU 单核 IPC/频率墙，降内部分辨率几乎无效；`gs_ms` 最大且 `gpu_ms` 接近帧时间才是 GPU 墙。老 CPU + 核显机器第一瓶颈通常是 VU1/CPU 单核，不是显卡。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`gpu-performance-2026-10-30.md`。

[R2-2] **参考基线硬件**：i3-4170（2C4T / 3.7GHz）+ 12GB + Intel HD 4400（Haswell Gen7.5，仅 DX11.1，无硬件 Vulkan ICD）；DDR3-1600 双通道带宽约 25.6GB/s，内存带宽 / L3 是第一瓶颈，**消除多余拷贝的收益大于加 SIMD**。来源：`performance-audit-i3-4170.md`、`zhz3_dx11.md`。

[R2-3] **软件光栅只能兜底，不能作为可玩路径**：i3-4170 + HD4400 上软件渲染约 23 fps；llvmpipe/WSL、WARP D3D11 软件路径只用于 CI 冒烟，不代表可玩性能。无独显机器也要把核显固定管线用上。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`RENDERIZADO.md`。

[R2-4] **AVX2 不是默认收益项**：AVX2（x86-64-v3）对 VU1 生成代码实测 0% 收益（EXP-07）；便携基线固定 `-march=x86-64-v2`（SSE4.2 / POPCNT），v3 须显式 opt-in；发布编译禁止 `-march=native`。AVX2 能力探测必须查 CPUID.7 EBX bit5，AVX1-only 机器误开 AVX2 会 SIGILL。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`performance-audit-i3-4170.md`、`RENDIMIENTO.md`。

[R2-5] **内部分辨率梯子**：档位 {0.35, 0.45, 0.55, 0.70, 0.85, 1.00}，默认起始 0.70；降档阈值 <target-2、升档 >target+1、3 帧死区；降档冷却 2s、升档冷却 6s；只能在 Present 边界 / 渲染命令之间且 GPU 队列已同步的安全点调 scale，重建依赖 RT/深度/临时资源时不得丢当前画面或复用已释放纹理。0.5× 内部分辨率只救 GS 侧（i3-4170+HD4400 约 24→40 guest fps），VU1-bound 机器不涨帧。来源：`任务书-老CPU性能优化.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。

[R2-6] **帧时间口径**：以 guest 帧（`vid::Flip` / `guest_flip_hz`）的 p95 / p99 帧时间与最长慢帧为准，不看平均 FPS；`host_hz`（窗口 SwapBuffers 次数）低不等于 guest 慢，二者必须分开统计。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`战神原生PC移植-技术详解.md`。

[R2-7] **已被实测否决、禁止重复造轮子的优化**（负收益或无收益）：64KiB 批量推 GS stage（57.1→53.8 fps）；GS stage 空闲自旋 50µs 改立即睡眠（−2.26%）；VU1 `chain` 用 `preserve_none` 调用约定（慢 7–11%）；`-O1` 训练 PGO（最终构建 −9%）；FSR1 锐化器（GPU 开销翻倍、FPS 不变）；`FRAME_LATENCY=2`（GPU 饱和时 p95 32–35→51–74ms）；每批次 std140 UBO 替代约 35 个 glUniform；GL 状态去重缓存跳过重复 setter；调色板图集跨 CLUT 合批；canonical 状态宽松比较；把 TEXFLUSH 当 no-op；简单复用 TexSubImage2D；提高 GS worker 线程优先级；"3D alpha-blend 一刀切过滤"跳过 840 万批次（黑屏）。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`战神原生PC移植-技术详解.md`、`任务书-老CPU性能优化.md`、`handoff-2026-10-25-performance-phases.md`。

[R2-8] **线程模型现状**：GS worker 为 MTVU 式——kick 时拷 GIF/VIF1 bytes 入 job，worker 跑 VIF1→VU1→PATH1/2/3→GS frontend，DMA 完成留在 kick 的 EE 线程；VU1(N+1) 重叠 GS(N)，队列 4MB 有界。GS 提交成本会计入 VU1 worker（XGKICK→GS 前端在 VU1 线程同步跑，i3-10110U 上占 VU1 窗口 12–15%）。VU1 job 跨线程拆分不可行（程序从前一程序的 VF/VI 与 VU 内存常量起）。来源：`performance.md`、`handoff-2026-10-25-performance-phases.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。

[R2-9] **热循环里的 getenv 是隐形税**：IOP 空闲轮询与每条 XGKICK 查环境变量曾占游戏线程 38%（ucrtbase!strchr）；修法是一次性读取并由 `ps2Vu1ReloadEnvironmentOptions` 一类重载入口刷新。诊断/计数开关关闭时热路径只留一次 static bool 读 + 预测分支，不得常驻字符串扫描。来源：`RENDIMIENTO.md`、`r8_critic_report.md`。

[R2-10] **APU / 核显功耗联动**：APU 上 2× 战斗因 iGPU 抢包功耗致 CPU 降频掉到 37–45 fps；动态分辨率须把"CPU 降频"纳入判断，不能只看 GPU 帧时间。来源：`RENDIMIENTO.md`。

---

## 2. OpenGL GS 后端（F2）

[R2-11] **能力门槛要分级降级**：上游 GoW 移植的 `GSHwBackend` 目标 OpenGL 4.3 core；HD4000–4600 只有 GL 4.3–4.5，着色器用 GLSL 430，`glTextureBarrierNV` 回退，`glBufferStorage` 可选；上下文从 4.6 逐级尝试到 4.3，拿不到硬件渲染器就降级软件光栅兜底（`gs_sw_backend` 一类）。注意参考机 HD4400 实际只报 GL 3.3，完整管线需 GL4.6 core——新后端必须做能力探测与逐级回退，不得假设 4.3+ 一定可用。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`performance-audit-i3-4170.md`、`战神原生PC移植-技术详解.md`、`RENDERIZADO.md`。

[R2-12] **Windows 上下文形态**：上游补丁在 Windows 建 WGL 上下文（补丁头称 GL4.6），GPU 光栅可用时走图形管线，其余情况走 compute 路径；上下文或 shader 初编失败，wrapper 切回 CPU 并打 `[gow-gs] OpenGL no disponible; usando CPU`，该 fallback 不计入 GPU 验证。Linux 后端可编译但上下文是 stub，直接回退。来源：`RENDERIZADO.md`。

[R2-13] **顶点环 / 上传缓冲**：4MB orphan 环形 VBO + `MapBufferRange` 回绕才 orphan；`glBufferStorage` + 持久 coherent map 需 GL4.4，老驱动退回 `BufferSubData`；上游 patch59 用过 32MB 顶点环 + `glBindVertexBuffer` 按偏移绑定。环溢出必须返回 `kRingOverflow` 而不是回绕越界（旧代码重置 offset 后拷贝越过映射末尾致堆损坏）；绘制路径溢出到自己的 `spillVbo`，shuffle 路径到 `shuffleVbo`。来源：`战神原生PC移植-技术详解.md`、`performance-audit-i3-4170.md`。

[R2-14] **状态去重的正确粒度**：`UseProgram`/`BindVAO`/`BindBuffer` 只在真变化时发；prelude（Viewport / Scissor / CULL）缓存参数、参数没变就跳过重复调用。**反面教训**："缓存整条管线状态 + 跳过 setter"被实测证伪（53–55→37–40、gs_ms 翻倍）；两件事在 Intel 驱动上表现相反，不能类推。来源：`gpu-performance-2026-10-30.md`、`战神原生PC移植-技术详解.md`。

[R2-15] **clutFromTarget 类同步读回必须异步化**：`glReadPixels` 同步回读阻塞；改 PBO + `FenceSync` 立即返回，入口收割已完成 fence（GL3.0+，4.3 兼容）。来源：`performance-audit-i3-4170.md`、`optimization-tasks-2026-10-29.md`。

[R2-16] **纹理四条路径**：① 直接色纹理（key=tbp0/tbw/psm/tw/th/texa，失效时从 VRAM 解码 RGBA8 再 `glTexImage2D`）；② 调色板纹理（索引存 R8，256×1 RGBA 查表；**CLUT 变化不重解码索引纹理**，这是有意设计）；③ 渲染目标采样（绑 RT 的 color/depth 纹理，`TextureBarrier` 保证写后再采）；④ 重解释（reinterpret，地址映射 + 位重组）。`texCacheKey` 必须并入 CLUT slot / 失效序号，避免 CLUT 内容刷新后被错误合批。来源：`战神原生PC移植-技术详解.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（FIX-9）。

[R2-17] **深度缓冲按 ZBP 拥有**：一个 RenderTarget 对每个 ZBP 一份深度纹理（`depthByZbp`）；切已知 ZBP 只重新 `FramebufferTexture2D`，新 ZBP 才分配，超四份复用计数。共用一份深度纹理切 ZBP 会残留上一个缓冲内容。来源：`战神原生PC移植-技术详解.md`。

[R2-18] **呈现路径**：上游 Present 走共享纹理 blit 到窗口、60Hz 限速；队列保存 EE 送来的数据与状态，销毁上下文前在所属线程排空最后命令；VRAM 表只初始化一次。共享纹理零拷贝呈现是已落地项。来源：`RENDERIZADO.md`、`战神原生PC移植-技术详解.md`、`任务书-老CPU性能优化.md`。

[R2-19] **GL 诊断时序**：`GL_TIMESTAMP` 每帧两个计数器（Present 后第一图元开、下一帧关，4 帧后经 `GL_QUERY_RESULT_AVAILABLE` 读取）；`ClientWaitSync` 2s / fence drain、`waitRingSegment` 1s 等待 + `glFinish` 属安全兜底。关闭窗口时必须先切 CPU 后端、排空队列、在 GS 自己线程销毁 GL 后端；`LC_CTYPE` 被 GLFW 设成 `tr_TR.UTF-8` 时 `tolower('I')='I'` 会破坏 IRX 模块名 ASCII 比较，须恢复 `LC_CTYPE="C"`。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`RENDERIZADO.md`。

[R2-20] **资料中未见**：本资料夹没有"OpenGL 后端与 DX11 后端共用同一 GS 抽象接口（16 纯虚方法）"的具体设计；新 GL 后端如何接入 `gs_backend.h` 接口、与 `GSCpuBackend`/DX11 后端的 fallback 层级，需对照当前仓库自行设计验证。

---

## 3. 共享内存 / 带宽 / 拷贝 / 上传 / 读回（F3）

[R2-21] **术语口径**：资料中未见明确的"UMA / 统一内存 / 共享系统内存"术语；相关经验以"带宽瓶颈、减少拷贝、上传/读回路径"形式给出。面向核显（GPU 与 CPU 共用主存）设计时，拷贝次数与双向流量就是带宽成本，结论按此理解。来源：全夹检索（无 UMA 命中）。

[R2-22] **双副本 VRAM 现状（DX11 路径）**：4MB VRAM 在 host 与 GPU 各一份；`hostNewer_` 页集待上传，`gpuColor_/gpuZ_` 页集待下载；`pushGpu` 逐页 `UpdateSubresource`，`pullGpu` 先 `CopyResource` 到 staging，再 `Map(READ,0)` 阻塞同步映射，按脏页 `memcpy` 到 host 后 `Unmap`；Map 失败 latch 设备移除、置 `dxReady_=false`。来源：`165352_14548c_7_r10_b1_g1-s2_evidence.md`、`r8_critic_report.md`。

[R2-23] **减少整包 memcpy**：GIF 包在前端有 2–3 次整包 `memcpy`；优先用移动语义 / 零拷贝搬运；XGKICK 走 GIFtag 最多两次 `memcpy`，替代逐 qword 循环。包缓冲池用 22 个 2 的幂容量桶（256B..1MB），每桶线程本地 stash 最多 16 个缓冲；原每 XGKICK 一次 vector 分配/释放约占 VU1 worker 1.7%。来源：`performance-audit-i3-4170.md`、`performance.md`、`zhz3_dx11.md`。

[R2-24] **避免"拷贝了但没读"的对象复制**：`nativeTiming` 每首访 block 拷贝约 260KB 解释器对象（2048 解码缓存 ~180KB + 64KB XGKICK 缓冲）后立即清零，被拷贝数据未读；改同单元新构造对象、只继承必要标量，单 block JIT 降 30–50%。来源：`performance-audit-i3-4170.md`。

[R2-25] **HW 渲染目标的读回边界**：HW_RT 后 RTV/DSV 输出不经过 vramBuf UAV，必须在每个需要主机读回的点（ReadVram / SnapshotVram / Present 前 pullGpu / `latchHostPresentationFrame`）插 GPU fence/事件，做 RTV→staging→host 的 resolve/copy；**禁止只靠 `hostNewer_` 页集推断 RTV 脏页**。来源：`r8_critic_report.md`。

[R2-26] **纹理上传预算**：PNG 在 worker 线程解码，GPU 纹理预算 `GOW_TEXTURE_PACK_MB`（默认 1024MB，LRU）；直接色纹理解码走逐行 `ReadColorRun`，失败才逐 texel `GSSwizzle`。来源：`战神原生PC移植-技术详解.md`。

[R2-27] **读回时序错位是已知坑**：帧墙时间戳若打在 `pullGpu()` 之前，GPU 背压/读回阻塞会被计入下一帧 Present 间隔，单帧尖峰归因错位一帧；frameWall 必须移到 pullGpu 之后，或单独记录 pullMs。来源：`r8_critic_report.md`、`第8轮蜂群性能优化完整报告.md`。

---

## 4. draw call / 提交次数 / 合批 / 状态切换 / 环形缓冲（F4）

[R2-28] **现状量级（战斗窗实测）**：`avgBatch=1.044`，`ovl=7,744,867`（闭区间 bbox 相交打断计数，约 97% 图元因重叠被单独 Draw），Draw 约 3.3 万次/帧；UAV 软路径一图元一 `Draw(4,1)`。提交层约 100ms，硬件光栅化后可压到 <10ms。来源：`第8轮蜂群性能优化完整报告.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`。

[R2-29] **硬件光栅下不必因 bbox 重叠拆批**：HW_RT 路径由 ROP / Early-Z 保证同一 Draw 内图元严格有序，无需按 bbox 冲突拆批；仅 UAV 软路径保留冲突拆批。目标 `avgBatch 1.044 → 15~50+`，Draw 33k → 1,000–2,000（砍约 90ms CPU 提交）。来源：`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（P2）。

[R2-30] **合批状态键必须完整**：同一次 Draw 只能有一套 OM/深度/混合状态；状态键除 fbp/fbw/fpsm/scissor 外，必须纳入 `zbp/zpsm、zte/ztst/zmask、ate/atst/afail、abe/alphaKind、csel/asel/bsel/dsel/fix、fge/colclamp/dthe/fbmsk/date/pabe/fba、tex 配置`；任一变化先 flush 再开新批，否则整批回退安全路径。来源：`r9_g2_c1_m2_preaudit.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（FIX-18/FIX-20）。

[R2-31] **前端合批已落地项**：同状态图元合并为 `Op::Run` 段；Op::Vertices 只 memcpy 顶点 + primitive 部分；前端 submit 366–427→86–118 ns/顶点，前端总 1.24–1.36→0.37–0.41 s/5s。来源：`战神原生PC移植-技术详解.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。

[R2-32] **环形上传（RING）规格与安全边界**：RING 默认 32MiB（clamp 16–64MiB，向下取整到 `kPrimBytes` 倍数；`kPrimBytes=320B=80×uint32`）；战斗峰值约 15.94MB/帧，单 run 上限 512×80=40,960B。安全论证必须覆盖：buffer 范围、对齐（对齐量为 2 的幂；`sizeof(GsHwVertex)=40` 不能直接作 alignment，改 16B）、回绕、GPU 未完成读取时覆盖、`WRITE_NO_OVERWRITE` 语义、设备丢失/失败路径。来源：`r9_g2_b1_r92_reply.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（FIX-3/FIX-10）。

[R2-33] **RING 实测教训**：`DYNAMIC_RING` 实测更差（upd 773ms/s，上传耗时被放大约七倍），不要开环形动态上传做常规测试；RING 须先独立 A/B（范围/对齐/回绕/覆盖/NO_OVERWRITE/设备丢失），再与其他改动组合。来源：`第8轮蜂群性能优化完整报告.md`、`165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md`、`zhz3项目完整技术档案.md`。

[R2-34] **per-run 上传是 CPU 第二堵墙**：每 run 一次 `uploadRunSlots` 整段 `UpdateSubresource`，约 5,539 runs/s × 63µs ≈ 350ms/s；upd 大头是 run 整段上传，不是 slotCb Map。INST_SLOT（静态 identity VB + `DrawInstanced` 的 `StartInstanceLocation`）可去每批 slotCb Map，但 `BATCH=0 + INST_SLOT=1` 组合曾忽略 `StartInstanceLocation` 致 SLOTID 恒 0（FAIL 已修）；组合开关须逐状态门控。来源：`第8轮蜂群性能优化完整报告.md`、`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-35] **重复提交已被证伪**：同帧完全重复哈希率 0.45%（判据 <5% 排除重复提交），屏外 6–9%；前端无同址二次入队/重放循环，DMA 层无重复消费。不要把"减少重复提交"当主要优化方向。来源：`第8轮蜂群性能优化完整报告.md`。

---

## 5. VIF1 / DMA / 线程 / 卡死（F5，红线）

### 5.1 已钉死的根因：R16-D pending-image 误吞指令流

[R2-36] **根因**：`processVIF1Data` 主循环顶部的 pending-image 块，在 `m_vif1PendingPath2ImageQwc≠0` 且下一条 opcode **非 DIRECT/DIRECTHL** 时，把后续 `chunkQw` 个 qword 当图像数据拼成合成 PATH2 IMAGE 包发出，并 `pos += chunkQw*16` 跳过；peek 只判是否 DIRECT，**不校验 opcode 合法性**。错误假设是"DIRECT 之后紧跟的字节就是图像续传数据"。实测每帧 7520 字节 VIF1 块在 pos=2584（pending=128）吞 2048 字节、pos=4752（pending=4）吞 64 字节；被吞段含维系正常指令流的关键内容，peek=00000000 实为合法 NOP。来源：`ApeEscape3_R16黑屏排查与修复报告.md`、`q03.md`。

[R2-37] **复现条件**：仅 `PS2X_VIF1_ASYNC=1` 异步 worker 路径命中；同步路径不触发。默认基线开异步。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

[R2-38] **故障链条**：VIF1 指令流错位 → 误读 UNPACK 把像素写进 VU1 作业表 q28/q29/q30 → 快引擎在垃圾表上全部 fallback（`taken` 卡 321/322，`fallback` 191→639→1087→1535 持续暴涨）→ EE 卡死在 GS/VIF1 同步（`eePc≈0x27BC60`，sceGsSyncPath 一带），`vsyncTick` 停涨、FPS→0、黑屏。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

[R2-39] **关键因果判据**：`PS2X_VU1_FUNC=0` 关掉快引擎走纯解释器仍卡死（vsyncTick=534、eePc=0x27BC60、stall fns 0x3b2c00/0x3b2ef8/0x3b2ce8/0x3ac9d8/0x3b14f0、截图 avg 0.13）——**fallback 是下游第一个有计数器的报警器，快引擎只是受害者；根因在上游 VIF1 数据入口**，须沿数据流往上游找。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

[R2-40] **修法（R15 正确语义）**：删除 R16-D 块；GIF IMAGE 欠账 `m_vif1PendingPath2ImageQwc` 只在 DIRECT 分支内记账与兑现（`chunkQw=min(pending,qwCount)` 切合成包）；两次 DIRECT 之间的 UNPACK/MSCAL/FLUSH/NOP 照常执行——GIF IMAGE 数据只能经 DIRECT/DIRECTHL 载荷到达 GIF。消融验证：`PS2X_VIF1_NO_R16D=1` 下 FPS 9–11、vsyncTick 911、taken=1,576,320、fallback=0、标题画面正常；修复后默认环境 60s：FPS 9–10、vsyncTick 912、taken=1,567,488、fallback=0、presents=630、gpuPrims=8,975,280、gpuDraws=307,672、avgBatch=29.172、cpuPrims=0。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

[R2-41] **探针互斥坑**：`PS2X_PROBE_VU3D=1` 置 `s_vuAnyProbe=true` → `s_vu1FuncCfgOk=false` → 快引擎整条旁路（不产 vfbdump/vitrace）；要在快引擎开着时记录事件环，必须用独立开关 `PS2X_VIF1_TRACE_RING`（`g_epRingAlways`），且该开关不得纳入 `s_vuAnyProbe` 判定。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

[R2-42] **已知噪音不得当改动依据**：8 条 `[gs:warn] IMAGE packet truncated`（avail=0 expected=2048/64）在 R15 基线/消融/fix1/fix2 都存在，属已知噪音；**严禁为消警告在缺证据情况下改 GS 解包逻辑**——R16-D 正是被这类警告启发而犯错。来源：`ApeEscape3_R16黑屏排查与修复报告.md`。

### 5.2 线程归属、fence 与等待纪律

[R2-43] **线程与等待字段归属**：EE 主线程（GameThread）在 VIF1 fence/enqueue、GS fence/反压上阻塞；`vif1_fence`/`vif1_sync_lag` 守卫在 `t_onVif1Worker` 时 early-return，票据标 "EE thread only"；`gs_fence` 先 `gsFlushPending()` 再等 `st.q.empty() && !st.busy`；`gs_backpressure` 生产者混合（EE PATH3 提交侧 + Vif1Worker GIF 回调），计数器可能聚合两侧，不能单标 EE；`vif1_worker_busy/idle` 属 Vif1Worker（不是 GS worker）。来源：`165747_13d04d_6_r10_b3_g1-s2_evidence_v2.md`。

[R2-44] **等待/排空纪律**：等待/排空必须走既有 worker 队列与 `g_waitTicks` 口径；**不得在 VIF 解释循环内自旋忙等**。FLUSH 语义三命令不可混用：FLUSHE 不等 PATH，FLUSH 不等 PATH3（E-bit XGKICK 除外），FLUSHA 等 PATH3。来源：`r10_b3_g2-0-hw_report.md`、`165747_13d04d_6_r10_b3_g1-s2_evidence_v2.md`。

[R2-45] **停机顺序硬约束**：先封提交入口（EE/game requestStop）→ 排空消费者（vif1/copier→arbiter GS→vpExec/vpExec2）→ 探针（RPC/probe_ae/probe_prof/AN1）→ 日志 daemon 最后；全部 join 完成后才释放池/状态/缓冲；热重启复用同一序列；**禁止持锁 join、禁止 join 后再投递**。来源：`r16_critic_report.md`、`r16_builder_d_report.md`。

[R2-46] **arbiter 死锁规避**：join 不持锁——句柄锁内 `std::move` 到局部 `toJoin`，释放 `st.m` 后才 join（持锁 join 时 worker 回调完重获 `st.m` 会阻塞，主线程持锁等 join 自死锁）；排空谓词 `q.empty && !busy` 满足才移交线程；`cvWork` 唤醒消费者、`cvIdle` 唤醒背压/排空生产者；stop 仅锁内读写，worker 句柄只锁内移交；reset 先 shutdown 再加锁清状态。来源：`r16_builder_b_report.md`。

[R2-47] **EE 自旋等待要退化为有界睡眠**：`func_17A2A0` 的 `while(*0x29C7D0==1)` 空转抢核；`gow_espera.cpp` 改 100µs 步长睡眠并按 294.912MHz 补计周期（28–31→51–60 fps，VU1 18→9ms/帧）。信号量忙循环案例：`0x282148` stub 返回 0 触发信号量清理删除，改返回 1 后 thread2 正确阻塞。来源：`RENDIMIENTO.md`、`PS2_PROJECT_STATE.md`。

[R2-48] **调度器优先级反转**：真实 EEOS 规则 0 最低、127 最高、大数赢；旧调度器从 0 向上扫、小数号可抢占，致启动线程 prio0 垄断 CPU、游戏线程 prio1 永不调度；patch 47 改 `selectReady/requestPreemptionIfHigher/hasReadyAtOrAbovePriority/changePriority` 扫描方向。来源：`jp-edition-boot-fixes-2026-10-29.md`。

[R2-49] **其他已记录死循环/卡死根因**（排查时对照）：空队列 NULL 链表（`sub_0023B9D0`，队空 count=−1，链表头读 scratchpad[0x38] 永不相等）；heap free list 损坏（0x13DD20）；RB-tree NULL 对象（0x29DA60）；`0x171008/0x15F1E8` 列表自旋用 bounded hook（256 节点 + 范围检查）；IPU stub 曾调美版地址 0x00126428，选难度时跑绘制循环卡死 EE。来源：`jp-edition-boot-fixes-2026-10-29.md`、`game-internals.md`、`PS2_PROJECT_STATE.md`。

[R2-50] **已排除项（避免重复排查）**：`s_vuImmFlags`/`s_vuImmWrites`（`PS2X_VU_IMMF/IMM`）默认 OFF，`=1+=1` 组合无效；`PS2X_VU1_FAST=1` 复测同样卡死；missing-target 旧 `std::abort` 改 `MissingFunctionPolicy(SkipCallDebug)` + 日志；GS 三处副本隔行门控只影响画面合成，不碰 EE/VIF1 指令流；CPU/VK 后端改动与该卡死无关。次要嫌疑待核：`dispatchGuestBranch` 跳转语义（嵌套调用 vs `ctx->pc=targetPc; return false` 回中央调度）；`UploadFrame` `smode2_bq` 偏移错（读 0x40=SYNCH1，SMODE2 在 0x20，只影响显示裁剪）；STC 清除时机。来源：`q03.md`。

---

## 6. VU1 / VU0 / 微码（F6，红线）

[R2-51] **三降级路径**：录制 AOT 生成 C++ → 未覆盖块进程内 x64 JIT（10–65µs/块，约 14× 精确引擎，指令数 0.99× AOT）→ 精确解释器（慢 10–20×）。微码运行时才上传到 4KB 微内存，安装时看不到全部；入口白名单 0x0008（主调度器）/0x0040（一次性初始化），其余 `s_fbPc=0xF001`；0x0040 一个 handler 后 END，100% idle 是设计使然。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`vu1-x64-jit.md`、`r8_b3_vu1_report.md`。

[R2-52] **结构不支持的 block 必须留在 exact engine**：记 `State::failed`，不得强推 native；JIT 首访延迟十几到几十微秒/块，几十块同时进就是几毫秒瞬时卡顿。来源：`vu1-x64-jit.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。

[R2-53] **入口守卫（decline(0) 回退解释器）**：`m_xgkick.active || st.branchPending || st.ebit || m_stopRequested || st.haltAfterDelaySlot` 任一成立即回退；Level B 内核（lbFull/lbCopy/lbVert/lbLoop/lb8）同构守卫。来源：`vu1-x64-jit.md`、`r10_b3_g2-0-hw_report.md`。

[R2-54] **翻译结构检查（不支持即留精确引擎）**：branch 非倒数第二对、branch 在 delay slot、branch+E/D/T、CLIP+FCSET 同对、`h1+(h2|h3)` 上下位读写 hazard。MAC 写者 ADD/SUB/MADD/MSUB/MUL DEST≠0（macW），CLIP/FCSET（clipW）；flag 读 FlagSrc 按周期差可见性判断。来源：`vu1-x64-jit.md`。

[R2-55] **有意丢弃的状态**：MAC/STATUS/flags/cycles/exit 寄存器在功能引擎有意丢弃；CLIP 位只有 SSE 标量实现，AVX2 不计算 CLIP 标志；`execFmacFast` 只更新 FMAC 结果与 MAC/status，**不碰** FlgRing、`vu0_clip_flags`、`vu0_q`、`vu0_r`、`vi`、cycle 计数；影响 clip/vi 的指令未在白名单内即 `return false` 回退。来源：`r8_b3_vu1_report.md`、`r10_b3_g2-0-hw_report.md`。

[R2-56] **双缓冲 / XTOP / ITOP**：双缓冲翻转对应物是 VU 内存 1023 槽交换 + XTOP（rigid epilogue ILW vi6/vi7 from 1023 → `stqi(1023)` → `kick(vi7)` → `R.vi[12]=top`）；ITOP 在功能引擎被显式忽略（`(void)itop;`），真实 ITOP 更新/双缓冲语义在 `ps2_vif1_interpreter.cpp`。来源：`r8_b3_vu1_report.md`。

[R2-57] **回退 undo log 纪律**：每步记录被改写 qword 原值，失败回滚全部副作用并 `return false` 退解释器；`LAZY_UNDO` 未实现——快照必须在第一次 VU 写之前；须确认 run 期间无其他线程写同一 16KB（VIF1 worker 串行化/DMA 顺序）；调用方恢复/998 槽缩放回写须兼容；基线 fallback=0 懒恢复零覆盖，须强制 fallback+replay 对照。来源：`r8_b3_vu1_report.md`。

[R2-58] **入口 lane 推测**：JIT 编译时以 `cleanLanes(vu.m_state)` 为入口假设，代码依赖的 lane 成 `VU1NativeLanes::req`；`runNative` 与 `chain()` 每次入口对 req vs known 查（known 来自每块 gen/keep 摘要，**绝不能声称不干净**）；失败 `vu1x::despeculate(fn)` 同 key 重编 vf00-only 入口 req=0 重建 slot；推测 ld 仅在 ldn 会给同位时用，MADD/MSUB 向量操作数全 4 lane。来源：`vu1-x64-jit.md`。

[R2-59] **已修 VU1 bug（避免回归）**：registry UAF（改原位更新）；同对 upper/lower 写同一 VF 寄存器——exact engine 保留 upper 结果，lower 写丢弃（`suppress_vf`）；MAXi/MINIi 未 clamp、I 原始读不干净。来源：`vu1-x64-jit.md`。

[R2-60] **Fast VU 语义边界**：跳过操作数 Inf/NaN 归一化与 MADD/MSUB 宽位溢出检查，clamp 仍生效；4000 条记录中 23 条（0.56%）与精确引擎不同，且均为非规格化输入；Fast VU 是语义近似，**非逐比特**。chain 40–58% 与 XGKICK 12–15% 不受 Fast VU 影响。来源：`gow-native-pc-架构与老电脑流畅优化全解析.md`、`PS2_PROJECT_STATE.md`。

[R2-61] **遗留待核（不得当已正确）**：ESIN 未见显式角度约化（mod 2π / 象限折叠），大角度输入多项式误差放大；多项式系数为 host 浮点近似，未对照真机 EFU 定点微码表；`vu1_native_hand.inc` 与解释器/`vu1_hot_ops.h` 逐算子一致性未复核；VU0 fast 路径未逐指令对照；状态位 sticky bit 未建模；无 unwind 表；RWX 1GB。来源：`r10_b3_g2-0-hw_report.md`、`vu1-x64-jit.md`。

[R2-62] **生成器同步纪律**：`vu1n_gen.py` 语义改动必须同次移植到 `vu1x::translate`，fuzz 捕漏移植；JIT 输出与生成器 C++ 位级等价是被信任的前提。来源：`vu1-x64-jit.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。

[R2-63] **VU1 当前不是主墙**：DX11 软件光栅/绘制墙占帧时间约 88%；重负载战斗瓶颈在 VU1 CPU 时，VIF1 大包 2.5–2.9MB 需约 20ms CPU，帧 1.8+20≈21.6ms；60fps 需降 VU1 约 30% 或 EE/VU1 重叠（提前 FINISH 有呈现半成品帧风险）。来源：`r8_b3_vu1_report.md`、`RENDIMIENTO.md`。

[R2-64] **VU0 fast 回退闭环**：分类器未覆盖指令由 `return false` 拦截，不进入 fast 执行器，无静默跳过；fast 开关 `PS2X_VU0_FAST`，校验开关 `PS2X_VU0_FAST_CHECK`。来源：`r10_b3_g2-0-hw_report.md`。

---

## 7. DX11 / D3D11 根因（F7）

[R2-65] **现状基线**：UAV 路径约 1.0 FPS、895ms 帧间隔，draw 259ms、upd 53ms；每帧 930 万次未受 Hi-Z/Early-Z 剔除的软件着色 + UAV 写放大；PS 对 4MB VRAM 逐像素 `Interlocked` RMW，千万级原子/帧打满 HD4400（20 EU）。三层瓶颈：逐图元 UAV 原子光栅（GPU 墙，约 60% 帧时）+ 每 run 整段上传（CPU upd 墙）+ 每子批槽位更新。来源：`zhz3_dx11.md`、`第8轮蜂群性能优化完整报告.md`。

[R2-66] **根因一：每图元 Flush/Sync(Finish)/PushGpu 后单三角 Draw**。原文佐证：`avgBatch=1.044`、ovl 打断约 97%、一图元一 `Draw(4,1)`；UAV 软路径一图元一次 Draw。修法方向：硬件光栅路径由 ROP/Early-Z 保序，不必按 bbox 拆批；连续同态段合并为实例化批量 Draw（`DrawInstanced`），减少每图元的 Flush/Sync/PushGpu 往返。来源：`第8轮蜂群性能优化完整报告.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`。

[R2-67] **根因二：纹理/混合/深度状态漏斗过度回退**。源码实证 `hwEvaluate` 拒绝：非三角族、fbpsm≠0、`zmask==0 || ztst≠ALWAYS`（HW_R_Z_WRITE）、DATE、ABE、PABE、FBA……；原因码 4=纹理 PSM、5=索引 CLUT/纹理尺寸；纹理区间 `[texBase,texEnd)`（按 tbp0/tbw/psm/tw/th 算真实字节区间）与 FBP/ZBP 或 `hwOwned_/batchColor_/batchZ_` 相交即回退。**注意**：用户诊断中"对所有带纹理图元直接返回 TextureEnabled 回退 CPU""仅放行 ZMSK=1 && ZTST=1(Always)""enableHwBlend=false 使混合回退"这三个精确符号/条件，在资料夹原文中未见同名实现，需对照当前仓库 `gs_dx11_eval.cpp` 源码核验；资料中可确认的是白名单漏斗确实把绝大多数图元拒到 CPU/UAV 路径。来源：`165352_14548c_7_r10_b1_g1-s2_evidence.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`。

[R2-68] **ZMSK 位口径（矛盾标注）**：上游证据文件口径为"战斗窗 `zmask1`（不写深）仅 0.004%，99.99% 为 `ZMSK=0`（开写深）"；任务书 §3.3 改判口径：只有完整联合状态、深度精度、混合和页交接均证明等价时才进原生 D32F 路径，**任何不支持或未证明安全的状态（含 ZMSK=0）必须保序回退 UAV 安全路径，覆盖率不达标不得通过禁止回退强行达标**；禁止在 `DepthEnable=TRUE` 时用常数 z=0 冒充原始深度测试。用户诊断里的"ZMSK=1"位约定与上游相反，落地前以源码位定义为准核对。来源：`165352_14548c_7_r10_b1_g1-s2_evidence.md`、`165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md`。

[R2-69] **根因三：Present 路径双向拷贝**。原文链路：`flushPending()` → `pullGpu()`（CopyResource + 阻塞 Map 读回）→ QPC → `cpu_->Present()` → `finalizeFrame`；`PresentationFrame` 携带 `std::vector<uint8_t> pixels` host 侧像素副本。4MB host 镜像每帧读回 + pixels 上传呈现，至少一次量级双向拷贝。frameWall 已修到 pullGpu 之后（避免错位一帧）。**"raylib `UpdateTexture()` 逐帧喂 pixels"的具体调用点在资料夹原文未见，需对照当前平台呈现层核验**；`host_present=raylib_gl` 文案存在，但 swapchain 文案写死、不随后端变化。来源：`r8_critic_report.md`、`zhz3_dx11.md`、`165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md`。

[R2-70] **根因四：同一份 vram 缓冲同时当颜色/深度/纹理，SRV/UAV 绑定冲突**。原文实证：创建 `vramBuf` 时传了 `D3D11_BIND_SHADER_RESOURCE`，却把 srv 出参传 `nullptr`，从未创建 `vramSrv`；HW_RT 路径 PS 只读取 vram 做纹理/CLUT 采样、绝不写 vram，却仍把 vram 作 UAV 经 `OMSetRenderTargetsAndUnorderedAccessViews` 绑定。后果：经 UAV 读显存绕过只读 SRV 的 L1/L2 纹理缓存，每次采样变成高延迟非缓存全局读；RTV+DSV+Dual-Source+UAV 同绑触发 Haswell 管线保守串行化与 Hi-Z/RCC 降速。修法：为 vramBuf 创建只读 SRV `g_dx.vramSrv`；`hwInitPs` 改 `StructuredBuffer<uint> vram : register(t1)`，`hwPs`/`hwPsDiscard` 改 `t3`；默认非探针模式用标准 `OMSetRenderTargets(1, rtvs, hwDsv)`，实现 0 个 UAV 绑定。D3D11 禁止同资源同时绑 SRV 与 UAV 属通用绑定规则；"t0/t1 全设 nullptr"的具体行号在资料夹未见，需对照当前源码核验。来源：`zhz3_dx11.md`。

[R2-71] **跨路径解绑泄漏**：`unbindGpuState()`/`resolveHwRt()` 只清 3 个 UAV/SRV（u0..u2），漏清 u3 与 t3；`bindGpuState()` 未检查 `hwBound_.valid`，HW_RT 切回 legacy UAV 批次时可能跳过绑定用错着色器。修法：统一清空全部 4 个 PS SRV（t0..t3）与 4 个 UAV（u0..u3）并复位 `hwBound_.valid=false`；`bindGpuState()` 入口显式 `if (hwBound_.valid) unbindGpuState();`。来源：`zhz3_dx11.md`。

[R2-72] **脏页派发过保守（用户诊断第 4 点）**：原文实证硬伤 4——哪怕只有 2–8 个脏页需初始化/回写，GPU 也发射 512 个退化四边形实例或 512×64=32,768 个 CS 线程逐一查 bitmask 再 `return`；每帧约 25 次 HW/UAV 切换，近百万次无用线程调度。修法：`initHwPagesForBatch`/`resolveHwRt` 改为紧凑 `activePages` 派发（仅 activePages 实例/线程组，64 线程/组）。**"EstimateTargetPages() 按整行 `fbw*64*bpp` 估脏页、小三角形标脏大片页"这一具体函数与估页公式在资料夹原文未见同名实现，需对照当前 `gs_dx11_vram.cpp` 核验**；可确认的方向是页集应按真实 bbox/页交集求交（`batchColor_|batchZ_` 与 `gpuColor_|gpuZ_` 求交），不要按整行整帧宽标脏。来源：`zhz3_dx11.md`、`r9_g2_c1_m2_preaudit.md`、`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-73] **回退 UAV 的条件清单（HW_RT 漏斗）**：DATE（读 RT Alpha 判定）；ATE=1 且 AFAIL!=KEEP；COLCLAMP=0（mask）；亚字节位掩码；保留值(3)非法；DestAlpha×2；overbright>1.0；非常规 ABE；PABE/FBA/FGE(FOG)/DTHE/TEX-FB 重叠/非法裁剪盒；索引 CLUT/纹理尺寸不支持；非三角族；非常规帧缓冲 PSM。`ATE1/ATST0/AFAIL1` 走 `DepthEnable=TRUE` + `DepthWriteMask=ZERO`。来源：`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（FIX-8）、`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-74] **双源混合**：FL10_1+ 能力检测（HD4400 FL11_1），不支持回退 UAV；`OMSetRenderTargets` 只绑 1 RTV（NumViews=1），`SV_Target1` 仅混合源、禁 RTV/SRV 别名；调试层验证。遗留待实测：`SRC_ALPHA` 与 `INV_SRC_ALPHA` 共存时硬件按翻倍后输出 alpha 算 `1-a'`，与 PS2 `1-As/128` 有偏差；ZTST→D3D11 比较映射依赖"PS2 Z 已反深度"假设，未反深度时 GEQUAL/GREATER 方向反转；VS 丢弃 C++ 顶点 `invW(Q)`，透视校正/齐次除法未处理。来源：`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`（FIX-12/13/14）、`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-75] **HLSL / cbuffer 踩坑**：`linear`/`pass` 是保留字；全局 `const` 须 `static const`；字符串 >24KB 拆分；`NOMINMAX`；Y 翻转（D3D11 视口 y 向下）；`HwAux uint g_mask[16]` 违反 HLSL 16 字节数组步长规则，致 `g_fbp/g_fbw/g_zbp/g_zmask` 全读成 0——改 `uint4[4]` + `uint4 g_pages[128]`；cbuffer 布局 16B/双 uint 对齐须与 VS/PS 一致。SM5 无 fp64，Z 插值用 double-single 48-bit 尾数。来源：`zhz3_dx11.md`、`DX11渲染后端技术文档.md`、`ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md`。

[R2-76] **设备移除与交换链**：`isDeviceRemovedHr` 遗漏 `DXGI_ERROR_DEVICE_HUNG` 与 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`；Map 失败 latch 设备移除 sticky，置 `dxReady_=false` 后不得继续使用 RTV/UAV。Present 用 `DXGI_SWAP_EFFECT_DISCARD`（Win7 时代），在 Win10 DWM 下强制多一次位块拷贝；路线图为 `D3D11CreateDevice` + `CreateSwapChainForHwnd` 自建交换链。来源：`zhz3_dx11.md`、`DX11渲染后端技术文档.md`。

[R2-77] **三类同步屏障（六处 resolve 触发点）**：BeginTransfer / UploadImage / pushGpu / pullGpu / Present（flush+pull）/ FBP 切换（`activateHwTarget`）。UAV 回退分支 resolve 后显式 `pushGpu()` 再 `bindGpuState()`，保证 UAV RMW 看到 HW 结果；`hostNewer_.orWith(hwOwned_)` 与 pushGpu 上传闭环；FBP 切换 resolve 后建议显式 pushGpu（现靠 texOverlap 兜底，脆弱）。来源：`第8轮蜂群性能优化完整报告.md`、`r8_critic_report.md`。

[R2-78] **RING 描述符冲突**：`BUFFER_STRUCTURED` 与 `CPU_ACCESS_WRITE` 按 MS 文档不可兼得；`WriteDiscard` 生命周期须在每次 Map 后明确；ring 回绕不得覆盖 GPU 仍在读的旧区间。来源：`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-79] **开机 FMV / logo 路径**：片头 FMV/logo 走 FXC 经典帧捕获路径（`ps2_runtime.cpp` PROBE-FXC2），绕过 `GSRasterBackend::Present`；播片 guest 不发 GS kick。RD takeover 非 classic 分支不调后端 Present，但锁块仍执行。排查首帧/黑屏时须区分这两条路径。来源：`DX11渲染后端技术文档.md`、`r9_g2_b2_persist_audit.md`。

---

## 8. 与上一轮摘要的矛盾 / 待核标注

[R2-80] **覆盖率口径**：上一轮 v2 已标注——漏斗 ABE 口径是"ABE 开启率 99.98%"（M1 准入漏斗因 ABE 几乎全拒），kind1 97.98%；"拒 95%+"是概数，正式结论用 99.98% / 97.98%，且各边际百分比禁止相乘当联合覆盖。本轮沿用该口径。来源：`experience_digest_v2.md`（D2）、`165352_14548c_7_r10_b1_g1-s2_evidence.md`。

[R2-81] **ZMSK 位方向**：用户诊断写"放行 ZMSK=1 && ZTST=1(Always)"；上游证据文件以 `ZMSK=0` 为开写深。两者位约定相反，落地前必须以当前仓库 `gs_dx11_eval.cpp` 的位定义为准，不得照搬任一口径。来源：见 [R2-68]。

[R2-82] **资料中未见、需自行验证的清单**：① GL 后端如何接入 16 纯虚方法的 `gs_backend.h` 接口；② "TextureEnabled 直接回退 CPU"与 `enableHwBlend=false` 的具体实现；③ Present 层 raylib `UpdateTexture()` 调用点；④ `EstimateTargetPages()` 整行估页公式；⑤ t0/t1 SRV 全置 nullptr 的具体行号；⑥ UMA/统一内存架构在本项目代码中的显式抽象。以上均无原文依据，不得写入下游结论当作已证事实。

---

## 9. 对实现的硬性要求与禁忌 checklist（验收标准）

1. **不得卡死在 VIF1 DMA**：异步 VIF1 worker 路径下，禁止在 VIF 解释循环内自旋忙等；所有等待/排空走既有 worker 队列与 `g_waitTicks` 口径；fence 守卫按 `t_onVif1Worker` early-return，票据归属 EE 线程。
2. **VIF1 指令流字节解释必须保真**：IMAGE 欠账只在 DIRECT/DIRECTHL 分支内记账与兑现；不得凭"下一条不是 DIRECT"就把后续 qword 当像素吞掉；两次 DIRECT 之间的 UNPACK/MSCAL/FLUSH/NOP 照常执行。
3. **FLUSH 三命令语义不可混用**：FLUSHE 不等 PATH，FLUSH 不等 PATH3（E-bit XGKICK 除外），FLUSHA 等 PATH3。
4. **停机顺序**：封提交入口 → 排空 vif1/copier/arbiter GS/vpExec → 探针 → 日志 daemon；全部 join 后才释放资源；禁止持锁 join、禁止 join 后再投递。
5. **VU1 结构不支持的 block 必须回退精确引擎**：记 `State::failed`，不得强推 native；入口守卫（xgkick.active/branchPending/ebit/stopRequested/haltAfterDelaySlot）任一成立即 decline(0)。
6. **VU1 回退闭环**：失败走 UndoLog 全量回滚已改写 qword 后 `return false` 退解释器；快照必须在第一次 VU 写之前；确认 run 期间无其他线程写同一 16KB。
7. **未证明安全的 VU1/GS 状态一律保序回退安全路径**；覆盖率不达标禁止通过禁止回退强行达标；禁止 `DepthEnable=TRUE` 时用常数 z=0 冒充深度测试。
8. **跨后端/跨路径切换必须显式解绑**：切回 legacy 前检查 `hwBound_.valid`；全清 t0..t3 与 u0..u3；切换前刷出待提交批次；防止着色器串扰。
9. **同一资源禁止同时绑 SRV 与 UAV**：只读采样走 SRV，可写走 UAV；HW 渲染目标读回必须经 fence/事件做 RTV→staging→host resolve/copy，禁止只靠 `hostNewer_` 页集推断 RTV 脏页。
10. **脏页集按真实 bbox/页交集求交**：不按整行、整帧宽标脏；初始化/回写只派发 `activePages` 个实例/线程组，禁止空转 512 实例或 32,768 线程。
11. **减少双向拷贝**：Present 路径避免每帧 4MB 量级 readback + pixels 副本；读回优先 PBO/FenceSync 异步收割；上传走环形 NO_OVERWRITE 缓冲，避免每帧/每 Draw `UpdateSubresource` 与频繁 MAP_WRITE_DISCARD。
12. **环形缓冲安全论证前置**：范围、对齐（2 的幂，顶点 16B）、回绕、GPU 未完成读取覆盖、WRITE_NO_OVERWRITE、设备丢失/失败路径逐项过；DYNAMIC_RING 类实测负收益方案不得翻默认。
13. **合批状态键完整**：深度/混合/alpha/FBMSK/DATE/PABE/FBA/FOG/DTHE/纹理配置任一变化先 flush 再开新批；不支持就整批回退，不在一个 Draw 里塞两套 OM 状态。
14. **硬件光栅合批不受 bbox 重叠拆批限制**（ROP/Early-Z 保序）；仅 UAV 软路径保留冲突拆批；目标 avgBatch 从 1.044 提到 15~50+。
15. **GL 后端能力分级**：4.6→4.3 逐级尝试，GLSL 430，`glTextureBarrierNV`/`glBufferStorage` 可选；拿不到硬件渲染器降级软件光栅兜底；禁止假设 4.3+ 一定可用。
16. **便携基线**：`-march=x86-64-v2`（SSE4.2/POPCNT），AVX2 显式 opt-in 并查 CPUID.7 EBX bit5；发布编译禁止 `-march=native`；AVX2 对 VU1 无收益，不做宽度堆砌。
17. **状态去重只做参数级**：prelude/绑定在参数没变时跳过重复调用；不要做"整条管线状态缓存 + 跳过 setter"（实测负收益）。
18. **被证伪实验不重做**：见 [R2-7] 清单；尤其不要把 std140 UBO 替代 glUniform、跨 CLUT 图集合批、TEXFLUSH no-op、一刀切过滤透明混合当优化。
19. **诊断开关默认关**：关闭时热路径只留 bool 读 + 预测分支；探针互斥判定（`s_vuAnyProbe`）不得混入独立事件环开关；观测开销本身会拖慢帧率，正式运行不得常开诊断。
20. **设备移除 sticky**：Map/设备失败后置 `dxReady_=false`，后续不得继续用 RTV/UAV；错误码覆盖 `DEVICE_HUNG`/`DRIVER_INTERNAL_ERROR`。
21. **编译器生成代码纪律**：`vu1n_gen.py` 语义改动同次移植到 `vu1x::translate`；Fast VU 是近似非逐比特，对比基线必须 fallback+replay；fuzz 捕漏。
22. **帧率口径**：验收看 guest 帧 p95/p99 与最长慢帧，不看平均 FPS；guest_flip_hz 与 host_hz 分开统计；不得把 host 呈现次数当游戏帧率。
23. **只读约束**：不修改资料夹与 `ps2xRuntime` 既有源码做结论依据；新改动默认开关为 0/关，回滚方式为不设环境变量；未编译/未运行验证的条目标"待实测"。
24. **证据纪律**：每条结论可追溯到具体 md 文件；无原文依据的写"资料中未见，需自行验证"；失败数字与成功数字同样保留，不得省略。

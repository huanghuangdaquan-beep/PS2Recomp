# round3 总结（供主控查阅）

- 时间：2026-12-21（Asia/Shanghai）；项目：`C:\Users\nb\Desktop\ps2recomp`（分支 `feat/dx11-gs-backend`，HEAD=ad1f68c，raylib 5.5 前端）。
- 本轮目标：P0-1 OpenGL 3.3 Core GS 后端代码包；P0-2 DX11 六项根因修复；P1 纯 CPU/核显流畅优化；P2 VIF1 DMA 卡死 / VU1 bug 排查结论。

## 一、阻断结论（必须先看）

**本轮未能从 4 Neon 取到任何代码或设计正文。** agx 握手成功（页面配置、XSRF、模型列表正常返回），但 `generate` 执行被上游持续拒绝：

```
phase=FAILED, code=1060, message="Precondition check failed."
conversationId / requestId / responseId 均为空
```

模型核对不满足验收：生效配置仅 `模型=Neon (pro) [e6fa609c3fa255c0]`，正文回执未出现"实际响应模型: Neon / 4 Neon"。按任务规则，该结果判失败并丢弃，未据此产出任何代码。

### 已逐项排除/重试（全部仍 1060，证据见 `conversation.md` 轮 01）

1. `agx sync` / `agx login --cdp` 重新拉取页面配置、XSRF、实时模型列表；
2. 通道 webchannel ↔ http；模型 neon(Pro) ↔ helium(Fast)；feature remy ↔ chat；effort max ↔ low；
3. 本地代理 65532(nano) ↔ 7897(Clash Verge)；
4. 续问上一会话 `c_3f8e1cee3bcf9228`；显式 `--mode-id e6fa609c3fa255c0`；
5. 最小提示词 `hi`，排除提示词长度/内容触发。

### 判定与待办

- 属账号/区域/entitlement 或服务端灰度门禁，本地 cookie/通道/代理侧未发现可绕过点；非 curl 35、非超时、非客户端截断（raw 模式确认订阅首帧即 FAILED）。
- **恢复路径（需人工/后续轮次执行）**：优先 `agx login --cdp-login` 用可见专用浏览器完成一次 Google 登录续期；之后按 `body_01.md`…`body_20.md` 顺序，用 `_agx_run.ps1 -N <NN>` 逐轮取码；每轮必须复核回执含"实际响应模型: Neon / 4 Neon"，否则丢弃重问。

## 二、各轮题号 → 产出（本轮状态）

| 轮次 | 主题 | Neon 产出 | 备注 |
|---|---|---|---|
| 01 | GL 总体架构/文件清单/接口映射/env | 无（1060 阻断） | body 已备，prompt_01/reply_01 为阻断证据 |
| 02 | GL 公有头 `gs_gl_backend.h` | 无 | body_02 已备 |
| 03 | GL 设备/上下文/WGL/能力分级 | 无 | body_03 已备 |
| 04 | GL VRAM 承载/纹理采样写回 | 无 | body_04 已备 |
| 05 | GL 合批顶点环/状态键/溢出安全 | 无 | body_05 已备 |
| 06 | GL 着色器 GLSL430/采样混合深度 | 无 | body_06 已备 |
| 07 | GL 后端实现上半（16 虚方法 part1） | 无 | body_07 已备 |
| 08 | GL 后端实现下半（Present PBO/读写 VRAM/工厂） | 无 | body_08 已备 |
| 09 | CMake + 前端工厂接线 + 诊断 env | 无 | body_09 已备 |
| 10 | DX11 #1 排空/脏页精确求交 | 无 | body_10 已备 |
| 11 | DX11 #2 同状态合批去单三角 Draw | 无 | body_11 已备 |
| 12 | DX11 #3 UAV/只读 SRV 分离，开 tme | 无 | body_12 已备 |
| 13 | DX11 #3b 混合放开/深度门放宽 | 无 | body_13 已备 |
| 14 | DX11 #4 Present 局部回拷 | 无 | body_14 已备 |
| 15 | DX11 #5 命中率策略 + 计数暴露 | 无 | body_15 已备 |
| 16 | DX11 #6 同步/线程安全 | 无 | body_16 已备 |
| 17 | CPU #1 脏矩形 Present | 无 | body_17 已备 |
| 18 | CPU #2 线程粒度/热点/AVX2 探针 | 无 | body_18 已备 |
| 19 | P2 VIF1 DMA 卡死根因/补丁 | 无 | body_19 已备（已喂 R2-36..50 条目） |
| 20 | P2 VU1 微码/通路 bug 结论/补丁 | 无 | body_20 已备（已喂 R2-51..64 条目） |

## 三、已固化进提示词的设计约束（上游恢复后即按此落地，不需重猜）

### OpenGL 后端要点（计划）
- 严格派生 `GSRasterBackend`，16 纯虚签名逐字一致；可加实现类公有辅助方法，不新增纯虚接口。
- 面向统一内存（核显）：顶点/常量累积可增长 VBO 或 persistent coherent map；按完整状态键分组，一帧合并为极少 draw call；避免 `glFinish`/同步 `glReadPixels`。
- Present 双 PBO 轮换 + `GL_SYNC_FENCE`，延迟取上一帧，只读显示矩形；VRAM 用一份 GL buffer/texture（`GL_TEXTURE_BUFFER` + texelFetch）；imageStore 可用则用，否则 FBO 光栅化 + blit。
- 能力分级 GL 4.6→4.3 逐级尝试，GLSL 430；拿不到硬件渲染器（GDI Generic 1.1）干净回退 `GSCpuBackend`；初始化失败/设备丢失粘性标记，后续全委托 `cpu_`，不崩。
- 默认 OFF：env `PS2X_GS_BACKEND=gl` 启用；`PS2X_GL_*` 诊断 env 默认关；不依赖 glad/GLEW，GL 入口 `wglGetProcAddress` 手写；C++20。

### DX11 六项修复对应文件/补丁（计划，详见 `code/manifest.md`）
1. 排空/脏页：`gs_dx11_backend.cpp`（`BindAndDrawBatch` 422-423 每图元 `cpu_->Flush()/Sync(Finish)/PushGpu()`）、`gs_dx11_vram.cpp`；整行 `fbw*64*bpp` 估页改为按 bbox minX..maxX 行页求交，只上传 activePages。
2. 合批 Draw：`gs_dx11_backend.cpp`（530 `Draw(4,1)` 单三角）+ 环缓冲；HW_RT 由 ROP/Early-Z 保序不拆批，UAV 软路径仍拆批；scissor 掩码剔除。
3. 纹理路径：`gs_dx11_vram.cpp`（同 `gpuBuf_` 同时建 SRV+UAV，违 D3D11 绑定规则）、`gs_dx11_eval.cpp`（192 tme 一律拒）、`BindAndDrawBatch`（511-513 t0/t1 置空）；分离只读副本，每批 `CopyResource`，t0/t1 绑只读 SRV；跨路径全清 t0..t3/u0..u3。
3b. 混合/深度：`enableHwBlend` 接配置/能力，走已有 `mapBlend`；深度门至少放行 ztst=Always 与只写/只读合理组合；ATE1/ATST0/AFAIL1 深度写掩码 ZERO；未证明安全保序回退；ZMSK 口径以当前源码 `if (!gs.zbuf.zmask || test.ztst != 1u) reject` 为准。
4. Present：`gs_dx11_backend.cpp`（338-351 先 `PullGpu` 整块 4MiB 再 `cpu_->Present`）；只回显示矩形，GPU staging 一次 map；完整 PullGpu 仅限 CPU 回退图元/ReadVram/Snapshot；frameWall 打在 pull 之后。
5. 命中率：放行策略 + `acceptedCount_/fallbackCount_/rejectCounts_` 按理由枚举暴露；debug panel/env 日志默认关；计数不改变绘制决策。
6. 同步/线程安全：保留异步 GS 线程排空语义；跨线程锁序不变；禁止 EE 在 VIF1 DMA 等待自旋忙等；VU1 状态不乱；停机顺序与持锁 join 禁令；设备移除 sticky 覆盖 `DEVICE_HUNG/DRIVER_INTERNAL_ERROR`。

### CPU 优化补丁清单（计划）
- 脏矩形 Present：只转换/上传变动 scanline；减少全帧 `pixels` 重建与全量 `UpdateTexture`；保持 capture 快照/behind 队列/preferredSource/双 CRT 合成/alpha 归一化语义不破坏。
- 多线程光栅：`SetRasterThreads` 粒度映射到分片；避免每图元加锁/分配；热路径 env 只读一次；AVX2 显式 opt-in + CPUID.7 EBX bit5；基线 x86-64-v2；禁 `-march=native`；AVX2 对 VU1 无收益。

### VIF1/VU1 结论（计划输入已备，结论未取）
- 已喂入 digest：R2-36..50（pending-image 误吞为已钉死根因；IMAGE 欠账只在 DIRECT/DIRECTHL 记账；FLUSH 三命令语义；fence 归属/排空谓词；调度器优先级方向；已排除项）与 R2-51..64（三降级路径；入口守卫；翻译结构检查；丢弃状态；XTOP/ITOP；UndoLog；lane 推测；已修 bug；Fast VU 近似边界；遗留待核；生成器同步纪律）。
- 待 Neon 结合 `ps2_vif1_interpreter.cpp`、`vu/ps2_vu1_*`、`DMA.cpp`、`EeScheduler.cpp`、`ps2_runtime.cpp` 给根因假设排序与函数级补丁。

## 四、未验证 / 风险 / 需要实测的点（继承自任务与 digest，恢复后逐条标注）

- GL：WGL 隐藏窗口上下文 vs 复用 raylib 上下文；4.3 以下降级；imageStore/`glBufferStorage`/持久映射可用性；HD4400 级 Gen7.5 核显合批与带宽表现。
- DX11：双源混合能力与 `1-a'` 偏差；反深度前提缺失时 GEQUAL/GREATER 方向；VS 齐次除法；RTV/DSV/UAV 同绑在 Haswell 的串行化；局部回拷在当前呈现层的边界。
- CPU：脏矩形与隔行场模式/双缓冲清屏竞态；线程数与帧时间 p95/p99、最长慢帧（guest 帧口径，不看平均 FPS）。
- VU1：ESIN 角度约化、EFU 定点系数、sticky bit、`vu1_native_hand.inc` 与解释器逐算子一致性；Fast VU 非逐比特，对比基线必须 fallback+replay。
- 证据纪律：资料中未见原文依据的点（如 `EstimateTargetPages` 整行公式、raylib `UpdateTexture` 调用点、t0/t1 置空具体行号、UMA 显式抽象）一律标"资料中未见，需自行验证"，不写成已证事实。

## 五、本轮产物路径清单（round3 目录）

- 提示词组装：`_common.md`（接口/类型/现状/digest 硬约束）、`body_01.md` … `body_20.md`（各轮具体要求）。
- 运行脚本：`_agx_run.ps1`（webchannel+neon 调用、35 重试、模型/截断核对、回执解析；不含删除操作）。
- 会话记录：`conversation.md`（轮 01 阻断证据与排除清单）。
- 代码清单：`code/manifest.md`（目标文件规划与【完整/截断】标注规则；当前无源码落盘）。
- 阻断证据：`prompt_01.md`、`reply_01.md`、`reply_01.err`。

## 六、未完成项（上游恢复后继续）

1. 按轮 02→20 顺序取码，逐轮核对 4 Neon 回执；截断则 `-r` 续问并另存 part2。
2. 从 reply 按 `code/manifest.md` 相对路径还原源码，回填完整/片段标注。
3. 补写本总结第三/四节的实际结论与对应 reply 文件；所有未编译/未运行项标「待实测」。

## 七、退避重试窗口执行结果（2026-12-21 18:27 更新）

- 已按 30–60s 退避完成 20 次尝试（新会话 ↔ 续问 `c_3f8e1cee3bcf9228` 交替），全部 `code=1060 Precondition check failed.`，坐标三 ID 均空；逐条记录见 `agx_retry_log.md`，回执原文 `retry/probe_01..20.md`。
- **窗口用尽仍 1060**：未取得 Neon 正文，P0-1/P0-2/P1/P2 代码与设计结论均未生成；`code/` 无源码落盘。
- 独立审查另见：`dx11_work/03_impl/agx_review/round4_independent_review.md`（commit 2b2814b 只读审查，P0/P1/P2 问题清单 + 修复任务单）。
- 上游恢复后：按 `_agx_run.ps1 -N <NN>` 顺序取码，新轮次 prompt/reply 用新文件名；未改源码、未 commit、未删除任何既有文件。

### 窗口2 结果（2026-12-21 18:40 更新）

- 第二批 10 次尝试（45–60s 退避，新会话 ↔ 续问交替）全部 1060；状态预检：账号已登录、cookie 完整、Neon/Helium/Auto 模型列表正常，无第二账号。逐条记录 `agx_retry_log_3.md`，回执 `retry2/probe_01..10.md`。
- **窗口2 仍 1060**：未触发 round5 Neon 审查，未取码；`code/` 无源码落盘。

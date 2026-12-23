# round3/4 最终汇总（主控整合，2026-12-22）

> 主控（OrganizerAgent）整合口径，不覆盖任何既有报告；细节以原始文件为准：
> - 实现报告：`round3_report.md`（含 §13 续收口）、`round3_fix_report.md`（round6 裁决修复）、`round4_report.md`（收尾）
> - agx 本轮回执：`dx11_work/02_agx/round4/live/reply_01..07*.md`（Q1–Q7，全 Neon High）、`round4_summary.md`、`code/`（29 文件抽取补丁）、`manifest_extract.txt`
> - agx 送审：`dx11_work/03_impl/agx_review/round6_prompt.md` / `round6_reply.md` / `round6_verdict.md`（必须改 7 + 建议改 3；会话 c_d4aad6db2668f2b2，Neon High）
> - 自检输出：`round3_selfcheck_*.txt`、`round4_selfcheck_*.txt`；计时：`round3_rebuild_timing.txt`、`round4_rebuild_timing.txt`；日志：`round3_build_four.log`、`round4_build_four.log`

## 1. 本轮提交（分支 feat/dx11-gs-backend，基线 83bb8bf）

| commit | 内容 | 规模 |
| --- | --- | --- |
| 16c5419 | glhw xyoffset 变换层扣减、DX11 状态签名补全、Fast 脏页估计、CPU 脏行簿记+AVX2 探针 | 22 files，+1069/−60 |
| 976a2a2 | glhw 闭环 P0 修复（Read/WriteVram 块单位、Present PBO 收割槽位、深度门、PBO 回退前 Pull）+ 自检 gl_selfcheck3/hw + VU1 入口守卫钩子（`PS2X_VU1_NATIVE` 默认 OFF） | 16 files，+923/−180 |
| 80895f9 | round6 裁决 R6-1..R6-9（单位契约裁定、PBO 槽位分流、xyoffset float 口径、dimx uint64、Fast 上界取整、CPU 脏行扣 ofy、Fast 行兜底条件化） | 11 files，+378/−85 |
| dd71039 | glhw strip/fan/SPRITE 展开（`PS2X_GL_TOPO_EXPAND`）、CPU↔glhw 回放对比自检、CPU 脏行 Present 微基准 | 18 files，+865/−21 |

合计 83bb8bf..dd71039：46 files，+3014/−125；`git diff --diff-filter=D` 为空；工作区无未提交跟踪改动。

## 2. 用户 6 项要求逐项状态

### 1) agx 后置代码合入（reply_10–20b）
- **VU1**：`ps2_vu1_safety_guards.h` 已接线——`ps2_vu1_core.cpp` `run()` 顶部入口守卫钩子（采样 xgkick/branch/ebit/stop/halt，调 `ShouldDeclineNativeEntry`），默认 OFF（`PS2X_VU1_NATIVE`），`vu1_guards_selfcheck` 16/16 PASS。
- **CPU**：AVX2 探针（CPUID.7 EBX bit5 + OSXSAVE + XGETBV 校验）与脏行簿记接线进 `gs_cpu_backend.cpp`（R6-6 修正 ofy 扣减/UploadImage 标脏）。
- **DX11 batcher(11)/tex_state+HLSL(12)/blend_depth(13)/present(14)/stats(15)/sync_safety(16)**：**未合入**（agx round4 Q3–Q6 已给出设计/补丁并抽取到 `02_agx/round4/code/`；Q3 方案为 `PS2X_DX11_BATCHER_V2` 默认走现有 FlushPending；Q4 需按 `PixelStorageTraits` 对齐；Q6 需双 staging+双 EVENT）。保持旧路径、相关开关默认 OFF。
- **VIF1(reply_19)**：按 agx Q7 裁决不接线（本仓库无异步 VIF1 worker，FLUSH no-op 即精确语义；守卫头落树预留）。
- **CPU reply_17/18 锚点**：部分（探针/簿记已接，Present 行级复用解码与 AVX2 span 填充未切换到生产路径）。

### 2) GL / glhw 闭环
- **闭环 FAIL 根因已修**：PBO 收割槽位（原收割到未提交空槽→全黑）、Read/WriteVram 块单位（*32，后按 R6-1 裁定改为直传块单位）、Present 阻塞回退前缺 PullGpuPagesToHost、深度门放行 GEQUAL/GREATER、MakeCurrent 失败粘性失活。
- **自检 PASS**：`gl_selfcheck3` 5 Case（PureGPU-PBO / Mixed-Pull / NonZero-Base(fbp=64) / Strip-4v / Sprite-2v）与 `gl_selfcheck_hw` 2 Case 全 PASS，Present/ReadVram/GSMem::ReadCT32 三处像素一致。
- **xyoffset**：非零 ofx/ofy 在 glhw 顶点变换层做 `vertex - xyoffset`（12.4 定点 /16 传 VS uniform；bbox 用 float 同口径 floor/ceil — R6-3），不再一律回退 CPU；scissor 生效。
- **strip/fan/SPRITE 展开**：完成（GL_TRIANGLES；>4 顶点长带/扇回退 CPU；`PS2X_GL_TOPO_EXPAND=0` 回退）。
- **GLSL 分级**：430 探测 + 失败降级 330 + `PS2X_GL_FORCE_GLSL330` kill-switch（HD4400 实测 GLSL 4.30 / imageStore=1 / persistentMap=1 / texBarrier=1）。
- **PBO+Fence 双槽**：阻塞/非阻塞槽位分流已修（R6-2）；非阻塞异步收割与"仅显示路径"约束未完整启用。
- **未做**：FBO 深度脏页/同步、纹理增量脏页上传、独立隐藏窗口 HGLRC+互斥、`PS2X_GS_BACKEND=gl` 默认切 GPU / 关 dualSubmit（因 ABE 仍回退 CPU、无回放全量证据，保持 opt-in）。

### 3) DX11
- **状态签名补全**：`aref/datm/aem/colclamp/xyOffset/fogPack/dimx(uint64)/ctxt/tex1Pack(含 mmin、掩码)`（R6-4）；`LoadClut` 先 flush 待批；`mmin/ta0/ta1/clamp/tex0` 复核在键。
- **精确脏页加速**：新增 `gs_dx11_pages_estimate.h` Fast 估计（页步长/瓦片网格上界，`Fast ⊇ Precise`）；4000 轮随机自检漏标 0；Precise 79–85ms → Fast 0.92–0.95ms（≈0.01×）；R6-8 条件化行线性兜底后 extraPages 从 22357(+95.4%) 降到 8113(+34.6%)；R6-5 非对齐 base 与奇数 fbw 上界修正。
- **单位口径**：`fbp/zbp` 页单位（estimate 入口 `<<5` 转块）、`Read/WriteVram base` 块单位（glhw 去掉误加 *32）；fbp=64 自检 CASE3 交叉核对 PASS。
- **未做**：staging + QUERY_EVENT 异步读回（仍 `Map(READ)` 同步）、CLUT 采样路径、镜像增量脏页拷贝、batcher V2/tex_state/HLSL 合入、`SAME_STATE_BATCH`/`HW_BLEND` 默认放开（无回放对比证据，仍默认关）。

### 4) 纯 CPU 流畅化
- **CPU 脏行簿记**：接线并修正（扣 ofy、floor/ceil、scissor 裁剪、ClearFramebuffer/UploadImage 标脏）。
- **微基准（harness）**：30 帧整帧解码 7,864,320 B vs 脏行复用解码 593,920 B（**7.6%**），缓存命中 7,008,256 B，整帧 Present ≈3.327 ms/帧，pixel_match PASS（`round4_selfcheck_cpu_present.txt`）。
- **未切生产**：`thread_local snapshotBackend` 每帧 `Initialize→InvalidateAll` 使 live 脏行掩码传不到 snapshot 后端；`PS2X_CPU_DIRTY_PRESENT` 默认仍 0。AVX2 `FillCt32Span32` 标量回退就绪但未接栅格热路径（需独立 /arch:AVX2 TU + 运行时函数指针）。
- **UploadFrame**：直传条件与 `s_uploadBufferZeroed` 走查（P2-5），宽高/帧源切换残影回归自检未建。

### 5) 验证闭环
- 四配置增量编译 exit 0：round4 最终 A 409.33s / B 371.58s / C 302.21s / D 277.46s；新增 C 警告 0。
- 自检全 PASS：gl_selfcheck / gl_selfcheck2(exit 0) / gl_selfcheck3(5 Case) / gl_selfcheck_hw / gs_pages_selfcheck / vu1_guards_selfcheck / dx11_selfcheck(HARDWARE 0xb100) / ps2EntryRunner --help / **gs_compare_selfcheck**（CPU vs glhw：A 纯色 0/65536、B CT32 纹理 0/65536、C ABE accepted=0 fallback=1 像素一致、D xyoffset 0/65536 → PASS）/ cpu_present_selfcheck。
- 未做：DX11 后端逐像素对比（DX11 无独立跑通的渲染自检）；真机挂 ELF 的 guest 帧 p95/p99 实测。

### 6) 重编速度
- no-op 增量 8.79s、改单后端 .cpp 22.62s（round3 实测）；四配置全量 TU 重编 277–409s（2C4T + Unity batch32）；sccache 经查本机未安装（不可用，已如实记录）；Unity ON / PCH ON（runner 目标）/ 工程未显式 /MP；新增/更新脚本：`quick_rebuild_r3.ps1`、`build_four_r3.ps1`、`build_four_r4.ps1`；新后端头不进 PCH，改后端头不触发 PCH 全量。

## 3. agx 回执（本轮，全 Neon High）
- Q1–Q7（会话：c_c85ef1f3c44f5147 / c_381e115ad69f1ca0 / c_d8560f8d22d1c323 / c_3ed0aeba61407775 / c_d018c81baab80d42 / c_8d80e91c77139907 / c_0a0bcd3d0dd2e87a）；回执 `dx11_work/02_agx/round4/live/reply_01..07*.md`，抽取补丁 `round4/code/`（29 文件 + `smoke/gl_selfcheck_hw.cpp`）。
- 送审 round6（会话 c_d4aad6db2668f2b2，r_d331881cea673f95 / rc_2a0f7e6a71c5bb0c）：必须改 7（R6-1..R6-7）+ 建议改 3（R6-8..R6-10）；**已全部落实或核验**（R6-9 探针已含 OSXSAVE/XGETBV，R6-10 为未来 native 接入清单，记录在 `round6_verdict.md`）；agx 确认通过 9 项。

## 4. 删除审计（主控复核）
- 基线清单 2113 个文件（`baseline_manifest_pre_round3.txt`，SHA256）→ **missing=0**，changed=13（本轮保留式修改的源码），same=2100。
- `git diff --diff-filter=D 83bb8bf..HEAD` 为空；无 `git clean/reset --hard`；未删 CMakeCache/_deps/baseline_build。
- 所有旧路径/旧行为保留为开关分支或未选中路径（gl 骨架、DX11 旧逐图元路径、`PS2X_VIF1_LEGACY_PENDING_IMAGE`、`PS2X_GL_FORCE_GLSL330`、`PS2X_GL_TOPO_EXPAND`、`PS2X_CPU_DIRTY_PRESENT`、`PS2X_VU1_NATIVE` 等）。

## 5. 仍未闭环（下一轮建议顺序）
1. DX11：staging+QUERY_EVENT 异步读回；CLUT 采样；镜像增量脏页拷贝；batcher V2（LIST）/tex_state+HLSL swizzle 合入（`02_agx/round4/code/` 已有补丁）；DX11 渲染级逐像素自检→通过后再评估 SAME_STATE_BATCH/HW_BLEND 默认放开。
2. glhw：核心 4.30 已跑通 5 Case；仍缺深度附件同步、纹理增量上传、非阻塞 PBO 收割启用、独立 HGLRC+互斥、ABE/透明 GPU 加速（当前回退 CPU，像素正确）。
3. CPU：把脏行复用切到生产 Present（解决 snapshotBackend 每帧 Initialize 清空脏行掩码的架构卡点）；AVX2 span 填充热路径分派（独立 TU）；UploadFrame 残影回归。
4. 验证：真机挂 ELF，三后端（cpu/dx11/gl）逐像素对比与 guest 帧时间；DX11 回放对比。
5. 编译：安装 sccache（当前不可用）或实测 /MP 与 Unity 组合。
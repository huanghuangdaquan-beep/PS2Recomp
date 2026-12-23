# round2 最终汇总（主控整合，2026-12-21）

> 本文件为主控（OrganizerAgent）对三棒全部产物的整合口径，不覆盖任何既有报告；细节以各原始报告为准：
> - 经验增量纪要：`dx11_work/01_experience/round2_incremental_digest.md`（237 行，R2-1..R2-82 + 24 条 checklist）、`round2_coverage_check.md`（665/665，0 缺失）
> - agx 取码：`dx11_work/02_agx/round3/code/manifest_live.md`（67 文件）、`live/conversation_live.md`、`live/reply_01..20b.md`
> - 实现报告 1：`dx11_work/03_impl/round2_implementation_report.md`（commit 2b2814b）
> - 独立审查：`dx11_work/03_impl/agx_review/round4_independent_review.md`（P0×3 / P1×8 / P2×6）
> - 实现报告 2 / 收口定稿：`dx11_work/03_impl/round2_fix_round_report.md`（§10 为最终口径，commit 83bb8bf）
> - agx 二轮送审回执：`dx11_work/03_impl/agx_review/round5_reply.md`（Neon High）、`round5_reply_report_recheck.md`

## 1. 代码提交（分支 feat/dx11-gs-backend）

| commit | 内容 | 规模 |
| --- | --- | --- |
| ad1f68c（基线） | 上一轮 DX11 后端（默认 OFF） | — |
| 2b2814b | 第一轮落地：GL 骨架 + DX11 批量排空/精确脏页/合批/统计 + VIF1 R15 结算 + CPU 上传优化 | 19 files，+1935/−42 |
| 83bb8bf | 第二轮收口：独立审查/agx round5 必须改项 + glhw（agx GL 01–09 包）+ 保守默认回退 + DX11 UAV 拆批/区域回拷/纹理镜像 | 57 files，+12155/−69 |

`git diff --diff-filter=D ad1f68c..HEAD` 为空（历史无文件删除）；工作区无 `D` 条目。

## 2. 用户目标逐项状态

| 用户目标 | 本轮落点 | 默认状态 | 状态 |
| --- | --- | --- | --- |
| 无独显/纯 CPU 流畅 | 上传直传省全帧拷贝（`ps2_runtime.cpp` `PS2X_UPLOAD_OPTIMIZE`，默认 1）；agx `gs_cpu_dirty_present.h` / `gs_cpu_opt_helpers.h` 已落树未接线；CPU 后端仍为唯一默认后端 | 默认 CPU | 部分（Present 脏行缓存转换未接线，待下一轮） |
| 新增 OpenGL 后端 | 旧骨架 `gs/gl/`（WGL 4.6→4.3→3.3 core，失败回退 CPU）+ agx 完整包合入 `gs/glhw/`（15 文件、7 .cpp 入 CMake，FBO33/PBO/Fence/ring/state/shaders/vram），`PS2X_GS_BACKEND=gl` 选中 glhw；`PS2X_ENABLE_OPENGL` 构建开关（默认 OFF） | `=gl` 才启用 | 已落树并编译；闭环回写走 GSMem swizzle，`gl_selfcheck` PASS；`gl_selfcheck2` 闭环读回未 PASS（未真机出帧） |
| 共享系统内存带宽 / 驱动提交次数 | DX11：批边界一次排空（`PS2X_DX11_BATCH_DRAIN` 默认 1）、bbox 精确脏页（`PS2X_DX11_PRECISE_PAGES` 默认 1）、区域回拷（`PS2X_DX11_REGION_PULL` 默认 1）、只读纹理镜像 SRV（`PS2X_DX11_TEXTURE_SAMPLE` 默认 1）；同态合批（`PS2X_DX11_SAME_STATE_BATCH`）与混合（`PS2X_DX11_HW_BLEND`）按 agx round5 裁决**保守默认关** | 见开关 | 部分（合批默认关待回放验证；镜像整块 4MiB 带宽为重风险） |
| 无 EE 卡死 VIF1 DMA | `ps2_vif1_interpreter.cpp`：旧顶部吞 IMAGE qword 块收进 `PS2X_VIF1_LEGACY_PENDING_IMAGE`（默认 0，旧代码原文保留）；默认 R15 语义（欠账仅在 DIRECT/DIRECTHL 载荷内 `settleQw/remainQw` 兑现）；FLUSH* 保持 no-op 并注释（本仓库无异步 VIF1 worker） | 默认新语义 | 已落（编译验证；真机未验） |
| VU1 bug | 已对照 digest R2-51..R2-64 审计 `ps2_vu1_*`，未发现与条目直接冲突的高置信 bug，未改（agx reply_20 guard 头 `ps2_vu1_safety_guards.h` 落树未接线） | — | 审计完成 / 改动后置 |
| DX11 根因① 每图元 Flush/Sync/PushGpu + 单三角 Draw | 排空移至 `FlushPending` 批边界一次；通道拓扑统一 TRIANGLELIST；UAV 软路径全对 bbox 冲突拆批 | 排空 1、合批 0 | 已落 |
| DX11 根因② 纹理/混合/深度回退 | `TexSrv()` 只读镜像 + `CopyTextureMirror()` 于 flush 边界 + t1 绑定（采样默认开）；CLUT 默认关；混合默认关（未实测）；深度门仍仅 `ZMSK=1&&ZTST=1(Always)` | 纹理开/混合关/CLUT 关 | 部分 |
| DX11 根因③ Present 双向 4MiB 拷贝 | 无 GPU 写入跳过 PullGpu；有写入按显示区页集∩GPU 脏页回拷（只清本次回拷页）；`Map(READ)` 阻塞保留 | 默认 1 | 部分（同步 Map、显示区交集为页近似；PBO/Fence 后置） |
| DX11 根因④ UAV/SRV 冲突、粗脏页估算 | 只读纹理镜像缓冲 `texBuf_` 与 UAV `gpuBuf_` 分离，不再同资源同绑；`EstimateTargetPagesPrecise` 走 `GSMem::TargetPixelOffset` swizzle（逐像素调用，i3-4170 上为性能阻断，页步长采样后置） | 默认 1 | 已落（位图/步长性能优化遗留） |
| 统计可观测 | `PS2X_DX11_STATS` 周期日志 accepted/fallback/clutSkip/reject 计数（默认关） | 0 | 已落 |
| i3-4170+HD4400 收益依据 | 报告 §8/§10.3.1：实测项（GL 4.3 FBO PASS、no-op 4.91s、单 cpp 11.39s、PCH 263.86s）与推导项（20.8GB/s 口径：4MiB 单次回拷下限≈0.20ms）分层标注 | — | 已写入 |
| 通用性（无游戏特化） | 全树无游戏名/编号/固定 guest 地址/固定图元序列硬编码；能力探测 + CPU 回退；agx 包扫描未见特化 | — | 已核 |
| 重编速度优化 | 新后端声明独立头、不进 PCH；`quick_rebuild.ps1`、`build_configs.ps1`；实测 no-op 4.91s / 单后端 cpp 11.39s / PCH 头 263.86s / 四配置全量 323–374s；sccache 本机未安装（如实记录） | — | 已实测并写入 §7/§10.3.3 |

## 3. agx 通道回执（全程 webchannel + Neon，无 Hydrogen/Flash-Lite）

1. **阻断期**：`code=1060 Precondition check failed.` 两窗口共 30 次尝试（窗口1 20 次 + 窗口2 10 次，30–60s 退避，新会话↔续问交替），记录 `dx11_work/02_agx/round3/agx_retry_log.md`、`agx_retry_log_3.md`、`retry/probe_01..20.md`、`retry2/probe_01..10.md`；只读状态检查显示账号/cookie 正常（单账号 Pro，Neon 模型在列）。
2. **恢复后取码**：会话 `c_d1cf2ea3b6f811b1`，20 轮 + 续问 20b，全部核对 Neon(pro)/Neon High；落盘 67 文件到 `dx11_work/02_agx/round3/code/ps2xRuntime/`（含 `.r<NN>` 碰撞备份），清单 `code/manifest_live.md`。
3. **二轮送审**：会话 `c_d2658121728f1684`，回执 `dx11_work/03_impl/agx_review/round5_reply.md`（`r_7bcbb054395283a4` / `rc_fc4aa58e437e765b`，Neon High）：P0-2/P1-8 口径通过；P0-1/P0-3/P1-2/P1-5/P1-6 必须改；P1-1/P1-3/P1-4/P1-7 风险 → 处置矩阵见 `round2_fix_round_report.md §10.2`。
4. 合入情况：GL 01–09 → `ps2xRuntime/{include,src}/lib/gs/glhw/`（改名/新路径，不覆盖骨架）；5 个 header-only 守卫头落树未接线；DX11 batcher/tex_state/blend_depth/present/stats/sync_safety（reply 10–16）与 CPU/VIF1/VU1 `.cpp` 锚点补丁（17–20b）**后置未合入**（原因与前置见 §10.1.2）。

## 4. 构建 / 自检 / 删除审计（主控复核）

- 四配置保留式增量编译 exit 0：A(DX11 ON/GL OFF) 333.61s、B(OFF/ON) 332.02s、C(ON/ON) 373.93s、D(OFF/OFF) 323.37s；改默认值后复编 A exit 0 277.29s；无新增 C/C++ 警告（仅基线 LNK4006×2、LNK4088）。台账 `dx11_work/03_impl/quick_rebuild_timing.txt`、日志 `round2_final_build_*.log`。
- 自检：`gl_selfcheck.exe` PASS（HD4400 GL 4.3.0、FBO COMPLETE、读回 51,102,204,255）；`ps2EntryRunner.exe --help` 不崩；`dx11_selfcheck` 上一轮 PASS 本轮未重跑；`gl_selfcheck2` 闭环读回未 PASS（不计通过）。
- **删除审计（主控）**：基线清单 1775 个文件（`baseline_manifest_pre_s3.txt`，SHA256）→ 现存 **missing=0**，changed=13（本轮保留式修改的源码），same=1762；git 历史无删除；无 `git clean/reset --hard`。

## 5. 遗留（下一轮）
1. xyoffset 变换层减号扣减（当前非零 xyoffset 回退 CPU → GL 命中率趋零）；双画兜底关闭与 2048² FBO 深度/Z 同步。
2. DX11 合批/混合默认放开（需真机 `PS2X_GS_COMPARE` 逐像素回放）；签名补 `aref/datm/aem/colclamp/tex1/xyoffset/iip/fst/ctxt/fogcol/dimx/clutEpoch`；P1-6 页步长采样；只读镜像增量脏页拷贝；PBO/Fence 异步收割与显示区交集精确化。
3. 后置模块锚点接入：DX11 reply 10–16（batcher 需先改 TRIANGLELIST）、CPU reply 17–18、VIF1 reply 19、VU1 reply 20/20b。
4. GSCpuBackend Present 脏行缓存转换；AVX2 opt-in 探针接线（头已落树）。
5. 真机挂 ELF 出帧：cpu / dx11 / gl 三后端逐像素对比，guest 帧 p95/p99 与拷贝字节数实测（i3-4170+HD4400）。
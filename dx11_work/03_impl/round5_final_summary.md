# round5 收尾汇总（round5_final_summary）

- 日期：2026-12-22
- 分支：`feat/dx11-gs-backend`，HEAD = `0681ef2`（父 `d582a97`，再父 `df47836`）
  - `d582a97` round5 impl：30 files，+1949/−79（DX11 双槽异步回读、CLUT 采样、dx11_compare 自检）
  - `0681ef2` round5-fix：22 files，+605/−26（round7 裁决 R7-1..R7-8 修复）
  - `df47836..HEAD` 合计 44 files，+2532/−83
- 删除审计：对 `baseline_manifest_pre_round5.txt`（2292 条 SHA256）全量复核 → `missing=0`，`changed=30`（即两次提交的受跟踪改动文件），`same=2262`；`git diff --diff-filter=D df47836..HEAD` 为空。
- 默认开关一律未翻：`PS2X_DX11_ASYNC_PULL=0`、`PS2X_DX11_CLUT_SAMPLE=0`、`PS2X_DX11_CLUT_CSM2=0`、`PS2X_CPU_DIRTY_PRESENT=0`。

## 一、round5 十五项清单现状

| # | 项 | 状态 | 说明 |
|---|----|------|------|
| ① | DX11 staging + EVENT 异步回读 | **已落地（默认关）** | `gs_dx11_vram.h/.cpp` 双槽 staging+EVENT query+seq；`PullGpuAsync/PullGpuMaskedAsync/HasInFlightPull/InFlightPages`；Present 走异步（`enableCompare` 时强制同步）；其余路径先排干同步。R7-1/R7-2/R7-6/R7-7 已按裁决修。自检 `asyncPull=1` 与默认数字一致、无 lost。 |
| ② | DX11 CLUT 采样 | **已落地（默认关）** | 新增 `gs_dx11_clut_state.h/.cpp`：512×clutSlots R32_UINT 环形 CLUT + R8_UINT 索引纹理 LRU；CLD/CSM/CPSM/CSA/CBW/COU/COV 解码；HLSL `g_clutTex` R32_UINT + t2 索引；签名补 `cbw/cov/clutSlot/clutEpoch`；`nullSrv` 4 元素。R7-3（CSM1/CSM2 槽位分离）、R7-5（回绕失效）已修。`clutSample=1` 诊断下 C_T8 走 GPU accepted，无 CLUT 独立颜色差异。 |
| ③ | 纹理镜像增量拷贝 | **未做** | agx Q3 已给方案（`live\reply_03.md`）：连续脏页合并 `CopySubresourceRegion`，脏页≥75% 或段>32 回退整块 `CopyResource`，独立 `mirrorDirty_/mirrorNeedsFullSync_`，`PS2X_DX11_INCREMENTAL_MIRROR` 默认 0。 |
| ④ | batcher V2 合入 | **未做** | agx Q4 裁决：不可原样合入（6 处硬冲突：VB/CB 布局 48B/80B vs 56B/416B、截断缺符号、BatchKey 漏 `clutSlot` 违反禁跨 CLUT、nullSrv 越界、`tbw<2` 寻址、t0/t1/t2 槽位冲突）；batcher.{h,cpp} 修复后新增、tex_state 按函数吸收，需新对齐着色器。 |
| ⑤ | DX11 逐像素自检 + 放开默认评估 | **harness 已建并跑测（DIFF，如实）** | `smoke/dx11_compare_selfcheck.cpp`（升级版：非零底色、ReadVram vs SnapshotVram、cpuOnly/dxOnly/bothDiffColor/bothSame+bbox、强制 enableCompare、GPU 放行=0 退出码 3）。默认：A_Solid diff=253（cpuOnly=253, dxOnly=0），B_CT32 diff=800（cpuOnly=253, bothDiffColor=547），C/D/E/F 回退 CPU diff=0，snapMismatch=0。无证据 → 不放默认。 |
| ⑥ | glhw FBO 深度/host Z 同步 | **未做** | agx Q5a 已给补丁（`live\reply_05.md`）。 |
| ⑦ | glhw 纹理增量上传 | **未做** | agx Q5b。 |
| ⑧ | glhw 非阻塞 PBO 收割 | **未做（回归已 PASS）** | agx Q5c 双槽 PBO 设计。 |
| ⑨ | glhw 独立 HGLRC + 互斥 | **未做（既有实现未回退）** | agx Q5d。 |
| ⑩ | glhw ABE GPU 混合 | **未做** | agx Q5e 映射表（fix>0x80 与 C=1 Ad 回退 CPU）。 |
| ⑪ | CPU 脏行 Present 切生产默认 | **部分（仍默认 0）** | 写入侧簿记既有；读侧复用未接线（`gs_cpu_backend.cpp:4302-4304` thread_local snapshotBackend 读不到持久缓存）。agx Q6a 已给跨帧保留设计与 patch 块。`cpu_present_selfcheck` PASS（30 帧 2.888 ms/帧，复用 7.6%）。 |
| ⑫ | AVX2 热路径 | **未做** | 仅探针；agx Q6b 给独立 `gs_cpu_opt_avx2.cpp`（`/arch:AVX2` + per-file + 运行时探针分派）。 |
| ⑬ | UploadFrame 残影回归 | **未做** | agx Q6c 给 4 处漏项 + 回归矩阵 + 离线 smoke harness 设计；已知一处候选部分宽度清零隐患。 |
| ⑭ | 真机 ELF 三后端对比 | **阻断（已留证）** | `SCAJ_201.44`（ApeEscape3，entry 0x100134）：新 exe（三后端编入，2,770,432 B）三端各 70s 超时，全部卡入口 `DirectJump 0x100134→0x100134`（`[guest-branch:missing-target]`，本地无静态重编译函数表 + 无 IsoDisc 光盘层），未出帧、无 ISO 读盘；`PS2X_GS_COMPARE` 无可比帧。证据 `round5_elf_compare2_{cpu,gl,dx11}.txt` + `*_stderr.txt`（阶段 B 原始文件 `round5_elf_compare_*` 保留）。 |
| ⑮ | sccache 安装 + 重编耗时 | **安装完成，未生效** | sccache 0.18.0（winget）已装且 CMake configure 打印 `Using sccache: ...`，但 VS 17 2022 生成器不把 `CMAKE_C/CXX_COMPILER_LAUNCHER` 写进 vcxproj，`--show-stats` 全程 Compile requests 0；MSBuild `/p:CLToolExe=sccache.exe` 包装失败（`cannot find binary path`，丢了 cl.exe token）。恢复后普通构建 restore1 10.29s / 真 no-op 4.08s。下一轮：切 Ninja 生成器，或 shim 脚本 `sccache cl.exe %*`。 |

## 二、round7 送审（agx，Neon High，会话 `c_b4e75f11d6ed1578`）

裁决 R7-1..R7-11（4 P0 / 4 P1 / 3 P2），回执 `agx_review\round7_reply.md`、`round7_verdict.md`。已修 R7-1..R7-8（`0681ef2`）：

- R7-1 P0：Present 不再无条件清 `gpuWroteSinceSync_`，Sync 排干条件纳入在途槽/残留脏页 → 已修。
- R7-2 P0：BeginTransfer(dir=0)/UploadImage 标全盘 hostNewer 前先 PullGpu + Ready 检查 → 已修。
- R7-3 P0：CSM1/CSM2 拆独立槽位（`csm1Slot_/csm2Slot_` 及 epoch）→ 已修。
- R7-4 P0：982 专项 → 定位为 PS 侧 CT32 块级 swizzle 与 `GSMem::ReadCT32` 不一致；HLSL 新增 `AddrC32Swizzle`（表值取自 `GSMem::BlockTableC32/ColumnTable32`）→ **dxOnly 归零、snapMismatch=0**；残留：边覆盖 253（CPU 覆盖 800 vs GPU 547）、非索引 CT32 纹理镜像颜色 547、CT16/CT16S/Z32 swizzle 未移植。
- R7-5/R7-6/R7-7/R7-8 P1：全部已修。

agx 确认通过 7 项：双槽状态机/有序收割/粘性丢失区分、512×R32_UINT+t2 架构、CLD-CSM 布局与 TEXA 展开、签名/CB flags/SRV 解绑、默认开关保守。

## 三、agx round5 七问（全部闭环，Neon High）

- Q1 异步回读 `c_251b0d722198a7f9`：仅 Present 允许非阻塞；`PS2X_DX11_ASYNC_PULL` 默认 0。
- Q2 CLUT `c_399d0cc15672fa19`：512×1 R32_UINT + 索引缓存；6 处 C++/HLSL 不一致点。
- Q3 镜像增量 `c_68c2c4b5fe916c5b`：连续脏页合并 CopySubresourceRegion；≥75% 或 >32 段回退全量。
- Q4 batcher V2 定稿 `c_a86f339ff524c956`：6 处硬冲突不可原样合入（初版废稿保留为 reply_04a）。
- Q5 glhw 五项 `c_ff4ece6494ecc750`：深度附件/host Z、纹理增量、双槽 PBO、隐藏 HGLRC、ABE 映射表。
- Q6 CPU 三项 `c_5af0cd49cff36b32`：脏行簿记跨帧保留、AVX2 独立编译单元、UploadFrame 残影矩阵。
- Q7 回放自检 `c_161f7b1c197bfe80`：完整 harness + 分开关翻 1 量化门槛。
- 产物：`dx11_work\02_agx\round5\{conversation.md,round5_summary.md,live\,code\}`。

## 四、构建与自检（两次构建均四配置 exit 0，复用 baseline_build 未清缓存）

| 构建轮 | A(ON/OFF) | B(OFF/ON) | C(ON/ON) | D(OFF/OFF) |
|--------|-----------|-----------|----------|------------|
| impl `d582a97` | 283.44s | 321.01s | 291.82s | 232.41s |
| fix `0681ef2` | 237.61s | 242.49s | 270.14s | 218.73s |

均无 `error C`/`warning C`/`fatal error`，仅既有 raylib `LNK4006/LNK4088`。`baseline_build` 最终缓存：`PS2X_ENABLE_DX11=ON`、`PS2X_ENABLE_OPENGL=ON`。

自检（fix 轮，`round5_fix_selfcheck_*.txt`）：gl3 PASS、hw PASS、gl1 PASS（HD4400 GL 4.3.0）、pages PASS（4000 轮漏标 0）、vu1 PASS（failures=0）、compare(GL) PASS（diff=0）、cpu_present PASS（2.888ms/帧，7.6% 复用）、dx11 PASS（HARDWARE 0xb100）、dx11_compare DIFF（exit 4，见 §一 ⑤）。

## 五、下一轮明确优先级（有证据支撑）

1. **DX11 ⑤ 收尾**：边覆盖 253（PS 重心/边覆盖口径）→ 非索引 CT32 纹理镜像布局 547 → CT16/CT16S/Z32 swizzle；`dx11_compare` 必须默认全 PASS 才谈放开 `SAME_STATE_BATCH`/`HW_BLEND`/`CLUT_SAMPLE`/`ASYNC_PULL`。
2. **③ 镜像增量** 按 Q3 方案；**④ batcher V2** 需先建对齐 48B/80B 的新着色器并按 Q4 修 batcher。
3. **⑪ CPU 脏行读侧接线** 按 Q6a；随后 ⑫ AVX2（Q6b）、⑬ UploadFrame（Q6c）。
4. **glhw ⑥⑦⑧⑨⑩** 按 Q5 五段补丁落地。
5. **⑮ sccache**：切 Ninja 或 shim；**⑭ 真机**：需移植 IsoDisc 光盘层 + config 桩表注册（参考 fork `config_scaj201.toml` 有 202 条桩）。

## 六、产物路径

- 报告：`dx11_work\03_impl\round5_impl_report.md`、`round5_fix_report.md`、`round5_sccache_report.md`、`round5_elf_recon.md`
- agx：`dx11_work\03_impl\agx_review\round7_{prompt,reply,verdict}.md`；`dx11_work\02_agx\round5\`
- 自检：`dx11_work\03_impl\round5_{impl,fix}_selfcheck_*.txt`、`round5_impl_timing.txt`、`round5_fix_timing.txt`
- 真机：`dx11_work\03_impl\round5_elf_compare_{cpu,gl,dx11}.txt`(+stderr)、`round5_elf_compare2_{cpu,gl,dx11}.txt`(+stderr)
- 源码：`ps2xRuntime\src\lib\gs\dx11\gs_dx11_vram.h/.cpp`、`gs_dx11_clut_state.h/.cpp`（新）、`gs_dx11_backend.cpp`、`gs_dx11_eval.cpp`、`shaders/gs_uav_{common,ps}.hlsl`；`dx11_work\03_impl\smoke\dx11_compare_selfcheck.cpp`
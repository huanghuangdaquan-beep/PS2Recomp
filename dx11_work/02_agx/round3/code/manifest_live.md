# round3 live 代码清单（manifest_live）

> 来源：4 Neon（Neon High）逐轮取码，会话 `c_d1cf2ea3b6f811b1`。
> 标注规则：【完整】= 代码围栏闭合、遥测在、正文模型核对通过；【截断/仅片段】= 围栏未闭合或缺遥测，需 `-r` 续问补齐。
> 落盘根：`round3\code\ps2xRuntime\`（相对 `ps2xRuntime/` 路径）。

## P0-1 OpenGL 3.3 Core GS 后端

| 相对路径 | 状态 | 行数 | 字节 | 来源 reply |
|---|---|---|---|---|
| `include/runtime/gs/gl/gs_gl_config.h` | 【完整】 | 57 | 1519 | reply_02 |
| `include/runtime/gs/gl/gs_gl_backend.h` | 【完整】 | 148 | 6100 | reply_02 |

## P0-2 DX11 六项根因修复

（待 reply_10..16 回填）

## P1 CPU 后端低风险优化

（待 reply_17..18 回填）

## P2 VIF1 DMA / VU1 排查结论

（待 reply_19..20 回填）

## 轮次回执核对

| 轮 | 模型核对 | conversationId | requestId | responseId | 遥测 | 截断 | 字节 |
|---|---|---|---|---|---|---|---|
| 01 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_57cd2fe990a92850 | rc_a7a2bea3cbea0188 | 是 | 否 | 23897 |
| 02 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_37d51f5536050646 | rc_12b360880b58150e | 是 | 否 | 8931 |
| `src/lib/gs/gl/gs_gl_device.h` | 【完整】 | 368 | 18228 | reply_03 |
| `src/lib/gs/gl/gs_gl_device.cpp` | 【完整】 | 1047 | 35206 | reply_03 |
| `src/lib/gs/gl/gs_gl_pages.h` | 【完整】 | 179 | 4614 | reply_04 |
| `src/lib/gs/gl/gs_gl_vram.h` | 【完整】 | 322 | 10991 | reply_04 |
| `src/lib/gs/gl/gs_gl_vram.cpp` | 【完整】 | 1311 | 46531 | reply_04 |
| 03 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_45b9056b70a3d7ff | rc_71a83b7af9da4675 | 是 | 否 | 55051 |
| 04 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_73d1f4587ca9902c | rc_cde6670d09ec07aa | 是 | 否 | 63717 |
| `src/lib/gs/gl/gs_gl_ring.h` | 【完整】 | 149 | 4570 | reply_05 |
| `src/lib/gs/gl/gs_gl_ring.cpp` | 【完整】 | 484 | 16394 | reply_05 |
| `src/lib/gs/gl/gs_gl_state.h` | 【完整】 | 308 | 8801 | reply_05 |
| `src/lib/gs/gl/gs_gl_state.cpp` | 【完整】 | 707 | 23248 | reply_05 |
| `src/lib/gs/gl/gs_gl_shaders.h` | 【完整】 | 116 | 4040 | reply_06 |
| `src/lib/gs/gl/gs_gl_shaders.cpp` | 【完整】 | 669 | 21616 | reply_06 |
| 05 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_c38fba7e2ef322ee | rc_a0c9ee9bbdbc0545 | 是 | 否 | 54813 |
| 06 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_890f38936ae63eb8 | rc_e1de3db678268490 | 是 | 否 | 27240 |
| `src/lib/gs/gl/gs_gl_config.cpp` | 【完整】 | 150 | 3849 | reply_07 |
| `src/lib/gs/gl/gs_gl_backend.cpp` | 【完整·上半】 | 913 | 29068 | reply_07 |
| `src/lib/gs/gl/gs_gl_backend.cpp` | 【完整·下半，已与上半合并】 | 583 | 18956 | reply_08（合并后 1494 行；r08 备份 `gs_gl_backend.r08.cpp`） |
| 07 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_d83ac8b95e126fcb | rc_dc31e2e1993f9834 | 是 | 否 | 34395 |
| 08 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_cdeb415cf7561a9b | rc_6d315566d124217f | 是 | 否 | 20754 |
| `include/runtime/gs/gl/gs_gl_factory.h` | 【完整】 | 14 | 472 | reply_09（工厂实现 .cpp 未随轮次交付，见缺口） |
| `cmake/OpenGLBackend.cmake` | 【完整】 | 25 | 935 | reply_09 |
| 前端/CMake/ReleaseMode 接线补丁 | 【仅片段·内联 snippet】 | — | — | reply_09 §3.1–3.4（gs_frontend.cpp / gs_dx11_backend.cpp / CMakeLists.txt 增量块；工厂 `CreateGSGlBackendFromEnv` 实现文件缺失，待补） |
| 09 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_6183c4d031413a71 | rc_31b3f7c841c204f0 | 是 | 否 | 9205 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 217 | 7607 | reply_10：EstimateTargetPages 精确 bbox 求交 + EstimateFallbackBox + Submit 批次边界排空；函数级替换块，非整文件；方法名需对照 pages.h 核对（reply §4 待实测） |
| `src/lib/gs/dx11/gs_dx11_vram.h` | 【函数级补丁/片段】 | 6 | 407 | reply_10 |
| `src/lib/gs/dx11/gs_dx11_vram.cpp` | 【函数级补丁/片段】 | 64 | 1750 | reply_10 |
| 10 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_1c73801a02b817e6 | rc_6767368cdfc39e77 | 是 | 否 | 13434 |
| `src/lib/gs/dx11/gs_dx11_batcher.h` | 【完整·新增文件】 | 351 | 11074 | reply_11：状态键构造/比较、scissor 裁剪、冲突拆批接口、参数级去重 |
| `src/lib/gs/dx11/gs_dx11_batcher.cpp` | 【完整·新增文件】 | 626 | 20055 | reply_11：HW_RT 不拆批展开 / UAV 冲突拆批、环形上传 + spill、Draw/DrawInstanced 发射；⚠交叉核对：UAV 路径仍绑 TRIANGLESTRIP（reply 1134 行），HW_RT 绑 TRIANGLELIST（1128 行）；STRIP 跨图元桥接风险对照审查 P0-2 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 141 | 5806 | reply_11：接入 batcher；旧 round10 块另存 `gs_dx11_backend.r11.cpp` |
| 11 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_7bdad24db8e5273c | rc_51fa7a95b26e16d1 | 是 | 否 | 39404 |
| `src/lib/gs/dx11/gs_dx11_tex_state.h` | 【完整·新增文件】 | 363 | 12738 | reply_12：TexKey/CLUT 缓存/失效序号接口 |
| `src/lib/gs/dx11/gs_dx11_tex_state.cpp` | 【完整·新增文件】 | 861 | 28513 | reply_12：只读副本 CopyResource、t0/t1 SRV、CLUT 上传、重叠拒绝 |
| `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl` | 【完整·新增文件】 | 204 | 6550 | reply_12：FetchTexelRaw/CLUT 采样；⚠swizzle 寻址待与仓库 LUT 对齐（reply §未验证 2） |
| `src/lib/gs/dx11/gs_dx11_vram.h` | 【函数级补丁/片段】 | 30 | 1544 | reply_12；旧块另存 `gs_dx11_vram.r12.h` |
| `src/lib/gs/dx11/gs_dx11_vram.cpp` | 【函数级补丁/片段】 | 59 | 1935 | reply_12：UAV/SRV 分离只读副本；旧块另存 `gs_dx11_vram.r12.cpp` |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 【函数级补丁/片段】 | 25 | 954 | reply_12：解除 tme 一律早拒；未支持 PSM/CLUT 模式保守回退 CPU |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 163 | 5694 | reply_12：跨路径解绑清理、SRV 绑定；旧块另存 `gs_dx11_backend.r12.cpp` |
| `CMakeLists.txt`（仓库根增量 snippet） | 【增量片段】 | 7 | 250 | reply_12：WIN32+DX11 时 target_sources 加 tex_state.cpp |
| 12 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_58215010cb9b81bc | rc_6f9a4facb19dc1c1 | 是 | 否 | 62930 |
| `src/lib/gs/dx11/gs_dx11_blend_depth.h` | 【完整·新增文件】 | 214 | 7267 | reply_13：混合/深度准入与能力探测接口、DepthConvention |
| `src/lib/gs/dx11/gs_dx11_blend_depth.cpp` | 【完整·新增文件】 | 466 | 18090 | reply_13：mapBlend 放行、双源混合探测、MapDepthFunc、深度门放宽；反深度前提注释 |
| `src/lib/gs/dx11/gs_dx11_shaders.h` | 【函数级补丁/片段】 | 44 | 1858 | reply_13 |
| `src/lib/gs/dx11/gs_dx11_shaders.cpp` | 【函数级补丁/片段】 | 118 | 3912 | reply_13 |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 【函数级补丁/片段】 | 46 | 1679 | reply_13；ZMSK 口径按现状源码（!zmask=允许写）；旧块另存 `gs_dx11_eval.r13.cpp` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 40 | 1953 | reply_13；旧块另存 `gs_dx11_backend.r13.cpp` |
| `CMakeLists.txt`（仓库根增量 snippet） | 【增量片段】 | 6 | 212 | reply_13；旧块另存 `CMakeLists.r13.txt` |
| 13 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_71e169bbf4904042 | rc_0d90b831cef7d765 | 是 | 否 | 39943 |
| `src/lib/gs/dx11/gs_dx11_present.h` | 【完整·新增文件】 | 217 | 8257 | reply_14：显示矩形回拷/异步收割接口 |
| `src/lib/gs/dx11/gs_dx11_present.cpp` | 【完整·新增文件】 | 754 | 25276 | reply_14：按 request 显示区回拷、双槽 staging + QUERY_EVENT 异步收割；帧墙时间戳打在收割后；RTV2D 直出默认关闭待实测 |
| `src/lib/gs/dx11/gs_dx11_vram.h` | 【函数级补丁/片段】 | 22 | 1032 | reply_14；旧块另存 `gs_dx11_vram.r14.h` |
| `src/lib/gs/dx11/gs_dx11_vram.cpp` | 【函数级补丁/片段】 | 59 | 2288 | reply_14；旧块另存 `gs_dx11_vram.r14.cpp` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 146 | 5072 | reply_14：Present 改走显示区回拷；旧块另存 `gs_dx11_backend.r14.cpp` |
| `CMakeLists.txt`（仓库根增量 snippet） | 【增量片段】 | 6 | 204 | reply_14；旧块另存 `CMakeLists.r14.txt` |
| 14 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_658c337598544dbe | rc_3b2dfcd155e197d1 | 是 | 否 | 46409 |
| `include/runtime/gs/dx11/gs_dx11_stats.h` | 【完整·新增文件】 | 185 | 5618 | reply_15：计数容器/快照/复位接口（accepted/fallback/reject 分理由） |
| `src/lib/gs/dx11/gs_dx11_stats.cpp` | 【完整·新增文件】 | 197 | 6353 | reply_15：累加/复位、PS2X_DX11_DEBUG_STATS 日志输出；关闭时热路径仅 bool 读 |
| `include/runtime/gs/dx11/gs_dx11_backend.h` | 【函数级补丁/片段】 | 10 | 342 | reply_15：GetStatsSnapshot 声明 |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 【函数级补丁/片段】 | 62 | 3400 | reply_15；旧块另存 `gs_dx11_eval.r15.cpp` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 58 | 1919 | reply_15；旧块另存 `gs_dx11_backend.r15.cpp` |
| `CMakeLists.txt`（仓库根增量 snippet） | 【增量片段】 | 6 | 200 | reply_15；旧块另存 `CMakeLists.r15.txt` |
| 15 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_427495fe7c4c9a29 | rc_61a7bf279ed01ed8 | 是 | 否 | 22260 |
| `src/lib/gs/dx11/gs_dx11_sync_safety.h` | 【完整·新增文件】 | 107 | 3812 | reply_16：安全停机/排空/fence 守卫接口 |
| `src/lib/gs/dx11/gs_dx11_sync_safety.cpp` | 【完整·新增文件】 | 143 | 3946 | reply_16：ShutdownSafe 顺序、DrainCpuAsync、事件 fence 超时；VIF1/VU1 隔离 |
| `src/lib/gs/dx11/gs_dx11_device.cpp` | 【函数级补丁/片段】 | 12 | 446 | reply_16：DEVICE_HUNG/DRIVER_INTERNAL_ERROR 粘性识别 |
| `src/lib/gs/dx11/gs_dx11_vram.cpp` | 【函数级补丁/片段】 | 25 | 906 | reply_16；旧块另存 `gs_dx11_vram.r16.cpp` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 【函数级补丁/片段】 | 137 | 3586 | reply_16：同步点/锁序/排空边界；旧块另存 `gs_dx11_backend.r16.cpp` |
| `CMakeLists.txt`（仓库根增量 snippet） | 【增量片段】 | 6 | 212 | reply_16；旧块另存 `CMakeLists.r16.txt` |
| 16 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_58770379a45c6411 | rc_67272a739beb1793 | 是 | 否 | 17125 |
| `src/lib/gs/gs_cpu_dirty_present.h` | 【完整·新增文件】 | 421 | 13450 | reply_17：脏行簿记/双槽缓存/局部 scanline 转换接口 |
| `src/lib/gs/gs_cpu_backend.cpp` | 【函数级补丁/片段】 | 265 | 10671 | reply_17：CopyFrameToHostRgba/PresentFromLocalMemory/copySource 局部化增量；成员接线注释；非整文件 |
| 17 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_adfa01de48d7a7ec | rc_94934232555b81b2 | 是 | 否 | 28690 |
| `src/lib/gs/gs_cpu_opt_helpers.h` | 【完整·新增文件】 | 193 | 6507 | reply_18：AVX2 探针 FillCt32Span32 + CPUID 探测接口 |
| `src/lib/gs/gs_cpu_backend.cpp` | 【函数级补丁/片段】 | 107 | 4127 | reply_18：光栅分片/缓冲复用/热路径配置只读；旧块另存 `gs_cpu_backend.r18.cpp` |
| `cmake/ReleaseMode.cmake` | 【增量补丁/片段】 | 39 | 2026 | reply_18：x86-64-v2 基线、AVX2 opt-in、禁止 -march=native；非整文件 |
| 18 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_6d7bbe98f3227760 | rc_8842053e0d28a8b3 | 是 | 否 | 16778 |
| `src/lib/ps2_vif1_path2_guard.h` | 【完整·新增文件】 | 118 | 3614 | reply_19：PATH2 IMAGE 欠账记账/守卫接口（仅 DIRECT/DIRECTHL 兑现） |
| `src/lib/ps2_vif1_interpreter.cpp` | 【函数级补丁/片段】 | 59 | 2936 | reply_19：移除误吞块 + ProcessVif1DirectPayloadSafe；FLUSH 三命令分流；非整文件 |
| `src/lib/ps2_runtime_arbiter_guard.h` | 【完整·新增文件】 | 124 | 3428 | reply_19：arbiter join 不持锁/排空谓词/停机顺序守卫 |
| 19 | Neon High 通过 | c_d1cf2ea3b6f811b1 | r_c8614fbef806899c | rc_959f31c8cecee9b3 | 是 | 否 | 16697 |
| `src/lib/vu/ps2_vu1_safety_guards.h` | 【完整·两段合并】 | 218 | — | reply_20（截断段，存 `reply_20_trunc.md`）+ reply_20b 续问合并；入口守卫/结构检查/suppress_vf/lane 校验/UndoLog/Vu1Mem16KB 并发守卫；花括号 30/30 平衡 |
| `src/lib/vu/ps2_vu1_core.cpp` | 【函数级补丁/片段】 | 48 | — | reply_20b：ExecuteVu1NativeBlockWithGuards 统一入口守卫 + 写前 UndoLog + 逆序回滚闭环；非整文件 |
| 20 | Neon High 通过（首轮截断） | c_d1cf2ea3b6f811b1 | r_dfa4088a46a53fd7 | rc_8bc12387b33400f8 | 否 | 是 | 9204 |
| 20b | Neon High 通过（续问补齐） | c_d1cf2ea3b6f811b1 | r_4c67a2456b2a8875 | rc_a3b3341c616cecab | 是 | 否 | 9391 |

---

## 轮次总览（20 轮 + 续问 20b + 二轮送审）

- 取码会话：`c_d1cf2ea3b6f811b1`（01–20 同会话续问）；送审新会话：`c_d2658121728f1684`。全部回执核对为 Neon(pro) / Neon High，无 Hydrogen/Flash-Lite；err 文件全部为空。
- 代码落盘根：`code\ps2xRuntime\`；完整新增文件与函数级补丁/片段已在上方逐条标注；碰撞文件均以 `.r<NN>` 后缀另存，未覆盖既有产物。
- 覆盖范围：01–09 GL 后端线（架构/头/设备/VRAM/合批环/着色器/实现上下半/构建接线）；10–16 DX11 六项修复（排空与精确脏页/同态合批/纹理采样/混合深度/Present 局部回拷/统计计数/同步线程安全）；17–18 CPU 优化（脏行局部 Present/线程粒度与 AVX2 opt-in）；19–20 P2 结论（VIF1 误吞根因补丁、VU1 守卫与 UndoLog 闭环、待核清单）。

### 已知缺口 / 合入注意
1. reply_09 的 CMakeLists.txt / ReleaseMode.cmake / gs_frontend.cpp / gs_dx11_backend.cpp 接线为 prose 局部增量块，未落成独立完整文件；工厂 `CreateGSGlBackendFromEnv` 实现文件缺失，需补。
2. DX11 各轮 .cpp/.h 多为函数级补丁块（非整文件替换），合入时按锚点对照现有源码增量接入；pages.h/成员名等方法名需对照仓库现状 1:1 核对（reply_10 §4 等）。
3. 交叉核对提示（对照独立审查 P0/P1）：
   - 取回的 GL `gs_gl_backend.cpp` 已含 FBO33 路径 + 双 PBO/GL_SYNC_FENCE 显示矩形异步读回（§P0-1 闭环方向）与 `mtx_` 互斥保护 MakeCurrent 段（§P1-7）；合入前仍需复核回写是否真正落到 host VRAM 供 CPU Present 合成。
   - batcher UAV 软路径仍绑 TRIANGLESTRIP（HW_RT 为 LIST），对照 P0-2 桥接风险需合入前改 LIST 或退化连接点。
   - tex_sample HLSL swizzle 寻址待与仓库 LUT 对齐；多类未支持 PSM/CLUT/Mipmap/CLAMP 已保守回退 CPU。
   - ZMSK 口径按现状源码（!zmask=允许写），落地前与 GSCpuBackend 交叉核实极性；反深度归一化未完成前 GEQUAL/GREATER 不套用。
4. 待实测项（未真机编译/出帧）：HD4400 双源混合探测、swizzle 页交集、异步收割 p95/p99、AVX2 跨度收益、TSAN/停机压测、ESIN 约化与 EFU 系数、VU0 fast 逐指令、sticky bit/unwind/RWX、生成器同步 fuzz。
5. 二轮送审回执：`dx11_work\03_impl\agx_review\round5_reply.md`（Neon High，审会话 c_d2658121728f1684 / r_7bcbb054395283a4 / rc_fc4aa58e437e765b，按官方 round5_prompt 复核 3rd棒修复 + agx GL 包合入）；裁决：P0-2/P1-8 设计口径通过，P0-1/P0-3/P1-2/P1-5/P1-6 必须改，P1-1/P1-3/P1-4/P1-7 风险；遗留：GL 回写走 TargetPixelOffset swizzle、xyoffset 变换层扣减（减号）、strip/fan/sprite 先收窄 TRIANGLE、CT16 阈值 a>=0x80、UAV 拆批升级全批 tile 位图检测、签名仍漏 xyoffset/iip/fst/ctxt/fogcol/dimx。首轮独立报告复核稿另存 `round5_reply_report_recheck.md`（r_556b35db7af89029 / rc_facf5f570e0f2c42）。

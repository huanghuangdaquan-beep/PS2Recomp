# round9 给子代理2（agx）的优先级问题清单

排序：P0 阻塞自检/架构主线 → P1 挂接与遗留 → P2 优化/待验证。每条附证据 file:line。口径：默认关开关 + CPU 回退；未实测数字待回填；禁止游戏名/地址特化。

## P0-1  VU 微码夹具（对应主报告第 1 项）

- **Q1-1**：12 个夹具（V1 FMAC 累加、V2 sticky/红旗、V3 CLIP 24-bit、V4 延迟槽、V5 上下校碰撞 suppress、V6 VI 分支回绕、V7 Q/P/I 链路、V8 类型转换、V9 EFU、V10 XGKICK、V11 零/负/非规格化、V12 裁剪叠加）中，哪些先以现有精确解释器落基线哈希、哪些必须先补手算期望值？手算口径（FMAC 累加顺序、CLIP 移位历史、EFU 排队延迟、ITOF/FTOI 截断饱和）以哪份规范为准？
- **Q1-2**：夹具微码上下字拼装是否复用 `ps2_vu1_detail.h:7-19` 抽取宏反推？upper 操作码与 lower 操作码配对（如 MADD 上 + NOP 下）的合法组合表是否有现成参考？
- **Q1-3**：V5 上下校同 VF 碰撞的 suppress 口径——解释器当前保留哪一侧？守卫谓词级不变量（`vu1_guards_selfcheck`）与位级快照断言如何分工，避免重复造轮子？
- **Q1-4**：V10 XGKICK 边界在 headless `GS gs;` 桩下如何触发可观测状态？`m_activeGs` 非空引用之外，arbiter/GS 提交钩子需要哪些最小桩方法？
- **Q1-5**：快照哈希基线落盘格式（每夹具 hash + 逐字段快照）与后续回归对照口径：基线被解释器修订后，如何区分「语义修正」与「回归破坏」？

## P0-2  Q2 分阶段合入（对应主报告第 2 项）

- **Q2-1**：S2 EE 安全点必须退出交还调度器的事件全集（中断、异常、COP0 变更、SMC 脏标记、强制回退、缺函数）？闭合循环 burst 上限与周期检查点如何保证不残留已执行帧状态？
- **Q2-2**：S3 VU1 native 守卫清单（活跃管线/XGKICK/分支 pending/E-bit/停机/延迟槽/上下校碰撞/vi 回绕/CLIP/sticky 红旗）是否完备？产物绑定代码代际（SMC/微码重载/函数表替换）的失效时机与降级路径？
- **Q2-3**：三阶段开关与 headless 断言的对应关系：S1 配置准入、S2 调度快路径、S3 VU 块级 native 各自的编译回归集是哪些自检？

## P0-3  Q3 反馈引擎接线（对应主报告第 3 项）

- **Q3-1**：`feedbackEngine_` 以值成员还是指针入 `PS2Runtime`？DX11 后端 `AttachFeedbackEngine` 传入指针后，帧计数器/时间戳/热切参数成员应落在后端哪一层？`loadedCodeImageHash64_` 的计算来源（代码镜像/段哈希）？
- **Q3-2**：EE `DispatchEeBlock` 分派查表点与现有 `dispatchGuestBranch`（`ps2_runtime.h:342-348`）如何正交？守卫拒绝记 `GuardReject` 后落回基线的路径是否与 MissingFunctionPolicy 冲突？
- **Q3-3**：VU1 块哈希 `ComputeVu1MicroHash64`（入口 + 8 指令字环形）口径如何与 `ps2_vu1_native_blocks` 对齐？EE/VU 块是否共用一套 PGO 记录与代际失效？
- **Q3-4**：Present 遥测在 GL/DX11 双侧落点；白名单热切（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull）非白名单动作拒绝并退化回退的判定点在引擎还是后端？热切是否需要版本号/epoch 防撕裂？
- **Q3-5**：目标机验收阈值（收敛帧数、<200µs/帧、后台≤一核10%、≤2MB、PGO CRC 拒绝/代际失效）除离线四链路外，还需要哪些真机 profiling 夹具？阈值先用配置默认值还是 agx 给经验值？
- **Q3-6**：L2 离线 PGO 导出、L3 按需重编特化缓存（`recomp_l3_specializer.h`）本轮是否仅出方案？2MiB 上限 + LRU + 后台线程闭环还有哪些未覆盖边界？

## P1-1  Q1 FFmpeg 挂接（对应主报告第 4 项）

- **Q4-1**：MPEG 零拷贝池替换 `decodedFrames` 后，GetPicture 帧路径（`:2471`）与逐宏块路径（`:2617-2738`）、ring-fed 出队（`:2558-2566`）挂接顺序？`extractFrontRaw8`/`convertFrontToRgba32` 失败回退旧 `std::deque` 的判定条件？
- **Q4-2**：音频混音输出回调精确位置（`Spu2AudioOutput::submit :278-287` vs `fillHostAudio`）？PS2 采样率→48kHz 转换、声道布局、帧计数如何传给 `Ps2AudioResampler::resampleS16`？A/B 对照误差阈值口径？
- **Q4-3**：recorder `submitVideoFrameRgba` 挂 Present 成功后、截图 `saveScreenshotRgba` 触发点、音频 `submitAudioPcmS16` 挂混音点；编码线程 ≤2、目标机默认 1、开关默认关是否同意？
- **Q4-4**：`CopyFfmpegDlls.cmake` 5 核心 DLL 强校验缺即 FATAL_ERROR；`PS2X_ENABLE_FFMPEG=OFF` 时是否完全不导入 FFmpeg 库？LGPL notice 随包失败仅 WARNING 是否合规？

## P1-2  round6 遗留（对应主报告第 5 项）

- **Q5-1**：`GSDx11NonIndexedTex`（16 槽/32MiB/R8G8B8A8 Texture2D+SRV）接入后端 t1 采样时，键 `(tbp0,tbw,psm,w,h,uploadedEpoch)` 与 `GSDx11PageSet` 脏页失效如何配合？非索引 PSM 回退 buffer SRV/CPU 的层级？
- **Q5-2**：`GSDx11DepthTarget` 接入后，HW_RT SV_Depth 与深度比较/掩码生命周期如何补齐？Z32 在 D32_FLOAT 超 24 位尾数有损，DSV 路径默认仅承接 Z24 的边界是否接受？
- **Q5-3**：V2 batcher 夹具（`GSDx11BatcherV2`，`batcher.h:119`）离屏 Case 1–8 对齐 HEAD 接口；单批/分组/实例化三路径真机对照顺序？状态绑定（SRV/Blend/Depth/UAV）解绑口径（`backend.cpp:1045-1048/:1189-1192/:1483-1485`）还有无粘连风险？
- **Q5-4**：Q7 `GSDx11PresentHelper` 落地到 Present 上传规划；`PS2X_UPLOAD_OPTIMIZE=0` 全帧清零回退口径保留？对照 cpu_present 基线（6.400ms/帧 pixel_match=PASS）的验收指标？
- **Q5-5**：本机 ninja/sccache 是否可用？不可用则安装/替代方案；T0 冷 configure 全量/T1 无 sccache 增量/T2 sccache 热增量/T3 清统计重编，记录项是否还需加 PCH/unity 开关矩阵？
- **Q5-6**：ReleaseMode LTO（/GL+/LTCG）对增量迭代耗时的拖累；目标机无 AVX-512，`CPU_BASELINE "avx"` 是否合适？fast-math 禁止用于 VU/EE 定点与浮点 sticky 如何在编译选项层强制？

## P0-4  GL B1–B8 审计（对应主报告第 6 项）

- **Q6-1（ABI）**：GSVertex 旧 13 元素初始化按 HEAD 映射表（r/g/b float→u8，s/t u8→float）逐元素改写；`GSXyOffsetReg`→`GSXYOffsetReg`（`gs_types.h:159`）。是否还有其他隐式类型/字段错位？清零 C2065/C2397 后实跑基线？
- **Q6-2（B1/B2）**：CT32 棋盘格 swizzle 与非零 fbp 回拷；CLUT CSA*16 偏移 + 256 环绕（`backend.cpp:52/:57`）。回拷页写序号/纹理 epoch 失效口径是否与索引 CLUT 槽一致？
- **Q6-3（B3）**：混合 RT host 写不盖 GPU 像素（`vram.cpp:1031-1051`）。源页/目的页双 Pull 的页集计算与整 RT 上传触发条件？
- **Q6-4（B5）**：单/双源 Alpha 分路输出不就地翻倍；FIX=0xC0 必须回退 CPU。双源能力分级（`SupportsDualSourceBlend`）在 HD4400 上的探测结果；单源路径 Alpha 保真口径？
- **Q6-5（B6，待修）**：`AcquireRenderTarget`（`vram.cpp:395-396`）minHeight 256 固定，改用图元 bbox 高度的算法？缓存键含高度后，复用槽尺寸不符重建（`:509`）是否完备？
- **Q6-6（B7）**：PBO 跨 fbp 切换源校验已落地（`vram.cpp:936/:970`）；Path B（host 写回）交错时 fence/槽生命周期还有无泄漏/错帧风险？
- **Q6-7（B8，待修）**：复用外部上下文时，GL 状态跟踪器与 uniform 缓存全量失效边界（`backend.cpp:34/:285/:1274`）？非 adopted 归属路径的跨线程守卫是否补齐？

## 附：本轮待回填实测项

1. Q3 反馈闭环目标机 profiling 全部数字；
2. 音频混音回调行号、声道/帧计数传递；
3. GL B1/B2/B3/B5/B7 夹具实跑，B6/B8 补丁落地复测；
4. Ninja/sccache T0–T3 与 ReleaseMode LTO 迭代实测；
5. DX11 CT32 槽位/I_Z32 HW 深度/V2 三路径/Q7 helper 帧时间与像素一致性；
6. FFmpeg DLL 缺失降级与打包随包复测。

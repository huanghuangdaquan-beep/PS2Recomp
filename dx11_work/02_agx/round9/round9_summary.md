# round9 汇总（子代理2 → agx 回执落盘）

> **状态：Q1–Q6 全部回执落盘并抽取（Neon High 人工核对通过）；Helium 降级回执已作废备份。** 未改/未删 round6/7/8 与 ps2xRuntime/ps2xRecomp 源码。第一节阻断诊断为历史记录保留；完成状态见第五节。

## 一、环境诊断记录（2026-12-22 19:09–19:22，UTC+8）

| 检查项 | 结果 | 证据 |
|---|---|---|
| agx 登录态 | 完整 | `agx status`：Cookie 17 键、WebChannel 签名可用、已登录 |
| agx 小探针（webchannel / http 两种模式） | 失败 `curl: (35) schannel: failed to receive handshake, SSL/TLS connection failed` | `live/reply_01_01.md`（106B，仅配置行）、`live/result_01_01.txt`（ok=False, trunc=True, bytes=106）；脚本 8 次重试全 35；另两次手动小探针仍 35 |
| 直连 google | Connection reset（GFW） | curl 直连 www.google.com 000；baidu 直连 200（本机网络正常） |
| 代理 7897（verge-mihomo PID 20116） | TLS 握手失败 | CONNECT 200 后 7s 无 ServerHello；google/github/cloudflare 均 000 重置/握手失败 |
| 代理 65532（nano PID 6344，agx 当前配置 proxy） | TLS 握手失败 | 同 35；nano 监听 55961/65532，进程路径被沙箱隐藏，无法安全重启 |
| 本地网关 18080（python PID 11132） | 上游失败 | `/v1/models` 200；`/v1/chat/completions` 返回 `Upstream Gemini Agent failure: WebChannel 握手网络异常: curl 35`；gateway.log 最后成功 01:47:44，此后无 200 |
| mihomo 控制器写路由 | 404 Not Found | 命名 pipe `\\.\pipe\verge-mihomo`：GET /proxies 正常；PUT/POST/PATCH `/proxies/GLOBAL/select` 均 404，核心构建 stripped 写路由，CLI 无法切换节点 |
| 配置对照 | 上次可用代理 7897（`config.json.bak-r10-proxy-20261218`）；当前 65532（nano） | `config.json` |

**结论**：本机直连正常、登录态正常；两条本地代理中继到 Google 上游的 TLS 链路均中断，且无 CLI 可控的备用节点/网关通道。这属于环境网络问题，不是 prompt/模型问题；恢复前无法产出任何代码回执。

## 二、已备 body（新目录 round9，未发送）

| 题号 | body 文件 | 方向 | 嵌入源码（<<<FILE>>> 占位，发送时由 `_agx_live.ps1` 替换） |
|---|---|---|---|
| Q1 | `body_01.md` | GL B1–B8 剩余 bug 局部最小补丁 + harness ABI 适配（GSVertex/GSTex0Reg/GSXYOffsetReg） | gs_types.h、glhw config/device/state/vram/shaders/pages 头与 cpp、gl_b1_b8_selfcheck.cpp/main/bat |
| Q2 | `body_02.md` | VU1 真实微码位级快照夹具（12–20 条：FMAC 累加/sticky/CLIP/FTOI-ITOF/MAXI-MINI/延迟槽/上下校碰撞/VI 分支回绕/XGKICK/Q-P-I/EFU-ER-SQRT/保留指令） | ps2_vu1.h、ps2_vu1_core.cpp、vu_headless_selfcheck.cpp、vu1_guards_selfcheck.cpp、compile bat |
| Q3 | `body_03.md` | 反馈引擎 4 处主线接线（EE LookupPromoted/RecordFallback、EeScheduler 切片、VU1 hit/fallback、Present 遥测热切）+ profiling 合成 trace smoke；L2 PGO/L3 按需重编 P2 设计 | recomp_feedback.h/config、ps2_runtime.cpp、EeScheduler.cpp、ps2_vu1_core.cpp、gs_dx11_backend.cpp |
| Q4 | `body_04.md` | FFmpeg 主线挂接：MPEG 零拷贝池、Audio swresample、recorder/截图、DLL 缺失降级验证与探针补齐、开关全集表 | MPEG.cpp、Audio.cpp、frame_pool/resampler/recorder/ffmpeg_config 头、三后端 Present |
| Q5 | `body_05.md` | CT32/CT24/CT16 非索引解码槽位 + I_Z32/Z24 DX 深度写（按 HEAD 现有接口，不用 GSDx11PageSet/gs_dx11_pages.h） | clut_state、vram、config、eval、backend、uav_ps/uav_common hlsl |
| Q6 | `body_06.md` | Q2 留档补丁 S1→S2→S3 精确合入步骤 + function_emitter 离线单编；V2 batcher 夹具对接、present helper 落地、FAST_ITER/冷构建 sccache 实测补充 | ee_recomp_config/ee_native_state/fastpath_proto/selfcheck、vu1_native_blocks、batcher、ReleaseMode.cmake、dev_build_ninja.ps1 |

## 二·五、回执结果（2026-12-22 21:25 起回填）

### Q1 · GL B1–B8 局部补丁 + harness ABI 适配 ✅

- convId `c_3467e28a303c5206`；模型 Neon High；回执：
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_01_01.md`（37185B；closed=False/stage=False/trunc=True，B8 中段截断，已续问）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_01_01r.md`（28093B；closed=True/stage=COMPLETED/tele=True；bodyIncomplete=True 为启发式误报：围栏 12 成对、章节到总表收尾）
- 结果字段：`result_01_01.txt` ok=True cfg=True model=True trunc=True bytes=37185；`result_01_01r.txt` ok=True cfg=True model=True closed=True stage=True bodyIncomplete=True trunc=True bytes=28093。
- 代码落点：`code_q1\patches\`（18 个 inline 函数级补丁）；`code_q1\smoke\` 三件套 `gl_b1_b8_selfcheck.cpp`（19689B，6 用例：B1_B2 / B3 / B6 / B5_B8 / B7 / B4）、`gl_b1_b8_main.cpp`、`compile_gl_b1_b8.bat`。
- 核心裁决要点：
  1. **B1**：RT 编解码把页号 `rt.key.fbp` 当块号（漏乘 `32u`），直接/调色板纹理未走 `GSMem` swizzle；落点 `gs_gl_vram.cpp` Encode/Decode 系列；严格正确性修复，无开关。
  2. **B2**：片元采样漏 `(csa*16)&0xFF` 环绕；纹理失效依赖易被清空的 `hostNewer_`，改用按页写序号 `pageWriteEpoch_[512]`；落点 `gs_gl_shaders.cpp` FetchPalettedTexel/BindAndApplyUniforms + `gs_gl_vram.{h,cpp}`；无开关。
  3. **B3**：`SyncHostDirtyToRenderTarget` 无条件整页覆盖；`exactRtMatch` 采样活跃 RT 前漏同步 host 脏页；沿用已有 `PS2X_GL_FULL_RT_SYNC`（默认 false，走安全逐页局部上传）。
  4. **B4**：HEAD 实跑已 PASS（RuntimeLossNoUaf），无需补丁，夹具保留回归。
  5. **B5**：单源片元就地翻倍 `shaded.a` 破坏 CT32 目的 Alpha；`FIX>128` 静默 clamp 未回退；落点 `gs_gl_state.cpp` MapGsAlphaBlend/EvaluateGlBatch + `gs_gl_shaders.cpp`；沿用 `PS2X_GL_DUAL_SRC_BLEND`（默认回退 CPU 保真），`FIX>128` 恒回退 CPU。
  6. **B6**：4 顶点 Flat Strip/Fan 片 0 误用 `v3` 作 provoking vertex；SPRITE `FST=0` 未按 q 归一化；RT 下限固定 256 行；落点 `gs_gl_state.cpp` EvaluateGlBatch 顶点展开 + `gs_gl_vram.cpp` AcquireRenderTarget；无开关，保留 `PS2X_GL_TOPO_EXPAND=0` 拓扑回退。
  7. **B7**：跨 `sourceFbp` 失配未删 fence/清槽；Path B 交错未作废在途 PBO；落点 `gs_gl_vram.{h,cpp}` TryHarvestPresentReadback/DiscardPendingPresentReadbacks + `gs_gl_hw_backend.cpp` Present Path B；沿用 `PS2X_GL_PBO_NONBLOCK`（默认阻塞安全读回）。
  8. **B8**：`SetBlend` 共用单一 `blendValid_`，首批 `ABE=0` 后漏发 `glBlendColor`；adopted 外部上下文重入未全量失效状态缓存；落点 `gs_gl_state.{h,cpp}` InvalidateAll/SetBlend + `gs_gl_hw_backend.cpp` FlushPendingLocked；SetBlend 修复无开关，外部上下文复用沿用 `PS2X_GL_REUSE_CURRENT_CTX`（默认 0）。
- **给子代理3 注意**：patches 为局部函数体，**需按 HEAD 字段/签名局部适配核对**（旧 ABI 风险点：GSVertex 13 字段、GSTex0Reg 12 字段、`GSXYOffsetReg` 大小写、后端类 `GSGlHwBackend`/`GSGlConfig`/`LoadGSGlConfigFromEnv()`）；harness 三件套已按 HEAD ABI 给全，可直接落 `smoke/`。B6/B8 为待修项，B1/B2/B3/B5/B7 待夹具实跑对照。

### Q2 · VU1 位级快照夹具 + F1–F9 待确认裁决 ✅

- convId `c_e36330c8b6350a51`；模型 Neon High；回执：
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_02_02.md`（45193B；closed/stage=True/trunc=False，全量夹具 V01–V12a/b）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_02_02b.md`（1506B；RESUMABLE 截断，已续问）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_02_02br.md`（15060B；closed=True/stage=COMPLETED；bodyIncomplete=True 为启发式误报：F1–F9 小节 + 汇总表齐全）
- 结果字段：`result_02_02.txt` ok=True closed=True stage=True trunc=False bytes=45193；`result_02_02b.txt` stage=False/trunc=True bytes=1506；`result_02_02br.txt` ok=True closed=True stage=True bodyIncomplete=True trunc=True bytes=15060。
- 代码落点：`code_q2\smoke\vu_headless_selfcheck.cpp`（39903B 全量夹具，含 SnapshotHash 双跑/周期有界/Q 复位基线）；`code_q2\patches\q_01_夹具最小修正补丁...cpp`（3056B：UpperNop/UpperSpecial/LowerSpecial 编码器，补 `0x3Cu` 门控位与 E-bit）。
- 核心裁决要点（F1–F9）：
  1. **F1（V12 未写 Z/W 被覆盖，2 FAIL）**：非 HEAD 实现错、非 `dest=0xC` 编码错；**根因是 `ps2_runtime.lib` 过期**（旧库 dest 位序反转，写到 Z/W）+ 夹具缺 E-bit 停机；重编库并重链夹具后期望 `vf3=(2,2,9,9)`。
  2. **F2（V01 MADD/ACC、V02 sticky）**：夹具错——V01 应改用 `MADDA`（写 ACC），三轮后 `acc=(18,36,60,90)`；V02 改合法溢出/下溢种子 + 干净 FMAC；`mac=0`、`status[11:6]` sticky 保留。
  3. **F3/F4（V03 CLIP 0x1F）**：旧库过期；正确编码 `0x01E209FFu`；clip 单次 `0x09`、两次 `0x249`；`FCSET 0x123456` 后 `0x8D1589`。
  4. **F5（V05 MFIR / 上下校碰撞）**：夹具错——`LowerSpecial` 漏 `0x3Cu` 门控致 cycle0 判 reserved；补位后 `MFIR=0x81E30BFDu`；同包碰撞 upper 胜出，lower 被 suppress。
  5. **F6（V08 ITOF0/FTOI0 0x10/0x14）**：旧库过期 + 夹具顺序反；应先 FTOI0 后 ITOF0；期望 `vf2=vf3=(3,-2,0,100)`。
  6. **F7（V09 EFU ERSQRT/ERCPR/EEXP）**：夹具错——补 `0x3Cu` 并接 `WAITP`（可选 `MFP`）；输入 4.0f：`ERSQRT p=0.5`、`ERCPR p=0.25`、`EEXP p≈0.018316`，vf 不变。
  7. **F8（V10 XGKICK）**：夹具错——`XGKICK=0x80000BBCu`，`vuData` 写安全 EOP/GIF tag；合法 tag 正常 E-bit 停机无越界；全零触发 `0xFFFFFFFBu` 安全中止。
  8. **F9（V06 VI 分支回绕）**：夹具错——改用 vi1/vi2 并在回绕目标放 `UpperNop(true)`；延迟槽生效（`vi3=7`），pc 落停机包延迟槽后且不触周期上限。
- **给子代理3 注意**：先重编 `ps2_runtime.lib` 再实跑 V12/V03/V08 复核；夹具编码器补丁合入 `vu_headless_selfcheck.cpp`；解释器未实现指令按 reserved/未实现标注，不臆造硬件行为。

### Q6 · recomp 留档补丁 S1/S2/S3 分阶段合入 + round6 残留 ✅

- convId `c_3302e0239b9cb50b`（第三次尝试才拿到 Neon High；前两次被降级 Helium，已作废备份，未抽取）；回执：
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_06_06.md`（22730B；Neon High，stage=False/trunc=True，S3 sticky 函数中段截断，已续问）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_06_06r.md`（43179B；closed=True/stage=COMPLETED/tele=True；bodyIncomplete=True 启发式误报：围栏 16 成对、4 个 FILE 块、合入顺序表收尾）
  - 作废备份 `reply_06_06_helium.md`、`reply_06_06_helium2.md`（Helium，禁止作为依据）。
- 结果字段：`result_06_06.txt` model=True closed=False stage=False trunc=True bytes=22730；`result_06_06r.txt` ok=True cfg=True model=True closed=True stage=True bodyIncomplete=True trunc=True bytes=43179。
- 代码落点：`code_q6\ps2xRuntime\include\runtime\recomp_runtime_gate.h`；`src\lib\vu\ps2_vu1_native_blocks.{h,cpp}`（**.h 为人工拼装**：截断首段 + q_06 尾部补全）；`src\lib\gs\dx11\gs_dx11_present_helper.{h,cpp}`；`tests\gs_dx11_batcher_v2_offscreen_test.cpp`；`patches\q_01..q_09`（S1 地基、function_emitter 离线单编、S2 EE 分派、S3 core 接线、present helper、FAST_ITER/Ninja 口径）。
- 核心裁决要点：
  1. **S1 地基**：自检/熔断骨架，零执行路径触碰；`PS2X_RECOMP_SELFCHECK=0`；自检失败自动 `tripEeFastPath()`/`tripVu1FastPath()`；禁改任何 EE/VU1 执行循环与解释器语义。
  2. **S2 EE 快分派**：去直线 PC 回写 + 回边安全点 + 闭合循环；`function_emitter.cpp` 离线单编；开关组 `PS2X_RECOMP_FAST_DISPATCH/SAFEPOINTS/CLOSED_LOOP/NATIVE_STATE=0`；任一开关 0 或熔断即退出闭合循环切回 `runSliceBaseline`；禁在指令/延迟槽中间插安全点，禁删改 `runSliceBaseline`。
  3. **S3 VU1 块级 Native**：O1→O2/O4，真实下校编码解算（SQ/ISW/SQI/SQD 索引与 lane 掩码）+ 精确 UndoLog 闭环；入口守卫（活跃管线/XGKICK/分支延迟槽/E-bit/并发重入）；违例当拍 `undoLog.Rollback` + 还原 VU1State 交精确解释器；开关 `PS2X_VU1_NATIVE=0`、`TIER=O1`、`FORCE_FALLBACK_REPLAY=0`、`UNDO_CHECK=0`；禁改纯解释器基线、禁绕过守卫、禁用已证伪的 `preserve_none` 或游戏/地址特化。
  4. **残留补齐**：V2 Batcher 离屏夹具三路径（直传/CLUT/UAV Instanced）+ 三铁律（不跨 CLUT 合批、缺字段 key 保守拆批、UAV BBox 重叠拆批）；Present Helper 防重复拷贝、`alpha==0xFF` 直传、残余列/尾行清理；`PS2X_FAST_ITER` 默认 OFF；Ninja/sccache T0–T3 只给采样口径，不编加速比。
- **待实测/待核对（勿写成已确认）**：batcher 夹具帧时间与像素一致性；FAST_ITER+Ninja 增量对照；`native_blocks.h` 头文件依赖（`Vu1PairFlags`/`kVu1DataMemBytes`/`Vu1TranslateRejectReason`/`Vu1QwordUndoLog` 等来自 guards 头）需子代理3 编译核对；T0–T3 实测数字见 `round9_impl_report.md` §4.2。

### Q5 · DX11 CT32/CT24/CT16 非索引解码槽 + I_Z32/Z24 深度写（按 HEAD 接口） ✅

- convId `c_04af335cd83a982a`；模型 Neon High；回执：`C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_05_05.md`（80463B；closed=True/stage=COMPLETED/tele=True；bodyIncomplete=True 为启发式误报：围栏 44 成对、5 个 FILE 块、夹具收尾）。
- 结果字段：`result_05_05.txt` ok=True cfg=True model=True closed=True stage=True bodyIncomplete=True trunc=True bytes=80463。
- 代码落点：`code_q5\ps2xRuntime\src\lib\gs\dx11\`（`gs_dx11_non_indexed_tex.h/.cpp`、`gs_dx11_depth_target.h/.cpp`）；`tests\gs_dx11_q5_compare_test.cpp`（16453B 离屏 compare 夹具）；`patches\q_01..q_17`（eval.h/cpp、backend.h/cpp 接线、uav_ps.hlsl 补丁；q_02/q_04/q_07 等为头文件小桩片段，落地时以完整函数块为准）。
- 核心裁决要点：
  1. **非索引解码槽位**：CT32/CT24/CT16 独立成 `non_indexed_tex` 模块，R8G8B8A8_UNORM 槽；`CheckFormatSupport` 探测失败即 `MarkStickyFallback`，不跑飞。
  2. **深度目标**：`R24G8_TYPELESS`/`R32_TYPELESS` 能力探测；DSV+SRV 复用、LRU 深度槽；Z24↔D24 1:1 精确映射；Z32 在 D32_FLOAT 超 24 位尾数有损时，M1 UAV 路径用精确 32 位整数 Z，DSV 路径默认仅承接 Z24（反深度归一化未完成前仅 ALWAYS）。
  3. **接线口径**：按 HEAD 现有 eval/backend 接口函数级落地，不引入旧 `GSDx11PageSet`/`gs_dx11_pages.h`；`zte/ztst/zmask/date/datm` 对齐，失败粘性回退 CPU。
- **待实测（勿写成已确认）**：CT32 槽/Z32 深度真机对照；既有 DIFF 基线 B_CT32 colorDiff=547、G_CT16=1126、H_CT16S edgeDiff=1168、I_Z32 zDiff=0 PASS，合入后复测回填。

### Q4 · FFmpeg 主线挂接 ✅

- convId `c_b593247a089d1079`；模型 Neon High；回执：
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_04_04.md`（7718B；stage=False/trunc=True，MPEG 解码器补丁中段截断，已续问）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_04_04r.md`（87478B；closed=True/stage=COMPLETED/tele=True；bodyIncomplete=True 为启发式误报：围栏 26 成对、13 个 FILE 块、开关表收尾）
- 结果字段：`result_04_04.txt` stage=False/trunc=True bytes=7718；`result_04_04r.txt` ok=True cfg=True model=True closed=True stage=True bodyIncomplete=True trunc=True bytes=87478。
- 代码落点：`code_q4\ps2xRuntime\`（MPEG.cpp 40129B、ps2_audio_output_remapper.h/.cpp、ps2_audio_output_hook.snippet.cpp、gs_capture_hook.h/.cpp、dx11/glhw/cpu 三后端 Present 补丁、ps2_ffmpeg_config.h/.cpp、cmake/CopyFfmpegDlls.cmake、tests/test_ffmpeg_degrade_offline.cpp）；`patches\q_01` 为首段顶部头文件/帧序定义残留。
- 核心裁决要点：
  1. **MPEG 零拷贝帧池**（`PS2X_MPEG_ZERO_COPY` 默认 0）：`receiveFrames/convertFrame` 不再每帧 `sws_scale` 堆分配；4 槽环形池满严格背压不覆盖；`MpegFrameOrderEntry` 帧序元数据对齐零拷贝池帧与旧 RGBA 回退帧；`sceMpegGetPictureRAW8(xy)` 替换 TODO_NAMED 直通；`Flush/Reset/Delete/IsEnd/IsRefBuffEmpty` 同步清池与帧序。
  2. **Audio swresample 边界**：HEAD `Audio.cpp` 仅 libsd RPC/DMA 簿记，**严禁**侵入 `sceSdRemote`/手写 DSP；重采样挂在已解码/已混音 S16 PCM 输出到宿主设备的重映射边界（`Ps2AudioOutputRemapper::remapMixedPcmS16`，供 `ps2_audio*.cpp` 宿主回调）；开关 `PS2X_AUDIO_SWR_RESAMPLE` 默认 0；不改任何 libsd 返回值语义。
  3. **Present 录像/截图防双提交**：`GsCaptureHookScope` thread_local 深度守卫，仅最外层 `Present()` 出口提交一次，且在释放后端 `mtx_` 之后调用（规避锁序反转/析构 join 死锁）；步长判别：CPU 后端 640 固定步长 vs GLHW PBO 紧密排布，避免非 640 宽画面斜切。
  4. **运行期探针/离线降级**：分库探针 avcodec/avformat/avutil/swscale/swresample；测试注入 `PS2X_FFMPEG_FORCE_MISSING_DLL` / `setFfmpegRuntimeProbeOverrideForTesting`，不改磁盘真实 DLL 即可验证四挂接点降级链路；`CopyFfmpegDlls.cmake` 对 GPL 污染库（x264/x265/fdk-aac/postproc）FATAL_ERROR 硬阻断。
  5. **开关全集**：record bitrate/threads 钳制（threads `[1,2]` 适配 2C4T）、screenshot dir、strict dll copy 等；无 FFmpeg 时截图回退无依赖 24-bit `.bmp`。
- **待实测（勿写成已确认）**：音频混音输出回调精确行号、声道布局与帧计数；缺 DLL 真机降级对照；MPEG.cpp 内疑似遗留硬编码地址需子代理3 核对是否为 stub 既有口径（禁止特化新地址）。

### Q3 · 反馈引擎 4 处主线接线 + profiling 合成 trace smoke ✅（新口径：二进制/运行期数据 + C++ 反馈学习，非 LLM/NN）

- convId `c_a3257a44f22e25d6`；模型 Neon High（人工核对通过）；回执：
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_03_03.md`（31925B；closed=False/stage=True/trunc=True，VU1 接线中段截断，已续问）
  - `C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round9\live\reply_03_03r.md`（37942B；closed=True/stage=COMPLETED/tele=True/trunc=False，围栏 10 成对）
  - 备份 `reply_03_03r_helium.md`：首次续问被降级为 **Helium**（脚本 badModel 未拦），已作废重发 Neon；抽取**不得**采用该备份。
- 结果字段：`result_03_03.txt` closed=False/stage=True/trunc=True bytes=31925；`result_03_03r.txt` ok=True cfg=True model=True closed=True stage=True bodyIncomplete=False trunc=False bytes=37942。
- 代码落点：`code_q3\patches\q_01..q_12`（成员/配置/初始化/EE 分派/EeScheduler/VU1/Present 接线；q_08 为首段截断残留 VU1 片段，**以 q_09 完整版为准**）；`code_q3\smoke\recomp_feedback_profiling.cpp`（13781B，合成 trace 双跑快照哈希）。
- 核心裁决要点：
  1. **归属**：`feedbackEngine_` 挂 `PS2Runtime` 独占 `unique_ptr<RecompFeedbackEngine>` 成员，非 GS 后端/进程全局单例；`#include` 仅放 ps2_runtime.cpp/EeScheduler.cpp/ps2_vu1_core.cpp/gs_dx11_backend.cpp 四个 .cpp；总闸关闭时热路径仅单次 bool 分支（零 QPC/零原子 RMW/零堆分配）。
  2. **EE 分派接线**：落点 `PS2Runtime::dispatchGuestBranch`（ps2_runtime.cpp）；`LookupPromoted` 命中后过守卫（延迟槽/EXL/空指针/调用后客机异常/目标缺失），拒绝或异常记 `RecordBlockFallback` 回退基线 `lookupFunction`；冷块未命中仅记 `RecordBlockHit` 积累热点，不误拉黑。
  3. **EeScheduler 检查点**：替换 `run`/`checkpointDue`/`renewTimeSlice`；读 `eeSliceBudget`，预算耗尽/中断挂起/EXL·COP0 变更/SMC 脏标置位即退出交还调度器；后台提升产物在安全点 `CommitReadyPromotionsOnMainThread` 提交，线程安全。
  4. **VU1 接线**：微码代次 `codeGen` 变化时 `NotifyCodeInvalidated()`；命中/守卫拒绝/回退精确解释器三类计数；守卫串联 `ShouldDeclineNativeEntry` + 内存并发守卫 + UndoLog。
  5. **Present 遥测热切**：帧边界 `FlushPending`/`PullGpu` 后 `RecordFrameAndTick`；白名单项（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget 等）在锁保护下回写 `config_` 与 `EeScheduler`；互斥约束：compare 模式强制 asyncPull=false；V2 batcher 子开关依赖主开关；必须重启项由决策层直接拒绝。
  6. **P2 设计**：L2 离线 PGO 导出（magic/version/codeImageHash64/CRC32 + 符号排序文件，损坏丢弃回基线）；L3 默认零 JIT，Tier2 可选 `PS2X_FEEDBACK_L3_NATIVE=1` 生成 x86-64-v2 原生块（AVX2 须 CPUID 探针、禁 AVX-512、W^X、代码池 2MiB LRU）。
- **待实测（勿写成已确认）**：热点收敛帧数、采集+决策 <200µs/帧、后台线程占用、缓存 ≤2MiB、切换 ≤6 次/3600 帧、CRC 持久化/失效，全部待真机合成 trace 实测回填。

## 三、续跑步骤（网络恢复后，pwsh 7）

1. 先小探针确认链路：`"reply OK" | agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -`。
2. 按优先级逐题发送（每题后台运行，timeout ≥600000ms；回执落 `live/reply_NN.md`、`live/result_NN.txt`）：
   ```
   pwsh -NoProfile -ExecutionPolicy Bypass -File _agx_live.ps1 -N 01 -BodyFile body_01.md
   ```
   截断/closed=False/stageOk=False → 写 `body_NNr.md`，`-Resume <convId> -N NN -BodyFile body_NNr.md` 续问。
3. 回执合格（ok/closed/stage=COMPLETED、围栏成对、人工核对 Neon High）后抽取：
   ```
   pwsh -NoProfile -ExecutionPolicy Bypass -Command "& { . ./_extract_round9.ps1 -Replies @('reply_01_01.md') -CodeDir code_q1 }"
   ```
4. 回填本汇总：题号/方向/convId/reply 绝对路径/result 完整性/核心裁决/给子代理3 落点与优先顺序。

## 四、口径与约束（沿用 round8，未变）

- 反馈/学习口径：**运行期二进制/执行数据 → C++ 自适应改进，排除 LLM/神经网络/模型权重**。
- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；新路径默认 0 开关；保留 CPU/手写回退；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化；不预设加速比。
- 参考件（只读）：round7 `code_q1/code_q2/code_q3`；round8 `code_q1..code_q6`；方向文档 `dx11_work/01_experience/round9_optimization_directions.md`（V1–V12 夹具清单、S1/S2/S3 红线、B1–B8 现状表、CT32/Z32 残留口径已对齐）。

## 五、完成状态与未完成项

### 已完成回执落盘（Q1–Q6，Neon High 人工核对通过）

| 题号 | 方向 | convId | code 目录 | 回执完整性 |
|---|---|---|---|---|
| Q1 | GL B1–B8 补丁 + harness | `c_3467e28a303c5206` | `code_q1\`（patches 18 + smoke 三件套） | 首段截断，续问 closed/stage=COMPLETED |
| Q2 | VU1 夹具 + F1–F9 裁决 | `c_e36330c8b6350a51` | `code_q2\`（smoke 夹具 + patches 编码器修正） | 首份 closed/stage=True；两次续问后 COMPLETED |
| Q3 | 反馈引擎接线 + profiling smoke | `c_a3257a44f22e25d6` | `code_q3\`（patches 12 + smoke profiling） | 首段截断，续问 closed/stage=COMPLETED；Helium 备份作废 |
| Q4 | FFmpeg 主线挂接 | `c_b593247a089d1079` | `code_q4\`（13 个 FILE + 1 inline） | 首段截断，续问 closed/stage=COMPLETED |
| Q5 | CT32/Z32 适配 HEAD | `c_04af335cd83a982a` | `code_q5\`（4 FILE + tests 夹具 + patches 17） | closed/stage=COMPLETED |
| Q6 | S1/S2/S3 分阶段 + 残留 | `c_3302e0239b9cb50b` | `code_q6\`（5 FILE + patches 9） | 首段截断，续问 closed/stage=COMPLETED；两份 Helium 备份作废 |

### 给子代理3 的优先合入顺序

1. **S1 地基先行**（Q6 `recomp_runtime_gate.h` + 熔断骨架）：零执行路径触碰，自检/熔断就位后再上 S2/S3。
2. **Q2 VU 夹具与编码器修正**：先重编 `ps2_runtime.lib` 消除旧库过期干扰，合入 `vu_headless_selfcheck.cpp` 与 `UpperSpecial/LowerSpecial` 编码器，跑 V1–V12 复核 F1–F9 期望。
3. **Q1 GL harness 与 B1–B8 补丁**：`smoke` 三件套落 `smoke/`；patches 按 HEAD 字段/签名局部适配核对，B4 保留回归；B6/B8 待修，B1/B2/B3/B5/B7 夹具实跑对照。
4. **Q5 DX11 解码槽/深度写**：`non_indexed_tex`/`depth_target` 模块 + eval/backend 接线 + UAV hlsl，真机对照既有 DIFF 基线。
5. **Q4 FFmpeg**：MPEG 零拷贝池 → Audio 重映射边界 → capture hook 三后端 → 探针/降级；无 FFmpeg 回退路径先行。
6. **Q3 反馈接线**：成员归属 → EE 分派 → EeScheduler 检查点 → VU1 计数 → Present 热切；profiling smoke 合入；L2/L3 仅 P2 设计，不进默认路径。
7. **Q6 S2/S3**：S1 全绿后再合 EE 快分派、VU1 native；present helper 与 batcher 夹具随对应后端一起验证。

### 仍未完成 / 待实测（回执与真机验证口径，不得写成已确认）

- Q3 全部目标机数字：热点收敛帧数、采集+决策 <200µs/帧、后台线程占用、缓存 ≤2MiB、切换 ≤6 次/3600 帧、CRC 持久化/失效。
- Q4 音频混音输出回调精确行号、声道布局与帧计数；缺 DLL 真机降级对照；MPEG.cpp 内疑似遗留硬编码地址需核对是否为 stub 既有口径。
- Q5 CT32 槽/Z32 深度真机对照（基线 B_CT32=547、G_CT16=1126、H_CT16S=1168、I_Z32=0 PASS）。
- Q6 batcher 夹具帧时间/像素一致性；FAST_ITER+Ninja 增量对照；`native_blocks.h` 依赖编译核对。
- Q1 B6/B8 为待修项；其余 B 类待夹具实跑；Q2 重编库后 V12/V03/V08 复核。
- 本轮未改/未删 round6/7/8 与 ps2xRuntime/ps2xRecomp 源码；Helium 回执与未闭合 FILE 块未作为权威依据。

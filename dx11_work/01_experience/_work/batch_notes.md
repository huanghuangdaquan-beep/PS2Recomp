# 批次阅读笔记（逐文件：要点/分类）

## batch_01
- `165105_0f1b27_2_r10_g0_rev2_reply_gemini.md`：G0 放行回执，过程回执；复述口径：ZMSK=0 未证安全回退、PERSIST_RUN/SKIP_SCISSOR 需帧对齐比对、G1 只读、CTest 非空移 G2。无新代码结论。
- `165105_28661c_4_r10_b4_g1-s1_reply_gemini.md`：B4 范围登记回执；基线 HEAD cb0e586a、porcelain 17、子模块内部 27 行、exe SHA F4844031E6BF、ctest 0 注册。过程回执。
- `165105_3e5896_8_r10_b4_g1-s2_evidence_v4.md`：**实质证据**。见 supplement 要点 E1–E6（PresentLatch 生命周期风险；可观测性口径；run.ps1 缺陷；环境变量耦合；JALR 正确性；wait 计数口径）。
- `165105_bf4feb_3_r10_g0_rev2_followup_gpt61.md`：GPT6.1 放行回执，过程回执，无新结论。
- `165105_e95ae3_6_r10_b4_g1-s2_reply_gemini.md`：对 evidence_v4 的复核回执，复述证据要点，无新结论。
- `165105_f98ea2_5_r10_b4_g1-s1_reply_gpt.md`：GPT6.1 回执，强调身份 JSON 未核验、零注册≠通过，过程回执。

## batch_02
- `165352_14548c_7_r10_b1_g1-s2_evidence.md`：**实质证据（B1 DX11 后端）**。见 supplement 要点 D1–D8（回退原因码；pullGpu/pushGpu 同步；MISC/CPU_ACCESS 规范冲突；环容量/对齐/legacy 强制 DISCARD；R7 abortAt 修复；M2 ZMSK=0 红线；M1 深度/双源现状；历史 A/B 数字；slotCb 与模板诊断开销）。
- `165352_40d365_8_r10_b1_g1-s2_prompt.md`：上一证据文件的提交 prompt 镜像，内容重复（台账 06/07/08/09、RING、M2 快核），无新增结论。
- `165352_8cf8b5_5_r10_b1_g1-s2_reply_gemini.md`：对 B1 证据的复核回执，复述 kPrimBytes=320B/kRunMaxPrims=512/160KiB/DepthWriteMask=ZERO 等，过程回执，无新结论。

## batch_03
- `165747_13d04d_6_r10_b3_g1-s2_evidence_v2.md`：**实质证据（B3 VIF0/VU1）**。见 supplement 要点 V1–V6（VIF0 UNPACK 三层分级；门禁 vl==0；MASK/USN/STMOD 未接入；V4-5 位布局待 oracle；LAZY_UNDO 仅 skeleton 默认 OFF；emptyKick 无早退；四线程与 g_waitTicks[8] 归属；索引 3/backpressure 生产者待核实）。
- `165747_edfe3b_5_r10_g1_baseline_snapshot.md`：基线快照登记（HEAD cb0e586a、子模块 4a2cbbb9、exe SHA F4844031…、13 个关键源码 SHA256、ctest Total 0）；过程登记，无新技术结论。
- `165747_f76bdc_7_r10_b3_g1-s2_reply_gemini.md`：B3 复核回执，复述 VIF0 门禁/线程归属/LAZY_UNDO 口径，过程回执。
- `165953_e6382f_6_r10_b4_g1-s2_reply_gemini.md`：B4 复核回执，复述 PresentLatch/fps-ft-gt 口径/run.ps1 缺陷/环境变量耦合，过程回执（事实已入 batch_01 证据）。
- `170312_61244d_5_r10_b1_g1-s2_reply_gemini.md`：B1 复核回执，复述 320B/512 槽/160KiB、DepthWriteMask=ZERO、M2 rev2 ZMSK=0 冲突裁定，过程回执。

## chunk_subA（plain-name 独立文档，已通读）
- `architecture.md`：上游分层（EE 静态重编 ~6400 函数；VU1 预编译微码 + 解释器兜底；GL 渲染 1×-8×；IOP IRX 预编译 + HLE；SPU2/手柄/记忆卡/MPEG 原生服务）。
- `ARQUITECTURA.md`：构建链；traces 默认 OFF（`PS2X_ENABLE_RUNTIME_LOGS/AGRESSIVE_LOGS/IOP_RPC_TRACE`）；`GOW_PERF_DIAG` 独立；CPU/CPU 线程/GL 选择；patch 分层。
- `memory-card.md` / `MEMORY_CARD.md`：.ps2 格式（页 528B、簇 2 页、8MB=16384 页=8,650,752B；超级块/FAT/目录项）；DBCMAN RPC 0x80001300、MC2 槽 0x8000131C；4 个 IOP 缺陷（sceSifSetDmaIntr、WaitEventFlag、LWL/LWR 延迟槽、sceCdReadClock BCD UTC+9）；回归 555/555；`GOW_MC0`。
- `sound.md`：989snd 经 LIBSD 原生；2MB 采样 RAM；ADMA 1KB 块 256L+256R 48kHz；输出适配 100ms 延迟目标，>目标 +5% 快放；菜单 guest 钟快 3.7%；NAX 环半 abort；`GOW_AUDIO_STATS/GOW_IOP_DRIFT/GOW_SND_REGLOG`；设备走 raylib miniaudio。
- `fmv.md`：libmpeg2 0.5.1；序列结束 0x000001B7/程序结束 0x000001B9；`TEST.ZTE=0` 即无深度测试（被误判 ZTST NEVER 冻帧）；A/V 音频落后 PTS ~90ms；640×480 流上 448 行；逐顶点 UV 钳制 `aUVClamp`；环回绕归一化；P04MP05 环端 bug。
- `saves.md`：静态重编无法 savestate（宿主栈/worker 线程不可序列化）；存档=记忆卡副本；`GOW_MC0/GOW_SAVES_DIR`。
- `switch.md`：raylib 5.5 CMake 拉取 PLATFORM=SDL；SSE→NEON sse2neon；Switch 无音频后端；桌面标题 ~2.4% 真实速度；内存 32MB guest+32MB 函数表。
- `disc.md`：PAL SCES-53133 双层 UDF bridge；`DiscSource::openImage/openExtracted`；`.disc_layout/.disc_meta`；无运行时 ISO 读。
- `ps2-ports-review-2026-10-25.md`：VU1 worker 12.6–14.3ms 关键路径；IOP 混音 ~14% EE；cop0 Count 停滞；IOP 堆不复用 1.5MB；native ~7 指令对；超块；连续捕获 673 文件/16KB/3.5min、共 4140；`/fp:fast` 无 FMA 发出；clang-cl 构建 100s vs MSVC 45–60min。
- `jp-edition-port-2026-10-29.md`：每版本函数表/模板/override；6094/6258 同尺寸 97.4%；位移 +4288B；工具 build_edition/remap/port_overrides。
- `jp-widescreen-patch-desync-2026-10-29.md`：再发射指令补丁必须按目标版本重推；美版值逐字照搬导致分支跳进浮点常量 0x45000000；`audit_patches.py` equal/shifted/other。
- `gpu-performance-2026-10-30.md`：每批 ~58 次 GL 调用、~6900 调用/帧；119 批/445 图元（3.7 三角/批）；UBO 192B static_assert、槽距 256B（Intel16/AMD64/NV256）；持久环 512KB；自适应阶梯 {0.35…2.0}，<92% 降、>97% 升、15s 锁；窗口尺寸：1280×720 20.6Hz vs 640×360 32.7Hz（DWM 合成）；2320 图元/605 批粒子场景；`PS2X_GS_DISCARD_DRAWS=1` 59.6；`GOW_VU1N_X64=1` vu 2300→160ms/5s。
- `audio-standalone-mods-2026-10-26.md`：patch24 主音量饱和（24 声 ×14-bit 环绕/极性反转）；patch25 gow-native.boot；重采样队列 5% 快放抬高音高。
- `elf-and-recompilation.md`：函数发现并集 JAL/J/data 指针/代码构造地址；6482；重编译翻译缺陷修复（SQRT/RSQRT/DIV 零/非规范、BLEZ 等只测低 32 位→GPR_S64）。
- `runtime-changes.md`：GuestReservedLayout；cop0 Count 接 EE 钟；原生 EE 定时器/ DMA 请求/GS 显示服务；scratchpad 快路径；GS 中断 SIGNAL/FINISH；VU1 PCSX2 移植桥；FLG=3=IMAGE；GS dump recorder；2x 采样点半宿主像素；逐精灵 UV 钳制（共享侧留开）。
- `iop-changes.md`：单池 first-fit 0x10000–0x1F0000；模块 start 走 IOP 线程；`sceSifGetOtherData` 拷贝；sysclib printf 格式化；SIO2/DS2 模型；RPC 线程化。
- `visual-audit.md`：边带（2x 内部分辨率边缘处理）；墙面楔形阴影（VU1 裁剪标志）；调色板缓存键无 cbp 隐患；UV 条带竖条/缺口文字。
- `diagnostics.md`：全量诊断环境变量清单（PS2X_TRACE_*、GOW_IO_HIST、GOW_GS_HW_*、GOW_MPEG_DIAG、GOW_AUDIO_*、GOW_WARP、EE diff tester、PCSX2 参照）。
- `native-port.md`：去模拟分层清单；GSTextureStore 取代 2.2k 行 GSCpuBackend；LOCAL->HOST 不建模；CLUT 自 RT 取回退安全路径；硬件访问清单。

## chunk_subB（独立小文档，已通读）
- `adding-a-game.md`：通用加游戏 8 步流水线；管线与工具/启动器与游戏无关；override 按游戏注册；`status=playable` 仅当脚本化流程在 AMD+NVIDIA 上到达 gameplay 且画面正确。
- `vu1-native-flags.md`：VU1 裁剪标志 4 周期（kFmacLatency）跨块边界延迟；阴影体积两遍（前向 G+=255/后向 G+=1，COLCLAMP=0 环绕）；旧模型 62.7ms→本模型 77-79ms；3.3-3.6ns/VU1 周期；失配率 Olympus 0.96%/Cliffs 0.016%/Desert 0.42%。阴影楔形根因是 VU1 标志延迟，非 GS。
- `r5_summary.md`：ApeEscape3 EE 停滞根因：SREG 镜像映射错误（0x6DB8C0 应为 0x718FC0）；SG2 RPC 0x11223344 绑定需 HLE 回退；write128 缺 GS 特权寄存器分支；探针页基址；渲染失败锁存可恢复。修前 FPS4/0 kicks，修后 28-30fps。
- `build-and-run.md`：工具链 MSVC 14.51/VS18 2026、CMake 4.3；6482 函数；迭代用 RelWithDebInfo；PCH 头改动全量重建 20-40min；仅 .cpp 改动秒级~1min；勿叠加构建；runner 窗口 640x448。
- `translations.md`：text_sha1 门禁；代码相同的民间翻译可接受；代码不同的区域盘不支持；改动 .text 的翻译不支持。
- `2026-12-17.md`：亚版 SCAJ_201.44；新帧 0-1/s 而尝试 4/s；均批 1.046；重叠冲刷 424611/435164；核心 3FPS；DX11 BATCH=0 Draw(4,0)；增量构建约 9min；冒烟日志需 PS2X_LOG_SYNC=1；冷启动到统计窗口约 53s。
- `detail.md`：SDK 库状态表；音频稳定落后画面约 0.1s。
- `01-ideas.md/03-risks.md/04-brief.md`：空白模板，无实质结论。
- `sec_4.1.txt`（DX11 GS 后端源码头部注释，仅通读头 120 行）：包裹 GSCpuBackend；三角/精灵走 GPU HLSL 移植，传输/CLUT/线/点/不支持格式回退 CPU；VRAM 4MB 结构化 UAV；8KB 页双副本；无 interlock 等价物=每图元一次 Draw；SM5 双单精度 Z；批处理 StructuredBuffer 不相交包围盒；环境变量全集。
- `sec_4.2.txt`（DX11 present 源码头部，通读头 60 行）：RGBA→动态纹理→信箱三角形→IDXGISwapChain::Present；env PS2X_DX11=1、PS2X_DX11_PRESENT_INTERVAL=N；D3D11 失败回退 Vulkan；窗口仍 SDL_VULKAN；InitState 永久失败/瞬态失败有界重试（旧 one-shot tried 锁存 bug）。

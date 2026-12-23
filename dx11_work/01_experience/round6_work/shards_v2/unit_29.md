# unit_29 · entries 095-095 · 1 entries · 665625 bytes
FINDING	启动/渲染相关环境变量：PS2X_WINDOW_SIZE（宽x高）、PS2X_MSAA（请求≥2 生效 4x MSAA）、PS2X_WINDOW_BACKGROUND=1（背景窗置顶置底）、PS2X_SDL_RD=1（rdgfx_vk 初始化）、PS2X_SDL_UI；默认 SetTargetFPS 60，pace 开启时用 pace FPS	unit_29:347-413
FINDING	R16 统一停机序列：EE/game 停后依次排空 vif1/copier→VU1→GS arbiter→探针线程(RPC/ae/prof)→r16 取证 dump(iop/spr/ipu/intrman)→日志 daemon→AN1 观察线程；工作线程排空必须先于取证 dump	unit_29:52-66
FINDING	VIF1 异步 worker 线程：MSCAL/MSCNT 回调跑在 VIF1 worker，FBRST 与 VPU_STAT 停止位经 g_vifVpuStatBits（acquire/release）合并回 EE context，onWorker 判定 g_vif1JobFbrst!=~0u	unit_29:223-313
FINDING	PERF-GG1：generator 折叠进邻居的小函数无表条目，走慢速 fallback 解释器（日志 0x3AB9F0 约 203k 条）；热点小函数改手写原生版，用 SSE _mm_loadu_si128/_mm_storeu_si128 做 16 字节拷贝	unit_29:946-1018
FINDING	IPU HLE 覆盖：0x100E64 起 toIPU/fromIPU DMA + IDEC 作业，ps2xIpuIdecJob 解码后 dispatchGuestBranch 到 0x100F7C 退役；PS2X_IPU_HLE=0 全关、PS2X_IPU_DECODE=0 仅关解码	unit_29:1567-1582
FINDING	config.toml stub 注册：候选路径含 config.toml、../、../../、exe 目录及其多级上级、c:/ApeEscape3_Recomp/；0 个匹配即 FATAL abort；未实现 stub 被调用直接 ps2xFlushLog + abort	unit_29:2299-2412
FINDING	回退解释器 executeUnrecompiledCode：stepLimit 50000 步；COP1 仅实现 fmt=S(16)（add/sub/mul/div/sqrt/abs/mov/neg、adda/suba/mula/madd/msub 与 ACC），D/W/L/PS 格式未实现；LWC1/SWC1 裸拷贝；解释器无 MMI/lq 指令；未实现 PC 集合上限 200 去重	unit_29:2649-2923
FINDING	EE 线程性能：EeProfilerScope 用 __rdtsc 替代两次 steady_clock/QPC 读取（占 kb 场景 EE 线程约 7%）；TSC 差值按线程本地累积，每 256 个 scope 批量 flush；PS2X_EE_FAST=0 恢复每 dispatch 一次 locked fetch_add	unit_29:3012-3062
FINDING	周期记账批处理 PERF-LM：g_acctPending 累积 dispatch 周期，≥256 才 accountCycles；访问 IO 区（vaddr≥0x10000000，定时器/INTC/DMAC）前先 flush；PS2X_ACCT_BATCH=0 恢复按调用记账	unit_29:3064-3253
FINDING	dispatch 探针默认关闭：PS2X_DISPATCH_PROBES=1 才启用 FQ RAM dump（draw 0/60/300/1200）、FM 批次构建器顶点数探测（PCSX2 见 a2=4）、FZ2 包环空闲空间闸门（>0x3FFFF，obj 存 *0x64942C）、GX/GY 玩家名记录 0x742250/0x742258/0x742280	unit_29:3325-3437
FINDING	PS2X_DISPATCH_LEAN=1 默认开：调用路径单槽位查表；dispatch 链步数上限 1000；VF0 硬连线 {0,0,0,1}；MPEG 调用追踪目标 0x31A1B4/0x31A240/0x408000-0x413000；VU0 执行限量 4096 步	unit_29:3496-3948
FINDING	PERF-IK  scratchpad 快路径：对齐 SPR 访问直接 memcpy，绕过 PS2Memory 的 GS/IO 派发 try/catch 以及存储路径上的 DMAC/INTC 排空（两把锁 + vector swap）；Load8/16 在访问 IO 区前先 acctFlushForIo 记账	unit_29:4951-4999
FINDING	访客堆分配器：blocks 向量首适配 + 对齐拆分前后缀、相邻空闲块合并；calloc 清零；realloc 原地扩邻接空闲块，否则新块 memmove 拷贝 min(old,new)；异步回调栈池 0x000C8000-0x000F8000，主栈底 0x01FA0000	unit_29:4518-4949
FINDING	syscall 在分支延迟槽内执行直接 throw runtime_error（破坏原子基本块模型）；syscall 号取自 $v1；同步探针覆盖 CreateThread 0x20、Sleep 0x32、Wakeup 0x33、iWakeup -52/0xFFFFFFCC	unit_29:4333-4392
FINDING	GIF DMA 链从 MMIO 触发：写 D_PCR 0x1000E020/D_STAT 0x1000E010/GIF_TADR 0x1000A030/GIF_CHCR 0x1000A000；先试原生 image upload 链、再试 packed 链，都失败才走 processPendingTransfers；Store32 落盘后 drainCompletedDmacHandlers	unit_29:5464-5496
FINDING	VU0 硬件 Q 语义：x/0 → ±FLT_MAX（符号=fs^ft），sqrt(负数)用 |x|；PS2X_VU0_HWQ=0 恢复旧行为（0/截断）；R 寄存器为 23-bit LFSR，rnext 反馈 (r<<1)^((r>>4)^(r>>22))&1；watchdog 判坏 lane：!isfinite 或 |v|>1e7，5 秒汇总一次	unit_29:5240-5356
FINDING	EE 内核 syscall 覆写表：guest 基址 0x80011F80，镜像上限 0x00080000，覆写同时写 RDAM 镜像并登记地址；eeCheckpointDue 可被 g_ps2xSuppressCheckpoint 抑制，fnreplay 期间不产生 checkpoint	unit_29:5530-5671
FINDING	PS2X_RAMWATCH=addr:len 轮询指定范围（nonzero/sum/min/max/前 32 字节）；PS2X_RAMWATCH_SCAN 支持 '?' 通配匹配，memchr 64KB 分块、单次扫描预算 4ms，范围 0x100000-0x2000000	unit_29:5712-5927
FINDING	fnreplay 单函数回放：spec 可设 ram/out_ram/out_regs/pc/ra/stop_pc/skip_pc/gpr/hi/lo/fpr/vf/acc；PS2X_FNREPLAY_REPEAT 1-100000；MXCSR 默认向零取整（0x6000 掩码，PS2X_EE_RTZ=0 恢复就近）；种子周期 base 0x72D490/ovf 0x6A2E20，seedAdd 默认 3080000	unit_29:6004-6320
FINDING	迭代间 DMA 排空：清空 pending GIF/VIF0/VIF1 传输与 path3 FIFO；10 个 DMA 通道 CHCR 清 0x100、QWC=0；VIF1 stat 掩码清 0x1F000003；GIF 0x10003020 清 0xC00；VIF1 fence 后再 drainCompletedDmacHandlers	unit_29:6522-6562
FINDING	PS2X_SCHED=1：进程优先级提升 + timeBeginPeriod(1) 退出节能节流；GameThread 单独 apply 调度；PS2X_FT 帧时记录环形缓冲 1<<20，CSV 记录 work/wait/pres/draw/texdec 分段耗时与 phase（暂停/FX/影片/4s 内场景切换）	unit_29:6679-6858
FINDING	卡死诊断：固定热点 PC 区间 0x24FA40-0x24FA60 与 0x35F4B4，连续 5 次同 PC 触发 dumpEeDiagnostics；PS2X_THREAD_DUMP=1 导出 Thread1 寄存器 s7/s3/t6/t7/a0/a1/v0 及容器迭代计数	unit_29:6944-6999
FINDING	画面纵横比：PS2X_ASPECT=16:9/4:3/16:10/fill/native，PS2X_ASPECT_MAX 限制 fill 上限（21:9/32:9/16:9/16:10/4:3/none/自定义）；RD 接管时 g_rdAspectK=窗比/(4:3)；rdblack 探针 8×8 glReadPixels 采样，maxv<12 判黑屏	unit_29:7289-7446
FINDING	交换帧 pacing：periodTicks=QPC/getPaceHz，最小提前量 0.7×period；Windows 高分辨率 waitable timer + Sleep 兜底 + _mm_pause 自旋；暂停/失焦/最小化跳过 pacing；统计 resyncs、late>2ms、swap/draw/wait 百分位与 pace2 九段耗时	unit_29:7457-7630
FINDING	FG4 插帧额外呈现：帧间隔 D 夹 8-40ms、EMA 0.2/0.8；按 fg4Rate 细分时间点；等待余量 0.5ms、提前放弃余量 D×0.25；replay/全量额外呈现耗时分别 3/4 EMA 估计；跳过原因 t(超时)/not(不可插帧)/其他分类	unit_29:7836-8000
FINDING	RDG3 经典画面合成：beginFrame→clearScreenBuffers→drawFxBackground(prevTex)→drawClassicAdditive(fxRgba/w/h/stride)；level hold 覆盖层单独一遍；ps2x_dx11_present_active() 时跳过该 VK 合成路径（PERF-DX11P 互斥）	unit_29:8055-8174
FINDING	空转功耗优化：无新帧时 PS2X_IDLE_POLL_MS（默认 4ms）节流事件轮询；默认 sleep 900µs 而非满速 yield 自旋（旧行为占满逻辑核心、与 EE 线程争 SMT 功耗），PS2X_IDLE_SPIN=1 恢复忙循环	unit_29:8210-8238
FINDING	每秒性能剖面：ee/gs/xfer/present ms、prims、pixels；prof3 分区域统计慢 Load/Store（spr/mir/kseg/io/gs/oth）、dispatch/ret/ckpt 计数、记账与 IOP 耗时（TSC 折 ms）；EE TSC 差值按窗口挂钟折算微秒	unit_29:8278-8323
FINDING	AN1 异常探针（PS2X_AN1=1）：23 类 FPU/VU 异常（NaN/Inf/denorm/expgap24/div0/sqrtneg/huge/rsqrt0/bad store）；PC+kind 聚合计数，首现样本上限 400；独立 watcher 线程 F9 重置/F10 导出、触发文件 an1_reset.txt/an1_dump.txt、20s 计数变化自动导出；退出前 join	unit_29:8673-8966
FINDING	FPU 探针 PS2X_FPU_PROBE=1：按返回地址聚合 div0/rsqrt0/sat 三类计数，5s 或退出时 top20 导出，符号经 dbghelp SymFromAddr 解析（模块路径 + 偏移）	unit_29:8525-8671
FINDING	写入监听 PS2X_WWATCH=addr:len：按 host 返回地址符号 + dispatch 历史 fn0/1/2 + 访客 sp/ra/pc/a0-a3 记录；PS2X_WWATCH_AFTER 按 VBL 门控、PS2X_WWATCH_SIZE4 仅 4 字节写、PS2X_WWATCH_MAX 1-200000（默认 400）；10s 汇总符号/PC 命中数	unit_29:9014-9176
FINDING	SPU2 音频：48kHz 立体声、块 256 帧、环形缓冲 4096 帧（85.3ms）、目标填充 2560 帧（53.3ms），启动前预填防初始欠载；混音线程 wallclock 模式按目标填充量生产，guest-clock 模式由 vblank 驱动（48000×1001/60000 帧/帧）；PS2X_SG2_LLE=0 关音频，PS2X_AUDIO_OUT=0 静音	unit_29:9180-9697
FINDING	音频诊断：RMS/peak dBFS、可听块（peak>64）占比、activeVoices、keyOns/s、produced/consumed/underruns；PS2X_AUDIO_WAV 落 WAV 上限 1GB、每 96000 帧回写头；SDL 音频回调与 raylib AudioStream 双后端	unit_29:9282-9516
FINDING	VFS：rom0 只读、不可创建/截断；宿主路径做 lexically_normal 并拒绝绝对路径与 ".." 穿越；文件描述符从 3 起；HostOpenFile 直连 FILE*，MemoryOpenFile 全量驻留 vector	unit_29:9710-9920
FINDING	VIF1 解释器（4504 行）：VW 探针 PS2X_VW=1 按指令类统计每帧耗时（unpack 32 类/direct/mscal/mpg/state/nop/mark/other），并拆分 ringfull 阻塞、drain 阻塞、outside、idle、proc；PS2X_VIF1_FAST=1 默认开：热点解码/解包微优化，探针关闭时跳过死存	unit_29:10029-10220
FINDING	解包记录环：Dz 环 256 条（cmd/vn/vl/usn/flg/cl/wl/num/dest/src/fast）；Eh 环 200 条额外存源向量、dest 首 qw、mask、row/col，并按 vn/vl/usn 三维统计 handled_false 与 fast 命中；EP 事件环 128×256	unit_29:10225-10504
FINDING	PERF-UV SIMD 解包：vifDecode<VL,VN,ZX> 模板按 32/16/8/4bit 与有符号/零扩展解码；内层循环用 dm/cv/pm 三掩码做 (dec&dm)|(cv&c)|(old&pm) 逐 lane 混合（解码/常量/保护旧值），cl≥wl 单 SIMD 循环；PERF-V1J 直接解码进 VpRec 槽位，跳过 s_vpScratch 中转	unit_29:10889-10999
FINDING	VIF0 解析：MPG 拷贝进 VU0 代码区并 markVU0CodeModified；解包按 cl/wl 计算源向量可用性与目的向量地址（VIF0 无双缓冲 TOPS）；越界目的跳过对应源向量	unit_29:10682-10887
FINDING	VIF1 两级流水线（parser ‖ VU1 执行）：VpEvent 环 65536、VpRec 环 262144（A/B 实测 16K/64K 环频繁填满、满环自旋成本更高）；VP_WRITES 合并 4096 上限；双执行线程 256 slot；事件/槽位 head/tail 64 字节对齐，生产者/消费者 CV 等待	unit_29:11308-11360
FINDING	VU1 推测执行：1024 项预测表存 16 字节 key、swapped/kickOnly 多数饱和计数器（≥60000 折半）；前一段未完成时按 kickOnly 预测先跑，预测失效则回滚 E 快照重跑；GIF 按 turn 原子计数轮流提交，提交前后 ps2_gs_async_batch(false/true) 保证跨线程顺序	unit_29:11422-11852
FINDING	管道等待 PS2X_VPIPE_SPIN：默认 4000 次 _mm_pause 自旋后才 yield/睡眠；VIFSTAT=1 每秒输出 fn/vu/unpack/direct 毫秒与调用/字节/次均耗时，并按 op/cl/wl/mask/mode/usn/flg 形状直方图 top8	unit_29:11159-11276
FINDING	解包开关：PS2X_UNPACK_FAST 默认开、PS2X_UNPACK_VERIFY 校验、PS2X_UNPACK_SIMD 默认开；PS2X_VU1_DUAL/PS2X_VU1_DUAL_VERIFY 开双执行器；VERIFY 模式对比 W/GIF/entryMem 差异并统计 hot qword top24	unit_29:11278-11398
FINDING	VIF1 解包路径选择：fast path 条件 cl≥wl、源向量全解码、vn≤3、vl≤2、mode 0、目的范围内；满足则 SIMD 直出 VpRec；否则走标量通用回退（含 V4-5 打包颜色解包、未识别格式原样 raw-copy）；vl3/vn≠3 或目的回绕记 syncUnpack 触发 vpDrain(4)	unit_29:13380-14047
FINDING	rd_bounce 光线烘焙：自建 BVH（AABB slab 相交 + Möller-Trumbore 三角形求交，64 项栈，closestHit/anyHit）；每探针 128 条黄金角球面射线，叶节点 ≤8 三角形，阴影 eps 0.1，太阳转向阈值 cos2°；烘焙线程优先级低于常规	unit_29:14611-15063
FINDING	增强烘焙缓存：128 位 FNV 风格 key 覆盖 stage/太阳方向颜色/各片位置/索引/UV/贴图/克隆位姿；缓存头 magic 'BNC1' v2，存 origin/cell/nx/ny/nz 与探针浮点，payload 哈希二次校验；文件 cache/enh/bounce_<lo><hi>.bin；PS2X_ENH_CACHE=0 关闭	unit_29:15074-15246
FINDING	Vita 移植：newlib malloc/new 竞技场 96MB、sceLibcHeapSize 8MB；raylib debugNet 传输整体重定向到 TTY（debugNetInit/Finish/UDPSend/UDPPrintf/Printf）	unit_29:14540-14608
FINDING	缺失函数策略 MissingFunctionPolicy：BreakOnce（MSVC __debugbreak）、Stop（ps2xLevelHoldShutdown + requestStop）；首报时 dump a0/s0/record/vtable 各 4 字与 codeRegion 判定、dispatch history	unit_29:2474-2647
FINDING	sceSifGetSreg stub 必须读 SREG 镜像块 ae3SregMirrorAddr()：Asia 为 0x718FC0；旧硬编码 US 地址 0x0076A6C0 在 Asia 上读到垃圾	unit_29:2101-2123
ROW	095	zhz3项目完整技术档案.md	665625	yes	第25段：ps2xRuntime 多模块源码——主循环调度与内存/VIF1/SPU2 子系统、VFS 与 VIF1 解释器（含双执行线程流水线、SIMD 解包、推测执行）、rd_bounce BVH 光线烘焙与缓存、Vita 适配；覆盖大量环境变量开关、线程模型与性能剖面探针。
SUMMARY	unit_29	665625/665625	1	15265/15265

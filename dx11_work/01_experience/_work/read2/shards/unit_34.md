START	unit_34	2026-12-20 18:39:50
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	226242-230277	ok	SDL3+Vulkan 平台后端源码：窗口/事件/手柄/音频/交换链/DX11 present 旁路/FSR2/ImGui/失败告警，4029 行
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/platform/ps2_sdl_platform.cpp	226242-230275	SDL3+Vulkan 平台层：创建窗口与 Vulkan 设备/交换链，轮询事件与手柄，把 GS 帧经 DX11 present 或 Vulkan blit 上屏，含 FSR2/ImGui/自由相机/画笔调试入口
FINDING	PS2X_DX11_SKIP_VK=1（须同时 PS2X_DX11=1、PS2X_GS_DX11=1）跳过 Vulkan/lavapipe 初始化，SDL 窗口/音频/手柄/事件循环仍启动；DX11 present 失败时直接丢帧而不触碰空 VkDevice	ps2_sdl_platform.cpp 档案行 226541-226559、228048-228059
FINDING	DX11 present 旁路：ps2x_dx11_present_active/rgba/last_rect/last_error/shutdown（ps2_dx11_present.cpp）；cpuFrame 是 D3D11 路径权威帧缓存；DX11 活动时跳过第二次全帧 staging 拷贝，PS2X_SDL_STAGING_COPY=1 恢复旧行为	ps2_sdl_platform.cpp 档案行 226296-226301、228676-228729、228847-228878
FINDING	DX11 失败回退：vkSkipped 时丢帧；否则落入 Vulkan 回退路径，并在回退点把 cpuFrame 拷进 staging buffer	ps2_sdl_platform.cpp 档案行 228879-228931
FINDING	设备丢失锁存：fence/acquire/present 处 VK_ERROR_DEVICE_LOST 或 OUT_OF_DEVICE_MEMORY 调 ps2x_vk_report_device_lost；VK_ERROR_SURFACE_LOST_KHR 只重建交换链，不永久锁存为设备丢失	ps2_sdl_platform.cpp 档案行 226366-226372、228952-228992
FINDING	Vulkan 选卡要求 1.3、图形+present+swapchain；独显评分 100、集显 10；FSR2 额外队列要求 timelineSemaphore、descriptorBindingPartiallyBound、VK_KHR_GET_MEMORY_REQUIREMENTS_2	ps2_sdl_platform.cpp 档案行 227397-227470、227677-227733
FINDING	渲染失败通知分级：dx11-gs/dx11-present/gs-backend 优先级 3、gs-display 2、no-present-frame 1；PS2X_RENDERER_FAIL_MSGBOX=1 弹窗；写 renderer_failure.txt 并记录 PS2X_DX11/PS2X_GS_DX11/PS2X_NOFRAME_MAGENTA 环境	ps2_sdl_platform.cpp 档案行 229245-229356、229392-229399
FINDING	PS2X_VK_PRESENT 选择 present 模式：默认 FIFO，可选 mailbox / immediate(off) / fifo_relaxed(relaxed)，不支持则回落 FIFO	ps2_sdl_platform.cpp 档案行 226845-226858
FINDING	音频 48kHz S16 立体声；SDL 事件轮询节流 PS2X_SDL_POLL_MS 默认 4ms；无帧品红诊断 PS2X_NOFRAME_MAGENTA=1，前 3 帧及每 300 帧扫描均匀帧	ps2_sdl_platform.cpp 档案行 228643-228647、228763-228808、229755-229757
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	230278-230948	ok	Discord Rich Presence Windows 命名管道 IPC 源码，664 行；非 Windows 为空桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/platform/ps2x_discord.cpp	230281-230945	Windows 上经 discord-ipc 命名管道做 Discord RPC：读 discord.ini 配置，后台线程握手并推送 SET_ACTIVITY 状态/阶段名，含心跳 ping/pong 与 15s 限速
FINDING	Discord RPC 仅 Windows 实现：_WIN32 外 Start/Stop/SetStage 为空桩；管道遍历 discord-ipc-0 到 9，握手帧带 v=1 与 client_id，帧头为 opcode 加长度，单帧上限 64KB	ps2x_discord.cpp 档案行 230284-230288、230316-230324、230612-230638
FINDING	discord.ini 配置：enabled/client_id/large_image/large_text/details/state 与 [names] 阶段名映射；限速与重连间隔均 15 秒；空阶段名显示 In menus；SET_ACTIVITY 带 pid、timestamps.start、assets 与 nonce ps2x-序号	ps2x_discord.cpp 档案行 230446-230519、230322-230323、230669-230734、230917-230943
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	230949-230963	ok	Discord RPC 头文件：三个函数声明，8 行
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/platform/ps2x_discord.h	230952-230960	声明 ps2xDiscordStart/Stop/SetStage 三个 Discord RPC 接口，非 Windows 为空操作
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	230964-238882	ok	AE3 专用探针/诊断/HLE 源码，7912 行 363790 字节，含多条按任务编号的探针子系统
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/probe_ae.cpp	230967-238880	AE3 专用运行期探针：钩入 EE 函数/VIF1/GIF/VU1/INTC/信号量/调度器，统计 RDRAM 关键地址状态、视频流解包与 GIF 批处理，含原生 YCbCr 转 RGB 的电影 HLE、VBLANK 合并节流与每秒遥测转储
FINDING	探针总开关：PS2X_PROBE_AE（1/t/y）、PS2X_PROBE_BH 控制 AE/BH 子系统；DC 类探针由 PS2X_PROBE_DC 或 PS2X_PROBE_AE=1 启用；未启用时各 hook 首行即 return，记录均走 bhLog 与 ps2xSafeLog 双通道	probe_ae.cpp 档案行 231013-231025、232687-232701、238208-238218
FINDING	电影 HLE 原生解码：PS2X_MOVIE_HLE 默认开，PS2X_MOVIE_HLE_VERIFY/STRICT/MODE/BATCH/848_SHIFT 可调；CPU 内做 YCbCr 到 RGB（系数 1.402/0.344136/0.714136/1.772），GIF 走 Path1 BLIT 写帧缓冲，按 192 像素行分片，结束后从 GSDebugSnapshot 恢复 bitbltbuf/trxpos/trxreg/trxdir	probe_ae.cpp 档案行 233522-233541、233671-233783、233835-233904
FINDING	MSCAL 签名 FNV-1a 哈希 0xF72A6639E95D7AC8，区分 PC 0x048 与 0x848；每 MB 一批 GIF 块（96 字节头 + 1024 像素），刷批上限 1024 块/16MB；帧哈希 FNV-1a 对 VRAM 512x384 逐字节	probe_ae.cpp 档案行 234117-234155、234196-234221、234335-234360
FINDING	VBLANK 节流（PS2X_VTIME 默认开）：cause 3/2 用 pending 标志合并，handler 重复投递被丢弃，避免音频时钟被双计；produced/delivered/dropped 与累计 vblank 数每秒上报	probe_ae.cpp 档案行 238122-238185
FINDING	关键 RDRAM 锚点：f_state 0x772188、ctx 0x772180、设备槽 0x771B88、场景 vtable 0x006adfa8、环形缓冲头/尾 0x696E88/0x696E8C、guest tick 0x696FD0、等待条件 0x649DE0；场景路径串 0x772210 含 advertise 才激活 CB 探针	probe_ae.cpp 档案行 235550-235560、237842-237857、235938-235950
FINDING	卡死诊断：EE 空闲 ee_ms<=0.05 连续 3 秒转储线程状态；F 调用在启动后连续 3 秒为 0 判定停滞，转储 32 槽事件环与调度器/CID1 状态；idle 转储带线程状态与等待原因字符串	probe_ae.cpp 档案行 235654-235700、238460-238487
FINDING	转储产物：logs/vu1dump 下 vu1code.bin、brightN.bin/.txt、i848_序号_top*.bin、frame0_ycc.bin；logs/probe_bh_sink.txt；frames/bw_序号.png（每 3 秒最多 30 张）、frames/bx_序号.png（每 2 秒最多 40 张）；probe_ae_shutdown 回收采样线程并把 RDRAM/调度器指针置空	probe_ae.cpp 档案行 232930-232935、237430-237498、236993-237010
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	238883-239971	ok	Windows 栈采样 profiler 与调度器/节流调优源码，1082 行 50632 字节
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/probe_prof.cpp	238887-239968	双套 Windows 采样剖析器：全进程栈走查 prof2 与仅 EE 主线程 eeprof，按叶子/归属行/调用链/10 个命名桶统计；另提供进程/线程优先级与 EcoQoS 节流退出接口
FINDING	两套采样器均仅 _WIN32，非 Windows 为空桩；cgStartSamplerIfEnabled 由 PS2X_PROF_SAMPLE=1 起全进程采样器、PS2X_PROF_EE=1 起 EE 专用采样器，两者同设时 EE 优先；ps2_probe_prof_shutdown 置 stop 标志并 join，幂等	probe_prof.cpp 档案行 239874-239899、239900
FINDING	全进程采样器：TH32 快照枚举线程，挂起取 CONTEXT 后 StackWalk64 走 28 帧，1ms 高分辨率等待定时器，TIME_CRITICAL 线程并退出进程电源节流；符号/行号缓存各 16384 项；每 5 秒转储，线程占比 >1% 列前 30（余下列第二行），主线程另出归属行/包含计数	probe_prof.cpp 档案行 239066-239157、239206-239235、239392-239536
FINDING	10 个命名桶按帧符号命中归类：guest_fn(sub_/ps2_func_)、vif1(processVIF1Data)、gif(submitGifPacket/GifArbiter)、gs_draw(DrawPrimitive)、gs_xfer(UploadImage/PerformLocalToLocalTransfer)、mpeg(Mpeg/avcodec/ff_)、sched_wait(EeScheduler::run 且叶子处于等待)、native_mscal(handleMovieHleMscal)、present、sif_rpc(SIF/RPC/CID1/Sg2)	probe_prof.cpp 档案行 239188-239197、239329-239386、239513-239515
FINDING	EE 专用采样器：只挂起主线程，RtlLookupFunctionEntry + RtlVirtualUnwind 最多 20 帧，0.5ms 节拍；识别等待类叶子（Wait/Sleep/SwitchToThread/condition_variable 等）并拼最长 4 帧去系统模块的等待链；PS2X_PROF_EE_CHAIN 逗号分隔叶子子串额外命中最长 6 帧链；系统模块 ntdll/kernelbase/kernel32/msvcp140/ucrtbase/vcruntime 不计入链	probe_prof.cpp 档案行 239551-239601、239708-239726、239728-239737、239790-239856
FINDING	调度与节流：ps2x_sched_apply flags 位 1 设进程 ABOVE_NORMAL 优先级并退出进程节流，位 2 设当前线程 ABOVE_NORMAL 并退出线程节流（不改亲和性、不用 REALTIME/HIGHEST）；ps2xPerfPtOptOut 由 PS2X_NO_THROTTLE=1 触发，退出进程执行节流与定时器合并，结果记 [throttle] opt-out	probe_prof.cpp 档案行 239902-239929、239931-239968
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	239972-239981	ok	Android 触屏覆盖层占位空桩，3 行 102 字节
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_android_runtime.cpp	239976-239978	Android 触屏摇杆/按钮覆盖层 TODO 占位：__ANDROID__ 宏内为空实现
FINDING	文件仅有一行 TODO 注释与空的 __ANDROID__ 条件块，当前无任何触屏摇杆或按钮覆盖层代码	ps2_android_runtime.cpp 档案行 239976-239978
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	239982-240316	ok	音频后端源码（Raylib 声音），328 行 9531 字节
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_audio.cpp	239986-240313	VAG PCM 样本银行与 Raylib 播放后端：接收 VAG 传输解码后按物理地址缓存，解析 LIBSD 命令选声号/样本地址/音高，BGM 抢占、并发上限 4，PLATOFRM_VITA 下为空桩
FINDING	样本银行：onVagTransfer 从 RDRAM 解码 ps2_vag::decode 入 m_sampleBank[physAddr]；onVagTransferFromBuffer 另维护最多 32 条加载顺序环 m_loadOrderSamples/Keys；默认采样率 44100	ps2_audio.cpp 档案行 239977-239997、239999-240124
FINDING	命令解析：仅处理 sid 0x80000701；LIBSD_CMD_SET_VOICE 0x8010 或 rpcNum & 0xFF00==0x8100；声号从 sendBuf 偏移 4/8/12/16 取 <24 的值；样本地址从偏移 12..24 取 >=0x1000 且落在 RDRAM 范围；音高取偏移 8 的 uint16，pitch=4096/半音高；缺地址回落 m_mostRecentSampleKey	ps2_audio.cpp 档案行 240128-240178
FINDING	播放策略：样本先查样本银行，再按声号查加载顺序环，最后回落最近样本；BGM 判定 pcm 长度 > sampleRate*5；BGM 播放前停掉所有在播声音；同一样本键已在播则去重；并发上限 4，超出从前队头停止卸载；WAV 头由 buildWavFromPcm 内联拼装（16bit 单声道）	ps2_audio.cpp 档案行 239994-240048、240180-240212、240252-240291
FINDING	PLATFORM_VITA 编译期空桩：pruneFinishedSounds/playDecodedSample/stopAll 直接返回；stop(voiceId) 本体为空操作；析构走 stopAll 清理活动声音	ps2_audio.cpp 档案行 240214-240234、240239-240246、240295-240313
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	240317-240437	ok	VAG 音频解码源码，114 行 4177 字节
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_audio_vag.cpp	240321-240434	PS2 VAG 自适应差分解码：校验 VAGp 头，按 16 字节块解 28 个 4bit 样本，用 5 种合成滤波器系数与两级历史样本还原 16bit PCM
FINDING	头解析：magic 0x56414770（VAGp，大端），同时兼容小端翻转；dataSize @0x0C，sampleRate @0x10，采样率为 0 时回落 44100；长度 <48 拒绝解码	ps2_audio_vag.cpp 档案行 240346-240376
FINDING	解码：每 16 字节块 28 个样本，块首低 4 位 shift（>12 钳到 9）、高 3 位 filter（>4 钳到 0）；4bit 符号扩展后按 12-shift 移位；5 种滤波器系数（0 无滤波；1 60/64；2 115/-52；3 98/-55；4 122/-60），历史 s1/s2 递推，输出 clamp16	ps2_audio_vag.cpp 档案行 240337-240341、240384-240429
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	240438-240573	ok	PS2_DCALL 分发辅助与慢模式配置源码，129 行 3983 字节
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_dcall.cpp	240442-240570	PS2_DCALL 离线辅助：函数表链式分发循环、周期记账冲刷与函数回放(Replay)跳过/阻断检查；静态断言分发周期与 EE 调度器一致
FINDING	慢模式 g_ps2DcallSlowMode 判定：PS2X_DCALL=0、g_profCounts、PS2X_DISPATCH_PROBES 存在、PS2X_PROBE_VU3D=1、PS2X_ACCT_BATCH=0、PS2X_DISPATCH_LEAN=0、PS2X_FNREPLAY 存在，任一成立即进入慢模式	static_assert 要求 kPs2DcallDispatchCycles 等于 EeScheduler::kGuestDispatchCycles	ps2_dcall.cpp 档案行 240450-240493
FINDING	链式分发：把函数表基址/尾址/槽位数/表指针提升到局部变量；逐槽校验对齐与范围，槽内 fn 空指针或链长 >1000 即中断；每步累加 kPs2DcallDispatchCycles 到 g_acctPending，达 256 周期冲刷进调度器 accountCycles；回放激活时记账被跳过，并在阻断/到达停止 PC/trySkip 命中时提前返回	ps2_dcall.cpp 档案行 240495-240569
SUMMARY	unit_34	9	613380	613380	0	C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work\read2\shards\unit_34.md

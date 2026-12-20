START	unit_37	2026-12-20
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	263330-267840	ok	VIF1/VIF0 解释器完整源码：命令解析、UNPACK 解码、双线程 VU1 流水线与断言/验证探针
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp	263330-267840	PS2Memory::processVIF0Data/processVIF1Data：解析 VIF DMA 命令（NOP/STCYCL/OFFSET/BASE/ITOP/STMOD/STMASK/STROW/STCOL/MPG/MSCAL/MSCALF/MSCNT/FLUSH/DIRECT/UNPACK），维护 VIF 寄存器与 TOP/ITOP/TOPS/DBF 双缓冲，UNPACK 解码写入 VU1 数据区，DIRECT 提交 GIF Path2；内置 VU1 解析器||执行器两阶段流水线（VpEvent 环 65536、VpRec 环 262144、VP_WRITES 合并上限 4096）、双执行线程（Vu1Exec/Vu1Exec2）、投机预测表与 VERIFY 比对模式
FINDING	VIF1 流水线开关 PS2X_VIF1_PIPE 默认 ON（A/B mg5 实测 fps 39.3→43.0），=0 关闭；仅在 worker 线程、无 ae/vu3d/dc 探针、非电影、未开 UNPACK_VERIFY 时启用	zhz3项目完整技术档案.md 266142-266152
FINDING	VU1 执行环容量选择依据：16K/64K 小环被持续打满，全环自旋成本高于收益（A/B mh3），故 VpRec 环定为 262144 条；VpEvent 环上限 65536	zhz3项目完整技术档案.md 264643-264655
FINDING	流水线等待自旋上限 PS2X_VPIPE_SPIN 默认 4000 次 _mm_pause，之后才 yield/条件变量睡眠；可由环境变量覆盖	zhz3项目完整技术档案.md 264907-264911
FINDING	UNPACK 热点格式有 SIMD 批量路径：V2-16 每 16 字节加载解 4 向量，V2-32 每 16 字节加载解 2 向量；模板按 VL/VN/ZX/ALL_DECODED/WL1 展开，解码直接进 VpRec 槽位无 scratch 往返	zhz3项目完整技术档案.md 264307-264358
FINDING	FLUSHE/FLUSH/FLUSHA 都调用 ps2_gs_async_fence 排空待发 GIF 包保序，FLUSHA 额外再 fence 一次等待所有在途异步 GS 路径	zhz3项目完整技术档案.md 266407-266416
FINDING	UNPACK 语义：NUM==0 表示 256 向量；cl/wl 写周期决定源向量计数；imm 0x4000 零扩展、0x8000 相对 tops；掩码 spec 0=解码/1=row/2=col/3=写保护；mode 1 加 row、mode 2 加回写 row	zhz3项目完整技术档案.md 266710-266753
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	267841-267911	ok	Vita 平台适配层：堆大小常量与 debugnet→TTY 输出重定向
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/ps2_vita_runtime.cpp	267841-267911	仅在 PLATFORM_VITA 编译：声明 newlib 堆 96MB、sceLibcHeapSize 8MB；覆盖 raylib debugnet 的 init/finish/UDPSend/UDPPrintf/Printf，全部改为写 stdout 的 Vita TTY 日志
FINDING	Vita 运行时堆分配：_newlib_heap_size_user=96MiB（容纳 PS2 客人 32MB RAM+GS+缓冲），sceLibcHeapSize=8MiB；堆大小需放 native 对象以绕过 LTO	zhz3项目完整技术档案.md 267850-267853
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	267912-269099	ok	离线反弹光照探针网格烘焙器：BVH 求交、128 射线/探针、6 轴辐照度、磁盘缓存与后台线程
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_bounce.cpp	267912-269099	构建场景三角 BVH（含克隆体变换），每个探针沿黄金角球面 128 条射线求最近命中，按漫反射反照率×(ndotl×可见度+天空项)累加到 6 个轴向辐照度/天空项；命中后向太阳做 anyHit 阴影判定；结果存 RdBounceGrid 供渲染读取，支持磁盘缓存与后台 worker 线程更新/关停
FINDING	反弹探针预算：kMaxProbes=65536、kBaseCell=40.0、kRaysPerProbe=128、kLeafMaxTris=8、kShadowEps=0.1；网格超出预算时 cell 按 ×1.05 放大直到网格数落进预算；太阳方向变化阈值 cos(2°)=0.999390827	zhz3项目完整技术档案.md 267955-267960, 268744-268750
FINDING	反弹缓存开关 PS2X_ENH_CACHE 默认开（=0 关闭）；缓存文件 cache/enh/bounce_<128位hash>.bin，头 magic 'BNC1'(0x31434E42)、version 2，含 origin/cell/nx/ny/nz/probeFloats/payloadHash；先写 .tmp 再 rename，载荷哈希校验通过才采用	zhz3项目完整技术档案.md 268365-268372, 268423-268437, 268900-268949
FINDING	烘焙线程规模：hardware_concurrency-2 后钳制 1..8，helper 线程设 THREAD_PRIORITY_BELOW_NORMAL；探针按 64 一批原子领取；任务取消靠 activeJobId 代际号+stop 标志，中途退出丢弃结果	zhz3项目完整技术档案.md 268770-268795
FINDING	辐照度编码为 6 轴（±x/±y/±z）各存 rgb 加权和与天空加权和，天空底色 skyTerm={0.15,0.20,0.28}；双面几何取朝入射射线一侧的法线	zhz3项目完整技术档案.md 268764-268768, 268834-268845
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	269100-269136	ok	反弹网格数据结构与三句公共 API 声明头
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_bounce.h	269100-269136	定义 RdBounceGrid（origin/cell/nx/ny/nz/generation + probes 浮点向量，每探针 6 个 vec4：rgb=反弹辐射度、a=天空占比）；声明 ps2xBounceUpdate / ps2xBounceCurrent / ps2xBounceShutdown 三个公共函数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	269137-269736	ok	Vulkan 镜头虚化 DOF 后处理：焦点追踪、半分辨率 CoC/采集/平滑、全分辨率合成
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_dof_vk.inc	269137-269736	dofDraw 编排 5 段管线：1x1 焦点 ping-pong（R32 浮点）→ 半分辨率 CoC+颜色（RGBA16F）→ 黄金角圆盘 gather → 平滑 → 全分辨率合成回 colorImage（MSAA 时平均 resolve 到 resolveView）；内含资源创建/销毁、描述符布局/池、全屏三角形渲染封装 dofRenderQuad；DofUniforms 传 strength/focus/range/blur/highlights 与焦点模式、dt、reset 标志
FINDING	DOF 焦点模式 effMode 0..2：模式 0 取玩家草丛 pusher（RdGrassPusher[64]，ps2xSceneryGrassPushers）到相机距离（camRowW 点积，阈值 <50000）作为对焦目标，找不到玩家退回模式 1；模式由 settings.dof.mode 钳制	zhz3项目完整技术档案.md 269562-269585
FINDING	DOF 着色器位于 exeDir/shaders：fx_full.vert.spv，片段 dof_focus(/_ms)、dof_coc(/_ms)、dof_gather、dof_smooth、dof_comp(/_ms) .frag.spv；MSAA 变体只用于 comp 管线（samples=s_vk.msaaSamples），其余 passes 均 1x 采样	zhz3项目完整技术档案.md 269353-269370
FINDING	焦点时间积分：dt 钳制 0..0.25s、默认 0.016；场景 stage 切换时 resetFocus=1 重置焦点；焦点缓冲双缓冲 ping-pong（focusWriteIdx 交替）	zhz3项目完整技术档案.md 269517-269529, 269623-269624, 269727
FINDING	描述符池按帧数分配：UBO 5×framesInFlight、组合采样器 11×framesInFlight、maxSets=5×framesInFlight；颜色/深度/焦点用 Nearest 采样器，半分辨率 CoC/gather/smooth 用 Linear，全部 Clamp 包裹	zhz3项目完整技术档案.md 269343-269345, 269634-269645
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	269737-269796	ok	发光发射器配置表数据结构与持久化/记忆 API 声明头
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_emitters.h	269737-269796	定义 RdEmitterEntry（纹理内容 hash、颜色、intensity 1.5、radius 250、glow、enabled、isStatic、mergeDist 40、tmpl "steady"）、RdRememberedEmitter（静态发射器按区域记忆）、RdEmitClickInfo（点击拾取：texHash/texW/texH/isAdditive/depthWrite）；声明增删改查、保存/未保存、点击拾取、统计与记忆/遗忘/关停 API
FINDING	发射器默认参数：颜色 {1.0,0.75,0.45}、intensity 1.5、radius 250、glow 1.0、mergeDist 40、模板 "steady"；静态发射器（isStatic）会按区域记住位置（FEAT-T115b）	zhz3项目完整技术档案.md 269751-269758
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	269797-270348	ok	画质增强总头：巨型设置结构体（调色/泛光/雾/AO/DOF/草/风/体积雾/水面/云/昼夜/天气/反射等）与各子系统 API 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_enhance.h	269797-270348	定义 RdEnhanceFrame（相机矩阵/gsToClip/newComposition）与 RdEnhanceSettings 嵌套配置：grade/bloom/fog/ao/dof/shafts/rays/shadows/light/world/dark/mist/form/grass/wind/skySun/fogv/beams/bounce/relief/water/foam/glow/rim/clouds/tod/weather/ground/ref 及 sunDir/sunColor/ambient；声明增强开关/调试视图/应用、设置读写、TOD 昼夜循环、天气、光泽笔刷、帧生成 FSR 队列/世界帧、PerfHud 数据、水面障碍物多边形与调试掩码等 API
FINDING	DOF 设置默认值：strength 0.7、focus 100、range 150、blur 1.2、mode 0=角色/1=注视/2=固定、highlights 0.3；相机默认 near 10、far 100000、fovY 0.9	zhz3项目完整技术档案.md 269857-269863, 270270
FINDING	体积雾 fogv 预设：0 Clear beach、1 Bay mist、2 Halloween、3 Mountain cloud sea；分辨率 res 0=半/1=三分之一/2=四分之一/3=全分辨率；steps 8..64（默认 64）；含分层层参数 top/soft/density/billow/size/speed	zhz3项目完整技术档案.md 269985-269996
FINDING	水面 water 配置含质量档 quality 0=低/1=中/2=高、模式 mode 0=有浪海面/1=静水；大量波纹/泡沫/反射/折射参数（波浪、泡沫寿命、焦散、远距离 FFT 海浪、礁石阻挡、岸线弯曲等），另有独立 foam 结构细调沙/岩/海泡沫	zhz3项目完整技术档案.md 270070-270105
FINDING	帧生成：环境 PS2X_FRAMEGEN=off|fsr 选择，PS2X_FG_INPUTS=1 开启帧生成输入；运动矢量 R16G16_SFLOAT（前减后、像素坐标、y 向下），深度 R32_SFLOAT（0 近..1 清屏）；FSR 队列顺序 game/async compute/present/image acquire	zhz3项目完整技术档案.md 270233-270263
FINDING	PerfHud 记录 fps/avgMs/worstMs/low1Fps/gameFps、GPU frame/fx/bloom/shadow/dof/water/fog 分段 ms、frameTimes[200]、lamp/beam/puff 计数与 grassBladesDrawn	zhz3项目完整技术档案.md 270288-270312
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	270349-271264	ok	画质增强配置档案：字段反射表、INI 三层叠加解析/热重载、保存与 OurSun 开关
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_enhance_profile.cpp	270349-271264	用 offsetof 字段表 kFields（Bool/Int/Float/Float3/Str）把设置键映射到 RdEnhanceSettings；解析 default.ini→<level>.ini→<stage>.ini 三层叠加并按 mtime 热重载；从客人 RDRAM 0x649448 读 /stage/<name>；ps2xEnhanceProfileTick 按阶段切换/1 秒轮询触发重载与 ps2xLampsTick；ps2xEnhanceSave 写 .tmp 再 rename（失败回退 copy_file 覆盖）后重载；mutex 保护全局设置与未保存标志；另含 OurSun 显隐开关
FINDING	INI 目录由环境变量 PS2X_ENH_DIR 覆盖，默认 enhanced/levels；层级为 default.ini 基础层 → 阶段名最后一个 '_' 前的 level.ini → 完整 stage.ini，后者覆盖前者	zhz3项目完整技术档案.md 270886-270892, 270898-270916
FINDING	配置文件容错：任一文件解析失败则整份丢弃（不部分应用）；同阶段热重载遇到坏文件保留上一份好值；阶段切换时跳过坏文件、不带旧阶段值；BOM(EF BB BF) 首行剥离，# 为注释	zhz3项目完整技术档案.md 270936-270985, 270778-270784
FINDING	阶段名取自客人 RDRAM 0x649448（"/stage/<name>"，最长 63 字符），剥离 7 字符前缀后校验长度 1..31、字符限 a-z/0-9/_；非合法字符则 currentStage 为空	zhz3项目完整技术档案.md 271019-271061
FINDING	热重载时机：阶段切换立即重载并调 ps2xLampsTick；否则距上次检查 ≥1000ms 时比对三文件的存在性与 mtime，任一变化才 reloadProfiles(false)；保存后 g_unsaved 清 false 并立即重载使磁盘值与内存一致	zhz3项目完整技术档案.md 271063-271127, 271232-271236
END	unit_37	8/8

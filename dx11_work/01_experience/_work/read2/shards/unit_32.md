START	unit_32	2026-12-20 18:37:36
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	193423-197417	ok	EE 调度器 EeScheduler.cpp 全文：线程/信号量/事件标志/闹钟/中断/VSync 等待与事件循环、诊断探针
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/EeScheduler.cpp	193423-197417	EE 内核调度器：就绪队列优先级调度、信号量/事件标志/闹钟/IRQ 处理器注册与派发、VBlank 节拍与 present latch 异步工作线程、诊断快照与卡死 dump
FINDING	VBlank 周期 16667us、持续 1400us（NTSC 约 22/262.5 行），alarm tick 64us；PS2X_CKPT_BATCH 默认 1024 cycles 批量记账 EE 定时器/IOP/时间片	zhz3项目完整技术档案.md:193663-193666,194306-194310
FINDING	PS2X_PRESENT_ASYNC 默认开启（需 PS2X_GS_ASYNC=1），PresentLatchWorker 独立线程做 GPU fence 等待+反交错，重复 latch 合并为一次（dirty 标记）	zhz3项目完整技术档案.md:196236-196302
FINDING	PS2X_VBLANK_LATCH 三模式：0=关、1=常开、2=接管启动时跳过；classic 强制后 latch 粘性开启	zhz3项目完整技术档案.md:196364-196397
FINDING	EE 定时器 IRQ cause 9-12，VBlank Start 派 cause 2、VBlank End 派 cause 3；IRQ 处理器按 order 排序执行，未匹配 handler 仅计数不锁存重放	zhz3项目完整技术档案.md:195372-195541,196032-196038
FINDING	手柄注入：PS2X_INJECT_PAD 格式 btn:startMs:durMs（START/CROSS/CIRCLE/TRIANGLE/SQUARE 掩码）；PS2X_AUTO_PAD 自动轮询按键；PS2X_LEGACY_PAD=1 才走旧版按键覆盖	zhz3项目完整技术档案.md:196498-196585
FINDING	调试探针开关：PS2X_EX=1 测异常代价/栈深（RtlCaptureStackBackTrace 62 帧）；PS2X_SEMALOG 信号量限流日志（>200/秒汇总）；PS2X_SCHED_TRACE 调度跟踪；PS2X_AW2_PROBE/AW3 线程束探针	zhz3项目完整技术档案.md:193500-193504,193527-193531,193819-193828
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	197418-198081	ok	Audio.cpp 音频 stub：sceSdRemote 命令分发+大量合成器 TODO 占位
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp	197418-198081	处理 sceSdRemote 语音/块传输命令（0x80D0/0x80E0/0x80F0/0x8100），双核心传输状态；其余 sceSSyn/sceSynthesizer MIDI 合成函数均为 TODO_NAMED 占位
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	198082-198189	ok	Audio.h 音频 stub 函数声明头文件
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Audio.h	198082-198189	声明 resetAudioStubState 与全部 sceSd/sceSSyn/sceSynthesizer stub 原型（namespace ps2_stubs）
FINDING	音频 stub 仅双 core（kLibSdCoreCount=2），块传输位置掩码 0x00FFFFFF，状态查询偏移每次 +1024 字节（kAudioTransferUnit），循环 bank 标志置于状态字 bit24；DMA 模式 voice 传输返回字节数，PIO(0x08) 返回 0	zhz3项目完整技术档案.md:197435-197484,197533-197606
FINDING	绝大多数 sceSSyn_*/sceSynthesizer* MIDI 合成、LFO、包络、SPR DMA 接口在本构建中均为 TODO_NAMED 空实现，仅返回默认值	zhz3项目完整技术档案.md:197634-198077
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	198190-199193	ok	CD.cpp 光盘读取/流式播放 stub：IsoDisc/散文件两路、STMBLK 流式缓冲与 MPEG 通知
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp	198190-199193	光盘与流式播放：sceCdRead/SearchFile 从 IsoDisc 或散文件读 2048B 扇区；sceCdSt* 维护环形缓冲按 VSync 节拍生产/消费扇区，向 MPEG 回调数据/EOF/开始通知；含 CID1 RPC 阻塞与磁盘类型判断
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199194-199288	ok	CD.h 光盘 stub 声明与 CdDebugSnapshot 结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/CD.h	199194-199288	定义 CdDebugFileEntry/CdDebugSnapshot 调试快照结构并声明全部 sceCd* stub 原型与 g_hasReadInto120000 等原子标志
FINDING	CD 流节奏按 NTSC 59.94Hz（60000/1001 场/秒）折算扇区；转速码：2=X1(675 扇/秒)、3=X2(1350)、11=1.6x(1080)、4/0/1/20=X4(2700)；默认缓冲 64 扇区/4 bank/16 扇区每 bank	zhz3项目完整技术档案.md:198259-198303,198264-198277
FINDING	磁盘类型：ISO 镜像 >800MB 返回 0x14(SCECdPS2DVD)，否则 0x12；扇区定位 LSN 与 BCD 时间互转偏移 +150（75 扇/秒）；sceCdReadClock 用本地时间填 BCD	zhz3项目完整技术档案.md:198552-198563,198605-198650,198705-198722
FINDING	PS2X_RPC_BLOCK=1 时 CD RPC 调用在 CID1 驱动忙至指定 VBlank 前挂起为 External 等待（token 0x52504342），唤醒后记录阻塞毫秒数；STMBLK 读不到扇区时 waitVSync 挂起，续体回调里继续消费环形缓冲	zhz3项目完整技术档案.md:198210-198248,198958-199049
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199289-199325	ok	Common.h 公共聚合头文件
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Common.h	199289-199325	stubs 公共头：聚合 ps2_stubs/ps2_log/ps2_runtime/macros/syscalls/Unimplemented/host backend/Helpers/Support 及标准库头
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199326-199491	ok	Compatibility.cpp newlib 可重入内存/printf 兼容 stub
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Compatibility.cpp	199326-199491	封装 guest 堆：calloc/free/realloc/memalign/malloc_r 转 runtime guest 堆；ret0/ret1/reta0 直接返回并回 PC；mbtowc_r 字节直通；printf_r 格式化后限流写运行时日志
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199492-199519	ok	Compatibility.h 兼容 stub 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Compatibility.h	199492-199519	声明 calloc_r/ret0/ret1/reta0/free_r/realloc_r/memalign_r/malloc_r/printf_r 等兼容原型
FINDING	guest 堆由 runtime 统一管理：newlib 的 malloc_extend_top/trim_r/__malloc_lock/__malloc_unlock 在本构建为空实现或返回 0；printf_r 渲染上限 2048 字符，日志条数限流 kMaxPrintfLogs	zhz3项目完整技术档案.md:199394-199417,199449-199487
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199520-199576	ok	Deci2.cpp 调试协议 stub，全部 TODO
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Deci2.cpp	199520-199576	sceDeci2Open/Close/Poll/ExLock/ExUnLock/ExSend/ExRecv/ReqSend 等调试串口协议接口均为 TODO_NAMED 空实现
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199577-199599	ok	Deci2.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Deci2.h	199577-199599	声明 9 个 sceDeci2* 调试协议 stub 原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199600-199842	ok	DMA.cpp DMA 环境/send/sync stub 与寄存器镜像
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/DMA.cpp	199600-199842	维护 SceDmaEnv(0x14B) 镜像与 DMA 控制器 IO 寄存器（CTRL/PCR/SQWC/RBSR/RBOR/STADR）；Send/SendI/SendM/SendN 走 submitDmaSend，Sync 走 submitDmaSync；Reset 清寄存器后重新置位 DMAE(CTRL=1)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199843-199877	ok	DMA.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/DMA.h	199843-199877	声明 DmaAddr 与全部 sceDma* stub 原型
FINDING	DMA 寄存器镜像：CTRL 0x1000E000、PCR 0x1000E020、SQWC 0x1000E030、RBSR 0x1000E040、RBOR 0x1000E050、STADR 0x1000E060；PutEnv 用 sts/std/mfd/rele 查表映射进 CTRL 位域，rele-1 置于 bit8	zhz3项目完整技术档案.md:199625-199634,199717-199735
FINDING	libdma 复位注释：清寄存器后必须重新使能 DMAE(CTRL=1)，否则链式提交会被接受但永不执行；SendN 用 nonblocking 路径（submitDmaSend 第二参数 true）	zhz3项目完整技术档案.md:199782-199789,199820-199823
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	199878-200035	ok	FileIO.cpp 文件 IO stub：open/read/write/close/lseek 转发 fio 系统调用
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/FileIO.cpp	199878-200035	POSIX/sceFs 文件接口：open/read/write/close/lseek 转发 ps2_syscalls::fio*；fstat/stat 清零 128B 假结构体；sceIoctl cmd=1(HTCI 忙等) 直接写 ready=0；信号量初始化/退出/触发为 TODO
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	200036-200070	ok	FileIO.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/FileIO.h	200036-200070	声明 close/fstat/lseek/open/read/stat/write 及 sceFs*/sceIoctl/cvFsSetDefDev 原型
FINDING	sceIoctl 特例：cmd=1 是 HTCI 忙等轮询路径，游戏轮询 sceIoctl(fd,1,&state) 等待主机侧 I/O 不忙；stub 直接把 state 置 0(ready) 并返回 0，避免卡死	zhz3项目完整技术档案.md:199964-199979
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	200071-200744	ok	Font.cpp 点阵字体 stub：CLUT/字形表加载、字符串 GIF 包生成、对齐排版
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Font.cpp	200071-200744	字体子系统：FontInit 生成 16 级灰度 CLUT 并经 GIF 0x1000A000 上传；LoadFont 分配字形(0x2010B)与字距表(0xc400B)；GenerateString 按 L/C/R/J 对齐拼精灵 GIF 包；PrintfAt/PrintfAt2 先 vsprintf 再排版；Close 释放字形与字距
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	200745-200768	ok	Font.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Font.h	200745-200768	声明 sceeFontInit/LoadFont/GenerateString/PrintfAt/PrintfAt2/Close/SetColour/SetMode/SetFont/SetScale 原型
FINDING	字体表基址 0x176148、条目 0x24B；字形缓冲 0x2010B 对齐 0x40，字距表 0xc400B；双字节标志在条目+0x20；每字符字形记录 0x20B（u0/v0/u1/v1/dx0/dy0/dx1/dy1），字距表访问偏移 -0x1c20	zhz3项目完整技术档案.md:200156-200227,200422-200491
FINDING	字体 CLUT 经 GIF 通道 0x1000A000 上传：先写 ADDR(+0x10)、QWC(+0x20)，再写 CHCR STR mode0=0x101(+0x00)，随后 processPendingTransfers；alpha 按 i*0x80/15 渐变	zhz3项目完整技术档案.md:200107-200145,200286-200290
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	200769-202433	ok	GS.cpp GIF/GS 包构建器、DrawEnv/DBuff 种子、Load/StoreImage、SyncPath/SyncV 与 VIF1 包构造
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/GS.cpp	200769-202433	GS/GIF/VIF1 stub：guest 内存包构建器（init/reset/reserve/align/terminate）、GIF tag 生成与回填 nloop；DrawEnv/DBuff/DBuffDc 结构种子与回写；LoadImage/StoreImage 拼 GIF 上传包；SyncPath 轮询 VIF/GIF 状态寄存器、SyncV 等待 VSync、注册 VSync 回调；附带 probe_ae/ft2/m13/syncpath 诊断探针
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	202434-202493	ok	GS.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/GS.h	202434-202493	声明全部 sceGifPk*/sceGs*/sceVif1Pk* stub 原型
FINDING	包构建器状态字布局：+0=current 指针、+4=base、+8=pendingCount、+12=openAddr；GIF tag LOOP=0x1/REG=0x2/IMAGE=0x3/EOP=0x8；closePacketGifTag 按 flag(bit58) 与 nreg(bit60) 重算并回填 nloop	zhz3项目完整技术档案.md:200907-201149,201123-201141
FINDING	帧上传走 GIF 通道 0x1000A000：先写 ADDR(+0x10)、QWC(+0x20)，再写 CHCR STR mode0=0x101(+0x00)，然后 processPendingTransfers；LoadImage 包头部 6 qword（BITBLTBUF/TRXPOS/TRXREG/TRXDIR，tag 0x50-0x53），StoreImage 仅 5 qword 配置包再由 gs().consumeLocalToHostBytes 回收目标字节	zhz3项目完整技术档案.md:201418-201444,201506-201527
FINDING	SyncPath mode=0 轮询：GIF0 0x10009000 bit8、GIF1 0x1000A000 bit8、VIF1 0x10003C00 掩码 0x1F000003、VIF0 0x10003020 掩码 0xC00，超时计数 0x1000000；PS2X_SYNCPATH_ASYNC=1 时跳过帧切换调用（RA 0x0051E290）等待并按 PS2X_SYNCPATH_LAG 设滞后；PS2X_SYNCPATH_SKIP_RA 为十六进制返回地址跳过表	zhz3项目完整技术档案.md:202058-202145,202078-202125
FINDING	可变尾部参数解码：优先 reg8/9(/10)，寄存器全零再回退栈上 16/20/24 偏移；DBuffDc 切换时按 prim bit9 取 clearContext 调 clearFramebufferContext(rgbaq)，再 applyGsClearPacket 回写 TEST/PRIM/RGBAQ/XYZ2	zhz3项目完整技术档案.md:200853-200887,201943-201964
FINDING	sceGszbufaddr 按宽/高算块数：宽 ceil(w/64)，高依 bit2 取 ceil(h/64) 或 ceil(h/32)；再用 scratchpad+0x100 的 gparam 值（掩码 0xFFFF0000FFFF==1 则 ×1/65536 否则 ×2/65536）缩放产品	zhz3项目完整技术档案.md:202208-202251
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	202494-204501	ok	Helpers/Support.h 公共工具：CD 散文件定位、guest 读写、可变参数格式化、DMA 提交/同步、GS 内存结构与寄存器打包
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Helpers/Support.h	202494-204501	stub 层公共支撑：CD 路径规范化/伪 LBN 散文件索引与扇区读取；guest 内存 tryRead/write 与 C 串读取；Ps2VarArgCursor/Ps2VaListCursor 格式化核心；DMA 通道解析、submitDmaSend/submitDmaSync；GS 结构静态断言、makePmode/makeDispFb/makeDisplay/makeFrame/makeZbuf/makeTest/makeGiftag 打包与 DrawEnv/DBuff 种子/回写
FINDING	CD 散文件伪 LBN 从 0x100000 起逐文件累加；路径键做小写、去 cdrom0:/cdrom: 前缀、去 ;版本号、文件名数字去前导零；解析三级回退：精确路径→大小写不敏感目录遍历→leaf 索引→loose 全路径索引；IsoDisc 打开时优先走镜像扇区读取	zhz3项目完整技术档案.md:202608-202663,202828-202903,202938-202989
FINDING	DMA 10 通道基址表 0x10008000/9000/A000/B000/B400/C000/C400/C800/D000/D400；toDmaPhys 对 scratchpad 段(0x80000000 高位)保留偏移，其余掩码 0x1FFFFFFF；DMA tag 解析：qwc=bit0-15、id=bit28-30、addr=bit32+；submitDmaSend normal 模式 CHCR=0x181、chain 模式 0x185，均保留 CHCR bit6(TIE)	zhz3项目完整技术档案.md:203766-203791,203814-203835,203899-203916
FINDING	可变参数：EE ABI 前 8 槽走寄存器 r4-r11，之后栈参数按 8B 槽；64 位值在寄存器段按偶槽对齐；Ps2VaListCursor 按 va_list 地址 8B 步进并 8B 对齐；格式串 %n 被显式禁用（不写 guest 内存），浮点参数按 64 位 bits 读取 memcpy 成 double	zhz3项目完整技术档案.md:203291-203359,203361-203392,203604-203708
FINDING	GS 结构静态断言尺寸：GsImageMem=12B、DispEnv=40B、RegPair=16B、DrawEnv1/2=128B、Clear=96B、DBuffDc=0x330B；g_gparam 默认 interlace=1/omode=2/ffmode=1/version=3，写入 scratchpad+0x100；PSM 字节换算：32/24/8H/4HL/4HH=4B、16/16S=2B、8=1B、4=0.5B	zhz3项目完整技术档案.md:204138-204148,204246-204278,204496-204504
FINDING	submitDmaSync 维护 g_dmaPendingPolls 模型忙标志：mode!=0 递减一次，mode=0 立即清空；再与 CHCR bit8 硬件忙相与，返回 1=忙；PS2X_DMASEND_NOPOLL 未置 0 时跳过 VIF1(0x10009000) chain 提交后的阻塞轮询	zhz3项目完整技术档案.md:203920-203948,203993-204034
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	204513-205065	ok	IPU.cpp MPEG2 解码 stub：job 结构解析、自拼 ES、FFmpeg 解码与 YUV→RGB 回写
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/IPU.cpp	204513-205065	sceIpuInit/RestartDMA/StopDMA/Sync 薄封装；ps2xIpuIdecJob 解析 IPU job（cmd/ctl/inQw/outQw/src/dst），用 BitWriter 拼装 MPEG2 序列头/扩展/图像头/切片 ES，FFmpeg MPEG2Video 解码（单线程 LOW_DELAY），YUV420P 经 BT.601 近似转 RGBA8 写入每宏块 1024B 目标
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	205069-205085	ok	IPU.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/IPU.h	205069-205085	声明 4 个 sceIpu* stub 原型
FINDING	IPU 寄存器：CTRL=0x10002010、CMD=0x10002000；Init 完成后写 CTRL=0x40000000、CMD=0；job 内 cmd@2/ctl@3/inQw@4/outQw@6/src@8/dst@12，cmd 高 4 位须为 0x10，N=outQw/64 且 1..256；src/dst 带 0x80000000 高位即判失败	zhz3项目完整技术档案.md:204543-204585,204747-204834
FINDING	ES 拼装固定 start code：0x1B3 序列头、0x1B5 序列扩展+图像编码扩展、0x100 图像头、0x101 切片、0x1B7 序列尾；intra 量化矩阵取自 guest 0x0062EBB0 起 64 字节；ctl 位域 IDP=bit0-1/AS=bit4/IVF=bit5/QST=bit6	zhz3项目完整技术档案.md:204836-204926,204863-204867
FINDING	解码后每宏块 16×16 输出 1024B RGBA8，alpha 固定 0x80；Y→RGB 近似：lum=(149*(Y-16))>>6，R=lum+204cr、G=lum-104cr-50cb、B=lum+258cb；PS2X_IPU_DECODE=0 整体禁用解码，PS2X_IPU_LOG 打开探针/结果日志	zhz3项目完整技术档案.md:205020-205055,204724-204728,204546-204550
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	205087-205499	ok	IsoDisc.cpp ISO9660 镜像单例：路径探测、PVD 解析、目录遍历与扇区读取
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/IsoDisc.cpp	205087-205499	单例 IsoDisc：按 hint/PS2X_ISO/5 个相对候选路径打开 ISO；读 LBA16 PVD 校验 CD001，取根目录 LSN/size；readSectors 按 LSN*2048 定位；find 逐段遍历 ISO9660 目录记录做大小写不敏感+去版本号匹配；dumpDirectory 启动时打印根目录列表
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	205502-205558	ok	IsoDisc.h 声明与 Entry 结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/IsoDisc.h	205502-205558	定义 Entry{lsn,size,flags,date[8],name}，声明 instance/open/close/isOpen/readSectors/find 及 totalBytes/totalSectors/rootLsn/rootSize 访问器
FINDING	ISO 目录记录字段偏移：len_dr@0、LSN@+2、size@+10、date@+18(7B)、flags@+25、len_fi@+32、name@+33；目录项标志 bit1(0x02) 为目录；名匹配先大写再去 ';版本号'；. 与 .. 分别对应 len_fi=1/0 与 1/1	zhz3项目完整技术档案.md:205368-205386,205451-205479
FINDING	打开候选顺序：hintPath → 环境变量 PS2X_ISO → build/PS2Recomp/ps2xRuntime/ApeEscape3.iso → ApeEscape3.iso → 两级 ../ 变体；PVD 非法或读取失败即关闭文件并返回 false	zhz3项目完整技术档案.md:205211-205287
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	205560-206956	ok	LibC.cpp libc stub：堆分配/内存串操作/格式化输入输出/数学函数/64 位除法
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/LibC.cpp	205560-206956	guest 堆 malloc/memalign/free/calloc/realloc 转 runtime；memcpy/memset/memclr/memmove/memcmp 按 RDRAM/scratchpad 连续边界分块拷贝；str* 串操作边界裁剪并强制 NUL；printf/sprintf/snprintf/puts/fopen..fflush/vfprintf/vsprintf 走格式化核心与 host FILE 句柄表；sqrt/sin/cos/tan/atan2/pow/exp/log 等 host libm 封装；__divdi3 64 位有符号除法
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	206959-207027	ok	LibC.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/LibC.h	206959-207027	声明全部 LibC stub 原型（分配/内存/串/IO/数学/除法）
FINDING	memcpy 检测 dst∈(src,src+size) 重叠区间时复刻 guest 前向复制算法（16B 对齐块→8B→字节，经 16B 中转缓冲），因为 host ::memcpy 不保证重叠语义；传输大小经 sanitizeMemTransferSize 钳到 PS2_RAM_SIZE 并限流告警	zhz3项目完整技术档案.md:205691-205733,205576-205598
FINDING	格式化分级：printf fixedArgs=1、sprintf/fprintf fixedArgs=2、snprintf=3；sprintf/vsprintf 安全上限 256B 防覆写 guest 栈临时区；printf 日志限流 kMaxPrintfLogs=200；vfprintf 识别位于 guest 内存(0x100000..PS2_RAM_SIZE)的 FILE 结构，把渲染串写回其首字指针并推进该指针	zhz3项目完整技术档案.md:206287-206320,206907-206918,206872-206882
FINDING	浮点 ABI：单参数 math 取 f12→写 f0；atan2/pow 第二参数在 f14；__kernel_sinf/cosf 为 x+y 双参数归约；__ieee754_rem_pio2f nearbyint(x*2/π) 归约并把 y0/y1 写到 guest 地址+0/+4；__divdi3 除零返回 0，INT64_MIN/-1 特殊返回原值	zhz3项目完整技术档案.md:206637-206691,206939-206953
FINDING	host FILE 句柄表 g_file_map：fopen 生成非零句柄，fread/fwrite/fseek/ftell/fflush/fclose 按句柄查 fp；handle=0 的 fflush 等价 ::fflush(NULL)；PS2X_TRACE_PRINTF=1/true 时 vfprintf 输出诊断与 guest-log 到 stderr	zhz3项目完整技术档案.md:206409-206475,206616-206634,206852-206869
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	207029-208641	ok	MemoryCard.cpp 记忆卡 stub：双端口状态、host 文件句柄表、目录遍历/读写/格式化与容量桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp	207029-208641	sceMcInit/Chdir/Open/Close/Read/Write/Seek/Flush/Delete/Rename/Mkdir/Format/Unformat/GetDir/GetInfo/Sync 在两端口 McPortState 与 g_mcFiles 句柄表上映射到 host 文件系统；路径规范化、通配匹配、目录表 SceMcTblGetDir 填充；另有一组 mc*/mce* 文件选择窗口/图标/容量封装接口为空桩
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	208643-208752	ok	MemoryCard.h 调试快照结构与 stub 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.h	208643-208752	定义 MemoryCardDebugOpenFile/Port/Snapshot 结构，声明 getMemoryCardDebugSnapshot 与全部 sceMc*/mc*/mce* stub 原型
FINDING	命令码 0x01 GetInfo…0x13 Rename；结果码 0=成功/-1 换卡/-2 未格式化/-4 无条目/-5 拒绝/-6 非空/-7 句柄超限；卡类型 kMcTypePs2=2，空闲簇 0x2000，最大路径 1024，最大打开文件 32；属性位 R=0x1/W=0x2/File=0x10/Subdir=0x20/Closed=0x80/Exists=0x8000	zhz3项目完整技术档案.md:207044-207081
FINDING	sceMcSync 为异步模型：无待办命令返回 -1（游戏据此区分空闲轮询与完成），有待办返回 1 并把缓存 cmd/result 写回 guest；命令结果统一经 setMcCommandResultLocked 缓存到 g_mcLastCmd/Result；Init/End 重置句柄表与两端口当前目录为 /	zhz3项目完整技术档案.md:208301-208343,207691-207708,207995-208013
FINDING	容量桩：存档文件 0x838B、配置 0x34B、图标信息 0x3C4B、图标文件 0xB3F8B；所需空闲 KB = ceil(存档/1024)*15 + 配置KB + 图标信息KB + 图标文件KB + 11；文件选择框光标 g_cvMcFileCursor 钳制在 [-1,15]；GetDir 不存在目录时 PS2X_MC_GETDIR=zero 返回 0、=nodev 返回未格式化	zhz3项目完整技术档案.md:207153-207167,208554-208559,207903-207917
FINDING	路径映射：剥离 mc0:/mc1: 前缀，按 . /.. 规范化；port1 根目录由 mc0 派生 mc1（或 <leaf>_slot<port>）；GetDir 对 * /? 做通配匹配并按小写排序，目录表条目 64B（SceMcTblGetDir static_assert）；PS2X_MC_LOG=1 记录读写 CRC32 与头部 16B	zhz3项目完整技术档案.md:207266-207312,207383-207420,207106,208172-208187
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	208755-211647	ok	MPEG.cpp MPEG-2 影片 stub：FFmpeg 解码、PSS/PES 解复用、帧节奏调度、流回调与 RAW8 IPU 环写回
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp	208755-211647	多实例 MpegPlaybackState：av_parser_parse2+send_packet+receive_frame 解码并缓存帧；processPssBuffer 解复用 pack/PES，视频喂 ES、音频挂 PCM/ADPCM 回调；GetPicture 按 VSync 节奏取帧写回 host 缓冲；RAW8 路径从 guest IPU 环弹包并按 384B 宏块写 YCbCr；含 CdStream 代际/EOF 背压与 RPC 回调派发
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	211648-211691	ok	MPEG.h 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/MPEG.h	211648-211691	声明 resetMpegStubState/测试帧注入/CD 流通知与全部 sceMpeg* stub 原型
FINDING	FFmpeg 解码器：AV_CODEC_ID_MPEG2VIDEO，thread_count=1，pkt_timebase 1/90000，skip_frame=AVDISCARD_DEFAULT，err_recognition=0，刻意不开 LOW_DELAY（IPBBP 编码顺序，缓冲一帧 P 以保证显示顺序）；sws YUV420P→RGBA BILINEAR；帧记录 repeatPict 与 best_effort_timestamp(90k)	zhz3项目完整技术档案.md:209020-209056,209167-209218
FINDING	PES 流识别：视频 ID 0xE0-0xEF，音频 0xBD/0xC0-0xDF；长度前缀头 ID 0xBB/0xBC/0xBE/0xBF/0xF0/0xF1/0xF2/0xF8/0xFF；pack header 12B（0x40 标记时 14B）；PTS/DTS 为 33 位 90kHz 时间戳；长度 0 的 PES 靠下一个 start code 定界	zhz3项目完整技术档案.md:209634-209661,210034-210107,209736-209750
FINDING	帧节奏：帧率码 1-8 对应 23.976/24/25/29.97/30/50/59.94/60，可带扩展 N/D；画面间隔以 Q32 定点；PTS 33 位回绕；90kHz→NTSC 场时钟除数 3003（fields=pts*2/3003）；输出字段数=2+repeatPict；GetPicture 早到帧 waitVSync 续体重入，迟到帧校正 PTS 基准并贴当前 tick	zhz3项目完整技术档案.md:209373-209415,209521-209551,211145-211177
FINDING	GetPicture 回写：mpeg+0x00 宽、+0x04 高、+0x08 帧计数；内部对象 +0xd8 写图像地址（|0x20000000）；帧按 16px 宏块条带写 RGBA（alpha 固定 0x80），无帧写黑底；背压阈值 decodedFrames≥8(kMaxDecodedPicturesAhead) 且未见 EOF 时 demux 返回 0 消费，不挂起生产者，靠 guest 环形缓冲自然限速	zhz3项目完整技术档案.md:211210-211233,209293,210205-210222
FINDING	RAW8 路径：从 guest IPU 环（表 0x696D88、head 0x696E8C、tail 0x696E88，32 项）每轮最多弹 4 个包直接喂解码器；每宏块 384B = Y 256B + Cb 64B + Cr 64B；RGB→YCbCr：Y=16+((66r+129g+25b+128)>>8)，Cb=128+(-38r-74g+112b)>>8，Cr=128+(112r-94g-18b)>>8；PS2X_RAW8_ROWS 覆盖行列布局	zhz3项目完整技术档案.md:211258-211308,211378-211483,211359-211368
FINDING	流回调：AddCallback 为非流回调，AddStrCallback 带 streamType+streamId；RPC 回调数据块 0x20B：streamType@0、dataAddr@8、len@C、pts@10、dts@18；回调寄存器 a0=mpeg、a1=cbData、a2=callbackData；CdStream 开始时递增代际号，播放状态保留 decodeMode/imageBuffer/宽高；EOF 定稿后 completeExternalWait(类型1, mpeg, KE_OK)	zhz3项目完整技术档案.md:210368-210419,210595-210619,210631-210657
FINDING	sceMpegIsEnd 被强制返回 1（仅首条警告）；sceMpegCreate 校验剩余空间 >0x117，guestMalloc 0x600B 对齐 8 并按反编译偏移播种对象字段；sceMpegReset 保留配置重建状态；MpegCallLogger 经 PS2X_IPU_LOG=1 上报调用，vtable 0x006adfa8 的影片日志上限 60 条	zhz3项目完整技术档案.md:211545-211559,210821-210893,210569-210585,210660-210687
SUMMARY	unit_32	682354/682325	29

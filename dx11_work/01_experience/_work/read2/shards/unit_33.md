START	unit_33	2026-12-20 18:24:21
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	211692-213010	ok	Stubs/Pad.cpp：手柄状态桩实现，raylib 手柄/键盘映射、按压力度、录放轨迹与注入
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp	211692-213010	实现 scePad* 全套手柄 syscall 桩：2 端口×1 slot，后端 padBackend 优先，回退 raylib 手柄+键盘；支持录放轨迹(PADREC1)、按键注入与调试快照
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	213011-213109	ok	Stubs/Pad.h：Pad 桩函数声明与 PadInputState/PadDebugSnapshot 结构体定义
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Pad.h	213011-213109	声明 scePad* 桩、getCurrentPadInput/getPadDebugSnapshot 及调试快照结构体（2 端口×1 slot、32 字节 lastData）
FINDING	手柄输入链：runtime->padBackend().readState(port,slot,...) 成功则用后端数据，否则回退 applyGamepadState+applyKeyboardState；按键低电平有效(buttons=0xFFFF)，轴中位 0x80	档案 212294-212312、212887-212901 Pad.cpp
FINDING	手柄录放靠环境变量：PS2X_PAD_REC 录制、PS2X_PAD_PLAY 回放、PS2X_PAD_PLAY_HOLD 结束后保持末态、PS2X_PAD_PATH=read 走回放路径、PS2X_INJECT_PAD 注入按键(start:dur ms)、PS2X_PAD_STOP_MARK 到达标记即 _Exit(0)	档案 212064-212068、212148-212151、212919-212972 Pad.cpp
FINDING	录制文件格式 PADREC1\n 头 8 字节，每条 6 字节(buttons2+lx/ly/rx/ry)，兼容 7 字节旧记录；每 600 次轮询落盘，每 3600 次记日志；.marks 文件存标记号与轮询号	档案 212008-212019、212097-212114、212253-212260 Pad.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	213110-213136	ok	Stubs/RPC.cpp：三个 sceRpc 包函数均为 TODO_NAMED 未实现桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/RPC.cpp	213110-213136	sceRpcFreePacket/GetFPacket/GetFPacket2 直接走 TODO_NAMED，无实际逻辑
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	213137-213153	ok	Stubs/RPC.h：三个 sceRpc 桩函数声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/RPC.h	213137-213153	声明 sceRpcFreePacket/GetFPacket/GetFPacket2 原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	213154-214032	ok	Stubs/SIF.cpp：EE-IOP 间 SIF 命令、RPC 转发与 DMA 拷贝桩实现
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/SIF.cpp	213154-214032	实现 sceSif* 全套桩：命令处理器注册表、SIF DMA 描述符(16B)双向拷贝、IOP 堆分配/释放；RPC/Module/Elf 类函数转发 ps2_syscalls；DMA 完成后触发 cause 5 的 DMAC 处理器
FINDING	SIF DMA：每条描述符 16 字节(src/dest/size/attr)，count 上限 32；传输在 sceSifSetDma 中立即完成，sceSifDmaStat 恒返回 -1；按 EE→IOP / IOP→EE 分别走 readEeRange+writeIopMemory 或反向；拷贝前后经 PS2IopTransport::notifyTransfer(BeforeCopy/AfterCopy) 通知	档案 213215-213222、213494-213496、213827-213915 SIF.cpp
FINDING	SIF 命令包大小限 16–112 字节；runtime->guestMalloc(size,16) 分配，构造 GuestInvocation(kind=SifCommand) 经 eeScheduler().queueInvocation 排队，a0=包地址、a1=注册参数，完成回调 guestFree	档案 213394-213441 SIF.cpp
FINDING	SIF 寄存器默认值：boot status 0x4 置就绪掩码 0x00020000；main/sub/mscom 地址 0x80000000/0x80000001/0x80000002；IOP 堆分配对齐 64 字节	档案 213242-213262、213466 SIF.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214033-214097	ok	Stubs/SIF.h：sceSif* 桩与 dispatchSifCommand/resetSifState 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/SIF.h	214033-214097	声明 dispatchSifCommand、resetSifState 及全部 sceSif* 桩原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214098-214170	ok	Stubs/System.cpp：系统级桩，exit 请求停止运行，其余多为空返回
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/System.cpp	214098-214170	exit 调 runtime->requestStop()；getpid 恒返 1；builtin_set_imask/sceIDC/sceSDC/sceDevVif0Reset/sceDevVu0Reset 空返回；sceSetBrokenLink/sceSetPtm 为 TODO_NAMED
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214171-214193	ok	Stubs/System.h：系统桩函数声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/System.h	214171-214193	声明 builtin_set_imask、exit、getpid、sceIDC/SDC、sceDevVif0/Vu0Reset 等原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214194-214259	ok	Stubs/TTY.cpp：scePrintf 解析格式串并限幅日志，其余 tty 函数 TODO
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/TTY.cpp	214194-214259	scePrintf 读 1024 字节格式串、渲染后截到 2048 字符，按 kMaxPrintfLogs 限流；sceTtyInit/Read/Write/Handler/Resetttyinit 为 TODO_NAMED
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214260-214279	ok	Stubs/TTY.h：tty 桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/TTY.h	214260-214279	声明 scePrintf 及 sceTty* 桩原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214280-214335	ok	Stubs/Unimplemented.cpp：TODO/TODO_NAMED 未实现桩，计数限流后抛异常
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Unimplemented.cpp	214280-214335	TODO_NAMED 按名计数 g_stubWarningCount，超 kMaxStubWarningsPerName 次后返 -1；首次记录 PC/RA//-a3 并 throw std::runtime_error
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214336-214351	ok	Stubs/Unimplemented.h：TODO 桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/Unimplemented.h	214336-214351	声明 TODO/TODO_NAMED 原型
FINDING	未实现桩的行为：同一桩名警告超过 kMaxStubWarningsPerName 次后静默返回 -1，不再抛异常；每次首次触发会从  猜 Stub#、打印 PC/RA 与 a0-a3 参数，再 throw runtime_error	档案 214294-214330 Unimplemented.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	214352-215217	ok	Stubs/VfiArchive.h：VFI 单例档案解析、.sz 透明解压与目录枚举
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/VfiArchive.h	214352-215217	VfiArchive 单例：从 DATA.BIN 读 63 扇区 VFI 索引(魔数 VFI\0)，解析目录树/文件表；支持 .sz DEFLATE 透明解压(puff)与解压缓存、按路径/文件名查找、目录枚举、路径归一化与 CRC16；PS2X_VFI_SELFTEST=1 跑自检
FINDING	VFI 索引布局：DATA.BIN 首读 63 扇区=129024 字节；偏移 0x14/0x18/0x1C 分别为 fileTabOff/dirTabOff/dirEndOff；目录记录 8 字节头(recLen/subtreeEnd/parentOff/firstFile)，文件记录 12 字节头(recLen/dirRelOff/startSector/fileSize)	档案 214792-214818、214824-214849 VfiArchive.h
FINDING	.sz 透明解压：先读 4 字节未压缩大小头，其后为 Raw DEFLATE；用内置 puff(Mark Adler) 解压并缓存到 m_decompressedCache；find() 支持无 .sz→补 .sz、有 .sz→去 .sz、按文件名三层回退	档案 214966-215038、215050-215094 VfiArchive.h
FINDING	游戏路径归一化：去前后空白、反斜杠转正斜杠、大写转小写、剥 cdrom0:/host0:/cdrom:/host: 前缀与前导/、去掉 ;1 版本号与尾斜杠；文件名按 Kermit CRC16(初值 0xFFFF) 算 crc16	档案 214671-214731 VfiArchive.h
FINDING	VFI 自检基准(PS2X_VFI_SELFTEST=1)：期望文件数 3994；seurat_20x20.apefnt=6728B@LSN113644、seurat_20x20.ttxbin=7156B@LSN113648；任一不符即 std::abort	档案 215153-215198 VfiArchive.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	215218-216658	ok	Stubs/VU.cpp：VU0 向量/矩阵/投影 HLE 桩，带坏值审计与探测环
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/VU.cpp	215218-216658	实现 sceVu0* 全套 VU0 HLE：向量加减乘除/点积/叉积/归一化/插值、矩阵乘/逆/转置/旋转/相机/阴影/视屏投影；auditVu0Stub 包装做坏字(NaN/Inf/超1e20)审计与 8×512 HLE 环记录
FINDING	VU 探测开关 PS2X_PROBE_VU3D=1 才启用审计；Matrix 类函数按 16 字读入、其余按 4 字；每桩前 6 次调用必打印，坏值(IN_BAD/OUT_BAD)后再限 60 次；ps2x_recordHleCall 写 8 条×512 字节环，ps2x_dumpHleRing 倒序吐出	档案 215240-215249、215317-215318、215383-215394、215265-215292 VU.cpp
FINDING	坏存储(NaN/Inf 写入)探测：物理地址 0x785AF0–0x785C20 范围内的标量/矩阵写，先调 ps2x_probeBadStore(addr,lo,hi,pc,ra) 再落盘；isBadHleWord 命中 0xFFFFFFFF/0x7FFFFFFF/0x7F7FFFFF 等模式或指数全 1	档案 215251-215263、215450-215465、215510-215526 VU.cpp
FINDING	视屏投影 sceVu0ViewScreenMatrix：8 个标量浮点经 f12..f19 传入(p0..p7)，第 9 个 p8 在栈顶 0(sp)；zScale=p8*p7*(p6-p5)/(p8-p7)，zOffset=(p5*p8-p6*p7)/(p8-p7)；scaleMat 乘 projMat 输出	档案 216612-216651 VU.cpp
FINDING	定点换算：FTOI4 乘 16、ITOF4 除 16、ITOF12 除 4096；旋转矩阵按 Z→Y→X 顺序；屏幕裁剪保护带 kScreenClipGuard=4096，出屏码按 ±x/±y 置 0x1/0x2/0x4/0x8	档案 216022-216038、216139-216170、216341-216345、215634-215647 VU.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	216659-216715	ok	Stubs/VU.h：sceVu0* 桩函数声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Stubs/VU.h	216659-216715	声明全部 sceVu0* VU0 HLE 桩原型（向量/矩阵/投影/裁剪/定点换算）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	216716-216808	ok	Syscalls/Common.h：EE 地址范围解析与访客结构访问模板
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Common.h	216716-216808	汇总 include 并提供 resolveEeGuestRange（区分 scratchpad/RAM/kseg0/1 镜像，掩 0x1FFFFFFF）与 getEeGuestStruct<T>（对齐校验+ scratchpad 宿主指针）模板
FINDING	EE 访客地址映射：scratchpad 单独映射；RAM 直接偏移；0x20000000–0x40000000 与 0x80000000–0xC0000000 段掩 0x1FFFFFFF 落到 RAM；getEeGuestStruct 要求按 alignof(T) 对齐否则返空	档案 216758-216799 Common.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	216809-217050	ok	Syscalls/Deci2.cpp：Deci2 调试会话桩与 kputs 文本日志
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Deci2.cpp	216809-216815	Deci2Call 按 code 分派：1 开 socket、2 关、3/4/-7 发送/轮询返 OK、-5 接收返 0、-6 发送截 512B 打 stderr、-8/-9 加解锁、16 kputs 读 4096B；会话表+互斥锁；仅 _DEBUG/RUNTIME_DECI2CALL 编译
FINDING	Deci2 文本日志限流：普通文本 256 条封顶，未知 code 64 条封顶；send 文本截到 512 字节、kputs 读 4096 字节；不可打印字符替换为 '.'，\r 转 \n；无宿主调试通道时接收恒返 0 字节	档案 216877-216892、216974-217021、217025-217029 Deci2.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	217051-217396	ok	Syscalls/Dispatcher.cpp：数值 syscall 号到内核函数的分派大表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.cpp	217051-217396	dispatchNumericSyscall 先过 dispatchSyscallOverride，再按 syscall 号 switch 到线程/信号量/事件旗标/INTC/DMAC/GS/缓存/闹钟/SIF/Deci2/TLB 等内核函数；未命中返 false
FINDING	SIF 寄存器 syscall 号：0x79=sceSifSetReg(reg,val)、0x7A=sceSifGetReg(reg)；反汇编定位 0x118B60(li v1,0x79)、0x118B70(li v1,0x7A)；reg 位 31 为 PS2 约定(0x80000000|号)。注释记录 run168 黑屏前该分支缺失，Unimplemented 提示出现 11271 次且 CD 零读	档案 217354-217372 Dispatcher.cpp
FINDING	SIF 数据通路 syscall：0x76 DmaStat、0x77 SetDma、0x78 SetDChain 直连 Stubs/SIF.cpp；0x7C=Deci2Call；0x82=InitTLB；0x7F=GetMemorySize；0x85=SetMemoryMode	档案 217342-217388 Dispatcher.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	217397-217411	ok	Syscalls/Dispatcher.h：dispatchNumericSyscall 声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.h	217397-217411	声明 dispatchNumericSyscall 原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	217412-217834	ok	Syscalls/FileIO.cpp：FIO 文件 VFS 桩与 VAG 音频缓冲累积
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/FileIO.cpp	217412-217834	fioOpen/Close/Read/Write/Lseek/Mkdir/Chdir/Rmdir/Getstat/Remove 走 runtime->vfs()，挂载 hostRoot/cdRoot/mcRoot；按魔数 0x56414770(VAGp) 累积 VAG 数据(上限 16MB)，close 时交 audioBackend.onVagTransferFromBuffer
FINDING	VAG 音频识别：首 4 字节大端或小端等于 0x56414770 即视为 VAG；read 时按 fd 累积，容量上限 16*1024*1024 字节；close 后才把整块缓冲连同首缓冲访客地址交给音频后端	档案 217427-217434、217477-217502、217544-217570 FileIO.cpp
FINDING	FIO 挂载来自 PS2Runtime::getIoPaths() 的 hostRoot/cdRoot/mcRoot 三态；lseek 结果超 32 位(>0x7FFFFFFF)返 -1 并报警；getstat 填 io_stat_t：mode 含目录/只读位、size/hisize 拆高低 32 位、ctime/atime/mtime 经 encodePs2Time	档案 217421-217425、217650-217654、217786-217793 FileIO.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	217835-217858	ok	Syscalls/FileIO.h：fio* 桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/FileIO.h	217835-217858	声明 fioOpen/Close/Read/Write/Lseek/Mkdir/Chdir/Rmdir/Getstat/Remove 原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	217859-218333	ok	Syscalls/Helpers/Loader.h：SIF 模块跟踪与 ELF 访客内存加载
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Loader.h	217859-218333	含访客 C 串/字节拷贝、FNV-1a64 哈希、SIF 模块双索引(refCount)跟踪；loadElfIntoGuestMemory 校验 MIPS EXEC ELF，按 PT_LOAD 段写入 scratchpad/RDRAM，从 MIPS_REGINFO 偏移 20 取 gp；runSifLoadElfPart 填 GuestExecData(epc/gp/sp)
FINDING	ELF 段加载：仅加载 PT_LOAD 段；vaddr 落 scratchpad 区间则写入 scratchpad，否则按 translateAddress 落 RDRAM；memsz>filesz 部分 memset 0；filesz>memsz 报错；段越界报错	档案 218175-218241 Loader.h
FINDING	GP 取值：先遍历 ELF 程序头/节头找 kElfPtMipsRegInfo/kElfShtMipsRegInfo，从 regInfo+20 拷 gp；取不到则回退当前 (r28)；sp 取 (r29)；入口 epc=header.entry	档案 218085-218127、218252-218261、218304-218308 Loader.h
FINDING	SIF 模块缓存：按模块 id 与归一化路径双键索引，记录 refCount/loaded；同 id 换路径会清旧路径映射；模块动作日志上限 kMaxSifModuleLogs；模块缓冲标签用 FNV-1a64(偏移 1469598103934665603/质数 1099511628211)	档案 217970-218030、217891-217908、217941-217947 Loader.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	218334-218439	ok	Syscalls/Helpers/Path.h：PS2 路径归一化与宿主根目录回退
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Path.h	218334-218439	toLowerAscii/stripIsoVersionSuffix(剥 ;数字)/normalizePs2PathSuffix；getConfiguredHostRoot/CdRoot/McRoot 按 配置→elfDirectory→当前目录 回退，mcRoot 默认 elfDirectory/cwd 下 mc0 子目录
FINDING	路径归一化规则：反斜杠转正斜杠；仅当分号后全为数字才剥版本后缀；剥前导 / 或 \\；mc0: 为记忆卡前缀；宿主根回退链 hostRoot/cdRoot 用 elfDirectory 或 cwd，mcRoot 额外拼 mc0 子目录	档案 218340-218435 Path.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	218440-218846	ok	Syscalls/Helpers/Runtime.h：RPC 池、路径转换、OSD 配置打包与启动模式表
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Runtime.h	218440-218846	RPC 拷贝/清零(上限 1MB)与包/服务器/TLS 池轮转分配；translatePs2Path 按 Host/Cdrom/MemoryCard0/NativeHost 解析；OSD/OSD2 配置位域打包与清洗、时区偏移编解码；启动模式表预建 id 1/3/4/5/6/7
FINDING	RPC 传输上限 1MB：rpcCopyToRdram/rpcZeroRdram 超过 kMaxRpcTransferBytes(1*1024*1024) 截断并限 8 次警告；RPC 包池/服务器池/TLS 池按索引取模轮转，分配前先清零	档案 218458-218471、218529-218549、218771-218781 Runtime.h
FINDING	OSD 配置位域：bit0 spdif、bit1-2 画面比例、bit3 视频输出、bit4 日语文本、bit5-12 ps1drv、bit13-15 version、bit16-20 language、bit21-31 时区偏移(11 位有符号, clamp ±1024/1023)；OSD2 为 format/flags/version/language 各 8 字节	档案 218652-218680、218682-218697 Runtime.h
FINDING	默认 OSD 初始化：spdif=1(disabled)、screenType=0(4:3)、videoOutput=0(RGB)、japLanguage=1、version=1(OSD2)、language=1(English)，时区取本机偏移；启动模式表在 ensureBootModeTable 内建 1/3/4/5/6/7 六条	档案 218752-218768、218835-218840 Runtime.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	218847-219211	ok	Syscalls/Helpers/State.h：内核常量、RPC/线程/信号量结构、池地址与 ELF 结构
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/State.h	218847-219211	定义线程/等待状态与 KE 错误码、SIF RPC 头/客户/服务器/队列结构、ee_thread(0x24)/status(0x30)/sema(0x18)/io_stat_t；RPC/TLS/BootMode 池基址与容量；ELF32 头/程序头/节头与 GuestExecData(epc/gp/sp/dummy)
FINDING	运行时池布局(EE 内核空闲区 0x000A0000–0x000C0FFF)：RPC 包池 0x000A0000(64B×512)、RPC 服务器池 0x000A8000(0x80 stride×256)、TLS 池 0x000B0000(0x100 块×256)、BootMode 池 0x000C0000(4KB)；Guest syscall 表访客基址 0x80011F80	档案 219074-219077、219099-219114 State.h
FINDING	C333 兼容性事故：RPC 描述符原先放 0x01F00000–0x01F30FFF(游戏文件暂存区, 阶段包暂存到 0x01F9FFFF)；写 0x01F10200 覆盖 bg.pck.sz 32 字节，zlib inflate 少 355 字节，舞台纹理/堆损坏；故池迁到游戏从不触碰的 EE 内核区 0x000A0000–0x000FFFFF	档案 219095-219098 State.h
FINDING	ELF 判定常量：魔数 0x464C457F，machine=8(MIPS)，type=2(EXEC)，PT_LOAD=1；MIPS REGINFO 程序头类型 0x70000000、节头类型 0x70000006；ELF 头 52B、程序头 32B、节头 40B、GuestExecData 16B；SIF 模块路径上限 260B、缓冲探测 2048B、加载文件路径上限 252B	档案 219123-219128、219190-219193、219118-219122 State.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	219212-219521	ok	Syscalls/Interrupt.cpp：INTC/DMAC 中断处理器与 VSync 等待桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Interrupt.cpp	219212-219521	INTC/DMAC 使能、处理器增删/启停均转 eeScheduler；WaitVSyncTick 经 waitVSync 挂起，带 PROBE-M13 syncv 统计与 DC 探测回调；SetVSyncFlag 校验访客 flag/tick 地址后交给调度器
FINDING	VSync 等待：WaitVSyncTick 记录 startTick，fixedResult<0 视为隔行；PS2X_SYNCV_LOG=1 时统计 resumeTick 相对上一帧的差分布(d0/d1/d2/d3/d4p)、nowait 次数与主机 min/avg/max 毫秒，并读 IO 寄存器 0x10000000/0x10000800 对比计时；非主线程(tid!=1)打 [syncv] 日志	档案 219311-219412 Interrupt.cpp
FINDING	中断处理器参数：addHandler 传 cause/handler/线程内联标志/a0/(r28)/(r29)；AddIntcHandler2 与 AddIntcHandler 等价；dispatchDmacHandlersForCause 直接 eeScheduler().dispatchIrq(true, cause)；cause==3 的移除/禁用动作经 probe_ae 记录	档案 219250-219281、219301-219304 Interrupt.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	219522-219557	ok	Syscalls/Interrupt.h：中断/VSync 桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Interrupt.h	219522-219557	声明 dispatchDmacHandlersForCause/GetCurrentVSyncTick/WaitVSyncTick/SetVSyncFlag 及 INTC/DMAC 使能与处理器增删启停原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	219558-223423	ok	Syscalls/RPC.cpp：SIF RPC 绑定/调用/注册、DBC 手柄与 SG2 音频 HLE、CID1 文件命令与磁盘时序模型
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/RPC.cpp	219558-223423	SifInitRpc/BindRpc/CallRpc/RegisterRpc/CheckStatRpc/SetRpcQueue/RemoveRpcQueue/RemoveRpc/sceSifSendCmd；内置 HLE 服务 DBC_BASE/DBC_PAD/DBC_PORT0/DBC_PORT1/SG2_AUDIO；CID1(file3.irx) Open/Close/Read/Seek/Getstat/EnumDir/ReadPath/Mount 走 VFI；带 VBL 延迟队列、磁盘速率/寻道模型、RPC 阻塞与探针统计
FINDING	HLE SID 表：0x80001300 DBC_BASE、0x8000131C DBC_PAD、0x8000131E DBC_PORT0、0x8000131F DBC_PORT1、0x11223344 SG2_AUDIO；SG2 仅在 IOP LLE 不可绑定(canBindRpc 失败)或 PS2X_SG2_LLE=0 时回退 HLE，否则要求载入 tools/iop/sg2iopm1.irx	档案 220459-220647、220649-220662、221159-221171 RPC.cpp
FINDING	DBC 手柄双缓冲布局：端口0 A=0x00784D40/B=0x00784DC0，端口1 A=0x00784E80/B=0x00784F00，工作区=0x00757D40；包头 01 0a 06 04 01，载荷 6 字节(buttons_lo/hi+rx/ry/lx/ly)在 +0x1C，序列号 +0x7C；DBC 版本返回 0x0310，手柄模式字 0x07(DualShock2 模拟)	档案 220357-220394、220475-220568 RPC.cpp
FINDING	CID1 文件命令码：0x03 Open(路径在 src+0x1C，旧布局 +0x20 回退)、0x04 Close、0x06 Read fd、0x07 Seek+Read、0x09 Getstat、0x0A 目录枚举、0x0B ReadPath、0x0D Mount；FD 基值 3，16 个描述符槽；.str 电影流起始偏移 0x800，其余 0；目录枚举布局为 N×64B stat + N×4B 指针 + 字符串池，mode 文件 0x2000/目录 0x1000	档案 222110-222118、222217-222256、222756-222861 RPC.cpp
FINDING	磁盘时序模型：默认入流 2.4e6 B/s、出流 5.4e6 B/s，按 LSN(上限 2295104) 插值；寻道 30–150ms 按距离插值；costMs=seekMs+bytes/rate*1000+1；busyUntilVbl=start+costMs/16.683；PS2X_LOAD_TIMING=fast 关闭延迟，PS2X_DVD_RATE_IN/OUT、PS2X_DVD_SEEK_MIN/MAX_MS 可调；0x06/0x0B 延迟到模型 dueVbl，0x07 延迟 PS2X_CID1_LAT_VBL(默认 1)	档案 219927-220045、222409-222447、222599-222645 RPC.cpp
FINDING	RPC 调用 ABI：参数既可在寄存器(a0-a3/8-11)也可在栈(sp+0x10/0x14/0x18/0x1C/0x20)，selectRpcAbi 按指针/大小合理性(RAM 0x10000–PS2_RAM_SIZE、size≤0x02000000)选择；PS2X_RPC_BLOCK=1 时非 nowait 调用挂起等待外部完成，超时 10×EE 时钟，等待类型 'RPCB'(0x52504342)	档案 221271-221359、221977-221988、221723-221776 RPC.cpp
FINDING	SIF sreg 命令 0x80000001(SET_SREG)：索引在包 +0x10、值在 +0x14；sreg 31 握手时回写 ack=1，sreg 30 缺省置 0x80(file3.irx 状态)；镜像地址可由 PS2X_SREG_MIRROR 覆盖	档案 223040-223076 RPC.cpp
FINDING	SG2 音频 HLE：24 语音；KeyOn  opcode 0x1C(掩码)、VoiceStatus 0x09、Poll 0x1A；状态缓冲前 8 字节写 0x7FFF；语音位置按 vblDiff*16384/18 mod 0x10000(无 VTime 时主机时钟 54857 次/秒)，+0xC0 起每语音 4B	档案 220728-220754、220803-220851 RPC.cpp
FINDING	角色选择 FEAT-DE：PS2X_MC=boy/girl 存 g_mcPendingChoice；在 Getstat(0x09) 路径含 /etc/norma/ 时把选择写入访客 0x00649910(原值仅 0/1 才覆盖)	档案 219579-219600、222701-222717 RPC.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	223424-223450	ok	Syscalls/RPC.h：SIF RPC 桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/RPC.h	223424-223450	声明 SifStopModule/LoadModule/InitRpc/BindRpc/CallRpc/RegisterRpc/CheckStatRpc/SetRpcQueue/RemoveRpcQueue/RemoveRpc/sceSifCallRpc/sceSifSendCmd/sceRpcGetPacket 原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	223451-223840	ok	Syscalls/Sync.cpp：信号量/事件旗标/闹钟内核桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Sync.cpp	223451-223840	Create/Delete/Signal/Wait/Poll/Refer Sema、Create/Delete/Set/Clear/Wait/Poll/Refer EventFlag、Set/Init/Cancel/Release Alarm，全部转 eeScheduler；i 前缀版本为中断安全路径
FINDING	事件旗标模式位：WEF_OR=0x01、WEF_CLEAR=0x10、WEF_CLEAR_ALL=0x20；属性 EA_MULTI=0x02；mode 越界返 KE_ILLEGAL_MODE(-405)，bits=0 返 KE_EVF_ILPAT(-423)，非 MULTI 且已有等待者返 KE_EVF_MULTI(-422)	档案 223464-223469、223673-223694 Sync.cpp
FINDING	信号量状态回填：ReferSemaStatus 把 count/maxCount/initCount/waiters.size()/attr/option 写回 ee_sema_t；CreateSema 按 init_count/max_count/attr/option 创建；Alarm 回调参数额外带 (r28) 与 (r29)	档案 223539-223544、223603-223608、223798-223804 Sync.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	223841-223882	ok	Syscalls/Sync.h：同步桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Sync.h	223841-223882	声明 Sema/EventFlag/Alarm 全套桩及 i 前缀中断安全版本原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	223883-224891	ok	Syscalls/System.cpp：GS/OSD/ELF 加载/TLB/堆栈/FindAddress 等系统桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/System.cpp	223883-224891	GsSetCrt/GetIMR/PutIMR、Get/SetOsdConfigParam(2)、SifLoadElf/Part/LoadModuleBuffer、SetupThread/SetupHeap/EndOfHeap、InitTLB、FindAddress、QueryBootMode、GetThreadTLS、Copy、GetEntryAddress、RegisterExitHandler、dispatchSyscallOverride
FINDING	GS CRT：GsSetCrt 把 interlaced 写 smode2 bit0、frameMode 写 bit1；若 pmode 低 2 位为 0 则置 bit0 保持 CRT1 使能；GetMemorySize 恒返 PS2_RAM_SIZE	档案 223892-223912、224482-224487 System.cpp
FINDING	堆栈布局：SetupHeap 基址 16 对齐，默认堆顶 kDefaultGuestHeapEnd=0x01FA0000；EndOfHeap 返 guestHeapLimit，缺省 0x01F00000；SetupThread 栈指针 16 对齐，stack=0xFFFFFFFF 时 sp=PS2_RAM_SIZE-size，栈底 0xFFFFFFFF 用主栈顶	档案 224359-224420、224424-224480 System.cpp
FINDING	FindAddress(0x83)：窗口按 4 字节对齐扫描，目标与表项都做内核别名归一化(0x80000000–0xC0000000 掩 0x1FFFFFFF)；诊断采样前 8 个/非零 8 个/匹配 4 条，命中日志 16 条、未命中 128 条封顶	档案 224513-224552、224678-224801 System.cpp
FINDING	SyscallOverride 调用：findEeSyscallOverride 命中后构造 SyscallOverride invocation，pc=handler、sp=invocationStackTop、ra=0，完成回调把 completed.r[2] 回传 parent.r[2]；已有同号 invocation 则不重入	档案 224275-224310 System.cpp
FINDING	OSD Config2 分段写入：SetOsdConfigParam2 只拷 min(size,4) 字节；copyBytes≥3 从 raw 第 3 字节取 version、≥4 取 language，再 syncOsdConfigRawVersionLanguage 回写 config1	档案 224031-224090 System.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	224892-224937	ok	Syscalls/System.h：系统桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/System.h	224892-224937	声明 dispatchSyscallOverride、GS/OSD/ELF/堆栈/TLB/FindAddress/Deci2Call/QueryBootMode/TLS/Copy/ExitHandler 等原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	224938-225381	ok	Syscalls/Thread.cpp：EE 线程生命周期/优先级/调度/状态桩
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Thread.cpp	224938-225381	Create/Delete/Start/Exit/ExitDelete/Terminate/Suspend/Resume/GetThreadId/ReferStatus/Sleep/Wakeup/CancelWakeup/ChangePriority/RotateReady/ReleaseWait，转 eeScheduler；i 前缀为中断安全路径；ExitHandler 序列先于线程退出
FINDING	线程状态/等待类型映射：状态 Running/Ready/Waiting/WaitingSuspended/Suspended/Dormant → THS_RUN/READY/WAIT/WAITSUSPEND/SUSPEND/DORMANT；等待 Sleep/Sema/Event/VSync/External·Mpeg/None → TSW_SLEEP/SEMA/EVENT/4/5/TSW_NONE	档案 224957-224996 Thread.cpp
FINDING	StartThread 校验：必须 Dormant、入口 hasFunction；栈指针为空且 stackSize≠0 时 guestMalloc(stackSize,16) 并置 ownsStack；DeleteThread 成功后 removeEeExitHandlers，ownedStack 归还 guestFree	档案 225194-225228、225177-225192 Thread.cpp
FINDING	退出处理器：exitThreadWithHandlers 把 takeEeExitHandlers(tid) 逐个构造 ExitHandler invocation(pc=func、a0=arg、sp=invocationStackTop、ra=0) 顺序执行，最后一个 onComplete 回调 exitCurrent(deleteThread)；无处理器则直接 exitCurrent	档案 225011-225044 Thread.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	225382-225424	ok	Syscalls/Thread.h：线程桩声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/Kernel/Syscalls/Thread.h	225382-225424	声明 FlushCache/Enable·DisableCache/ResetEE/SetMemoryMode/InitThread 及线程生命周期/调度全套原型
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	225425-226241	ok	platform/ps2_dx11_present.cpp：DX11 经典帧 Present 路径、设备丢失回退与前端适配接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/platform/ps2_dx11_present.cpp	225425-226241	替代 Vulkan swapchain blit：RGBA 帧→动态纹理→letterboxed 全屏三角形→IDXGISwapChain::Present；含生命周期状态机、瞬态重试/永久失败分类、ResizeBuffers、宽高比/裁剪几何、失败通知与 shutdown；经 C 接口供 SDL 前端调用
FINDING	Present 路径定位：为无 Vulkan 驱动的 GPU(Intel HD 4400)去掉软件 Vulkan(lavapipe) Present 成本(约 51ms/帧)；窗口仍由 SDL_WINDOW_VULKAN 创建、Vulkan 设备保持初始化，仅 classic frame blit+Present 改道 D3D11；D3D11 初始化失败时 ps2x_dx11_present_rgba 返回 0，调用方回退 Vulkan	档案 225429-225443、226035-226050 ps2_dx11_present.cpp
FINDING	开关与参数：PS2X_DX11=1 由 ps2x_dx11_present_active 判定；PS2X_DX11_PRESENT_INTERVAL=N 为 DXGI 同步间隔，默认 1、合法 0..4，strtoul 校验 endptr/ERANGE/前导负号/尾空白，非法回落 1；PS2X_DX11_FAIL_TEST=init|shader 强制走初始化/着色器失败与清理路径	档案 225437-225438、225705-225723、225687-225699、225798-225799 ps2_dx11_present.cpp
FINDING	生命周期状态机：Never/Ok/PermanentFail/TransientFail；kMaxInitRetries=10，退避 kRetryBackoffCalls=120(60Hz 约 2s)；TransientFail 在 presentCalls<nextRetryCall 前跳过 init；DXGI_ERROR_DEVICE_REMOVED/RESET/HUNG/DRIVER_INTERNAL_ERROR 或 GetDeviceRemovedReason 为 REMOVED/RESET 判瞬态；UNSUPPORTED/NOINTERFACE/INVALIDARG 判永久	档案 225486-225492、225529-225544、225585-225610、225775-225778 ps2_dx11_present.cpp
FINDING	设备丢失回退：Map/Resize/CreateTexture/CreateSRV/Present 失败且 isDeviceRemovedHr 命中→markDeviceLost：releaseAll 释放全部 COM 对象、置 TransientFail、排程重建、ps2xRendererFailureNotice(阶段 dx11-present-device)；非设备失败仅返回 0 交调用方走 Vulkan；resize/map/present 非设备失败日志均 300 次限频；永久失败通知阶段为 dx11-present	档案 225622-225639、225890-225905、225931-225944、226065-226073、226189-226202 ps2_dx11_present.cpp
FINDING	交换链/设备创建：B8G8R8A8_UNORM、BufferCount=2、Windowed=TRUE；首选 DXGI_SWAP_EFFECT_FLIP_DISCARD(Win10+ 无额外 DWM blit)，驱动/OS 拒绝则释放部分对象回退经典 DISCARD；Feature level 11_1/11_0/10_1/10_0，E_INVALIDARG 降一档重试；GetBuffer(0) 建 RTV	档案 225730-225770、225783-225791 ps2_dx11_present.cpp
FINDING	帧上传与裁剪：R8G8B8A8_UNORM 动态纹理，Map WRITE_DISCARD；stride 与 RowPitch 相等整块 memcpy，否则逐行拷贝；validW/validH 裁剪出 cropW/cropH，UV uMax=cropW/w、vMax=cropH/h；null frame 只清黑(RGBA 0,0,0,1)不采样陈旧纹理	档案 225856-225910、226061-226102、226176-226181 ps2_dx11_present.cpp
FINDING	宽高比几何：ps2xGfxGetAspectMode() 2=16:9、3=1.6、4=native(源区域比例)、其余(含 fill=mode1)=4:3；native 模式按 min(swapW/cropW, swapH/cropH) 等比缩放；结果矩形水平垂直居中；VS 按 SV_VertexID 生成全屏三角形(无顶点缓冲)，16B VS cbuffer(uvScale.xy+pad)，采样器 POINT/CLAMP，光栅化 SOLID/CULL_NONE/DepthClip TRUE，Draw(3,0)	档案 226104-226146、225644-225663、225822-225847、226148-226181 ps2_dx11_present.cpp
FINDING	前端 C 接口：ps2x_dx11_present_active 开关、ps2x_dx11_present_last_rect 供 FEAT-PICK 鼠标映射(返最后 letterboxed 目的矩形与交换链尺寸)、ps2x_dx11_present_last_error 最后失败原因、ps2x_dx11_present_shutdown 在 SDL 窗口销毁前释放设备/交换链并重置状态机；诊断走 ps2xSafeLog(stderr 默认重定向 NUL，除非 PS2X_VERBOSE_LOG=1)	档案 225981-226030、225471-225473 ps2_dx11_present.cpp
SUMMARY	unit_33	36	575265	560679	0	全部 36 个行区间逐字读完；36 条 SRC、59 条 FINDING；未读完项 0
END	unit_33	2026-12-20	completed

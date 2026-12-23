# unit_49 · entries 692-708 · 17 entries · 470022 bytes

ROW	692	sec_4.7.txt	51514	yes	IopEmulator 实现：导入库分发(sysmem/cdvdman/loadcore/threadman/libsd 等)、线程调度与挂起回调；SG2 诊断原子计数器+11 个探针 PC；KcStats 每秒输出 busy%、instrs M/s、top-8 热 PC；idleSkipUntil 空闲跳过与 PS2X_IOP_BATCH 批跑(默认关,A/B 无增益)。
ROW	693	sec_4.8.txt	23740	yes	DiagSampler 诊断采样器：env PS2X_FRAME_DUMP/EVERY(60)/MAX(20)、STATS、SAMPLER、GS_VRAM_DUMP(tick:/mc/cid1:/cross)；FNV-1a 帧哈希(每32字节采样)、非黑像素占比(>8)；每秒 fps/vblank/GIF 包数/逐 FBP 图元/EE 线程/输入 RPC 速率统计。
ROW	694	sec_4.9.txt	18190	yes	IopCpuCore MIPS R3000A 解释器：指令字段解码、延迟槽/挂起加载(pendingLoad)、加法溢出异常、JR/JALR 4 字节对齐 AdEL 异常、乘除移位分支、lb/lh/lw 与 sb/sh/sw 字节半字未对齐 AdES 异常。
ROW	695	sec_4.10.txt	18069	yes	VU1 解释器上通道 FMAC 指令：PS2X_VU_FAST(默认1)对未读 Q/I 的上通道跳过 normalizeOperand 纯位变换；覆盖 ADD/SUB/MUL/MADD/MSUB bc/q/i、MAX/MIN、ITOF/FTOI 缩放(16/4096/32768)、CLIP 裁剪平面、OPMSUB/OPMULA 交叉乘。
ROW	696	sec_4.11.txt	10360	yes	Vulkan GS 后端 stage V0 自检：建实例/枚举物理设备(优先独显)/设备/图形队列，640x512 RGBA8 离屏清除并回读校验首末像素，上报 VK_EXT_fragment_shader_interlock；DEVICE_LOST/OOM 与 DX11 对称锁存 g_vkDeviceLost。
ROW	697	sec_4.12.txt	159385	yes	SDL3+Vulkan 平台后端(大文件)：经 ps2x_dx11_present_* 桥接 D3D11 classic-frame present；集成 FSR2/灯效/自由相机/ImGui；kMaxFramesInFlight=2；PS2X_DX11_SKIP_VK=1 跳过 Vulkan；暂存缓冲与 B8G8R8A8 交换链(条目内继续)。
FINDING	PERF-KE 空闲跳过：EE 每秒约 4.5M 次调用 runCycles，原每次空闲都做 DMA/回调/定时器/就绪队列扫描占 EE 线程约 9%；idleSkipUntil 记录最早唤醒时刻(线程唤醒/DMA irq/回调/定时器/vblank/SPU2 半缓冲)，此前直接前进周期计数；外部入口(RPC/SIF/模块加载/内存写/reset)清空该提示	unit_49 行 760-817
FINDING	PERF-JK IOP 批跑：PS2X_IOP_BATCH=<EE cycles> 控制 IOP 批跑步数(2048≈7us@2048)，默认关闭(0)，注释 A/B(li vs lj)显示无增益；IOP 周期=EE 周期/8，余数由 eeCycleCarry 保存	unit_49 行 1007-1027
FINDING	KcStats 性能探针：每 1 秒在 stdout 输出 window_ms、runCycles/runCpu busy 毫秒与百分比、loopIters/idleIters、指令 M/s、64 字节 PC 桶 top-8 占比；runCpu 结束切片按 pc&~0x3F 累计直方图	unit_49 行 100-127、574-581
FINDING	VU 快速归一化：PS2X_VU_FAST 默认 1，对不读 Q/I 的上通道指令跳过 normalizeOperand；判定 qUsed/iUsed 按操作码选择器；=0 恢复无条件归一化	unit_49 行 2203-2210、2252-2264
FINDING	Vulkan 设备选择：枚举物理设备时优先 DISCRETE_GPU；检查 VK_EXT_fragment_shader_interlock(供 stage V2)；DEVICE_LOST/OUT_OF_DEVICE_MEMORY 对称锁存 g_vkDeviceLost，与 DX11 行为一致	unit_49 行 2744-2755、2806-2830

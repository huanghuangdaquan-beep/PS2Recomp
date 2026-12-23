# unit_21 · entries 095-095 · 1 entries · 665614 bytes

FINDING	本单元为 PS2 R5900 重编译工程源码汇编，含三大块：(a) 游戏 snowfesta_f 反编译 C 函数（switch(ctx->pc) 分发 + PS2_DCALL 调用目标PC/返回PC）；(b) 重编译器 census/上下文比对与差异转储设施；(c) 新写的开发工具与 gs_cpu_backend CPU 光栅化后端	unit_21.txt 全文
FINDING	游戏反编译运行时模型：GPR 经 SET_GPR_U32/U64/S32/S64/ZE32 与 GPR_U32/U64/S64 读写；FPU 寄存器 f[0..23] 经 FPU_MUL/SUB/ADD/DIV/SQRT/ABS/NEG/MOV/ABS_S 与 fcr31 条件位（0x800000 比较位、0x100000 除零位）；向量走 vu0_vf + PS2_VMUL/VADD/VSUB/VBLEND/VPPACW；内存走 READ/WRITE 8/16/32/64/128；每段末尾校验 runtime->eeCheckpointDue()	unit_21.txt:1
FINDING	0x3C2C00 段：FPU 线段求交/投影辅助：距离平方与 eps(0x7217DC)、half(0x7217E0) 比较，段端点裁剪（最多 2 个端点结果存 sp+0x96/0x9C），含法线/切线投影、判别式开方与区间包含判定	unit_21.txt:11
FINDING	DECOMP-DI sub_003A07C8(0x3A07C8–0x3A0E98)：多层带状平铺全屏/暗角 GS 精灵叠加；*(float*)(a0+4)==0 早退；GIF A+D 6 寄存器四边形发射器 writeGifAd6_07C8（0x60 字节包）；4 个带状循环各 3 瓦片，滚动相位按 224(0xE0) 取模；GS 寄存器 ALPHA=0x42、TEST=8、CLAMP=0x47；包体经 0x3B7798 提交刷新	unit_21.txt:620
FINDING	DECOMP-DI sub_003A3BA8(0x3A3BA8–0x3A4384)：实体/特效矩阵与粒子更新；变换矩阵存 $s6+0x7C0/0x990；提交 0x267F8C/0x26B1E0/0x26B310；3 个挂接点槽 $s6+0xA9A/0xA9E/0xB50（分别由 0xA98/0xA99/0xA34 标志门控）；局部偏移 (1,10,0,1) 矩阵变换；调用 0x1651E4/0x1652A8/0x15DF6C 挂接	unit_21.txt:1247
FINDING	DECOMP-DI sub_003A1ED4(0x3A1ED4–0x3A2558)：凸包/多面体碰撞冲量；0x29045C 查询邻近碰撞面，对 $s3+0x9D0..0xA20 的 6 个变换面求值，顶点裁剪在 $sp+0x70/0x90 乒乓缓存，冲量由 0x3A0670/0x3A06F8 施加	unit_21.txt:2562
FINDING	DECOMP-DJ sub_003A13B4(0x3A13B4–0x3A1948)：0xB60 字节雪橇/载具实体构造函数，从出生描述 $a1 初始化 14 个局部碰撞面、变换、物理/FX 句柄与 HP；vtable=0x006B73C0，物理初始化 0x39FF78，惯量张量 0x3A0038，模型初始化 0x281870	unit_21.txt:3577
FINDING	sub_003A2558(0x3A2558–0x3A2D98)：8 点地形探针与转向；8 个本地凸包点经 0x29023C 射线探测世界碰撞，施加弹簧/浮力/阻尼力，转向与油门输入来自摇杆状态 0x006496F8；探针向上偏移 +5.0f、向下 -10.0f	unit_21.txt:4371
FINDING	sub_003A2D98(0x3A2D98–0x3A3BA8)：雪橇主 tick：武器冷却/主副开火与 wake FX、3 档 HP 伤害烟雾火焰与销毁；物理步进调用 0x3A1ED4 凸包碰撞、0x3A2558 地形探针/转向、0x3A0328、0x3A05D0	unit_21.txt:5001
FINDING	DECOMP-DK sub_003A4750(0x3A4750–0x3A5534)：尾迹/丝带环缓冲；四边形条带构建器（0x3A47F8/0x3A4DD4）、线段绘制 0x3A53E4、分配+初始化 0x3A54E4；GS ALPHA_1=(1<<39)|0x44、TEST_1=0x51001；管理器 0x649434、gsCtx=mgr+0x28；顶点/颜色/标志缓冲	unit_21.txt:7001
FINDING	重编译器 census/验证设施：g_entries 注册表约 719 个 DecompEntry 描述符（入口地址/大小/insn 计数/DECOMP-DI..DK 标签），kCensusAddrs 对应 719 个地址；compareContexts 比对 ABI 可见 GPR/FPR/VU0；compareMemoryRegion 支持跳过区间；dumpExperimentalDiff 输出实验性差异	unit_21.txt:8001
FINDING	dev_console.cpp：v1 开发者控制台；命令文件；warp <stage> [spawn] 跳转关卡；区域更新 hook 0x4DE1A4，新区域场景 0x20C378，场景切换 0x208BF4，场景管理器全局 0x635530，区域 vtable 0x6ADE10；另含自由相机	unit_21.txt:10001
FINDING	DiagSampler.h：帧转储、统计、VRAM 转储触发；FNV-1a 哈希、非黑像素占比；GS 帧缓冲/PSM/DISPFB 统计采样	unit_21.txt:11001
FINDING	games_database.cpp：游戏序列号（SLUS/SLES/SCFA/SCPS/SLPM/ULJM/ULUS 等）→ 标题映射表	unit_21.txt:12001
FINDING	gs_cpu_backend.cpp（约 5699 行）：CPU 软件 GS 光栅化后端。WritePixel：scissor 裁剪→雾（fge 按 fog 混合）→alpha 测试分类 PixelWriteMask→目标 alpha 测试→深度测试 ZTST 0=NEVER/1=ALWAYS/2=GEQUAL/3=GREATER→alpha 混合（asel/bsel/csel/dsel/fix，Csel=2 取 fix）→fbmsk 位保留→目标 alpha 保留→CT16/CT24/CT32 格式打包→写色/写深度	unit_21.txt:15077
FINDING	CLUT 查表 LookupCLUT：4/8 位索引；cpsm=CT32/CT24/CT16/CT16S；csa 页掩 16bit=0x1F/8bit=0x0F，CLUT 基址 csa<<4；4 位索引掩 0x0F；查表后 applyTexa	unit_21.txt:15250
FINDING	SampleTexture：wrapU/wrapV 0=clamp/1=repeat/2=mirror，min/max U/V 范围裁剪；fst 模式取整数 UV，否则 s/q、t/q 乘纹理尺寸；256 项 texel 缓存（epoch 失效）；线性过滤走 4 邻点双线性 lerpChannel；索引纹 T8/T8H/T4/T4HL/T4HH 走 LookupCLUT	unit_21.txt:15288
FINDING	探测计数器（probe_ae::bhLog）：ec 空图元窗口统计（零像素图元、scissor/atest/date/ztest 失败计数）、可转储 logs/gs/ec_<idx>_t<sec>s.png 与 zbuf 灰度图；ee z 统计 zwriters/zjunk/clear 候选；CT 签名时间表按 5 秒间隔输出 Top10（kind/尺寸/纹理/混合/alpha/ate/zte/ztst/zmsk/fbmsk/frame psm@fbp/fast 路径）	unit_21.txt:15001
FINDING	DrawSprite 快路径：① CX 页对齐无纹理填充（64×32 页对齐、CT32、无雾/date、常深/无混合/fba 关），按页 fill_n 2048 字；② CM 1:1 纹理直拷（fst、UV 整数对齐、1:1、界内、wrap 0/1、CT32、颜色恒等、无混合/ate/date/fbmsk/fba）；③ CQ/CV 1:1 CT32 双线性 blit（恒等混合或通用 alpha 混合+深度测试+z 写）；cn 大精灵(≥20000px)失败位直方图 a–n	unit_21.txt:15621
FINDING	环境开关：PS2X_GS_PAGE_FAST（页快路径，默认开）、PS2X_GS_SPRITE_FAST（精灵快路径，注释称 446 精灵位精确匹配 mismatch_px=0，默认开）、PS2X_GS_SPRITE_VERIFY（仅 1/t/T 开启比对）；VRAM 页基址 framePageBaseToBlock，页 2048 字；PSM 枚举 CT32/CT24/CT16/CT16S、Z32/Z24/Z16、T8/T8H/T4/T4HL/T4HH	unit_21.txt:15593

SUMMARY	第 17 段：snowfesta_f 雪橇/载具与特效系统反编译函数（凸包碰撞冲量、实体构造、8 点地形探针转向、主 tick、GS 叠加渲染、矩阵/挂接槽更新、尾迹丝带环缓冲），附重编译器 census 注册表与上下文/内存比对验证设施，以及新开发工具：dev_console（warp 跳关）、DiagSampler 帧/VRAM 诊断、games_database 序列号表，核心是 gs_cpu_backend.cpp 的 CPU 软件 GS 光栅化（像素写、CLUT、纹理采样、sprite 多档快路径与探测统计）。
ROW	095	zhz3项目完整技术档案.md	665614	yes	第17段：snowfesta_f 雪橇/特效反编译函数 + 重编译器 census 比对设施 + dev_console/DiagSampler/games_database 工具 + gs_cpu_backend CPU 软件光栅化后端（像素写/CLUT/纹理采样/sprite 快路径与探测统计）

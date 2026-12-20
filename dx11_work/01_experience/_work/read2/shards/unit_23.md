START	unit_23	2026-12-20
FINDING	本文件为 EE 图形反编译交付 harness；DMA tag 编码：REF=0x30000000、CALL=0x50000000、END=0x70000000、NEXT=0x20000000、CNT=0x10000000；VIF：UNPACK V4-32=0x6C、STCYCL=0x01000101、STCOL=0x31、STROW=0x30、FLUSH=0x11、MSCAL=0x14	zhz3项目完整技术档案.md 行102195-102575
FINDING	RenderCtx 显存/节点池：activeList +0x6868、freeList +0x6870、freeBudget +0x709C、allocTotal +0x70B8、reuseTotal +0x70BC、freeNodeStack +0x689C/栈顶 +0x70A0；节点标志 0x1000 可合并、0x10、0x100 已激活；分配失败返回 9	zhz3项目完整技术档案.md 行103966-104293
FINDING	可重入反编译模型：被调用者让出后按 ctx->pc 中的 fallthrough PC 恢复（DECOMP-BQ2/BR2/BT2），状态保存在 ctx 寄存器 s0..s4 与栈帧；间接调用经 dispatchGuestBranch(JALR) / PS2_DCALL	zhz3项目完整技术档案.md 行103227-103232、104133-104149
FINDING	FEAT-RD16 宽高比补偿：全局 g_rdAspectK>1 时视锥体矩阵 X 轴乘 1/rdK（testFrustumAabb 内两组矩阵 +0x260/+0x1A0 均缩放）	zhz3项目完整技术档案.md 行105074-105100
FINDING	材质/渲染状态用 256 桶哈希表缓存：MatState 桶表 +0x414、RenderState 桶表 +0x14；哈希 h=累加字段后 h+=h>>16、h>>8；环形桶链命中后把条目提升到桶首；排序键由浮点位异或符号掩码生成	zhz3项目完整技术档案.md 行105371-105622、105625-105837
FINDING	GS 图像上传分两条路径：≤0x7FFF QW 套用模板 0x006290C0；更大用 GIFtag IMAGE(bit59)+TRXDIR(0x53) 按 0x7FFF 切块；纹理条带按 bpp 算 dbpStep/totalQwc/maxChunk，width==16 且 psm<2 时用 8x2 矩形	zhz3项目完整技术档案.md 行105839-106074
FINDING	buildGfxPassPackets 用跳转表 0x007204F8 按 obj+4 的 type 0..7 派发；VU1 平铺通道依次写 GS 寄存器 0x4D/0x41/0x19/0x4F/0x48/0x3F，末尾 MSCAL(0x14) 目的 pc 依 type==5 取 0x848 或 0x48	zhz3项目完整技术档案.md 行106122-106656
FINDING	VU1 光照报文构建器：buildVu1LightListPacket 按 itemType 1/2/3/4 派发 handler 0x34D/0x320/0x398/0x321/0x39B；buildVu1LightingPacket 处理 5 个光照数组(+0x10/+0x18/+0x20/+0x28/+0x30)；buildVu1ObjectHeaderPacket 发 0x168/0x690/0xB6/0x389/0x3DC(蒙皮)/0x3DE(非蒙皮)	zhz3项目完整技术档案.md 行108694-109193、109200-109615
FINDING	DrawList 回调节点：从 pktBufState->tail(+0x18) 向前扣 16B 分配，回调固定 0x003B90A8，挂到 list->tail(+0x0C) 并 count(+0x24)++；sortDrawListScratchpad 在 scratchpad 0x70000000 按 8B/entry(key+node) 做鸡尾酒排序，mode1 升序/2 降序/其他不排，最后重链 next 指针	zhz3项目完整技术档案.md 行109622-109638、109645-109742
FINDING	rayIntersectTriangleVu0 用 VU0 交叉积实现 Möller–Trumbore 射线三角形求交；skipCull 跳过背面剔除；distMask bit0 查 t>=0、bit1 查 t<=maxDist(常数 0x721750)；vu0_status bit2 置位则判未命中	zhz3项目完整技术档案.md 行109749-109990
FINDING	OBB-OBB SAT 碰撞 sub_003C4360：辅助 vu0Dot3x3(3x3 点积) 与 vu0SatCrossStep(交叉轴)，分 3 批交叉轴测试；vu0_status bit2 置位即判未命中	zhz3项目完整技术档案.md 行112244-112614
FINDING	SPR/全局 DMA 初始化 sub_003B3470：DCTRL 0x1000E000|2、DPCR 0x1000E020|0x300，SPR 内存映射 0x1000D000 段与 0x1000D400 段各设 MADR/SADR/QWC；经 libc 0x404230/0x412CB0/0x413280/0x412FE0 加载执行	zhz3项目完整技术档案.md 行112975-113225
FINDING	GS 纹理寄存器块 sub_003B9758：组 6-QW A+D(TEX0_1/TEX1_1/TEX2_1/MIPTBP1_1/MIPTBP2_1)，TBP/TBW/CSA 由 3AD018 计算；按 PSM 0x20/0x10/0x8/0x4 分支算 TBW 移位，位移位写回 TEX0/MIPTBP 各字段	zhz3项目完整技术档案.md 行113807-114122
FINDING	VU0 蒙皮/矩阵混合 sub_003BA2A0：DMA 两段缓冲进 SPR(0x70000000/0x70000800)，依次跑 VU0 微程序 tpc=0xF0、0x88、0xCD0；FFE 通道 0x1000D000/0x1000D400 各写 MADR/SADR/QWC，结果 DMA 回出，对齐到 0x80 边界	zhz3项目完整技术档案.md 行114994-115251
FINDING	模型绘制派发 sub_003B5048：t0==2 时先 3A9300/3BD690/3BA898 视锥剔除；3BBB50 分配绘制节点；按 item 类型分派 3B5900/3B6508/3B6740/3B62C0，或内联 3B57C0+3B5890 拼 CALL 报文；剔除比较经 FPU_C_EQ_S 写 fcr31 bit23(0x800000)	zhz3项目完整技术档案.md 行117753-118153
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	102154-120153	ok	ee_gfx_decomp.cpp 第1/3块：EE 图形反编译交付 harness，覆盖 VU0 矩阵/射线求交、VU1 光照与蒙皮批次、视锥剔除、DrawList 节点分配与排序分组、DMA/VIF/GIF 报文打包，共 232 个可恢复函数。
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/decomp/ee_gfx_decomp.cpp	102154-120153	EE 图形层反编译：DMA tag/VIF 命令字/GIF A+D 报文组装、VU0 向量与 OBB-SAT/射线三角形测试、VU1 光照与蒙皮批量导出、DrawList 节点分配/合并/排序分组。
SUMMARY	unit_23	643952/643952	1

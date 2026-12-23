# unit_20 · entries 095-095 · 1 entry · 665649 bytes
FINDING	本单元为反编译的 PS2 EE(R5900) 客户机代码：大量 sub_003xxxx_decomp() 用 C++ 模拟 MIPS 指令，状态在 R5900Context ctx（GPR、ctx->f[20..31] FPU、ctx->vu0_vf[4..12] VU0 向量），靠 runtime->eeCheckpointDue() 抢占、PS2_DCALL 可恢复调用、dispatchGuestBranch 跳转；非后端渲染代码	unit_20 行1-2315
FINDING	sub_003BAF98(539 active insns) 构造视锥/投影/裁剪矩阵与 GS-tag 包：含 g_rdAspectK 宽高比修正 FIX-WS1；GS 标签立即值 17/2、QW 14、(1<<60)|0x8001、64、1018/1017、400、1004、994、0x60028010、0x14000001，最后经 3B3D88 提交	unit_20 行632-1434
FINDING	sub_003C17B0(341 insns) 是 3D 线段-线段最近点/平方距离几何：VU0 做 dot3 内积，参数 P0/D0/P1/D1 与出参 out_s*/out_t*，返回 f0=|dist^2|	unit_20 行1675-2314
FINDING	sub_003BEE20(284 insns) 是射线/球体-三角形相交检测：按 16 位索引取 3 顶点，VU0 算叉积/点积、sqrt 求模长，返回 v0=-1 命中 / 1 未命中；索引字 READ16、顶点按 i<<4 取 16 字节	unit_20 行2316-2500
FINDING	多个间接跳转表：sub_003AFF08 用 0x007208C0 表(限 <36)、sub_003B9B00 用 0x00721270 表(kind<6)、sub_003AD070 用 0x00720430 表(a3<45)，按寄存器索引读目标地址后 dispatchGuestBranch(IndirectJump)；另有 JALR 间接调用经对象 +0x10 回调	unit_20 行3284-4750
FINDING	VU0 向量几何算子：3x4 矩阵*vec3(sub_003C3E00)、4x4 矩阵*vec4(sub_003BD368)、矩阵*vec 后取 z 分量(sub_003BAC00)；均用 PS2_VMUL/VADD/BLEND 与 shuffle 做点积规约，结果 WRITE128 写回	unit_20 行4368-4882
FINDING	sub_003B0A48 构造 GS 标签包：tag=(17<<58)|0x8001，立即值 0x5510、0x46，参数 a0+16/24/32/40/48/56；sub_003B8A98(138 insns) 遍历 4 段各 4096 字节的链表节点做插入/链接，偏移 SLL32(kind,13) 即 0x2000	unit_20 行3782-4596
FINDING	sub_003AD608(424 insns) 解析顶点/属性位域：掩码 0x3FFF/0xFFF/0x3F，移位 56/54/40/34/30/26/20/16/14，打包成 VU0/GS QW；调用 3B9B00/3B9B88/3ACFB8/3AD070/3ACFA0；0x3ACFA0 用 ps2_plzcw32 实现前导零计数 PLZCW	unit_20 行6228-6630
FINDING	sub_003B42D0(196 insns) 从链表结构组装 GS 标签包：长度立即值 476/556/23/1/43/48，标签位 0x65008003/0x01000101/0x60000000/0x30000000；sub_003B6CF0(188 insns) 栈帧约 568 字节，串联 13 个助手含 VU0 矩阵乘 3BD368/3BAC00	unit_20 行5805-6925
FINDING	sub_003AE868/3AE808 调用宿主地址 0x0042B320，尺寸参数 48 与 0x128(296)；sub_003BD270 为 DMA/VIF 头 QW 子入口，立即值 0x44/0x48/0x42/0x58/0x54，高字 0x42；3A7680 沿链表反复调 3A7650，READ16 偏移 20/22/28/32/36/40	unit_20 行5086-6885
FINDING	sub_003C72E8 是驱动打开/建通道：校验 driverIdx∈[0,7]，钳制 p1[0,0xFFFF]、p2[0,0x7F]、p3[0,0x1FFFF]、p4[0,0x80]、p6[0,0x80]，p5 角度用除法取模包回 [0,360)；驱动表 0x0069C0B8[idx*4]，open 函数表偏移 +0x00，JALR 调用；校验返回 handle∈[0,63]，把 drvPtr 写入通道表 0x00746218+handle*44；错误经 0x0042B528 打日志，格式串 0x00721AE0/1B00/1B68/1B88/1BB0/1BD0/1BF8/1C20	unit_20 行8404-9259
FINDING	sub_003C7FD0 是驱动控制/使能：校验 idx∈[0,7]，使能标志钳到 [0,1]，经 drv 表偏移 +0x0C 的 ctrl 函数 JALR 调用；与 3C72E8 同一套校验/日志框架	unit_20 行9261-9599
FINDING	一批叶子访问器：头结构偏移 20/24/52/56 取字、偏移<<4；sub_003B8A58 哈希桶链表插入，bucket=(~word>>(param&31))&0xFF，槽位=base+bucket*16；VU0 dot3 在 3BD470；FPU 比较 FPU_C_OLE/OLT_S 置 fcr31 的 0x800000；3C28D8(68 insns) 比较 z 向/半径距离做几何剔除	unit_20 行9601-10000
FINDING	骨架蒙皮/网格 GS 包构造函数群：3B6508(142)/3B6740(166)/3B7220(144)/3B7460(156 insns)，循环遍历顶点段，VU0 矩阵乘 3BD368/3BD690、3BAC00 取可见性；骨骼索引字节→骨骼矩阵表，标签位 0x50000000、0x6C038000、0x60028003、0x14000001、0x15、立即值 0x190/0x3F4/0x3F2；剔除比较后写 VIF/GS 数据	unit_20 行10434-12500
FINDING	地址/指针重定位：3A9770(88 insns) 把结构内相对指针减基址/加基址两轮修复；3B9C48(58 insns) 是浮点二分查找（mid=lo+hi>>1，FPU_SUB/OLT 比 f12 与元素）；3B9D78(41 insns) VU0 线性插值（vp4*k + vq4*(1-k)），3B9E60 循环遍历 16 字节元素串调它；3BA0C8(102 insns) 按参数位掩码分派到 3B9E60/3B9FA8/3BA010/3B9ED8	unit_20 行11602-12381
FINDING	sub_003B5900(621 insns) 是最大的批量网格/蒙皮/剔除 DMA-VIF1 构造器：栈帧 0xF10，局部槽位含剔除盒×2、视锥/质心输出、骨骼输出 A/B、绘制链表、批次计数、子网格迭代等；meshObj 偏移 0x40/0x80/0x94/0x98/0xA0/0xA4/0xAC/0xF4/0x134/0x138/0x178/0x1C0/0x200/0x204/0x244；批次每批最多 16 个（remCount<17）；按 cullMode(0/4/5/12) 分派 3BA0C8/3BA2A0/3BA5F8/3BD368/3BAC00；DMA tag 0x50000000(CALL)/0x30000000(REF/QWC)/0x60000000(END)，VIF 命令字 0x65008003/0x6C038000/0x60028003/0x01000101/0x14000001，立即值 0x190/0x3F4/0x3F2/0x30/0x17/0x2B/0x1DC/0x22C；骨骼表基址 0x00720D40，VIF END 常量 0x007211C8	unit_20 行12697-14173
FINDING	sub_003A0038(168 insns) 是旋转/朝向矩阵构造：FPU 平方和 sqrt 归一化，VU0 QFSRV/PAND/PNOR/POR 做通道旋转洗牌，全局常量 0x71F878/0x71F87C；四次回调宿主 0x44BD80 写 128 位矩阵列；除零置 fcr31 0x100000；3A0028 清零对象偏移 224/240 的 128 位	unit_20 行14175-14472
FINDING	物理/动画簇：3A06F8(51 insns) 扭矩/冲量叶子，VU0 做差向量平方/叉积/缩放写回对象偏移 240；3C2AA8(56 insns) 由输入向量构造正交基（按 |x| vs |y| 选轴、sqrt 归一化、除法）后尾调用 3BD450；3A1AEC(63)/3C36C8(145)/3C3910(65 insns) 是落地/高度钳制与区间有效判断，比较 fcr31 cc 位 0x800000，越界回写 0x60/0x754 处浮点	unit_20 行15001-18149
FINDING	sub_003A4384(183 insns) 碰撞/对象遍历分派：栈帧 224，先调 29023C，命中后按 vtbl+0x0C JALR 回调；遍历两个对象数组（元素步长 8 字节，vtbl+0x14 回调）；对象位置偏移 0x7D0、标志偏移 0xA34、第二表偏移 0x980；未命中时取 y 分量与地板常量 0x71FCD8 比较，低于地板则清 0x60 处值；PS2_PPACW 累加、VU0 位置向量点积累加	unit_20 行18640-19051
FINDING	sub_003C2B88(284 insns) 射线/线段-圆柱相交测试：栈帧 224，保存 f20..f23，调 3BD498/3C2AA8/3BD470/3BD338/3BD3B0；sub_003A4604(82 insns) 数组段裁剪：由起止指针算 count=(end-beg)>>2，不足则调 42B21C 截断并把新 end 写回 +0x1C，多余元素逐字清零；3B99B8 初始化结构（立即值 0x34/0x36/0xE/6/0x14/0x16，位 0x1000000000008005）并校验格式 fmt∈{3,4,0x82}	unit_20 行18151-19139
FINDING	全段共性模式：每个 decomp 函数以 R5900Context ctx 模拟 MIPS/GPR/FPU/VU0 状态；跨调用用 PS2_DCALL(pc,ra) 可恢复，循环前 runtime->eeCheckpointDue() 抢占；跳转经 dispatchGuestBranch(DirectJump/IndirectJump/IndirectCall)；FPU 比较置 fcr31 0x800000、除零/非数置 0x100000；常量集中在 0x0071F878–0x0072180C（浮点/向量字面量）、0x00720D40 骨骼表、0x007211C8 VIF END、跳转表 0x00720430/0x007208C0/0x00721270	unit_20 行1-19139

ROW	095	zhz3项目完整技术档案.md	665649	yes	第16段：反编译的 PS2 EE(R5900) 客户机代码：几何射线/三角形/圆柱相交检测与 VU0 矩阵向量运算，GS/VIF1 蒙皮网格批次包与 DMA 标签构造，驱动通道管理，动画/物理向量四元数与落地钳制，链表哈希/位域/二分查找等数据结构；全部为 DECOMP-DH 反编译块，经 PS2_DCALL 可恢复调用、检查点抢占与间接跳转模拟

SUMMARY
- 单元仅 1 个条目 #095《zhz3项目完整技术档案.md》，为第 16 段（共 33 段），无 `### NNN` 头；源文件 665,649 字节、19,139 行，已从第 1 行逐页读到 EOF（分 500 行/页，Read offset/limit 翻页，无抽样）。
- 内容是重编译产物反编译出的 PS2 EE 客户机 C++ 模拟代码（DECOMP-DH 块）：每个 sub_003xxxx_decomp 用 ctx 的 GPR、f[20..31] FPU、vu0_vf[4..12] VU0 向量模拟 MIPS 指令，并非 DX11 后端渲染实现。
- 几何簇：线段-线段最近点(3C17B0)、射线-三角形(3BEE20)、射线-线段-圆柱(3C2B88)、正交基构造(3C2AA8)、3x4/4x4 矩阵×向量、dot3、归一化、线性插值；VU0 做乘加/洗牌/累加，FPU 做 sqrt/除法/比较。
- 渲染打包簇：最大函数 3B5900(621 insns) 批量蒙皮/剔除 DMA-VIF1 构造；另有 3B6508/3B6740/3B7220/3B7460 网格骨架包、3BAF98 视锥投影裁剪标签包、3B0A48/3B42D0/3B6CF0/3B8920/3B0B78 标签包助手、3BD270 VIF/DMA 头；DMA tag 0x50000000 CALL/0x30000000 REF·QWC/0x60000000 END，VIF 命令 0x65008003/0x6C038000/0x60028003/0x01000101/0x14000001。
- 系统簇：3C72E8 驱动开通道（校验 idx∈[0,7]、参数钳制、角度包回 [0,360)、句柄∈[0,63]，驱动表 0x0069C0B8、通道表 0x00746218+handle*44，错误经 0x0042B528 日志）；3C7FD0 驱动使能控制。
- 数据结构簇：3B8A58 哈希桶链表插入、3B8A98 链表段链接、3A9770 指针基址重定位、3B9C48 浮点二分查找、3A4604 数组段裁剪清零、3AD608 顶点属性位域解析、3ACFA0 PLZCW 前导零计数、3A4384 对象数组 vtbl 回调遍历分派。
- 运行模型：跨函数用 PS2_DCALL(pc,ra) 可恢复调用，循环前 eeCheckpointDue() 抢占让出；分支走 dispatchGuestBranch(DirectJump/IndirectJump/IndirectCall/JALR)；FPU 比较置 fcr31 0x800000、除零/非数置 0x100000；浮点/向量字面量集中在 0x0071F878–0x0072180C。
- 未发现 DX11/图形后端直接实现、材质/贴图/着色器描述、或中文业务段落；本段是游戏客户机几何、打包与系统服务的反编译还原。

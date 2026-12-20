START	unit_24	2026-12-20 18:34:58
FINDING	EE 反编译函数采用可恢复 switch 分派：按 ctx->pc 匹配 case 跳转 label，循环内多处调用 runtime->eeCheckpointDue() 判断检查点到期即 return，实现断点续跑	zhz3项目完整技术档案.md:120213-120248, 120285-120298
FINDING	sub_003AEF08 通过 READ128 载入 4x4 矩阵到 vu0_vf[4..7]/[8..11]，设 vu0_tpc=0x0 后调用 runtime->executeVU0Microprogram(rdram,ctx,0x0u) 跑 VU0 微程序再回写结果	zhz3项目完整技术档案.md:120407-120425
FINDING	跨函数调用统一走 PS2_DCALL(target, returnAddr) 宏，失败即 return；间接跳转用 runtime->dispatchGuestBranch(..., GuestBranchKind::IndirectJump, "JR") 并附跳转表基址 0x0072131C	zhz3项目完整技术档案.md:120251-120270
FINDING	sub_003BAC40 为纯 FPU leaf（(void)runtime）：内联 ldF/stF lambda 经 READ32/WRITE32 浮点存取，做 MUL/SUB/DIV 矩阵运算，除零置 fcr31 0x100000，结果写入 0x40 字节结构体（含 12 个 WRITE32 清零位）	zhz3项目完整技术档案.md:120857-120933
FINDING	抽出 tailJumpCtx81C 公共尾跳 helper：在 $sp-16 保存 $ra，$a0=*($a0+0x81C)，再 dispatchGuestBranch(DirectJump,"J")；多个 6–8 指令 leaf 直接复用	zhz3项目完整技术档案.md:121673-121679
FINDING	4D 向量 leaf 用 PS2_VADD/PS2_VSUB SIMD 包装经 READ128/WRITE128 存取：sub_003BD398 做 v=*$a1+*$a2，sub_003BD3C8 做 vf0-vf0 再减 vf4 实现取负	zhz3项目完整技术档案.md:121711-121731
FINDING	sub_003BAF98 是大函数（539 条活跃指令）：在分配缓冲里构建视锥/投影/裁剪矩阵/GS-tag 包，帧内循环保存 f20..f27 共 8 个浮点寄存器，经 0x3B3CE0 分配缓冲后提交	zhz3项目完整技术档案.md:122079-122152
FINDING	中断/断点处理：当 GPR(20)==0 时调用 runtime->handleBreak(rdram,ctx)；除法函数完整复刻 DIV 语义（除零、INT32_MIN/-1 边界、lo 商 hi 余）	zhz3项目完整技术档案.md:121408-121446
FINDING	宽屏宽高比补偿 FIX-WS1：全局 g_rdAspectK>1.0 时，投影矩阵相关分量 f4/f3、f26/f25 都乘上 g_rdAspectK（保存原值再恢复），用于非 4:3 画面适配	zhz3项目完整技术档案.md:122612-122616, 122648-122672
FINDING	GS/VIF 数据包构造：写 DMA/VIF 头 QW，GS 图元立即模式常量 0x6C0A8006/0x6C068000/0x60028010，混色/缩放常量 400/1004/994/1017/1018，最后经 0x3B3D88 提交包	zhz3项目完整技术档案.md:122785-122854
FINDING	sub_003C17B0 做 3D 线段-线段最近点/平方距离：内联 vu0Dot3ToF 用 PS2_VMUL+VBLEND+VADD 配合 shuffle 累加三轴点积到浮点寄存器；setFcrLe/setFcrLt 包装 FPU_C_OLE_S/FPU_C_OLT_S	zhz3项目完整技术档案.md:123122-123153
FINDING	FPU_CVT_W_S 把浮点转 32 位整数，结果按位打包进 GPR 高/低半字（<<16、<<48、<<32 拼接），用于 GS 坐标打包	zhz3项目完整技术档案.md:122721-122739
FINDING	碰撞几何函数：sub_003C17B0 线段-线段最近点/平方距离（341 条），sub_003BEE20 射线/球-三角形相交测试（284 条）；均用 VU0 向量运算，内联 vu0Cross/vu0Dot3Reg 做叉积与三轴点积	zhz3项目完整技术档案.md:123122-123125, 123763-123785
FINDING	VU0 专用数学：ps2x_vu0_sqrt 求平方根、ps2x_vu0_rsqrt(1.0f, ft) 求倒数平方根，结果存 vu0_q；FPU_ABS_S/FPU_NEG_S/FPU_MOV_S 包装浮点运算	zhz3项目完整技术档案.md:123919-123920, 123998-123999
FINDING	回调函数指针调用：对象 +0x10 处读 cb 地址，经 dispatchGuestBranch(IndirectCall, "JALR") 间接调用，返回值 $v0 判定命中/未命中；三角形索引经 READ16 取 3 个顶点，顶点 stride 16 字节	zhz3项目完整技术档案.md:124028-124047, 123832-123837
FINDING	整数溢出异常模拟：addChecked 内联做有符号加法，超 INT32_MAX/MIN 时调用 runtime->SignalException(ctx, EXCEPTION_INTEGER_OVERFLOW)，否则写回 GPR	zhz3项目完整技术档案.md:124249-124255
FINDING	sub_003BE9F0 为球-三角形相交测试（292 条），结构与 3BEE20 平行：边界叉积/点积、rsqrt 归一化、三条边内侧判定，回调 JALR 由对象 +0x10 取函数指针	zhz3项目完整技术档案.md:124217-124220, 124477-124492
FINDING	跳转表 sub_003AFF08：索引 $a1 范围 0..35，表基址 0x007208C0，按 4 字节槽读目标 PC 后 dispatchGuestBranch(IndirectJump,"JR")；$a1=0 或越界走兜底分支	zhz3项目完整技术档案.md:124731-124759
FINDING	游戏对象链表/字段偏移：链表头在 +0x6868、后继在 +0x686C；状态字段集中在 +0x70B4..0x70E0；节点 +0x4 为 next 指针、+0x20 为标志、+0x28/+0x2C 为计数	zhz3项目完整技术档案.md:124920-124934, 125120-125152
FINDING	sub_003C3E00 做 3x4 矩阵 × vec3：VU0 VMUL 三通道后用 shuffle+VADD 逐轴规约到 vu0_acc，再与 vf0 乘加，结果 WRITE128 回 *$a0	zhz3项目完整技术档案.md:125815-125859
FINDING	类型分发跳转表 sub_003B9B00：kind 从对象 +0x19 读，范围 0..5，表基址 0x00721270，4 字节槽读目标 PC；位移量用 SRA32(READ16(+0x14/+0x16), a1&0x1F)	zhz3项目完整技术档案.md:125891-125932
FINDING	前导零计数 ps2_plzcw32：sub_003ACFA0 对 64 位上下半字分别 CLZ 打包，再由 31-lzc 得位位置；乘法产物写 lo/hi 寄存器	zhz3项目完整技术档案.md:126045-126057
FINDING	sub_003B8A98 按 4096 字节块遍历链表节点（4 路计数），按节点标志调 3B8A58/3B8A18 做释放/整理；节点 +0x4 next、+0xC 子指针、+0x20 标志	zhz3项目完整技术档案.md:125229-125326, 125471-125520
FINDING	sub_003BD368 为 VU0 4x4 矩阵 × vec4：读矩阵 4 行到 vf4..7、向量到 vf8，按 _MM_SHUFFLE 广播各通道后 VMUL+VADD 规约到 vf9，WRITE128 回写	zhz3项目完整技术档案.md:126221-126238
FINDING	FPU 条件标志：FPU_C_OLT_S 比较结果写入 fcr31 位 0x800000（条件位），后续以该位分支；absMask 0x7FFFFFFF 经 _mm_and_ps 取向量绝对值	zhz3项目完整技术档案.md:126878-126915
FINDING	sub_003C4008 是 120 条指令的几何编排器，依次调 3BD338/3BD398/3BD3B0/3C3E00(两次)/3BD450/3C3D80，栈帧 160 字节，保存 $16..$22/$31	zhz3项目完整技术档案.md:126770-126961
FINDING	sub_003B6FE0（144 条）连续调 3A9270/3A9280/3B8840/3BD690/3BA898/3AFD98/3BD2E0；GS tag/图元常量 0x50000000、0x6C038000、0x60028003、0x14000001、0x01000101；对象 +2100 偏移读参数	zhz3项目完整技术档案.md:126963-127153
FINDING	sub_003B42D0（196 条）为嵌套双层对象遍历：外层链表逐对象，内层按 16 字节步进；循环调 3BA090 查找、3BA680 按尺寸 476/556/23/43 分配、3BA7D8 提交；GS tag 常量 0x60000000/0x65008003/0x01000101	zhz3项目完整技术档案.md:127252-127673
FINDING	位域打包模式：用 READ32 取字段后按掩码 0x3F/0xFFF/0x3FFF 截取，再经 <<14/20/26/30/34/40/54/56 位移拼进 64 位 QW，分高低 32 位 WRITE64 写入 GS 数据缓冲（对象 +112..+276 偏移）	zhz3项目完整技术档案.md:128044-128061
FINDING	sub_003AD608（424 条）是大型位域/GS 包构造器：类型字节（+19/+17）映射 0..4 → 常量 10/1/0/20/19；循环内乘法经 lo/hi 写回，调 3ACFB8/3AD070(跳转表)/3ACFA0(CLZ) 完成编码	zhz3项目完整技术档案.md:127675-128077
FINDING	sub_003AE808 调 0x42B320 分配 0x128(296) 字节对象并清零前 16 字节，返回；同类 3AE868 分配 48 字节	zhz3项目完整技术档案.md:128101-128151, 126533-126574
FINDING	sub_003B6CF0（188 条，560 字节栈帧）是大型渲染/编排器：双层对象链表循环，依次调 3A9270/3A9280/3B3D80/3BA090(两次)/3BA2A0/3BA5F8/3BD368/3BAC00/3BA7D8(两次)/3B57C0/3B5890/3B8840/3B8898；分配尺寸 0x1DC(476)/0x22C(556)	zhz3项目完整技术档案.md:128373-128768
FINDING	sub_003A73E8 按关联类型分发：校验对象 +8 是否 0x00100001、+12 与 $a1 比对，再调 3AED00/3A85E0/3AEB90/3A8490 建立/解除对象链接；返回码 0/3/4 表示不同关系	zhz3项目完整技术档案.md:128846-128979
FINDING	自相对指针修正（sub_003A9718）：READ32(a0) 非零则 WRITE32(a0, 原值 + a0)，典型重定位 fixup；sub-entry 包装模式统一：pc==0 时先置入口 PC，再委托父函数 decomp	zhz3项目完整技术档案.md:129015-129026, 129087-129105
FINDING	通用 leaf 占比很高：1 指令 leaf 仅 `ctx->pc = GPR_U32(ctx,31)` 即函数返回；2 指令 leaf 置返回值后返回；本表含大量此类空壳/桩函数	zhz3项目完整技术档案.md:128770-128785, 129063-129121
FINDING	sub_003C72E8 为驱动打开/通道创建函数：driverIdx 校验 [0,7]；param1 钳制 [0,0xFFFF]、param2 [0,0x7F]、角度 param5 折回 [0,360)；经 JALR 调 drv->open(p1..p6)，句柄校验 [0,63]，驱动记录写入 0x00746218 + handle*44；驱动表基址 0x0069C0B8，日志/报错走 0x42B528	zhz3项目完整技术档案.md:129851-130153
FINDING	sub_003AC3F8 为 FPU 链式运算（DIV/MUL/SUB）配合三次调用 0x41D490（疑似三角/查表），末尾 qmtc2ViaT0 helper 把 FPR 搬入 vu0_vf[6..8]，再 VMUL+VADD 三通道规约后 WRITE128 回写	zhz3项目完整技术档案.md:129228-129306
FINDING	通道记录构建 sub_003C6F88（62 条）：先调 3C6DA0/3C6E40/3C6EE0 取对象，循环按 44 字节步长写 11 个字段到 0x00746218，再经 3CDC50/3CC100/3CD418 做存在性校验，DirectJump 分派	zhz3项目完整技术档案.md:129551-129709
FINDING	GS tag 常量再现：(0x19<<58)|0x8001、0x00F55510、0x30000000 标志掩码；sub_003B0B78 填 16/24/32/40/48/56 偏移字段后调 3AFDD8 提交	zhz3项目完整技术档案.md:129371-129417, 129308-129332
FINDING	sub_003C7FD0 为驱动 ctrl/使能：idx 校验 [0,7]，enableFlag 钳制 [0,1]；从驱动对象 +0x0C 读函数指针 JALR；与 3C72E8 对照可得驱动 vtable 布局：+0x00=open、+0x0C=ctrl	zhz3项目完整技术档案.md:130708-131046
FINDING	角度归一化：负角 r = x % 360 后 r+360；≥360 直接 r = x % 360；商入 lo、余入 hi；日志区分角度负/已折回/正三类格式串	zhz3项目完整技术档案.md:130304-130355
FINDING	头表访问器 leaf：READ32(obj+8) 取 header 指针；字段按 header+20/24/32/52/56 寻址，索引偏移 = idx<<4；8 位符号扩展用 (raw<<8)>>8；多组对称 getter 成对出现（20/24 与 52/56）	zhz3项目完整技术档案.md:131048-131109
FINDING	哈希桶插入 sub_003B8A58：inv=~key，bucket=(inv>>(shift&0x1F))&0xFF，slot=base+bucket*16；链表经 slot+12 尾指针、node+4 后继指针串接，循环到 next=0	zhz3项目完整技术档案.md:131194-131235
FINDING	sub_003AC4B0 为向量插值混合：点积<0 取负向量；按阈值(0x00720288)选 slerp 或 lerp，rsqrt 归一化；调 0x41D628（疑似反三角/slerp 系数）与 0x41D490 三次；FPR↔VF 经 fToVf/qmtc2ViaT0 搬运	zhz3项目完整技术档案.md:131485-131670
FINDING	sub_003B6508（142 条）骨骼蒙皮渲染：骨索引数组 READ8，骨矩阵地址 = boneIdx<<2 + 表基址；嵌套循环逐骨写 GS tag QW；常量 0x6C038000/0x60028003/0x14000001/0x50000000；对象偏移 +0x834、+0x800	zhz3项目完整技术档案.md:131881-132153
FINDING	长度/距离比较族：FPU_C_OLE_S（≤0）与 FPU_C_OLT_S（<0）置 fcr31 位 0x800000；3C0C00 做平方长循环，长度≤0 走默认系数(0x0072176C)，否则除法归一	zhz3项目完整技术档案.md:131722-131879, 131313-131483
FINDING	蒙皮渲染存在多个平行变体：3B6740(166 条,0xC0 栈帧)、3B7220(144 条,0x80 栈帧) 与 3B6508 同构——骨索引循环 bone!=-1 时骨矩阵地址=boneIdx*4+表基址，每个骨写两个 QW（tag<<32 | 0x50000000）；包尺寸常量 0x190/0x3F4/0x3F2	zhz3项目完整技术档案.md:132155-132486, 132488-132764
FINDING	sub_003A9770 为重定位指针 fixup 循环：先把 +0/+4/+8 及表内 count(+16) 个 4 字节元素的绝对指针减基址写成相对偏移；3A9808 分支反向把基址加回；典型序列化/反序列化或段内重定位	zhz3项目完整技术档案.md:133049-133153
FINDING	子入口 thunk 批量生成：3C17B0 有 20+ 个 sub-entry（3C18D4/18DC/18FC…），均先置 pc 再委托父 decomp；3A7C20 特例：扁平化自调用，先存 a0=s1/a1=s2/ra=0x3A7C2C 再调 3A7BB8，子函数尾声返回 3A7C2C 重入循环尾	zhz3项目完整技术档案.md:132766-132956, 132967-132978
FINDING	二分查找 sub_003B9C48：浮点有序表上 mid=lo+((hi-lo)>>1)，FPU_SUB_S 减后用 C_OLT_S 置 fcr31 条件位，下界/上界收紧；3B9CB0 为表内线性插值：f=f0*系数+f1，表基址 +12、stride 8 字节两浮点；越界返回对象 +0/+4 原始浮点	zhz3项目完整技术档案.md:133209-133379
FINDING	sub_003B9D78 为 VU0 向量混合：条目 stride 32 字节（两个 128 位），VMUL 加权 + VADD 规约；系数取自 f0 的 X/Y 通道 shuffle；缺省向量在对象 +16/+0；3B9E60 按字节范围逐 16 字节条目循环调用	zhz3项目完整技术档案.md:133410-133511, 133513-133585
FINDING	DMA/VIF tag 封装 helper（3B5900）：dma_call=(addr<<32)|0x50000000；dma_ref_qwc=(addr<<32)|0x30000000|qwc——0x50000000 为 CALL tag、0x30000000 为 REF tag，低 32 位为 QWC	zhz3项目完整技术档案.md:134144-134153
FINDING	sub_003BA0C8（102 条）按 GPR10 位 1/2 分发：复制对象头字段（READ32/+4/+6/+8 到 +0/+4/+8/+12/+16），再调 3BE5F8/3B9E60/3B9FA8/3BA010/3B9ED8；对象表 stride 16，循环步进 8 字节	zhz3项目完整技术档案.md:133587-133828
FINDING	sub_003B5900（621 条，0xF10 栈帧）为批量网格/蒙皮/剔除 DMA-VIF1 构建主函数：帧内显式槽位常量记录 cullBox1/2、frustumOut、centroidOut、boneOutA/B、drawList/drawTag、meshIter/End、cullStatePtr、pktBufState、frustumCtx、cullMode、curDrawNode、batchEnd/RefCnt、subMeshIter/End	zhz3项目完整技术档案.md:134155-134207
FINDING	批处理策略：remCount=(meshEnd-meshIter)>>4，batchCount=min(remCount,16)，batchEnd=iter+batchCount*16；每批调 3B3D80/3B3D88 提交；调用链含 3BA0C8(剔除判定)/3BA2A0/3BA7D8(分配 0x1DC/0x22C)/3BD368(矩阵乘)/3BAC00(视锥)/3AFD98/3BD2E0/3B57C0/3B5890	zhz3项目完整技术档案.md:134430-134445, 134957-135004
FINDING	网格对象偏移表：+0x40 bbox、+0x80 base80、+0x98 field98、+0xA0 fieldA0、+0xA4 fieldA4、+0xAC cullStatePtr、+0xF4/+0x134/+0x138/+0x178/+0x1C0/+0x200；renderCtx 偏移 +0x814 pktBufState、+0x834 frustumCtx	zhz3项目完整技术档案.md:134324-134397, 134869-134871, 135150-135151
FINDING	旗标/剔除模式分发：meshFlags 位 0/1/3(0x8)/4(0x10)，掩码 0x18；cullMode 0/4/5 三路分支；对齐公式 aligned=(ptr+0x7F)&~0x7F，refPtr=aligned+cnt*4；REF tag=0x30000000、CALL=0x50000000、0x60000000 为收尾 tag	zhz3项目完整技术档案.md:134455-134477, 135095-135109
FINDING	子网格 REF 包：VIF 命令字 = (t5<<18)|0x65008003，低字 0x01000101；查表基址 0x00720D40（按 t7*0x30 索引），VIF 结束常量 0x007211C8；小包分配 0x17(23)/0x2B(43) 字节	zhz3项目完整技术档案.md:135250-135297, 135262-135279
FINDING	sub_003A0038（168 条）由 vf0 构造旋转/轴矩阵：VU0 整数运算 PS2_PAND/QFSRV/PNOR/POR，长度归一化与 FPU_DIV_S；四次调用 0x44BD80，模式参数 1/2/1/2；浮点常量取自 0x71F878/0x71F87C	zhz3项目完整技术档案.md:135634-135919
FINDING	sub_003A0328（170 条）为向量积分/动画更新：pos += vel*dt（对象 +160/192 位置、+224/240 速度），三轴点积长度用 blendv 屏蔽 Y 通道，sqrt 后超限归一化；对象偏移 +176/+256/+260/+264；调 441F40/3A02D8/441F70	zhz3项目完整技术档案.md:135968-136153
FINDING	四元数步进 sub_003A05D0：qDelta=半角(0x3F000000 缩放)，叉积与 w 分量用 shuffle/blendv 拆分，q 乘积后 rsqrt 归一化回写；对象偏移 +0/+16/+176/+208	zhz3项目完整技术档案.md:136285-136349
FINDING	追踪/目标步进 sub_003A0670：vf3=vf2-vf1 求 lenSq 与 dotV；长度非小时以 dot/lenSq 加权 vf3 叠加到目标(+224)，否则直接加 vf4；阈值常量 0x71F884	zhz3项目完整技术档案.md:136351-136424
FINDING	128 位键查找 sub_003A59C0：PCEQW 逐通道等值 + PPACH 聚合，条目 64 字节(stride 64)，计数在 +36；键常量取自 0x71FD00/0x71FD10；对象头 0/16/64/80/96 偏移	zhz3项目完整技术档案.md:136564-136686
FINDING	构造器 sub_003A5AD0：写 vtable 0x006B7428，字段 88/92/768/784/1872/1876/1904/1952/96/100，全局指针 0x69A070 存对象自指；调 20AE70/4432CC/3A58E4/3A61A4/3A63D0/3A66F4；3A5EA8 按 mode(+88) 选常量表 0x71FD90/DB0/DD0/DF0，缓存于 +768	zhz3项目完整技术档案.md:136688-136800, 136802-136915
FINDING	状态机 sub_003A6224：对象 +4 状态、+0/+12 计数、+8 浮点值、+16 槽位；槽位上限表基址 0x69A080、stride 32；slot≥9 清状态；3A60C8 做区间分类，f1=f0/f1 后与 0x71FED0/4/8/C/0/E0 比较选阈值对	zhz3项目完整技术档案.md:137043-137093, 136937-137028
FINDING	触发/相位机 3A640C(160 条) 与 3A6700(185 条)：FPU 区间比较触发相位，PPACW 由常量 0x40400000/0x40A00000/0x40000000 构造相位向量；调用 35AB88(事件)/165518(向量)/36252C(包)/36F548(插值)；常量表 0x71FF00..64、0x71FF80..D0、0x72000C..1C	zhz3项目完整技术档案.md:137118-137450, 137462-137805
FINDING	全局倒计时 0x69A074：3A6AF0 递减并钳制 0..60，3A6B24 读值判 <1；3A6B34 为直线静态初始化块，把 0x720040..0x720100 常量 QW 批量写入全局 0x745F40/50/60/70 与 0x69A080..0x69A190，逐条指令置 pc 并模拟延迟槽(in_delay_slot/branch_pc)	zhz3项目完整技术档案.md:137815-137849, 137851-138145
FINDING	收尾区段 DECOMP-DH thunk 群（138148-138227）：3B9C58/BD2A0/B9E9C/B9DB4/B82C0/BA154/B8498/AEF90/B9B60 等入口均先置 pc 再委托父 decomp；3BD26C 单指令先写 GPR12=0x40 再落入 3BD270	zhz3项目完整技术档案.md:138148-138235
FINDING	3A5E1C：先调 3A5EA8 取缓存，mode 从全局 0x64991C 读，idx=mode-1 范围 <6，跳转表基址 0x71FD6C，4 字节槽读目标 PC 后 IndirectJump JR；3A5C60 调 44BE58，环形/槽位字段 +0x280(槽号)/+0x2F0(环号)，对象自身 +0x70	zhz3项目完整技术档案.md:138278-138333, 138601-138653
FINDING	构造器/尾跳模式：3A19C4 写 vtable 0x6B73C0 到对象 +0、子对象指针 +0xB50，链式调 281870/281994/2801EC/20B944/1651E4/16525C/3A6070，tail-jmp 41A3B0；3A55F0 经对象 +12/+16/+24 取链调 5B7468/619D70/619D2C；3A5778 清零对象 +16/+32/+36/+40/+41 后跑 14 次检查点循环	zhz3项目完整技术档案.md:138335-138419, 138421-138484, 138486-138599
ARCLINE	zhz3项目完整技术档案.md	120154	138650	643961	18497	read2/unit_24
SRC	ee_gfx_decomp.cpp（反编译导出，档案内第 3 篇源码区）	zhz3项目完整技术档案.md	120154-138650
SUMMARY	unit_24 读完 ee_gfx_decomp.cpp 第 3 篇源码区 120154-138650 共 18497 行/643961 字节。内容为 R5900(EE) 反编译函数群：可恢复 switch 分派+检查点续跑；FPU/VU0 向量与矩阵运算；视锥/投影/裁剪矩阵构建；线段-线段、射线/球-三角形相交；批量网格/蒙皮/剔除 DMA-VIF1 打包；驱动 open/ctrl 通道表；哈希桶/二分查找/状态机/相位触发机；对象链表、重定位 fixup、静态常量初始化。调用经 PS2_DCALL 与 dispatchGuestBranch(DirectJump/IndirectJump/IndirectCall/Return)。未读完项 0。
END	unit_24	643961	643977	120154	138650	0

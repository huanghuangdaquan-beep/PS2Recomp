# unit_19 · entries 095 · 1 entries · 665617 bytes

FINDING	本单元为 #095 技术档案正文中段：EE(R5900) 反编译运行时函数，以 PS2_DCALL 模拟跨函数调用、按 ctx->pc 分派 resume 点；VU0 向量运算经 SSE intrinsics(PS2_VBLEND/VSUB/VMUL/VADD) 映射，寄存器在 ctx->vu0_vf[7..9] 与 vu0_acc 间流转。	unit_19 行1-13
FINDING	DrawListNode 空闲链表合并：节点 prev/next 在 +0x00/+0x04，flags 在 +0x20(0x1000=空闲,0x10=计费位)，size 在 +0x2C；sub_003B7FC0 用滑动窗口在 head=$a0+0x6868 的链表上找满足 needed 字节且计费节点尺寸和最小的区间，输出 outStart/outEnd；sub_003B80F0 coalesceDrawNodes 合并连续空闲节点以满足 $a2 字节需求。	unit_19 行1947-2013
FINDING	渲染包(VIF packet)拼装：meshData=obj+0x08，count=meshData+0x34 的 24 位；项表在 meshData+0x38，itemType 在 +0x41、itemMode 在 +0x40；type2 写 VU1 cmd 0x34D + 2 QW、每项 0x30 字节；qwc=((count<<2)+0xF)>>4；包内 STCYCL(1,1) 字 0x01000101，UNPACK 0x0C008000，lightEnv+0xE0。	unit_19 行5976-6032
FINDING	重编译运行时机制：调用经 PS2_DCALL(目标pc,返回pc) 模拟，函数体按 ctx->pc switch 分派 resume 点；内层循环每步检查 runtime->eeCheckpointDue() 让出；尾调用经 runtime->dispatchGuestBranch(DirectJump,"J")；除零由 runtime->handleBreak(rdram,ctx) 处理；FPU 除零置 fcr31 的 0x100000 位。	unit_19 行13982、16014、18679
FINDING	矩阵/向量数学：sub_003BAC40(131条指令,FPU) 两段各把约12个浮点结果写入 t2/t3 结构体偏移 +0x00..+0x3C，常量在 0x007213E0/0x007213E4；sub_003BD3F8 做 vec4 线性插值 out=a1*t+a2*(1-t)；sub_003BAF88 标量 lerp f0=f12+(f13-f12)*f14。	unit_19 行18089-18241
FINDING	渲染对象字段：viewData+0x814=renderCtx；drawObj 字段在 +0x28/+0x2C/+0x30/+0x24/+0x14；描述符表基址 0x00746218、每项 44 字节；索引校验上限 63，越界经 0x42B528 报错(消息指针 0x00721BF8/0x00721BD0/0x00721AE0/0x00721B00)，失败返回 -1。	unit_19 行10075、17986、9930
FINDING	sub_003B1268 为可续跑的命令包构造函数：向包内写大量 GFX/VIF 命令字(0x1000000B、0x6C098000、0x190、0x3F7、0x3F4、0x60018009、0x55555555、0x7C50003C、0x01000101、0x6C028000、0x66008050 等)，QW 拷贝循环带 checkpoint；GPR[30] 计数与 0x51(81) 比较；内建 lo/hi 除余模拟(INT32_MIN/-1 特例)。	unit_19 行18243-18683

ROW	095	zhz3项目完整技术档案.md	665617	yes	第15段：#095 技术档案中段，为 EE(R5900) 反编译运行时函数群：DrawListNode 空闲链表分配/合并、VIF 渲染包拼装(STCYCL/UNPACK/VU1 cmd 0x34D)、mesh 项遍历与灯光矩阵变换、FPU 矩阵结果写回、命令包构造 sub_003B1268；全程 PS2_DCALL 模拟调用、pc 分派 resume 点、eeCheckpointDue 检查与除零 handleBreak。

SUMMARY	unit_19	665617/665617	1	18683/18683


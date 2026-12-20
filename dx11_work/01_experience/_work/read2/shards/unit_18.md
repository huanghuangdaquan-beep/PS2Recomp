START	unit_18	2026-12-20 18:31:12
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	65085-65288	ok	R15 Builder-D 交付报告：Analyzer/IOP/VIF/Memory 共 6 产品文件改动 + iop_kernel.cpp 只读审计
DOC	_diag/r15_builder_d_report.md	65085-65286	R15 Builder-D 报告：CFG fallthrough、SPU DMA INTC 锁存、idleSkipUntil 清除、JALR 对齐异常、VIF fence/srcPtr、DMA 翻译失败计数
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	65288-66184	ok	R15 独立 Critic 红队报告：多阶段验收清单/假 API 对照/HwAux 布局重算/18 项残余裁决/A2 编译失败根因与实机复核
DOC	_diag/r15_critic_report.md	65288-66182	R15 独立审查：假 API 黑名单、2192B HwAux 布局、DXBC 缓存、HW PS strip 闸门、CTest 39/50 与实机出帧证据
FINDING	假 API 黑名单：submitImpl/g_gsSubmitTicks/flushPendingGifPackets/vif1AsyncState() 仓库实测缺失；真实符号为 m_backend->SubmitRun()、g_gqSubmit、vpDrain()/vpFlushPendingWrites()/submitGifPacket()、vifAsync()	档案 65497-65509
FINDING	A2 编译失败根因：HW PS vram 由 RW UAV 换 SRV t3 后，共享源残留 writePsm(vram 赋值+InterlockedAnd/Or) 与 rmw 对 SRV 写入被 fxc 语义检查拒绝；stripHwWriteFunction(:2110-2127) 剔除两函数、hwPsHasVramWrite(:2132-2151) 复扫闸门；HwPsJob.err 捕获 D3DCompile 完整错误文本	档案 66015-66068
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	66185-66384	ok	R15 最终报告：24 产品文件 diff 统计、四 Builder 改动、18 项残余逐项裁决与编译/CTest/实机证据索引
DOC	_diag/r15_report.md	66185-66382	R15 收口报告：13 已修/1 NOT_A_BUG/1 仅诊断/2 ARCH_DEFER；CTest 39/50 与基线一致，HW_RT 实机出帧
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	66385-66645	ok	R16 Phase-1 基线失败审计 Builder-A：11 项 CTest 基线对照、断言 stderr 被吞取证、SEGFAULT 与 CLUT 用例定性、三层退出测试设计
DOC	_diag/r16_builder_a_audit.md	66385-66643	R16 审计 A：0xC0000005 崩溃帧待抓；10 CLUT 用例分 got0x0/残留旧板/CT16 半透明黑；异步栈池 C333 迁移阈值待复核
FINDING	10 个 gs_cache.clut 用例失败归类：got 0x0（#22/23/30/35）、残留旧调色板（#24/25/29）、reserved CLD 被改写（#26）、CT16/16S 半透明黑（#31/32）；同夹具 9 个索引用例通过，基础 CLUT 载入/查表链路可用	档案 66519-66533
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	66646-67034	ok	R16 第二阶段 Builder-A 报告：用例定性、VU0/SyncV 夹具修复、SEGFAULT minidump 解析、480-line 与 CLUT 两项产品修复及 CT16 遗留
DOC	_diag/r16_builder_a_report.md	66646-67032	R16 报告 A：dump 0xC0000005 定位 480-line 末行越界读；折半改隔行判定；T4 旋绕与绘制期 CLUT 重载尊重 CLD
FINDING	SEGFAULT minidump：ExceptionCode 0xC0000005 读访问，故障地址 0x1cb373cb6a0=RAX+0x12b600（479×640×4 末行偏移），RIP RVA 0x75f80，堆缓冲≈0x98000（640×240×4）；崩溃在 480-line 用例 lambda 越界读，与帧高压到 240 同一根因	档案 66763-66776
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	67035-67304	ok	R16 第一阶段 Builder-B 只读审计：arbiter detached worker 生命周期/UAF 取证、shutdown 接口设计、Studio 编译缺口、run.ps1/bat 验证方案
DOC	_diag/r16_builder_b_audit.md	67035-67302	R16 审计 B：GsAsyncWorker 无 stop 谓词、m_gs 先析构存 UAF；建议 ps2_gs_async_shutdown；Studio 从未构建，5 FetchContent + SDL2/SDL3 共存风险
FINDING	arbiter UAF 证据链：worker 回调经 st.fn 持有 this lambda；成员逆序析构 m_gs 先于 m_gifArbiter；detach 后 runtime 无法补 join；join 线程绝不能持 st.m（否则回调重获锁死锁）；建议 ps2_gs_async_shutdown() 在 requestStop 后、m_gs 析构前调用，谓词 !q.empty||stop，drain() 停机后拒绝提交	档案 67098-67114, 67142-67145
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	67305-67533	ok	R16 第二阶段 Builder-B 落地：arbiter 改 joinable 停机+静态值对象、run.ps1/bat 退出码链、Studio CMake 字体拷贝与构建前置
DOC	_diag/r16_builder_b_report.md	67305-67531	R16 报告 B：ps2_gs_async_shutdown/reset 排空后锁外 join；PacketPool/GsAsyncState 去 new；Studio 需 -DPS2X_BUILD_STUDIO=ON 独立目录构建
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	67534-67901	ok	R16 第一阶段只读审计 Builder-C：3 处 detached 线程站点取证、停机序列缺口、VK 设备丢失锁存链符号表与纯 atomic 桩测方案
DOC	_diag/r16_builder_c_audit.md	67534-67899	R16 审计 C：RPC 探针/日志守护/AN1 watcher 无停机点；g_vkDeviceLost 唯一 atomic，跨 TU 走 ps2x_vk_report_device_lost
FINDING	RPC.cpp:2773 detached 探针捕获 rdram 值拷贝，5×1s 读 rdram+ae3MapData(0x00771BB8) 调 onBpDev30Log；runtime 5s 内析构即悬垂解引用；线程体缺 rdram && addr+4<=PS2_RAM_SIZE 守卫；建议模块级 s_probeStop atomic + s_probeThreads 注册表，先置停再 join	档案 67567-67588, 67636-67646
FINDING	VK 锁存：g_vkDeviceLost 全工程唯一 atomic（ps2_vk_backend.cpp:14）；ps2x_vk_report_device_lost(int) 跨 TU 统一 setter，仅 DEVICE_LOST/OOM 置位；gs_backend 7 站/rd_gfx_vk 3 站/sdl 6 站 noteVkFatalResult；SURFACE_LOST 只重建交换链、不进设备丢失锁存；可纯 atomic 往返桩测，无需 VkInstance/显卡	档案 67773-67789, 67792-67827
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	67902-68185	ok	R16 第二阶段 Builder-C 实现：RPC/日志/AN1 改 joinable、统一停机序列接线、EeScheduler 接 arbiter shutdown/reset、VK 锁存桩测与 C2598/C3861/C2561 修复
DOC	_diag/r16_builder_c_report.md	67902-68183	R16 报告 C：析构统一排空 12 步；锁外置停 move 出锁锁外 join；VK 桩测 5 用例；extern "C" 须全局作用域
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	68186-68587	ok	R16 第一阶段 Builder-D 只读审计：线程 detach 生命周期/UAF 矩阵、SPU DMA INTC 位映射取证、SPR CALL/RET 与 IPU DMA 运行期取证方案
DOC	_diag/r16_builder_d_audit.md	68186-68585	R16 审计 D：vif1/copier/vpExec/prof 无停机点直 join 死锁；0x24/0x28 越界待注册表取证；SPR CALL/RET、IPU DMA 待实跑
FINDING	SPU DMA INTC 位映射：kDmaSpu0Irq=0x24(36)/kDmaSpu1Irq=0x28(40) 超 32 位 I_STAT，<32u 守卫跳过锁存；PS2Tek 位表 DMAC 完成汇聚 IRQ3(bit3)、SPU2 语音中断 IRQ9(bit9)；dispatchInterrupt 按 irq 键查 m_handlers 不读 I_STAT；guest 音频 IRX 未重编译，真实 a0 待 RegisterIntrHandler 注册表 dump 取证，禁止猜位改常量	档案 68375-68421
FINDING	SPR 链 tagId 5=CALL/6=RET 在 default 按 CNT 扁平搬运、无返回地址栈；IPU ch3=0x1000B000/ch4=0x1000B400 仅探针不入搬运队列，emulator 无 IPU/MPEG 解码路径；静态主游戏段多次写 B000/B400/0x10007010，动态已采场景 movie=0，需 PS2X_IPU_LOG=1 跑片头/过场确认	档案 68437-68495
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	68588-68931	ok	R16 第二阶段 Builder-D 实现：4 个停机接口落地、4 个取证 dump 门控、VifBufPool 值对象化、diff 统计与 C3861/C2668 前向声明修复
DOC	_diag/r16_builder_d_report.md	68588-68929	R16 报告 D：vif1/copier/vpExec/BM/BU/prof 全部 stop+排空+解绑+join；SPR/IPU/INTC/intrman 探针默认零成本；全树 detach() 0 命中
FINDING	停机五步法：锁内置 stop→四 CV notify_all→cvIdle 等排空谓词(q.empty&&!busy&&copierQ.empty&&!copierBusy)→解锁→置空 [this] 回调槽→joinable() 判 join→最后 clearVifBufPool；~PS2Memory 首行调 shutdownVif1Async 先于 RDRAM/VRAM/VU 缓冲释放；入队入口持锁+cvSpace 唤醒后双检 stop	档案 68646-68652, 68682-68687
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	68932-69663	ok	R16 红队独立预审+Phase-1/2/3 复核：T1-T9 线程生命周期裁决、硬件取证红线、脚本/Studio/VK 锁存口径、F1/F2/F3 必修清单
DOC	_diag/r16_critic_report.md	68932-69663	R16 Critic：ARCH_DEFER 整体驳回必须落地停机握手；静态 PASS 附 F1 作用域/F2 dump 接线/F3 注册表快照；三处 >448 折半站点待动态核 Progressive 480
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	69665-69719	ok	R5 攻坚小结：EE/boot 停滞与 GS 不 kick 两大根因（SREG 镜像地址错配、SG2 RPC 绑定回退）及实跑对照
DOC	_diag/r5_summary.md	69665-69719	R5：亚版 sreg 镜像 0x76A6C0 错配 TENTATIVE 0x6DB8C0，真实 0x718FC0；SifBindRpc 0x11223344 需 HLE SG2_AUDIO 回退；write128 补 GS 特权寄存器分支
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	69721-70124	ok	R7-B1 DX11 提交墙优化报告：观测统计补齐、fb9 零像素跳过、dynamic ring、run 级批量+slotBase 偏移；F1 修复 slotCb 非法 Map 与失败粘性回退
DOC	_diag/r7_b1_report.md	69721-70124	R7 B1：avgBatch/fb9out-empty-degen-bbox/cycMs 观测；SKIP_EMPTY 四分支 CPU 同构零像素证明；RUNBATCH 整 run 单锁上传+cbuffer g_slotBase；HD4400 无 ROV 禁并行合批
FINDING	slotCb 缺陷：修复前 USAGE_DEFAULT 却 Map(WRITE_DISCARD)，D3D11 规范仅 DYNAMIC+CPU_ACCESS_WRITE 合法，Map 返回 E_INVALIDARG 被 SUCCEEDED 静默吞、g_slotBase 恒 0 致错槽；COMPARE=1 时 RUNBATCH 自动回退逐图元故查不出；修复后 slotCb 改 DYNAMIC+CPU_WRITE，updateSlotBase 返回 bool+HRESULT 检查+粘性 slotCbBroken_ 永久禁用 run 偏移，失败绝不 Draw	档案 70051-70054, 70066-70068
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	70126-70544	ok	R7-B2：隐藏入口注册 4 个合法 indirect-call target（函数表 slot 计算与 false positive 排除）；guest-fallback-interp COP1 单精度/ACC/LWC1-SWC1 语义补齐
DOC	_diag/r7_b2_report.md	70126-70544	R7 B2：0x49711c/24/2c/38 注册 slot 941127/29/31/34；延迟槽与函数体中部不注册；解释器补 13 条 FPU 指令复用 FPU_* 宏，ldc1/sdc1/转换类保留 UNIMPLEMENTED
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	70546-70771	ok	R7-B3 VU1/VIF1 热路径审计：t_seq 诊断死写门控清理；undo log/upper 归一化等候选未改；AVX2/Release 选项齐备
DOC	_diag/r7_b3_report.md	70546-70771	R7 B3：PS2X_VU1_SEQTRACE auto 门控 replay 序列记录；热点循环已是 AVX2 8 宽/紧标量，getenv 全 static 缓存；fallback=0 冷路径候选留 R1 后立项
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	70773-71051	ok	R7-B4 GS 前端/同步/统计口径：[wait] 首行生命周期混入根因修复（首次 fence 基线快照）；前端热路径已 lean，无确定低风险收益
DOC	_diag/r7_b4_report.md	70773-71051	R7 B4：B4WaitBaseline 在首次 fence 快照 g_waitTicks 并清零 GS/前端/VK/fsite 统计；busy+idle≈window、fence≈busy≈backpressure 嵌套不可相加；顶点拷贝必需不可改指针
FINDING	[wait] 首行异常根因：旧 s_t0/s_tsc0/s_prev 声明在每 4096 次 fence 的 checkpoint 块内，首次合格打印时 s_prev 仍为 0，v[i]=(进程启动累计 TSC)/tpm，而 window_ms 仅覆盖 checkpoint 间隔；修复为首次 EE fence 用 B4WaitBaseline 快照 g_waitTicks[0..6] 并把 exchange 读后清零的 GS/前端/VK 统计与 fsite 环归零，时钟从这一刻起算	档案 70791-70795, 70821-70858, 70887-70910
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	71053-71363	ok	R7-B5 全仓静态扫描/平台/呈现/基线脚本/诊断税/线程：M1 选项首参修复、M2 SKIP_VK 开关、SPU2 审计无 bug、r7_ab_run.ps1 基线脚本
DOC	_diag/r7_b5_report.md	71053-71363	R7 B5：getExecutablePath 跳过选项取首个位置参数；PS2X_DX11_SKIP_VK=1 三条件门控跳过 lavapipe；ps2xSafeLog 入口无条件 vsnprintf 4096+锁为唯一结构性税；提权/忙等默认关
FINDING	M3 跨边界遗留：LibC.cpp:327/448 guest strcpy/strcat 经 host 侧无长度参数 ::strcpy/::strcat 写穿 2MB RDram，是否越界取决于源串 NUL 与分配余量；建议 owner 用 strnlen/memchr 限定 RAM 区间或 getMemPtr 保证可写长度，B5 未改（Kernel/Stubs 非可写目录）	档案 71117, 71291
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	71365-71655	ok	R7-C1 红队多轮门禁：B4/B5/B2/B3 静态 PASS；B1 slotCb 非法用法 FAIL 修复后余 R1-1 漏画一批/R1-2 残留 base；240s 战斗段实测复核
DOC	_diag/r7_critic_report.md	71365-71655	R7 Critic：B1-R1-1 fill-fail 分支 abortAt 误用 i 应为 runFailFirst_（[首槽,i) 整批丢失）；R1-2 失败回退后 legacy 不重置 g_slotBase；COMPARE 不回退 SKIP_EMPTY 但回退 RUNBATCH
FINDING	240s 战斗段实测：B4 首窗 fence7038≤window23094、busy+idle=23068 差 0.11%，后续窗 busy+idle≈window；B2 fallback=0 但 4 原生入口无命中计数，“0 fallback”兼容“根本没调用”，需入口 hit 日志；SKIP_EMPTY=4 约 25.9µs/prim 为基线一半，但正确性须 COMPARE=1 或逐帧截图闭环	档案 71632-71640, 71648-71651
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	71657-71811	ok	R8 总控验收汇总：负载真实性/后端 GPU-CPU 墙/INST_SLOT/HW_RT M1/VU1/DMA Stall 实测矩阵与下一步建议
DOC	_diag/r8_acceptance_summary.md	71657-71811	R8 验收：真实高图元负载打在逐图元 UAV 原子光栅上；GPU 像素墙 presents 160→460；HW_RT 被 zWrite 白名单拒 99.9% 图元 batches=0；DYNAMIC_RING 更差不翻默认；4 入口 native-hit 全 0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	71813-72620	ok	R8-B1 DX11 GS 后端：观测探针开关、INST_SLOT 去 slotCb Map、HW_RT M1 白名单/页归属/resolve 屏障与 v6/v7 热修
DOC	_diag/r8_b1_report.md	71813-72620	R8 B1：probe=1 VS/PS 早退保提交、probe=2 跳过 Draw；INST_SLOT identity VB+StartInstanceLocation；HW_RT 18 拒绝码白名单，zmask=1+ZTST=ALWAYS 深度旁路；v7 修 X3079 返回签名/X4509 UAV 命名空间/fbp<<5/u1 解绑
FINDING	HW_RT 页归属不能线性 fbw*4 行步长 memcpy：PS2 C32 页表 swizzle；initHwPagesForBatch 按 64×32 瓦片反解 lin=(pg-fbp)&511; rr=lin/fbw; cc=lin%fbw，逐行 ReadVram+UpdateSubresource 填 RTV；resolveHwRt CopyResource 到 staging 后逐像素 WriteVram 回 host；回退后补 pushGpu 把 HW 结果上传 vram UAV 供 RMW 混合	档案 72470-72485
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	72622-72625	partial	r8_b2_gs_audit_report.md 仅读到标题与元数据（区间边界），正文未在本片范围
DOC	_diag/r8_b2_gs_audit_report.md	72622-72625	partial	仅标题+SHA256 元数据，正文未读（属下一片区间）
END	unit_18	2026-12-20 18:31:12

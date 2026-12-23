# unit_11 · entries 095-095 · 1 entries · 665606 bytes
FINDING	RING primsBuf 为 DYNAMIC+CPU_ACCESS_WRITE+SHADER_RESOURCE+BUFFER_STRUCTURED(stride=4)，MISC 与 CPU_ACCESS 标志规范禁止并用，创建合法性未实测；目标 GPU HD 4400 支持性待核验	unit_11 L2-10 / L235
FINDING	全 TU 未查询 MapNoOverwriteOnDynamicBufferSRV 特性，无 ID3D11Query/fence 跟踪在途槽位，高帧率回绕可能覆盖尚未消费的槽位（静念未证明）	unit_11 L12-20 / L426
FINDING	常量 kPrimBytes=320B、kRunMaxPrims=512，单 run 160 KiB；RING/INST_SLOT/legacy 三模式同帧混切时 instWord/g_slotBase 可能残留导致 PS 读错槽位	unit_11 L132 / L22-30
FINDING	GS 异步仲裁队列软上限默认 8MB（PS2X_GS_QUEUE_MB），谓词 queuedBytes<cap 不拦截单包超限；cvIdle 通知条件 idleWaiters&&(ticketWaiters||q.empty||≤3/4 cap) 存在通知饥饿窗口；批取出每批最多 64 包，合并块上限 64 KiB，缓冲池上限 64 MiB（桶 256B–1MiB）	unit_11 L1529 / L1539 / L2084-2092
FINDING	前端 SubmitRun 停表区间（8549→8553）含 zpktFlush/splitRunSubmit 两个诊断钩子；g_gqDraws 累加的是图元数 m_runPrims.size() 而非驱动绘制调用数；build 计时在 lean 模式跳过，build_ms=0 不代表无耗时	unit_11 L1489-1502
FINDING	VIF0 UNPACK 写入门禁 ps2_vif1_interpreter.cpp:807 要求 vl==0；vl≠0 整条写分支跳过但 843 仍消耗源字节；无 USN 零/符号扩展；STMASK 未参与写入选定；打包布局按 4 字节 stride 取组件错位；VIF0 游戏命中状态标「未验证」，无运行时探针	unit_11 L3336-3342 / L3347-3353
FINDING	四线程身份：Vif1Worker(memory 1059)、Dma1Copier(1203)、GsWorker(arbiter 298)、GameThread(runtime 9234)；g_waitTicks[0]=vif1_fence、[1]=vif1_enqueue、[2]=gs_fence、[3]=gs_backpressure、[4]=vif1_worker_busy、[6]=vif1_worker_idle；跨线程时间不可相加，busy 不证明 GPU 满载；gs_backpressure 生产者归属待核实	unit_11 L3357-3367
FINDING	HW-B3-01 FLUSHE/FLUSH/FLUSHA 两处分派仅探针后 continue，无等待 VU 微程序结束/PATH 排空/同步（条文双来源确认缺失，命中未验证，风险中）；HW-B3-02 VIF1 通用循环 PROTECT/CONST 槽仍无条件推进源指针（cl<wl 口径待 oracle，中）	unit_11 L4269-4310 / L4745-4786
FINDING	HW-B3-03 定性被 §11.1 反转：VI 硬件为 16 位×16（PS2Tek+官方手册双来源），16 位截断方向正确，降级低·待核；旧档"32 位高 16 位丢失"前提撤销；HW-B3-07 VIF0 读取从未赋值的 tops（恒 0），TOPS 叠加为 VIF1 口径误植死代码，条文闭合	unit_11 L4312-4332 / L4441-4464 / L5104-5131
FINDING	B4 基线：父仓 HEAD cb0e586a… 17 状态行（6 M+11 ??），子模块 4a2cbbb… 27 行；ctest -N Total Tests: 0 仅表示未注册测试；两个既有 IOP 测试 exe 构建来源与当前源码一致性未独立核实，运行结果不能证明当前 JALR 源码通过；B4 范围 4+4+57+4=69 文件，ps2xIOP/tests/** 5 个测试源归 B5	unit_11 L5276-5331 / L5534-5537
FINDING	B4 问题02 IOP JALR 144-151 先锁存旧 rs 再写 rd、零寄存器 reg==0 丢弃，已落盘；问题03 EeScheduler 析构 443-447 仅 requestStop 无 join/排空；PresentLatchWorker 2798 刻意泄漏 new、2816-2836 detached 无线程退出标志、GS*gs 裸指针每次覆盖，存在悬空引用/重置竞态可能（静态推断，未实跑复现）	unit_11 L6007-6018 / L6037-6057
FINDING	B4 问题12/13/14：new_fps 计锁存可见新帧/生产者 kicks，不是成功呈现次数；长帧 [ft] 长停顿保留无 ≥1000ms 过滤、末尾未完成区间未必入样；[gt] swapchain 文案写死 raylib_gl/no VkSwapchainKHR/present_mode=n/a；异步后端样本空时 gs_ms=0 不能读作空闲；探针脚本 test_frame_accounting.py 曾调用 MSVC 编译运行，违反 G1 严禁编译承诺，结果已从放行依据剔除	unit_11 L6071-6100
FINDING	B4 问题04 DiagSampler fps 直接取窗口帧数未除以实际秒数，xgkick/mpg/unk_op/unsupp_gs 四字段恒写 0 未接计数器；问题11 vif1_fence(EE) 等待含 worker 占用却整体记 EE，跨线程不可加；问题19 run.ps1 默认 ELF SCUS_975.01 与实际亚洲版 SCAJ_201.44 不符，Kill(bool) 重载 PS5.1 无、异常静默吞掉、退出码不回传；问题27/28 DX11 脚本仍带 VK_ICD_FILENAMES 与 PATH 前置耦合，两 bat 无 setlocal 不回滚；main.cpp:229-241 未 getenv PS2X_DEFAULT_BOOT_ELF（仅读编译宏），与脚本设置矛盾	unit_11 L6110-6155
FINDING	归档段另含回放/基准证据：gsq33-window 等区间测量、zpkt image⊆zero 占比 79.6%；B5 范围 ps2xIOP/tests/** 5 个测试源不在本步；本步全程 G1 只读约束：不改源码/CMake/脚本/测试/配置、不翻默认开关、不编译、不启动 ps2EntryRunner.exe、不 git 变更	unit_11 L2204-2240 / L6350-6353
ROW	095	zhz3项目完整技术档案.md	665606	yes	第7段：zhz3 项目诊断归档，覆盖 DX11 后端 RING/实例化 SRV 缓冲与槽位回绕、B2 前端 GS 异步仲裁队列与帧计时口径、B3 VIF0/VIF1/VU 指令缺口（UNPACK 门禁、FLUSH 未排空、16 位截断、tops 死代码）、B4 IOP JALR/调度器生命周期/可观测性/启动脚本问题，以及 v1–v5 提示词与 Gemini 双通道裁决回执
SUMMARY	unit_11	665606/665606	1	6844/6844

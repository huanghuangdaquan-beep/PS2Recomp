# unit_08 · entries 095-095 · 1 entries · 665943 bytes

FINDING	Vulkan 后端 RD72 等阶段：GS Vulkan 后端需 VK_EXT_fragment_shader_interlock，是 AMD iGPU / 移动平台可移植性风险；SDL3 模式无窗口缩放/全屏/纵横比选项，present 为 FIFO	displayed lines 21-28
FINDING	性能剖面：IPC 2.35、分支误预测 0.56%、L1D miss 1.4%，瓶颈是指令膨胀（1 条 MIPS 编译成 15–30+ x86 指令）；523MB 二进制对应每条 4 字节 MIPS 约 500 字节主机码；目标缩到 30–60MB	lines 79-83, 190-196
FINDING	编译链建议：MSVC 对超大自动生成函数放弃寄存器分配，建议换 clang-cl，常规输出快 1.5–2x；CFG(/guard:cf)、/Qspectre、/GS、/RTC 均有额外开销；Hyper-V/VBS/HVCI 内存完整性可损失 5–10%	lines 63-68, 198-203
FINDING	商店场景与 PCSX2 对比（2026-11-02，shop 20s 窗口）：我们 82.8–86.7 CPU-ms/帧、3.56 核忙、41–43 fps；PCSX2 24.8–25.1 ms、1.49–1.51 核、60 fps；我们约 3.4x PCSX2，Present+主循环约 22ms/帧是 PCSX2 没有的部分	lines 711-731
FINDING	RTT 方案（GL FBO 取代 Vulkan GS readback）：studio_b 8400 prims/帧走 Vulkan GS 后端、约 37 次 flush/帧（每次 submit+fence ~0.4ms）= ~14ms，GsWorker 96% 忙；验收目标 studio_b >=57fps、GsWorker <8ms；已否决 bulk decode RD73/RD74、async readback、sync 合并 RD76（43→31fps）	lines 1042-1047
FINDING	Release1 阻断项 B5 过渡提前结束根因：同步 sceSifCallRpc 被 HLE 立即返回，主线程不停 tick；PCSX2 白屏保持期间 TID1 WaitSema(10)、TID2 等信号量、TID3/4 SleepThread，我们缺对应的 stage-loader 线程；T3 开关 PS2X_RPC_BLOCK=1（默认关）	lines 1244-1255
FINDING	B2 网格爆炸根因线索：VU1 clip 输入顶点近 FLT_MAX（PS2 除零→±FLT_MAX，PCSX2 也有），我们 IEEE 算术 (v1-v0) 溢出 Inf、t*Inf(t=0)=NaN→输出全零巨三角；真机 VU 饱和到 ±FLT_MAX 不产 Inf/NaN；M10 饱和 clip 算术把坏输出从 ~100k/run 降到 0–2k	lines 1265-1272
FINDING	EE FPU  rounding 审计：PCSX2 规则 add/sub 有效加截断、有效减就近、mul 截断、div/sqrt 就近、rsqrt 先截断根再截断除；我们主机 RTZ 一律截断，sub 30/64、div 29/64、sqrt 24/64 差 1 ulp；修复在 ps2_runtime_macros.h（头文件→全量重建）	lines 1328-1331
FINDING	VU1 HLE 清单（image 86503d39，tools/vu1gen 生成）：32 个候选入口共 1093 指令对，已实现 13（167 对）、缺失 19（926 对）；主处理器 1EE0 蒙皮占 ~34.6% 周期，2440 刚体次之，2900 裁剪第三；5 个 handler 200 条记录共 50,100 条浮点存储全部核对 0 失配，周期公式 2+9n 等已 VERIFIED	lines 4939-4946, 5419-5456, 5468-5503
FINDING	Enhanced 渲染器任务报告 T1–T21 落地清单：灯具类型/动画/附着物体/克隆件、辉光/轮廓光、体积云、水面涟漪与 3 级 Tessendorf FFT 大洋、体积雾、天气（晴云雨风暴雨）、雪地沙地脚印高度场、SSR 光泽遮罩、昼夜时间系统；默认 OFF，参数走分区 ini + F1 面板	lines 6157-6732
FINDING	任务规格谱系：FR1–FR7 单函数/整帧回放 harness（PCSX2 RAM 镜像对比、调度器/定时器/DMA 绕过）；FG1–FG10c 帧插值探针（批次匹配、状态缓存、replay 缓存、draw 分桶）；M1–M14 算术与尖刺探针（FPU/VU0/VU1 watch、clipPolygon 坏点转储、16 位 XY 包裹）；PA1–PA1d 暂停帧边界死锁；CULL1–5 视锥/LOD/部件盒探针；IP1/IP2/IPU1 选关预览 IPU 解码；FSR1/FSR2 FSR 帧生成	lines 6744-8294
FINDING	已知未决缺陷链：尖刺多边形源自 clipPolygon 输出全零顶点（M8/M9/M10/M11/M12，FIX-M10 饱和算术、FIX-M12 在顶点 shader 做 12.4 包裹）；爆炸网格对象矩阵 X 平移被污染到 1e12–1e14（M5/M6 找 EE 写入者）；暂停菜单黑屏因边界记录 EMA/minGap 死锁，3070/3075 翻转被拒（PA1d 修复）	lines 8161-8294

SUMMARY	本片段为 #095《zhz3项目完整技术档案.md》第 4 段（共 33 段），打包的是《捉猴啦 3》PS2 重编译项目（ApeEscape3_Recomp，SCUS_975.01）的中段技术档案：(A) 性能与架构：IPC/指令膨胀/编译链分析、商店/PCSX2 对比基线、RTT 与直接渲染路径方案、再生流程与重编译函数规模；(B) VU1 HLE：主镜像 86503d39 的 32 个 handler 闭环公式、存储/周期核对、灯光/蒙皮/刚体/裁剪数据内存布局与光照现状；(C) Enhanced 渲染器 T1–T21 已交付特效（灯具/辉光/云/水/雾/天气/脚印/反射/克隆/昼夜）；(D) 大批探针与修复任务规格：FR 回放、FG 插值、M 算术尖刺、PA 暂停帧切、CULL 视锥、IP 选关 IPU、FSR 帧生成；核心未决问题是 clipPolygon 尖刺、EE 侧脏浮点写入与暂停边界死锁。

ROW	095	zhz3项目完整技术档案.md	665943	yes	第4段：捉猴啦3 PS2 重编译项目中段档案：性能基线与编译链分析、VU1 HLE handler 闭环公式与数据布局、Enhanced 渲染器 T1–T21 特效清单、FR/FG/M/PA/CULL/IP/FSR 探针修复任务规格，核心未决为 clipPolygon 尖刺、EE 脏浮点写入与暂停帧边界死锁

START	unit_21	2026-12-20 18:33:18
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	86983-87342	ok	C1红队第9轮G2/C1预审与终审归档：G1.5谓词静态核对、240s实跑覆盖率96.72%、R9-2环形上传门禁复审、M2设计预审
DOC	_diag/r9_g2_c1_review_g1.md	86983-87342	C1红队预审/终审：G1.5 w2_alpha覆盖率96.72%，resolve条件放行，F2 atst7异常复现，R9-2六条硬门禁与M2设计坑(A/B)归档
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	87343-87392	ok	B2 PS2X_GS_SKIP_SCISSOR 静审呈批：静态PASS，P2 NaN守卫加固，G3像素零差异+skipped≤scissorEmpty验收口径
DOC	_diag/r9_g2_c1_skipscissor_prompt.md	87343-87392	C1呈批B2裁剪跳过开关：默认关/早退位置/记账镜像/真实顶点数逐条原行证据；NaN哨兵在全批NaN时会误跳，定点域不可达
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	87393-87420	ok	总指挥对SKIP_SCISSOR静审的裁定回执：批准静态PASS，NaN守卫搭车PERSIST_RUN补，G3不带COMPARE做像素比对
DOC	_diag/r9_g2_c1_skipscissor_reply.md	87393-87420	总指挥回执：Q1批准静态PASS+P2加固，Q2方案①补isfinite守卫零编译轮次，Q3全票批准像素比对+skipped≤scissorEmpty闭环
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	87421-87653	ok	W10报告：电影缺失/黑屏攻坚，VFI路径解析与游戏侧movie路径审计，定位g/前缀为debug/截尾残尾
DOC	_diag/w10_report.md	87421-87653	Asia ELF电影格式串debug/%s/movie/new_%s.str(0x5945F8)；g/是debug/砍掉debu的残尾；VfiArchive.find()无前缀重写，最小修复在find()补全或RPC.cpp:2618偏移探测
FINDING	Asia ELF电影路径格式串为 debug/%s/movie/new_%s.str（文件偏移0x5945F8/VA 0x6935F8）；日志里的 g/ 是 debug/ 被截掉前4字符 debu 的残尾，非区域前缀；VfiArchive::find() 回退链为直接匹配→.sz→去.sz→basename，normalizeGamePath 只小写化/反斜杠/去前缀/去;1，无 debug↔g 重写或别名表	zhz3项目完整技术档案.md:87439,87461-87483,87520-87528
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	87654-87910	ok	W11报告：电影黑屏后游戏侧降级路径分析，stall采样为通道表更新+睡眠非电影FSM，方案A首选VFI层g/→debug/别名
DOC	_diag/w11_report.md	87654-87910	Open失败后无后续CID1请求，主循环停睡眠；首选VFI find()/findDir()加g/hk/movie→debug/hk/movie定向别名；PS2X_MOVIE_FALLBACK被ae3IsUs门控亚版不装hook
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	87911-88119	ok	W12报告：SG2 HLE一次性注册评估+黑屏期运行行为；HLE表只插不删且无条件覆盖IOP结果，黑屏为游戏逻辑等待态非渲染崩溃
DOC	_diag/w12_report.md	87911-88119	SG2 sid 0x11223344：initRpcHleServices在IRX加载前，HLE条目永不erase，SifCallRpc HLE分支不查iopResult.handled；最小改法RPC.cpp:1992加!iopResult.handled守卫
FINDING	SG2 HLE 覆盖风险：RPC.cpp:1992-2018 的 HLE 分支不检查 iopResult.handled 就无条件执行，随后又发一次完成信号量（IOP 在 1964-1972 已发）；最小改法 A 是 1992 行加 !iopResult.handled 守卫，信号量补 !signalCompletion&&!signalNowaitCompletion 条件；全仓 HLE 条目只插不删（无 erase）	zhz3项目完整技术档案.md:87928,87979-87985
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	88120-88632	ok	W1文档对照审计：战神PC移植技术详解×DX11呈现层，修复6条失败路径缺陷，落地标题栏+失败文件+可选模态框的renderer failure notice
DOC	_diag/w1_doc.md	88120-88632	DX11 present四态机Never/Ok/PermanentFail/TransientFail；新增PS2X_DX11_FAIL_TEST=init|shader钩子；PS2X_NOFRAME_MAGENTA=1才洋红；GS未知PSM哨兵0xFFFF00FF在gs_backend:382/480/520
FINDING	DX11 呈现层四态机 Never/Ok/PermanentFail/TransientFail；releaseAll()逆序释放COM；ps2xRendererFailureNotice(stage,detail) 标题栏锁存 rendererFailureLatched 抑制周期FPS刷新，写CWD renderer_failure.txt，PS2X_RENDERER_FAIL_MSGBOX=1 才弹模态框；GS 未知PSM洋红哨兵 0xFFFF00FF 位于 gs_backend:382/480/520；PS2X_DX11_FAIL_TEST=init|shader 强制失败钩子	zhz3项目完整技术档案.md:88277-88281,88242-88248,88572-88596,88602-88616
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	88633-88846	ok	W1呈现管线组报告：DX11紫屏排查，呈现代码不合成洋红，根因在上游未latch帧/未知PSM哨兵；修复UV裁剪/letterbox/上传时序/resize失败重试
DOC	_diag/w1_report.md	88633-88846	洋红兜底点ps2_runtime.cpp:1968-1999整屏填255,0,255,255；哨兵0xFFFF00FF分布gs_backend:382/480/520、cpu_backend:2181/2239/3582、gs_draw.frag:96/193/233；aspect模式2=16:9/3=1.6/4=源比例
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	88847-89330	ok	W2对照报告：战神文档×ps2_dx11_gs_backend.cpp；补设备丢失sticky锁存、强制失败钩子、初始化COM泄漏修复与RAII守卫
DOC	_diag/w2_doc.md	88847-89330	DX GS后端latchDeviceRemoved()在Present/读回失败锁存降级CPU不重建；FL列表含10.x但shader硬编码SM5.0+PS UAV；PS2X_GS_FAIL_TEST=context|shaders；releaseDx11Ctx逆序释放
FINDING	FL 列表 :947 含 11_1/11_0/10_1/10_0，但 VS/PS 硬编码 SM5.0（vs_5_0 :966、ps_5_0 :973）且 PS 经 UAV 写 VRAM（:988-991，u0 绑定 :1684）；FL10.x 设备能建设备却建不成 shader，SM4.0 不支持 PS UAV；releaseDx11Ctx() :923-944 按 staging→SRV/buffer→UAV/VRAM→PS/VS→context→device 逆序 Release，DxBlob RAII :948-962 托管 VS/PS/err blob，DxInitGuard :964-972 early return 自动 release	zhz3项目完整技术档案.md:89018-89024,89260-89269
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	89331-89502	ok	W2报告：DX11 GS光栅后端紫屏根因排查，结论为无整屏洋红功能根因，PSM覆盖完整，问题在上游EE未出帧；清理死三元+空帧/回退节流诊断
DOC	_diag/w2_report.md	89331-89502	页表偏移C32=0/Z32=65536/C16=131072/C16S=262144/Z16=393216/Z16S=524288/P8=655360/P4=917504；Y翻转1-y/1024；pushGpu 8KB页上传/pullGpu只拷标记页；COMPARE门控PS2X_GS_COMPARE=1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	89503-90088	ok	W3对照审计：GS前端+CPU后端呈现帧生产链，13项逐条排除紫屏根因，回填gs-cpu/gs-display/gs-backend失败通知接入点
DOC	_diag/w3_doc.md	89503-90088	后端选择DX11→VK→CPU；显示解码fbp=&0x1FF/fbw=(>>9)&0x3F/psm=(>>15)&0x1F；无有效显示CPU Present返回空帧；接管模式:3000无条件hasFrame=true但像素空，RD=0不激活
FINDING	寄存器探针读错页：0x12001000 是 CSR/IMR 页（ps2_memory.cpp:225-273），DISPFB1/DISPLAY1 实际在 0x12000000+0x70/0x80/0x90/0xA0；旧 bq 探针读 CSR 页，display 为空不能证明 guest 未配显示；GS 寄存器映射 ps2_memory.cpp:245-260：DISPFB1=0x70、DISPLAY1=0x80、DISPFB2=0x90、DISPLAY2=0xA0、BGCOLOR=0xE0	zhz3项目完整技术档案.md:89757,90024,90154-90155
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	90089-90261	ok	W3报告：GS前端+CPU后端呈现帧生产链审计，排除copy越界/通道颠倒/竞态，定位bq探针读错GS寄存器页，RD空帧分支当前不激活
DOC	_diag/w3_report.md	90089-90261	DISPFB1=0x70/DISPLAY1=0x80/DISPFB2=0x90/DISPLAY2=0xA0/BGCOLOR=0xE0；bq探针误用0x12001000(CSR页)应为0x12000000；rgbaOk仅判LastFrameRgba非空，兜底帧也算；seq仅hasFrame自增
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	90262-90623	ok	W4对照报告：运行时帧供给与回退路径12项对照；整屏洋红改黑/保留帧，seq延迟提交，无帧达阈值120次/2000ms触发失败通知
DOC	_diag/w4_doc.md	90262-90623	ps2x_dx11_present_active()只看env不看g_p.ok；FXC/level-hold:10419/10471按env短路；无帧通知no-present-frame阈值≥120或≥2000ms；原因四类empty-no-latched/zero-dim/oversize/row-bounds
FINDING	W4 第三轮无帧通知：static s_consecutiveNoFrame/s_noticeFiredForStreak/s_firstFailWall（ps2_runtime.cpp:1984-1986）；阈值连续失败≥120 或墙钟≥2000ms（OR）且本段未通知时调 ps2xRendererFailureNotice(no-present-frame,...)（:2012-2027）；成功 copy 后 :2125-2127 清零重新武装；ps2x_dx11_present_active()（ps2_dx11_present.cpp:494-502）只读 PS2X_DX11 env 不反映 g_p.ok，永久失败后仍返回1	zhz3项目完整技术档案.md:90593-90606,90331-90353
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	90624-90779	ok	W4最终版报告：洋红唯一整屏来源=运行时失败兜底，seq延迟提交+黑帧保留；PS2X_MOVIE_FALLBACK与电影场景状态取证
DOC	_diag/w4_report.md	90624-90779	ps2xSdlUploadFrame全工程仅两处(失败兜底/正常上传)；s_uploadBuffer 640×512(:1826)始终全画布上传(:2277)；DX11 UV裁剪:600-607/648-650/671；vblank latch EeScheduler.cpp:2847-2880
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	90780-91051	ok	W5定时器链表报告：sub_00439100定时器链表编程器反编译级分析，退出停滞三条件A/B/C取证
DOC	_diag/w5_report.md	90780-91051	退出条件A=Timer2中断持续产生派发(advanceEeTimers:1508-1592/dispatchIrq(11) EeScheduler:963,2565-2573)；条件B=0x71903C握手标志被置位(setter 431210无直接jal)；条件C=FC不长期卡>=0
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	91052-91394	ok	W6 EE Timer2/中断投递链路取证：COMP写不清EQUF；软件handler直派与真实INTC/COP0异常向量存在缺口；entry_438d10 Status掩码分析
DOC	_diag/w6_report.md	91052-91394	掩码0xFF57FFFF清bit19/21/23(0x00A80000)保留EIE/IM2/ERL/IE；根因排序1探针旁路2 INTC/COP0缺口3 COMP/EQUF语义4周期记账；已排除HOLD过滤/CUE复位/W1C
FINDING	中断派发缺口：定时器路径不写 INTC_STAT 0x1000F000/INTC_MASK 0x1000F010；dispatchIrq 过滤软件维护 m_enabledIntcMask+已注册 handler（EeScheduler.cpp:2021-2038）；直派构造 GuestInvocationKind::Interrupt、PC=handler（:2064-2074），不写 COP0 Cause IP2、不切真实向量 0x80000200、不检查 Status.IE/EIE；直接写 INTC_MASK MMIO 不同步 m_enabledIntcMask；Timer2 基址 0x10001000（ps2_memory.cpp:320-325），偏移 COUNT=0x00/MODE=0x10/COMPARE=0x20/HOLD=0x30	zhz3项目完整技术档案.md:91286-91320,91520-91522
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	91395-91608	ok	W7 EE/boot停滞取证：write128缺GS分支为已证实BUG，kseg1别名0xB2000000隐患，探针错页修复
DOC	_diag/w7_report.md	91395-91608	write128修复建议：对齐检查后加isGsPrivReg分支，128-bit只取低64位高64忽略，CSR走原子；入口先Ps2PhysicalAddress()归一化覆盖0xB2别名；探针diff 0x12001000→0x12000000
FINDING	已证实 BUG：write128 对 0x12000000 段无 isGsPrivReg/gsRegPtr/CSR 分支，IO 兜底 isIoRegister 与 GS 区间不相交，函数直接返回、128-bit GS 写静默丢弃（无异常/计数/日志）；PS2_GS_BASE=0x12000000、PRIV_REG_SIZE=0x2000（ps2_memory.h:48-50）；kseg1 uncached 别名 0xB2000000 在地址翻译之前判定，isGsPrivReg 只比裸地址不识别别名，建议入口先 Ps2PhysicalAddress() 归一化（ps2_address.h:39-42）	zhz3项目完整技术档案.md:91412,91429-91473,91493-91505
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	91609-91768	ok	W8 EE/boot停滞只读日志重建：IOP握手后紧凑自旋，kicks全程0，ee_ms约48%占用
DOC	_diag/w8_report.md	91609-91768	停滞形态：EE握手后约48%占用紧凑自旋，GS零kick/图元/像素，dispfb=0x1400 display垃圾值；fns固定0x4311f8/0x438da0/0x439100(SetNextComp)/0x438d90；15:22最早运行即存在
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	91769-92053	ok	W9 ISO资源盘点：电影文件真实存在，路径偏移4字节假象；ISO9660/VFI结构与45个.str清单
DOC	_diag/w9_report.md	91769-92053	电影debug/hk/movie/new_dolby_pl2.str LSN301939 1,968,128B；VFI 266目录3997文件无g目录；RPC.cpp:2618 Open用src+0x20跳过debu，探针:2550 opcode0x03用0x1C两处不一致
FINDING	字节级证据：请求 srcExtra=0x009c4220 size=64 op=0x3 slot=0x007204bc seq=110；偏移0x1C起 ASCII debug/hk/movie/new_dolby_pl2.str\0，0x20起 g/hk/movie/...；RPC.cpp:2618 case0x03 Open src+0x20→2621 find→2624 NOT FOUND；探针 :2550 opcode==0x03?0x1C:0x20；两处偏移不一致是电影找不到的直接诱因；本盘只有 debug/hk、无 debug/us，w10/w12 把电影映射 debug/us 建议在本亚版不成立	zhz3项目完整技术档案.md:91987-92013,92025
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	92054-92268	ok	增强图形Stage1计划：原始/增强开关、相机矩阵与深度、per-level配置、分级/泛光/雾/AO/DOF/光束十任务
DOC	ApeEscape3_Recomp/docs/superpowers/plans/2026-11-27-enhanced-graphics-stage1.md	92054-92268	Enhanced仅Vulkan；RdEnhanceFrame含vpScaleZ/vpOffsetZ/camera[16]/cameraValid/gsToClip[16]；ps2xEnhanceOn/SetOn(PS2X_ENHANCED默认0)；ps2xEnhanceApply在世界与HUD间；profile顺序内置→default.ini→level.ini→stage.ini
FINDING	Stage1 路线：Enhanced 仅 Vulkan；ps2xRdPublishCamera(const float rows[16]) 取自 VU memory 998..1001（对象矩阵 978..981）；ps2xEnhanceApply 在世界几何与 HUD 之间；profile 顺序内置→default.ini→<level>.ini→<stage>.ini；PS2X_ENHANCED 默认0；预算每帧最忙线程额外最多约1ms；PS2X_ENH_DEBUG=depth|grid，PS2X_ENH_VERIFY=1 每60帧前后读目标日志 [enh] verify maxdiff	zhz3项目完整技术档案.md:92109-92121,92160-92165,92143-92146,92152
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	92269-92465	ok	Scenery Shadows计划：纯解码器+独立线程服务+Vulkan调试线/太阳深度图；SA解码服务/SB调试视图/SC太阳阴影/SD隐藏游戏阴影覆盖层四任务
DOC	ApeEscape3_Recomp/docs/superpowers/plans/2026-11-28-scenery-shadows.md	92269-92465	rd_scenery_decode.h/.cpp无Vulkan包含；rdSceneryDecode(false=无piece)；ps2xSceneryTick每present；layoutHash/matrixHash变才重发布；4096深度图正交；kage模型跳过规则三条件全满足
FINDING	解码器记录规则：记录 0x700000..0x1200000 每16字节，count+0x40 为1..6、LOD指针+0x3C；保留字节+0x32==1 且 radius(float+0xCC)≤2000，仅第一LOD；VU 位置地址 0x1DC..0x22B；两次扫描 layoutHash 相等才接受；SC 太阳阴影 4096×4096 正交深度图；测试基线 castle_a pieces=26 triangles=28260、beach2 pieces=45 triangles=24962	zhz3项目完整技术档案.md:92351-92358,92369-92378,92385-92386
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	92466-92533	ok	True Darkness计划：emitter pick工具模式/emitter表/灯架模板/中性基色/灯墙阴影/角色阴影
DOC	ApeEscape3_Recomp/docs/superpowers/plans/2026-12-05-true-darkness.md	92466-92533	T113工具模式(None/Lamps/Fog/Grass/Beam/Emitter pick)；T115 emitter表纹理+model为键跨区保存；T117 dark.flatten(0..1)；T118 dark.shadows(1)入ps2xLevelHoldQueryReady；T119 dark.charlamps(3)最近2-3灯
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	92534-92988	ok	Enhanced Graphics设计：三阶段路线A/B/C、已知GEO1度量、约束与后续日月/阳光/大气/自由相机/放置灯/草/雾/bounce/浮雕/DOF/水方案
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-11-27-enhanced-graphics-design.md	92534-92988	选方案C(整级固定scenery)按A/B/C顺序；GEO1全帧一VP矩阵VU1 998..1001、对象矩阵978..981、约3700 draw/59500点；Enhanced仅Vulkan；含草/雾/bounce/浮雕/DOF/水全部追加决策
FINDING	设计已知度量（castle 一帧 GEO1）：全帧一视图投影矩阵（VU1 998..1001），对象矩阵独立 978..981；约3700 draw、59500点；方案对比 A 成品图+深度+相机 / B 加世界位置法线 / C B+整级固定 scenery，选 C 按 A/B/C 顺序；testFrustumAabb sub_003BA898；自由相机 hook 视图矩阵构建器 0x406558（从 0x359EF8 调用，golden_pcsx2.md s33）；放置灯每区最多32、<stage>.lights.ini	zhz3项目完整技术档案.md:92581-92599,92605-92624,92704-92753
FINDING	后续视觉方案决策：草为 GPU 实例化曲叶，草地色取所生三角形纹理而非屏幕采样（beach 快照 293/293 批次按名+id 匹配）；体积雾一个 3D 网格；bounce 光烘焙（Step1 bake 5.2s/29680 probes）；表面浮雕 step2 后 PARKED（关卡纹理分辨率极低）；DOF 用 circle-of-confusion gather blur；水方案替换游戏水（Mario Sunshine 风，beach 海床 sea_a_base y-208 有三角缺口需周围补洞）；scenery-shadows 为 stage3 首个可构建部分，角色/移动物体投影不在本部分，游戏 blob 阴影保留	zhz3项目完整技术档案.md:92853-92879,92933-92942,92967-92979,93049-93056
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	92989-93030	ok	宽屏选关设计：4:3 carousel 在宽屏多显关卡，方案A让游戏画更多条目
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-11-27-level-select-widescreen-design.md	92989-93030	选关为4:3绘制carousel；宽屏区域居中最宽16:9多显图标；方案A让游戏画更多条目(选)，B同条目宽间距兜底，纯渲染器重排放弃；验证leveselect.padrec 4:3/16:9/ultrawide
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	93031-93167	ok	scenery-shadows设计草案：方案A阴影图/角色阴影/远近双图；失败标准与风险开放项
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-11-28-scenery-shadows-design.md	93031-93167	方案A太阳阴影图(选)；记录+0x32==1半径≤2000仅第一LOD；两扫描一致才接受；角色阴影复用姿势三角形；远近双图近500单位四倍锐/远图整级；未证三角形集完整与仅角色用此路径
FINDING	远近 scenery 图（2026-11-29）：单图 2000 单位宽留远景未照亮、边缘随玩家移动近边锯齿；换两图——近图 500 单位宽相机前方四倍锐，远图适配整级仅关卡/太阳变化重绘；角色阴影复用游戏每帧姿势三角形，世界位置=inverse(camera)*point，三角形每帧画进相机旁第二小太阳图合并；失败标准含阴影滑动/游动/相机转 pop、锯齿块边、亮面条纹自阴影、进区卡顿、不存在物体投实影	zhz3项目完整技术档案.md:93145-93164,93063-93077
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	93168-93186	ok	effects-ready设计：加载屏早建+冻结兜底，PS2X_READY_LOG=1 测量各就绪点
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-12-04-effects-ready-design.md	93168-93186	非加快加载；加载屏期间早期构建(C)，未就绪首帧前冻结(B)保加载图，安全超时约5s；PS2X_READY_LOG=1测量改名/数据稳定/首3D帧/各特效就绪/原海移除
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	93187-93281	ok	true-darkness设计：灯表/三步骤/验收；emitter 原生发光模型与每灯阴影图方案
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-12-05-true-darkness-design.md	93187-93281	emitter表键纹理+必要时模型自发光；方案A每灯阴影图(选)，拒B屏幕空间/C预计算体积；Step1暗剪影中性色→Step2墙阴影入就绪列表→Step3角色阴影；每区最多32灯，GPU约2ms目标
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	93282-93317	ok	F1面板布局与控制器选择设计：删未用调试标签，手柄选 Auto/特定 pad/None，键盘始终伴随
DOC	ApeEscape3_Recomp/docs/superpowers/specs/2026-12-07-f1-panel-and-controllers-design.md	93282-93317	标签 Display/Controllers/Graphics tools/Debug；移除CPU寄存器/Memory/GS/DMA-IO/Kernel/IOP-SIF/RPC History；手柄选Auto/特定pad/None，键盘不列始终伴随；非目标raylib前端/重映射/双人/震动
SUMMARY	unit_21	517486/522537	28
END	unit_21	2026-12-20 18:47:20

START	unit_14	2026-12-20
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35922-35972	ok	B1 G1 Step1 通道自检/范围登记 prompt：基线哈希、台账项 06/07/08/09/RING/M2、只读纪律
DOC	_diag/r10_b1_g1-s1_prompt.md	35922-35972	B1 战区范围登记：主后端 cpp 272023B(SHA 4E68912DA082)、exe 173209600B、ctest 0、台账项与写权分级
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	35973-36010	ok	attempt1 Gemini 回执：通过放行，但指出 M 项计数笔误、共享头写权约束、证据三层分离
DOC	_diag/r10_b1_g1-s1_reply_attempt1_gemini.md	35973-36010	Gemini 4 Neon 裁定通过 Step2；纠偏：6 个 M+11 个 ??、共享头跨区影响、RING/M2 红线核查
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36011-36041	ok	attempt1 GPT 回执：暂不放行，要求补齐本步双通道有效回执、收紧共享头写权、区分登记与独立验证
DOC	_diag/r10_b1_g1-s1_reply_attempt1_gpt.md	36011-36041	GPT-6.1 Terra 暂不放行；须两通道本步回执均明确通过，G0 回执不能代替
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36042-36049	ok	attempt2 Gemini 回执：TLS 握手失败，身份无效（1 行错误）
DOC	_diag/r10_b1_g1-s1_reply_attempt2_gemini.md	36042-36049	curl (35) schannel SSL/TLS handshake failed，会话解析失败
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36050-36087	ok	attempt2 GPT 回执：返工后范围原则通过但仍暂不放行，要求补齐本步两通道回执与完整路径
DOC	_diag/r10_b1_g1-s1_reply_attempt2_gpt.md	36050-36087	GPT 复核计数/共享头/证据分层方向正确；放行前须逐字读取本步 Gemini 原文与 GPT JSON
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36088-36131	ok	正式 Gemini 回执：通过放行 Step2，5 项返工纠偏核验落实，附 RING/M2 附加条件
DOC	_diag/r10_b1_g1-s1_reply_gemini.md	36088-36131	Gemini 裁定通过；Step2 源码定位须基于当前 4E68912DA082 重锚，RING 论证回绕/对齐/覆盖/WRITE_NO_OVERWRITE
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36132-36157	ok	正式 GPT 回执：对/通过同意放行，但指出排外清单 4 个后端文件路径仍只写文件名需补全
DOC	_diag/r10_b1_g1-s1_reply_gpt.md	36132-36157	GPT-6.1 Terra 裁决通过；G1 只读，测试规格交 B5；未直接复测 Windows 工程
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36158-36251	ok	B1 G1-S1 报告：基线实测表、文件写权分级、双通道身份核验、3 次提交历史与附加条件落实
DOC	_diag/r10_b1_g1-s1_report.md	36158-36251	Step1 双通道均通过；6M+11?? 脏文件、exe SHA F4844031E6BF、RING 回绕/对齐/设备丢失、M2 保序回退 UAV 红线
FINDING	DX11 主后端实现文件 ps2_dx11_gs_backend.cpp 实测 272023 字节、SHA256 前缀 4E68912DA082；ps2EntryRunner.exe 173209600 字节、SHA 前缀 F4844031E6BF；ctest -N 为 Total Tests: 0（测试注册归 B5）	zhz3项目完整技术档案.md 35942-35943, 36176-36177
FINDING	RING 批次台账：PS2X_DX11_RING 默认关、需同时 RUNBATCH=1；历史抽查值 32MiB / 16–64MiB / kPrimBytes=320B，均标待核验；须论证回绕、对齐、GPU 未完成读取覆盖、WRITE_NO_OVERWRITE 安全、设备丢失路径	zhz3项目完整技术档案.md 35960, 36233
FINDING	M2 rev2 HW_RT 设计尚未编码、默认关；红线：未证安全状态(含 ZMSK=0)保序回退 UAV、禁 DepthEnable=TRUE 配常数 z=0 冒充深度测试、禁边际概率相乘充当联合覆盖率	zhz3项目完整技术档案.md 35961, 36234
FINDING	台账 06：bbox 相交即拆批，avgBatch≈1.044（历史日志口径待核验）；08：非批处理 Draw(4,count) 第二参语义，报告记录已修 Draw(4,0) 待核验	zhz3项目完整技术档案.md 35956-35958
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36252-36320	ok	scope 范围登记：基线命令输出、5 个文件写权分级、台账 06-09/RING/M2 待核验、G0 回执背景；含两份重复副本登记(s2_evidence/s2_prompt)
DOC	_diag/r10_b1_g1-s1_scope.md	36252-36309	范围登记基线：HEAD cb0e586a、exe SHA F4844031E6BF、ctest 0、主后端 cpp 272023B、排外 B2/B3/其他后端清单
DOC	_diag/r10_b1_g1-s2_evidence.md	36311-36314	与 r10_attach 副本逐字节一致，重复收录不重复展开（SHA 1a100987...）
DOC	_diag/r10_b1_g1-s2_prompt.md	36316-36319	与 r10_attach 副本逐字节一致，重复收录不重复展开（SHA c5dc9ebe...）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36321-36537	ok	G1-S2 只读分析主 prompt：台账06-09源码实证、RING 创建合法性/生命周期/压测规格、上传slotCb口径、M2 rev2 快核，内联本批 Gemini 回执
DOC	_diag/r10_b1_g1-s2_prompt_for_gpt_with_gemini.md	36321-36537	06 bboxOverlapsBatch 3922-3933；07 Submit 2319-2339 fallback reason 1-9；08 Draw(4,0) 4144；RING kPrimBytes=320B/kRunMaxPrims=512/单run160KiB；M1 DepthWriteMask=ZERO
FINDING	台账 06 源码实证：bboxOverlapsBatch 3922-3933 闭区间像素盒相交；gpuDraw 4214-4220、accumulateRunSlot 4399-4405；flushPending(cause) 3939-3945 计 fOverlap_/fFull_/fExt_；avgBatch=gpuPrims_/gpuBatches_ 5823，ovl=fOverlap_ 5855；日志 gpuDraws 填 gpuBatches_ 是批次/绘制调用数非图元数	zhz3项目完整技术档案.md 36336-36340
FINDING	台账 07 回退链：Submit 2319-2339（!dxReady_||vertexCount==0→cpuDraw；reason>0 计 fallback_[]；reason9 掩码→skipEmpty）；pullGpu 2888-2927 CopyResource→Map(READ,0) 阻塞同步映射；pushGpu 2834-2859 按 hostNewer_ 脏页 UpdateSubresource；slotCbBroken_ 粘性 3501-3502 禁用 run 快路径；latchDeviceRemoved 2867-2886	zhz3项目完整技术档案.md 36345-36348
FINDING	台账 08：useInstancedDraw=batchEnabled_||(instSlotActive_&&runMode_) 4139-4140；true→DrawInstanced(4,count,0,startInstanceLocation) 4142，false→c->Draw(4,0) 4144；D3D11 Draw 第二参是起始顶点位置非实例数；复验规格交 B5（SV_VertexID∈0..3、CMP_DETAIL 逐像素、SLOTID 不卡 0、1-ULP）	zhz3项目完整技术档案.md 36353-36356
FINDING	RING 规范冲突已登记：makeStructured Desc 1503-1523 把 BUFFER_STRUCTURED(MISC) 与 CPU_ACCESS_WRITE(CPU) 放同一 Desc；规范明确 MISC_FLAG 不能与 D3D11_CPU_ACCESS 标志并用；全文件未查 MapNoOverwriteOnDynamicBufferSRV（D3D11.1）；CreateBuffer 失败外层回退保持条件化，不得视为已安全兜底	zhz3项目完整技术档案.md 36368-36382
FINDING	RING 容量/对齐：ringActive_=ringUploadWanted_&&runBatch_ 2088；默认 32MiB、非法/0 回退 32MiB、clamp 16–64MiB、按 320B 向下对齐；kRunMaxPrims=512，单 run 512×320B=163840B=160KiB；16MiB 对齐后 16776960B/52428 槽(尾差256B)，32MiB 对齐后 33554240B/104857 槽(尾差192B)；单次上传不拆环两端	zhz3项目完整技术档案.md 36383, 36423-36425
FINDING	SubmitRun 持锁 m_ 2359-2575；Phase2 末尾 flush 2551-2556（abortAt==0xFFFFFFFF 才 flushPending(2u)）；ringWriteBytes_ 溢出判定 4294-4295，doDiscard=newFrame||ringDiscardPending_||overflow 4296-4297；Map 类型 WRITE_DISCARD:WRITE_NO_OVERWRITE 4321-4323；ringRunBaseSlot_=baseBytes/kPrimBytes 4348；源码未见 fence/Query 跟踪先前 run 完成，回绕波及在途槽位属未证明阻塞项	zhz3项目完整技术档案.md 36393-36413, 36417
FINDING	M2 当前 M1 状态：hwEvaluate 3555-3599 拒绝非三角/fbpsm≠0/zmask==0||ztst≠ALWAYS/DATE/ABE/PABE/FBA；DSV D32_FLOAT 1928/1935 但 DepthWriteMask=ZERO 1952；无 SRC1_ALPHA 双源混合；双源需 FL10_1+ 能力检测（HD4400 FL11_1），OMSetRenderTargets 只绑 1 RTV(NumViews=1)，SV_Target1 仅混合源禁 RTV/SRV 别名	zhz3项目完整技术档案.md 36454, 36467
FINDING	历史 A/B 仅在 r9_g2_ring_analyze.out.txt(101行) 内摘录：b1 Presents 270、r1 Presents 340 分母未对齐；r2/r3/r2b/r3b 退出 -1073741510(0xC000013A) 无窗数据；落盘 CSV r9_g2_ring_windows/runs/intervals.csv 一致性未核对；上游原始日志未附，登记为 G1 未完成交后续门禁	zhz3项目完整技术档案.md 36437-36443
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36538-36575	ok	attempt1 Gemini 回执：通过放行 Step3；指出 09 需核对 hasPrevTmpl_ 复位时机、RING 补 midFrameDiscard 压测与 Debug Layer
DOC	_diag/r10_b1_g1-s2_reply_attempt1_gemini.md	36538-36575	Gemini 4 Neon 裁定通过；gpuDraws=gpuBatches_、ovl=fOverlap_、avgBatch 分母关系准确；RING 缺 fence/Query 跟踪在途读为剩余风险
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36576-36610	ok	attempt1 GPT 回执：错/打回暂不放行；要求补 RING API 能力/资源类型证据、DISCARD 数据生命周期、修正压测规格、补齐只读证据与门禁记录
DOC	_diag/r10_b1_g1-s2_reply_attempt1_gpt.md	36576-36610	GPT-6.1 Terra 打回；WRITE_NO_OVERWRITE 需查 MapNoOverwriteOnDynamicBufferSRV；单 run 160KiB<16MiB，压测应改多 run 累积至容量边界
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36611-36654	ok	attempt2 Gemini 回执：通过；认可补证 RING API/生命周期/压测规格，纠正 160KiB<16MiB 算术
DOC	_diag/r10_b1_g1-s2_reply_attempt2_gemini.md	36611-36654	Gemini 裁定通过；primsBuf DYNAMIC+CPU_ACCESS_WRITE+SRV 绑定，未探测 MapNoOverwriteOnDynamicBufferSRV 为合规缺口；runFailFirst_ 后缀重提重复/遗漏待核验
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36655-36695	ok	attempt2 GPT 回执：再打回；要求登记 BUFFER_STRUCTURED 与 CPU_ACCESS_WRITE 同 Desc 规范冲突、容量规格按 320B 余数收紧、收紧生命周期失败路径结论
DOC	_diag/r10_b1_g1-s2_reply_attempt2_gpt.md	36655-36695	GPT-6.1 Terra 二次打回；16MiB 容量除以 320 余 256B 不能恰好填满；Present 注释非已证明运行事实；CreateBuffer 实际返回/Debug Layer 待验证
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36696-36735	ok	attempt3 Gemini 回执：通过；确认 RING 创建合法性/生命周期/压测规格闭环到位，M2 rev3 清单属后续设计要求
DOC	_diag/r10_b1_g1-s2_reply_attempt3_gemini.md	36696-36735	Gemini 裁定通过；CreateBuffer 失败无运行时重建回退；容量规格与 320B 粒度及单次 Map 不跨环两端自洽
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36736-36766	ok	attempt3 GPT 回执：单通道对/通过，但总门禁暂不放行——第三次 Gemini 原始回执无法核验，旧 conversationId 不能拼接
DOC	_diag/r10_b1_g1-s2_reply_attempt3_gpt.md	36736-36766	GPT-6.1 Terra 内容通过；每次 DISCARD 前待提交批次须已发出；不能仅因无 fence 断言 DISCARD 不安全；G2 移交保留 RING 合法性/回退/重提等价性待验证项
FINDING	门禁纪律：相同 conversationId 跨次会话复用，不能用旧回执拼接成新一次双通道放行；每次提交须核验本批 Gemini 原始 $LASTEXITCODE=0、4 Neon/COMPLETED/非空正文/requestId/responseId，wrapper 退出码 0 不等于通过	zhz3项目完整技术档案.md 36750-36752
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36767-36806	ok	attempt4 Gemini 回执：通过放行 Step3；确认 RING Desc 审计/MISC-CPU_ACCESS 冲突/MapNoOverwrite 独立前置/重提与 320B 规格自洽
DOC	_diag/r10_b1_g1-s2_reply_attempt4_gemini.md	36767-36806	Gemini 4 Neon 裁定通过；前序 attempt1/2/3 回执隔离不附入本次凭据；M2 rev3 清单属后续设计要求
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36807-36840	ok	attempt4 GPT 回执：内容对/通过但总门禁暂不放行——本批 live Gemini 回执缺失，旧同名文件不能代替
DOC	_diag/r10_b1_g1-s2_reply_attempt4_gpt.md	36807-36839	GPT-6.1 Terra 内容通过；bbox 安全结论以盒覆盖真实写入范围与提交/flush 顺序正确为前提，RMW 竞态未仅凭摘要排除
DOC	_diag/r10_b1_g1-s2_reply_attempt5_gemini.md	36841-36845	与 r10_attach 165352_8cf8b5_5 副本逐字节一致（SHA 18870a36...），重复收录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36846-36899	ok	attempt5 GPT 回执：错/打回暂不放行；要求补 RING 历史 A/B 独立复核证据、静态生命周期可核对证据、收紧验证规格与失败处置；含 4 份重复副本登记
DOC	_diag/r10_b1_g1-s2_reply_attempt5_gpt.md	36846-36878	GPT-6.1 Terra 打回；上一 run 待绘制槽位在下次 DISCARD 前已发出 draw 是关键前提；合法资源方案/能力门控明确前 RING 不得视为安全可启用
DOC	_diag/r10_b1_g1-s2_reply_attempt6_gemini.md	36880-36883	与 r10_attach 170312_61244d_5 副本逐字节一致（SHA 67f7779f...），重复收录
DOC	_diag/r10_b1_g1-s2_reply_attempt6_gpt.md	36885-36888	与 attempt5_gpt 副本逐字节一致（SHA 39f5d8dd...），重复收录
DOC	_diag/r10_b1_g1-s2_reply_gemini.md	36890-36893	与 r10_attach 170312_61244d_5 副本逐字节一致（SHA 67f7779f...），重复收录
DOC	_diag/r10_b1_g1-s2_reply_gpt.md	36895-36898	与 attempt5_gpt 副本逐字节一致（SHA 39f5d8dd...），重复收录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36900-36946	ok	B1R 通道阻塞记录：Gemini 服务端 1060 Precondition check failed，跨模型/传输/特征模式复现，未取得裁决回执，待恢复重提
DOC	_diag/r10_b1r_blocker_channel_1060.md	36900-36946	18:23 起全部代理 Gemini 1060；agx 单账号无故障转移槽位；本地代理 127.0.0.1:65532 存活；已落盘 G2-0/HW/G2-1 报告与 prompt，待恢复按原命令重提
FINDING	通道阻塞诊断：1060 为 Google 侧账号/会话级前置条件拒绝；隔离测试显示 -m neon/-m fast(4 Hydrogen)、--mode webchannel/http、--feature-mode remy/chat 均复现；accounts.json 不存在单账号；session_state.json logged_in=true、cookie 17 键、core_ok/signing_ok=true	zhz3项目完整技术档案.md 36912-36925
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	36947-37547	ok	B1R G1-S2 只读分析证据（独立核实版）：基线锚点、台账06-09源码实证+原文行号、RING 创建合法性/生命周期/区间对应/压测规格、历史 A/B 行定位、slotCb 口径、M2 rev2 快核
DOC	_diag/r10_b1r_g1-s2_evidence.md	36947-37547	B1R 干净上下文替补（B1 因三次内容打回被 §7.4 弃用）；常量 kPrimStride=80u→320B、kMaxBatchPrims=256u、kRunMaxPrims=512u；主后端 cpp 272023B SHA 4E68912DA082
FINDING	源码常量：kPrimStride=80u(uint32 words/图元, 与 shader 共享)，kPrimBytes=kPrimStride*4=320B(161/162/164 行)；kMaxBatchPrims=256u(168)；kRunMaxPrims=512u(169)；单 run 512×320B=163840B=160KiB；coveredPx 观测由 PS2X_DX11_COVERED_PX=1 开启(5828-5833)	zhz3项目完整技术档案.md 36969-36975, 37084
FINDING	台账 06 计数器：fOverlap_/fFull_/fExt_/stDiff_ 4467；gpuPrims_/cpuPrims_ 4474、gpuBatches_ 4475；avgBatch=gpuPrims_/gpuBatches_ 5823；gpuDraws 位填 gpuBatches_（批次/绘制调用数非图元数）5846；ovl 位填 fOverlap_ 5855；HW 批另计 hwBatches_/hwPrims_/hwDraws_ 4155-4165；ovl/gpuDraws 比值不等于已证明 97% 拆批同因	zhz3项目完整技术档案.md 37064-37079
FINDING	台账 07 回退原因码 2741-2745：1=非三角/精灵 2=帧 PSM 3=Z PSM 4=纹理 PSM 5=索引 CLUT/纹理尺寸 6=裁剪 8=DX 未就绪 9=bbox/顶点填充失败(7、10-15 未用)；fallback_[min(reason,15)] 2327；reason9 且 skipEmptyMask_ 位开才 ++skipEmpty_，否则 cpuDraw 2331-2338；退化三角形仅 fb9Degen_ 计数 4514，无激活跳过路径	zhz3项目完整技术档案.md 37102-37115, 37129-37134, 37146
FINDING	脏页同步：pushGpu 2834-2859 按 hostNewer_ 遍历 512 页逐页 UpdateSubresource(vramBuf, host_+pg*8192)；pullGpu 2888-2927 CopyResource(vramStaging,vramBuf)→Map(D3D11_MAP_READ,0) 阻塞同步映射，Map 失败 latchDeviceRemoved 置 dxReady_=false；cpuDraw 2929-2945 先 flushPending 再 pullGpu 全量同步；slotCbBroken_ 粘性 3501-3502，2352 起本会话禁用 run 偏移快路径，定义 4527	zhz3项目完整技术档案.md 37138-37141, 37497
FINDING	RING 开关环境变量：PS2X_DX11_DYNAMIC_RING 2047、PS2X_DX11_RUNBATCH 2052、PS2X_DX11_RING 2059；ringActive_=ringUploadWanted_&&runBatch_ 2088（无 RUNBATCH 惰性无效）；默认 32MiB，非法/0 回退 32MiB，clamp 16-64MiB，按 320B 向下对齐 2061-2087；16MiB 对齐 16776960B/52428 槽(尾差256B)，32MiB 对齐 33554240B/104857 槽(尾差192B)	zhz3项目完整技术档案.md 37276-37294, 37439-37442
FINDING	RING 上传 Map：newFrame=(ringFrameId_!=frameId) 4293；overflow=ringWriteBytes_+bytes>ringCapacityBytes_ 4294-4295；doDiscard=newFrame||ringDiscardPending_||overflow 4296-4297；bytes>容量 ++ringAllocFail_ return -1 4298-4304；Map 类型 WRITE_DISCARD:WRITE_NO_OVERWRITE 4321-4323；Map 失败 ++ringMapFail_/dDynMapFail_ return -1 且保留 pending DISCARD 4325-4338；ringRunBaseSlot_=baseBytes/kPrimBytes 4348；legacy 交替 4067-4069 置 ringDiscardPending_ 强制下次 run DISCARD	zhz3项目完整技术档案.md 37371-37398, 37425
FINDING	M1 HW 拒绝条件 hwEvaluate 3555-3625+：非三角/fbpsm≠0/zmask==0||ztst≠ALWAYS/HW_R_Z_WRITE/DATE/ABE/PABE/FBA/ATE/FGE/DTHE/COLCLAMP/FBMSK；DSV DXGI_FORMAT_D32_FLOAT 1928/1935，DepthWriteMask=ZERO 1952，DepthEnable=FALSE 1951，BlendEnable=FALSE 1942；无 SRC1_ALPHA 双源；目标 GPU HD4400 FL11_1；双源需 FL10_1+ 能力检测，OMSetRenderTargets 只绑 1 RTV(NumViews=1)，SV_Target1 仅混合源禁 RTV/SRV 别名	zhz3项目完整技术档案.md 37512-37513, 37526
FINDING	历史 A/B r9_g2_ring_analyze.out.txt：b1 Presents 270/Upd 70.69/Draw 355.05；r1 Presents 340/Upd 15.19/Draw 328.11；r1 Present130-310 窗 Upd 16.02-24.38ms，末三窗 35.27→68.77→73.90 回弹；r2/r3/r2b/r3b ExitCode -1073741510(0xC000013A) 无窗；CSV r9_g2_ring_windows/runs/intervals.csv 一致性未核对	zhz3项目完整技术档案.md 37467-37484
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	37548-37687	ok	B1R G1-S2 提交 prompt：身份/基线锚点、06-09 与 RING/M2 结论摘要、风险越界未验证清单、附件清单；本步起仅 Gemini 单通道裁决
DOC	_diag/r10_b1r_g1-s2_prompt.md	37548-37687	2026-12-18 17:25 用户指令停用 GPT 通道仅 Gemini 4 Neon 裁决；B1R 为 B1 干净替补；RING 5 类压测用例(填满/跨界/帧内回绕/legacy 交替/失败注入)交 B5/G2
FINDING	门禁通道变更：2026-12-18 17:25 用户直接指令，G1-S2 起停用 GPT 通道，仅由 Gemini 4 Neon 单通道裁决，不要求 GPT 回执、不以缺 GPT 回执打回；前序 B1 G1-S1 双通道回执为历史记录	zhz3项目完整技术档案.md 37560, 37683-37685
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	37688-38638	ok	B1R prompt_with_evidence：主 prompt 全文 + 附录 A 证据全文(源码实证/行号/历史A/B行定位) + 附录 B 28 条台账全表 + 附录 C G0 双通道回执 + 附录 D 历史 A/B 采集器原始输出
DOC	_diag/r10_b1r_g1-s2_prompt_with_evidence.md	37688-38638	内联 28 条台账(01 B5 延迟槽/02 B4 JALR rd=0/03 B4 线程悬空/05 B2 计时诊断/06-09 B1 拆批/07 回退/08 Draw 语义/09 模板诊断/10 B2 GIF 仲裁/15 B3 VIF0/16 B5 CTest 注册/26 B5 pixdiff/27-28 B4 启动脚本)
FINDING	台账全量 28 条归属：01 elf_analyzer.cpp BEQL 延迟槽→B5；02 iop_cpu.cpp JALR rd=0 写 r31→B4；03 EeScheduler.cpp detached 线程悬空→B4；05 gs_frontend.cpp 提交计时含两次诊断调用、draws 累加图元数→B2；10 ps2_gif_arbiter.cpp 容量/双向等待→B2；15 ps2_vif1_interpreter.cpp VIF0 解包→B3；16 ps2xTest/CMakeLists.txt ctest 0 项→B5；26 r9_pixdiff.py 无 NumPy 分支忽略透明度→B5	zhz3项目完整技术档案.md 38438-38464
FINDING	覆盖缺口扫描口径：36911 文件为扫描范围非逐行语义审查；28757 个 C/C++ 尝试语法树解析，1885 个解析疑点；3 个大文件仅文本检查；23242/23245 生成实现匹配入口名(差额 3 不武断)；229 Python/48 PowerShell 语法检查；二进制仅登记	zhz3项目完整技术档案.md 38468
FINDING	G0 放行回执：Gemini conv c_c1382c99a12ea545 4 Neon COMPLETED 裁定通过放行 6 子代理；GPT-6.1 Terra conv 6b24c100-72a4-83ec-ad76-ab1424512037 answerTier 6.1 Terra 极高；关键锚点 new_fps 35 零/22 非零、ABE kind1=97.98%、t4=98.87%、image/zero≈79.6%	zhz3项目完整技术档案.md 38477-38530, 38489
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	38639-38691	ok	G1-S2 正式 Gemini 回执：对/通过放行 G1 Gate 汇总，无阻塞返工；附 2 条非阻塞笔误与 G2 携带复核注记
DOC	_diag/r10_b1r_g1-s2_reply_gemini.md	38639-38690	conv c_21dcc14cc59f9bcc requestId r_7fb5705bfc0bee39；确认 06-09/RING/M2 边界闭环；历史 A/B 时间口径更正为 PresentFrom/PresentTo 序号非秒
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	38692-38746	ok	G1-S2 attempt1 Gemini 回执：投递缺漏附件未送达，暂不放行；属投递问题不计 §7.4 内容打回，补传附件后复核
DOC	_diag/r10_b1r_g1-s2_reply_gemini_attempt1.md	38692-38745	conv c_21dcc14cc59f9bcc requestId r_3b82b4286bc4b0af；5 份本地附件未随消息上传，通道无权读本地路径；预审方向正确边界清晰
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	38747-38903	ok	B1R G1-S2 最终报告：基线锚点、06-09 与 RING/M2 逐项证据定位、10 项未验证清单、回执身份字段与原句、非阻塞注记
DOC	_diag/r10_b1r_g1-s2_report.md	38747-38902	comm log 17:33:02 gemini=True(ok conv c_21dcc14cc59f9bcc attempt=2) gpt=SKIPPED(user directive Gemini-4-only)，退出码 0，封装输出 GEMINI_ONLY_REPLY_RECEIVED
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	38904-38966	ok	G2-0-HW 只读静态审计 prompt：审计范围 7 类、登记缺陷 HW-B1R-01..10、未验证未覆盖清单、裁决请求
DOC	_diag/r10_b1r_g2-0-hw_prompt.md	38904-38965	G1 Gate 已通过附条件放行进入 G2(conv c_59dac6f675d8f047)；HW-B1R-03 为 RING/INST_SLOT/legacy 混切 cbuffer 残留 instWord/g_slotBase 未回写；08 超大矩形页集合保守 setAll
FINDING	G2-0-HW 审计观察项：01 RING 结构化 SRV MISC/CPU_ACCESS 规范冲突(中未实测)；02 动态缓冲无在途跟踪、MapNoOverwriteOnDynamicBufferSRV 未探测(中未证明)；03 三模式混切 cbuffer 残留(中未证明)；04-07 重复台账 06-09；08 超大矩形页集合保守 setAll(新低观察)；09 HW_RT M1 白名单与 ZMSK 回退未见禁回退残留；10 混合/深度/采样/雾语义待帧级 pixdiff	zhz3项目完整技术档案.md 38936-38945
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	38967-39211	ok	G2-0-HW prompt_with_report：prompt 全文 + 附录 A 审计报告全文（十类核查区、HW-B1R-01..10 逐条含行号/原文/影响/风险/修法/复现/台账对应、未验证 7 项、证据索引）
DOC	_diag/r10_b1r_g2-0-hw_prompt_with_report.md	38967-39210	HW-B1R-03 残留细节：3979-3980 RING 强制 inst=0、3989-3994 INST_SLOT 仅设 StartInstanceLocation、4016-4025 非 run 复位不回写 g_slotBase、PS 公式 1385
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39212-39394	ok	G2-0-HW 独立审计报告：与上件附录 A 同文（SHA 7fe802ab...），十类核查区与 HW-B1R-01..10 登记完整
DOC	_diag/r10_b1r_g2-0-hw_report.md	39212-39393	退化三角形 denom=(fy1-fy2)*(fx0-fx2)+(fx2-fx1)*(fy0-fy2)，fabs<0.001f→FILL_TRI_DEGEN 3315-3319；bbox 空→FILL_TRI_BBOX_EMPTY 3325-3329
FINDING	语义映射源码实证：ABE 公式 (A-B)*C>>7+D clampU8 1146-1173；PABE 逐图元 alpha≥0.5 门控 1149；FBA 置 Alpha 高位 1174-1175；FBMSK 保留目标位 1178-1180；深度写入仅 writeDepth && !(flags&F_ZMASK) 1188-1189；zmethod 2=zv>=storedZ、3=zv>storedZ 1131-1137；sampleTexture FST 非透视除 q 1035-1066；FGE 线性雾插值 1320-1328	zhz3项目完整技术档案.md 39090-39093, 39273-39276
FINDING	诊断 env 门控清单：PERF_PROBE 2125-2128、NULL_PS 2130-2132、FRAME_DIAG/PRIM_DIAG/COVERED_PX 2136-2142、HW_RT_SURVEY/SURVEY_EVERY 2149-2152、UPD_DIAG/UPD_EVERY 2158-2161；probeMode 1 跳纹理/着色/UAV 写、2 跳 Draw 4130-4148；HW 绑定 3881-3918，UAV u0=null/u1=vram，TRIANGLESTRIP	zhz3项目完整技术档案.md 39080, 39094
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39395-39466	ok	G2-0 只读复核 prompt：N6-① makeStructured 失败外层调用链、N6-② 两模式索引叠加、N6-③ RING Desc/回退/能力探测现状，6 项未验证清单
DOC	_diag/r10_b1r_g2-0_prompt.md	39395-39465	initDx11Ctx 失败点 1781/1787/1793/1805/1814/1819/1826/1838/1864/1884；Initialize 2228-2260 dxFailed_ 粘性 + ps2xRendererFailureNotice("dx11-gs",...)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39467-39727	ok	G2-0 prompt_with_report：prompt 全文 + 附录 A 复核报告全文（构造器原文、10 失败点表、Initialize 分支原文、VS 公式与三分支表、updateSlotBase cbuffer、残留观察、证据索引）
DOC	_diag/r10_b1r_g2-0_prompt_with_report.md	39467-39725	VS 公式 697-713：g_instMode!=0 → slotIdx*STRIDE+BBOX，否则 iid+g_slotBase；三分支 A RING/B INST_SLOT/C legacy 3968-4007；identity VB SLOTID=i 1875-1877
FINDING	三模式残留：RING 批次 updateSlotBase(ringFirst, forceLegacyInst=true) 写 instWord=0(3481-3482)；其后 INST_SLOT 分支 3989-3994 只设 StartInstanceLocation 未调 updateSlotBase 恢复 instWord=1；非 run legacy 复位 g_slotBase=0 4008-4030；INST_SLOT 常驻 g_instMode=1 在 RING 强制 inst=0 后是否显式回写未见；HW_RT 目标创建失败只禁用 HW_RT 不拖垮上下文 1894/1964-1968	zhz3项目完整技术档案.md 39673-39680, 39626
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39728-39739	ok	G2-0 正式 Gemini 回执：执行阶段 FAILED，服务端 1060 Precondition check failed，无裁决正文
DOC	_diag/r10_b1r_g2-0_reply_gemini.md	39728-39738	code=1060；WebChannel SID nX-g6u...NOxw
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39740-39788	ok	G2-0 attempt1 Gemini 回执：对(待原文核验)，暂不放行——核心报告未上传未内联；属投递缺漏不计打回；列出 3 类缺失原文核验点
DOC	_diag/r10_b1r_g2-0_reply_gemini_attempt1.md	39740-39787	conv c_21dcc14cc59f9bcc requestId r_ab32b3a09db0608；补传 report 全文逐字内联后当场终裁
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39789-39978	ok	G2-0 独立复核报告：与 prompt_with_report 附录 A 同文（SHA 3f392cd0...），10 失败点表/Initialize 分支/VS 公式三分支表/残留观察/6 项阻塞/证据索引
DOC	_diag/r10_b1r_g2-0_report.md	39789-39977	页表总长 ≠ 1441792 判失败 1814-1817；slotInstBuf 失败 failReason="slot instance buffer creation failed" 1884-1888；identity VB 创建 1873-1890
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	39979-40038	ok	G2-1 只读深排与 diff 草案 prompt：待裁决队列 P-01..07 总表、草案要点、未验证清单、逐项裁决请求
DOC	_diag/r10_b1r_g2-1_prompt.md	39979-40037	队列 7 条：中 2(P-01 RING 缓冲合法性/在途、P-02 混切 cbuffer 残留)、低-中 1(P-04)、低 4(P-03/05/06/07)；裁决顺序 B5 门禁→B1R→B2→B3→B4R→C1
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40039-40302	ok	G2-1 prompt_with_report：prompt 全文 + 附录 A 深排草案报告全文（P-01..07 逐项含源码原文/缺陷推导/影响/diff 草案 A/B 方案/复现验收/台账对应、未验证 7 项、证据索引）
DOC	_diag/r10_b1r_g2-1_prompt_with_report.md	40039-40301	P-01 方案 A 去结构化 DYNAMIC SRV(R32_UINT)、方案 B 保守 DEFAULT+UpdateSubresource；P-02 方案 A 出口规整 b0、方案 B PS 侧增 g_instMode 对齐 VS
FINDING	P-01 草案：能力探测叠加 1592-1597 读 opt.MapNoOverwriteOnDynamicBufferSRV，不支持时 NO_OVERWRITE 降级 WRITE_DISCARD 或回退 DEFAULT；在途跟踪可用 ID3D11Query(D3D11_QUERY_EVENT)/FL11.1 ID3D11Fence 等待，或双缓冲代际槽位；失败回退 legacy per-prim 并粘性禁用 RING 本会话	zhz3项目完整技术档案.md 40163-40174
FINDING	P-02 草案注意：INST_SLOT 下 PS 经 iid+g_slotBase，iid 已含 StartInstanceLocation；补 updateSlotBase(batchFirst_,false) 恢复 instWord=1 前需同帧 trace 确认 base 取值(0 或 batchFirst_)，避免双重偏移；PS 方案 B 增 g_instMode，PS main 与 VS 同构 b=instMode?slotIdx*STRIDE:(iid+g_slotBase)*STRIDE	zhz3项目完整技术档案.md 40206-40213
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40303-40507	ok	G2-1 独立深排草案报告：与 prompt_with_report 附录 A 同文（SHA 936ad155...），P-01..07 逐项草案、未验证 7 项、证据索引完整
DOC	_diag/r10_b1r_g2-1_report.md	40303-40506	P-03 合并前提：GSDrawState 完全一致(模板 memcmp=0)、包围盒不跨档、PS2 写入序后覆盖前语义不变；P-04 可选 pullGpu 按 gpuColor_/gpuZ_ 位集逐页 staging 拷贝替代整缓冲 CopyResource
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40508-40555	ok	B2 G1-S1 prompt：任务书 SHA E1B2948B…、基线复核、B2 四文件哈希/行数、台账 05/10 与 PERSIST_RUN/SKIP_SCISSOR 验收边界、写者边界声明
DOC	_diag/r10_b2_g1-s1_prompt.md	40508-40554	B2 分区：gs_frontend.cpp 389274B/8692 行 SHA 24424678…；ps2_gif_arbiter.cpp 24331B/633 行 1A4626FA…；arbiter.h 1043B/46 行 9D6C88D0…；frontend.h 8942B/260 行 4A74DED8…
DOC	_diag/r10_b2_g1-s1_receipts_bak_1540/r10_b2_g1-s1_reply_gemini.md	40556-40559	与 r10_b1_g1-s1_reply_attempt2_gemini.md 逐字节一致，重复副本不重复收录
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40561-40592	ok	B2 G1-S1 GPT 回执(备份)：登记与快照一致无走偏，但双通道门禁暂不能凭本次材料认定完成，不构成 Step 2 正式放行
DOC	_diag/r10_b2_g1-s1_receipts_bak_1540/r10_b2_g1-s1_reply_gpt.md	40561-40591	conv 6b24e348-4294-83ee-a1b3-8d42fd975fe9；两份 G0 原始回执/JSON/本机命令原始输出未随附，无法独立验证完整性
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40593-40628	ok	B2 G1-S1 Gemini 回执：通道误路由告警——请求发至 Gemini 会话，回复不计入通道 B 放行；附件未送达；通道 A 维持通过
DOC	_diag/r10_b2_g1-s1_reply_gemini.md	40593-40627	conv c_7fce6fcbb02a0ced requestId r_e2786d8623ce9fdb；通道 B 未裁决/不得视为放行，须把请求实际发至 GPT-6.1 Terra 通道
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40629-40656	ok	B2 G1-S1 GPT 回执：对/通过同意进 Step2；但 §7.3 封装字段(model/answerTier/非空 response)未向本通道提供，门禁保持未放行直至 JSON 与 Gemini 退出码 0 核验
DOC	_diag/r10_b2_g1-s1_reply_gpt.md	40629-40655	conv 6b24ea27-3f08-83ee-9740-b3f62325e84b；Gemini 回执非错误体，但其正文说明通道 B 尚未裁决不能代签；GPT 原始 G0 JSON 此次未附
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40657-40743	ok	B2 G1-S1 最终报告：基线复核、B2 四文件清单、回执身份字段与裁决原句、5 条附加条件、5 次重提历史、写入文件清单
DOC	_diag/r10_b2_g1-s1_report.md	40657-40742	最终判定双通道均放行；GPT JSON model/answerTier match=True、response.Length=1408>100；重提 5 次第 5 次 gemini=True/gpt=True 退出码 0(conv c_7fce6fcbb02a0ced attempt=1)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40744-40953	ok	B2 G1-S2 证据：05 计时口径/draws 计数、10 仲裁容量与唤醒风险、PERSIST_RUN 静态核对与未覆盖风险、开启配置验收方案、wait/gsq2/zpkt 口径
DOC	_diag/r10_b2_g1-s2_evidence.md	40744-40952	05 计数器 g_gqBuild/g_gqSubmit/g_gqDraws 23；submit 停表 8549-8553 包 SubmitRun 8550+zpktFlush 8551+splitRunSubmit 8552；draws 8554 加 m_runPrims.size() 图元数非批次
FINDING	台账 10 仲裁：kGsAsyncMaxBytes env PS2X_GS_QUEUE_MB 默认 8MB 47-51；生产者 gsFlushPending 270-296；消费者 gsAsyncWorker 298-420；票据等待 470-482；栅栏等待 424-438；cvIdle 通知条件 344/416 idleWaiters && (ticketWaiters || q.empty() || queuedBytes<=3/4 cap)；cvWork 标志位与等待同临界区未发现丢唤醒；批处理每批最多 64 包 376；未发现双向等待	zhz3项目完整技术档案.md 40810-40831
FINDING	PERSIST_RUN 屏障：persistOn 586-590、persistRunActive 591-594(RD 接管强制关)；RunFlush RAII 5963-5981；图像上传 7556-7558；snapshotVRAM 3794-3799；Present 4159-4163；KPersist 字段 1225-1233；未覆盖：跨包状态切换归属、快照后到达包读回竞态、tbp0/fbp 别名、reset/teardown 清空路径	zhz3项目完整技术档案.md 40854-40875
FINDING	等待计数口径：g_waitTicks[8] 627；vif1_fence=[0] 1431/1538、vif1_enqueue=[1] 1336/1356、gs_fence=[2] 437、gs_backpressure=[3] 286、vif1_worker_busy=[4] 1136/1145、vif1_worker_idle=[6]、[5]=n 计数 1432/1539；GsWorker busy/idle 由 g_gsqBusy/g_gsqIdle 统计([gsq] ps2_memory.cpp:1701)；zpkt 695-743 image⊆zero；obs3 image=26546 zero=33363 ≈79.6%	zhz3项目完整技术档案.md 40924-40943
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	40954-41004	ok	B2 G1-S2 prompt：05/10 定位与口径结论、PERSIST_RUN 静态核对、验收方案设计、计时线程归属；末节 GPT 通道专用说明
DOC	_diag/r10_b2_g1-s2_prompt.md	40954-41003	05 指标拆分：图元数(沿用 draws)/批次数(新增每非空 SubmitRun 计 1)/驱动绘制数(B1 后端侧)；停表修正 submit_run_ms 只包 SubmitRun、诊断钩子另计 diag_ms
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41005-41060	ok	B2 G1-S2 Gemini 回执：通过放行 G1 进入 G2 提案准备；逐项裁决范围正确/结论成立/验收覆盖充分/计时归属准确；附 3 条 G2 携带补充项
DOC	_diag/r10_b2_g1-s2_reply_gemini.md	41005-41059	conv c_7fce6fcbb02a0ced requestId r_b9aceb71a87349ab；本轮未附 evidence 原文件，裁决基于 prompt 内联关键证据；携带项：05 跨写者拆单(B2 前端/B4 日志)、10 唤醒语义区分生产者与栅栏票据、补 SKIP_SCISSOR 专项用例
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41061-41102	ok	B2 G1-S2 GPT 回执：对/通过同意进 G2 提案准备，不授权立即实施；指出验收方案 4 项须补正（批次划分/采样非侵入/SKIP_SCISSOR 专项/注入检测对应）
DOC	_diag/r10_b2_g1-s2_reply_gpt.md	41061-41101	conv 6b24ecdf-f154-83e8-aec2-feb1b00eaabd；10 风险成立但未证明实测故障/死锁；cvWork/反向嵌套仅能表述为所检查路径未发现，非全局无风险证明
FINDING	GPT 验收补正：不得要求两组逐次 SubmitRun 哈希/批次数相等（PERSIST_RUN 目的之一就是改变批次划分），应比较与批次划分无关、保序的规范化图元及有效状态；采样不改变待测行为，区分非侵入包事件记录与会触发屏障的检查点；注入须规定检测位置/超时/失败报告，仅计数相等不能证明检测器有效	zhz3项目完整技术档案.md 41091-41094
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41103-41209	ok	B2 G1-S2 最终报告：双通道回执身份字段与裁决原句、05/10/PERSIST/验收/计时结论摘要、Gemini 3 补充项 + GPT 6 补正项、未验证清单、门禁状态
DOC	_diag/r10_b2_g1-s2_report.md	41103-41208	GPT JSON response.Length=2166>100 match=True；G1 S1/S2 均双通道通过；G2 编码须新一轮全体双通道门禁批准，此前保持只读
FINDING	跨区改动分别报批：测试源与注册归 B5、日志范围归 B4、后端计数归 B1；拆分/回退必须先证明 GIF 顺序、原子性及线程语义；背压测试受控构造 ≥cap→(3/4 cap, cap) 窗口，覆盖批处理/非批处理并验证最终进度	zhz3项目完整技术档案.md 41183-41184
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41210-41345	ok	B2 G1 最终报告：S1+S2 双通道证据链、05/10/PERSIST/验收/计时核心发现、G2 纠偏项汇总、未验证 5 项、合规边界与全部文件清单
DOC	_diag/r10_b2_g1_final_report.md	41210-41344	G1 门禁 S1/S2 均通过；回执 S1 conv c_7fce6fcbb02a0ced/6b24ea27-3f08-83ee-9740-b3f62325e84b、S2 conv c_7fce6fcbb02a0ced/6b24ecdf-f154-83e8-aec2-feb1b00eaabd；未伪造未代签未自行放行
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41346-41666	ok	B2 G2-0-HW 静态审计报告：arbiter/frontend 分区核对、开关路径矩阵、HW-B2-01..10 缺陷清单(含 diff 草案/复现验收/重复判定)、#10 测试规格与修法草案、#05 计数三分草案、未验证 5 项
DOC	_diag/r10_b2_g2-0-hw_report.md	41346-41665	未经 Gemini 裁决；porcelain 18 行(6M+12??，多出 build-test 为副总控官 18:42 管理目录)；队列 10 条：中 2、低-中 2、低 2、备查 1、待核 1；重复 #10 两条/#05 两条
FINDING	HW-B2 新增缺陷：05 重复 include probe_ae.h×3 行 2-4(低)；06 IMAGE 短包静默截断无审计 6470-6477(低-中)；07 tag 中途越界 return 部分写状态未回滚未记账 6087-6088/6105-6106/6167-6171/6325-6326/6385-6386/6415-6416/6427-6428(低)；08 strtoul 无 ERANGE/上限校验 47-51(低)；09 coalesce 最多看前 64 tag、IMAGE/PATH2 direct HL 拒合并、native image upload 仅首包检测(备查)；10 EOP 位(tagLo>>15)仅 RD 激活时复位 serial，经典路径待核(待核)	zhz3项目完整技术档案.md 41520-41614
FINDING	开关矩阵补录：SKIP_SCISSOR env PS2X_GS_SKIP_SCISSOR 577-581 默认关，早退分支 8485-8493，skipNote 1097-1199，计数 1204-1218；ASYNC 128-138 默认关；BATCHPOP 145-158 默认 ON 每批最多 64 包；GIF_COALESCE 204-220 默认 ON 合并块上限 64KiB；缓冲池回收桶 256B-1MiB、thread-local stash、池上限 64MiB(176)	zhz3项目完整技术档案.md 41365-41375, 41406
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41667-41862	ok	B2 G2-0 证据：SKIP_SCISSOR 门禁静态定位(读取/聚合/早退/判定/计数/寄存器路径)、N1 zpkt 两口径算术与锁定、N2 全 33 窗 gsq/gsq2/wait 重算、战区边界注记、未验证 4 项
DOC	_diag/r10_b2_g2-0_evidence.md	41667-41861	obs3 日志 3040 行 wait/gsq/gsq2 各 33、zpkt 4 快照；skipNote 外扩 1px 余量 kScissorMarginPx=1.0f、退化 scissor 不计 disjoint、NaN/Inf 顶点不跳过
FINDING	N1 口径锁定：口径甲累计终值 zero=33363/image=26546=79.57%(L2689)，区间增量求和交叉核对一致；口径乙快照值直接 Sum(零 91663/图 72928=79.56%，parse_obs_logs.ps1:43) 把同一计数器重复计入，不得称逐窗合计；obs/obs2 未分窗重算	zhz3项目完整技术档案.md 41787-41814
FINDING	N2 全 33 窗：gsq producer_blocks 11-34(L731=11/L2261=34)、peakKb 8349-8447、pkts 3136-3776；gs_busy_ms 3933-6341、gs_idle_ms 0-18113；gsq2 draws 149586-310881、submit_ms 2827-4238、build_ms 全 0(lean 跳过)；wait fence_max 4839/bp_max 4700/busy_max 4913/idle_max 21906；原始行 gsq L731-L3001、gsq2 L732-L3002、wait L729-L2999	zhz3项目完整技术档案.md 41820-41847
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	41863-42047	ok	B2 G2-0 复核 prompt：A SKIP_SCISSOR 定位、B N1 zpkt 口径、C N2 全 33 窗重算逐项核验请求；本步仅 Gemini 4 Neon 单通道；未验证 4 项
DOC	_diag/r10_b2_g2-0_prompt.md	41863-42046	裁决口径：只读定位不授权改动；放行目标为进入 G2-0-HW 硬件静态审计；前五窗旧口径仅作历史对照
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42048-42058	ok	B2 G2-0 备份 attempt1 Gemini 回执 FAILED code=1060 Precondition check failed，无裁决正文
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42060-42070	ok	B2 G2-0 备份 attempt2 Gemini 回执 FAILED code=1060
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42072-42082	ok	B2 G2-0 备份 attempt3 Gemini 回执 FAILED code=1060
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42084-42100	ok	B2 G2-0 备份 attempt4 Gemini 回执 FAILED code=1060；正式 reply_gemini 与 attempt4 逐字节一致重复副本
DOC	_diag/r10_b2_g2-0_reply_bak_attempt1/r10_b2_g2-0_reply_gemini.md	42048-42058	SID=ZEVftz...tuBQ；FAILED 无裁决正文
DOC	_diag/r10_b2_g2-0_reply_bak_attempt2/r10_b2_g2-0_reply_gemini.md	42060-42070	SID=wHmveF...Hdqg；FAILED
DOC	_diag/r10_b2_g2-0_reply_bak_attempt3/r10_b2_g2-0_reply_gemini.md	42072-42082	SID=tQYuD3...NDbw；FAILED
DOC	_diag/r10_b2_g2-0_reply_bak_attempt4/r10_b2_g2-0_reply_gemini.md	42084-42094	SID=hC7Wc7...q6hw；FAILED
DOC	_diag/r10_b2_g2-0_reply_gemini.md	42096-42100	与 attempt4 逐字节一致（SHA eb73764a...），重复副本
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42101-42154	ok	B2 G2-0 状态记录（通道阻塞未裁决，非通过报告）：四次 wrapper 失败时间线、本机侧自检、合规记录、待基础设施处置 3 项
DOC	_diag/r10_b2_g2-0_status.md	42101-42153	四次 gemini=False attempt=3 exit=1 len=223(18:25:45/18:39:29/18:49:03/18:56:07)；agx cookie 17 键核心登录完整、WebChannel 签名可用；代理 0.0.0.0:65532 PID 948、网关 127.0.0.1:18080 PID 18904 /v1/models 401 存活
FINDING	1060 判定：上游 webchannel 账号/模型前置条件不满足，agx 源码未把 1060 映射到登出/额度类排障项；B2 排除非 prompt 触发/非会话登记损坏/非本机进程锁残留；无权重登换号代理切换；18:23 起 B1R/B3/B4R/B5/C1/DIAGTEST 同样 1060	zhz3项目完整技术档案.md 42139-42140
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42155-42204	ok	B3 G1-S1 prompt：G0 双通道回执、基线实测(HEAD/porcelain/exe/ctest)、B3 四归属文件 + 8 只读候选、台账 15 认领、线程归属纪律、证据边界声明
DOC	_diag/r10_b3_g1-s1_prompt.md	42155-42203	B3 归属：ps2_vif1_interpreter.cpp 202147B、vu1_func.inc 333774B、ps2_vu1_core.cpp 364186B、ps2_vu1_upper.cpp 17893B；台账 15 高/VIF0 解包旧行号 807-845
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42205-42262	ok	B3 G1-S1 prompt_run1：初版范围登记，12 个 VU 同区文件(4 主文件 + 8 共享头/inc)逐一登记 bytes/mtime/SHA；台账 15 与线程归属口径同终版
DOC	_diag/r10_b3_g1-s1_prompt_run1.md	42205-42261	共享文件：ps2_vu1_detail.h 1329B、vu1_flag_ring.h 2257B、vu1_hot_ops.h 24645B、vu1_native_api.h 3347B、vu1_native_hand.inc 109121B、ps2_vu1_lower.cpp 28969B、vu0_func.inc 57273B、vu0_fast.inc 85704B
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42263-42314	ok	B3 G1-S1 prompt_run2：口径修订第 2 次提交，双通道总指挥说明 + 终版范围登记(4 归属/8 候选)；不拼接旧回执
DOC	_diag/r10_b3_g1-s1_prompt_run2.md	42263-42313	通道 A=Gemini 4 Neon via agx、通道 B=GPT-6.1 Terra via chatgpt-web-mcp；各独立给对错结论
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42315-42353	ok	B3 G1-S1 正式 Gemini 回执：对/通过放行 Step2；基线复述完整，边界收紧准确，无走偏新风险
DOC	_diag/r10_b3_g1-s1_reply_gemini.md	42315-42352	conv c_ef2d5e8ff7ad3a34 requestId r_c27e53d67b55fc03；Step2 衔接提醒补记 PS2Recomp 子模块 HEAD/status 摘要
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42354-42391	ok	B3 G1-S1 reply_gemini_run1 备份：第 1 次回执留痕(原始曾被第 2 次失败调用覆盖)；通过并放行 Step2，附 2 项边界提醒
DOC	_diag/r10_b3_g1-s1_reply_gemini_run1.md	42354-42390	conv c_ef2d5e8ff7ad3a34 requestId r_3ac0cba4c333dede；vu0_func.inc/vu0_fast.inc 不得默认划为 B3 无条件可写域；线程交叉取证须附文件:行号与逐字日志
DOC	_diag/r10_b3_g1-s1_reply_gemini_run2.md	42392-42396	与 r10_b1_g1-s1_reply_attempt2_gemini.md 逐字节一致（SHA b5358535...），重复副本
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42397-42435	ok	B3 G1-S1 reply_gemini_run3：独立裁决对/通过放行 Step2；范围收紧消除跨区写域重叠隐患
DOC	_diag/r10_b3_g1-s1_reply_gemini_run3.md	42397-42434	conv c_ef2d5e8ff7ad3a34 requestId r_6619aa4ee8123494；vu0_*.inc 等 8 文件划为只读候选不视为可写范围
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42436-42461	ok	B3 G1-S1 正式 GPT 回执：对/通过同意进 Step2；身份凭据待封装脚本核验(退出码/model/answerTier)，核验前记待凭据核验
DOC	_diag/r10_b3_g1-s1_reply_gpt.md	42436-42460	conv 6b24ec7f-edac-83e8-b6c5-1fd8f17b55e7；Gemini 附件 c_ef2d5e8ff7ad3a34 非空明确通过；未独立重跑命令不能仅凭状态行证明源码未变化
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42462-42489	ok	B3 G1-S1 reply_gpt_run1：暂不放行(门禁证据不足，非判定 VIF0 问题存在)；要求收紧范围、保留两证据边界、亲自完成两通道调用并核验原始回执
DOC	_diag/r10_b3_g1-s1_reply_gpt_run1.md	42462-42488	conv 6b24e440-b298-83ee-a769-f25c2e4fb31c；ps2_vu1_lower.cpp/vu0_func.inc/vu0_fast.inc 仅作只读候选；任一回执缺失/无效/未放行保持停工上报
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42490-42588	ok	B3 G1-S1 报告：基线实测命令表、4 归属+8 候选清单、双通道回执身份字段与裁决原文、5 条附加条件、4 次重提历史、未决风险；含两份 g1-s2_evidence 重复副本登记
DOC	_diag/r10_b3_g1-s1_report.md	42490-42577	最终双通道通过进 Step2；GPT JSON response 1023 字符；wrapper 16:20:15 退出码 0 含 DUAL_CHANNEL_REPLIES_RECEIVED；Gemini conv c_ef2d5e8ff7ad3a34
DOC	_diag/r10_b3_g1-s2_evidence.md	42579-42583	与 r10_attach/171032_2e875f_6_r10_b3_g1-s2_evidence_v2.md 逐字节一致（SHA caa37b19...），重复副本
DOC	_diag/r10_b3_g1-s2_evidence_v2.md	42584-42588	同上重复副本（SHA caa37b19...）
FINDING	B3 重提历史：1 GPT 段等锁 1800s 超时 gpt=False exit2；2 Gemini 等锁超时(122B 失败回执)、GPT 暂不放行 exit2；3 Gemini ok 放行、GPT 三次 attempt 480s 超时无有效回执，wrapper 挂起 TaskStop 清理；4 gemini=True/gpt=True(chars=1023) 双通道通过	zhz3项目完整技术档案.md 42568-42571
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42589-42679	ok	B3 G1-S2 prompt：台账 ID15 VIF0 解包源码定位逐项核对、游戏命中未验证状态、四线程身份与 waitTicks 映射、VU1 LAZY_UNDO/emptyKick 约束核查、T1-T14 测试规格
DOC	_diag/r10_b3_g1-s2_prompt.md	42589-42678	父仓 HEAD cb0e586a(17 行)；子模块 PS2Recomp HEAD 4a2cbbb98bcaba(27 行 23M+4??)；VIF0 缺陷条件 807 if(m_vu0Data && pos+totalBytes<=sizeBytes && vl==0u)
FINDING	VIF0 解包缺陷对照：vl≠0 不写目标但仍消耗源字节(807 门禁、843 pos+=totalBytes)；vl=0 路径 831-840 为 32 位裸拷贝无 USN 零/符号扩展；STMASK 711-717 未参与写入选判定；打包源 4 字节 stride 与连续压缩布局不符；cl/wl 仅 821-826 截断跳过，缺跨度/越界显式检查与 fast/sync 分流；VIF1 对照 3440 写入门禁、3408 zeroExtend、3495-3507/3529-3543 符号扩展、3312 maskEnable、3460-3478 mask 判定	zhz3项目完整技术档案.md 42617-42625
FINDING	四线程身份：Vif1Worker memory:1057-1062、Dma1Copier memory:1201-1206(同 VIF1 异步侧非 GS 线程)、GsWorker arbiter:298-300 启动 585-592、EE GameThread ps2_runtime.cpp:9234-9236；waitTicks [0]vif1_fence 1431/1538、[1]vif1_enqueue 1336/1356、[2]gs_fence arbiter:437、[3]gs_backpressure arbiter:286/607、[4]vif1_worker_busy memory:1136/1145、[5]n 计数 1608、[6]vif1_worker_idle memory:1087；跨线程时间不可相加	zhz3项目完整技术档案.md 42639-42650
FINDING	VU1 约束：LAZY_UNDO env PS2X_VU1_LAZY_UNDO 594-616 默认 OFF，使用点 6788-6792 仅注释骨架；emptyKick 无早退，prims==0 仅增 idle/emptyKicks/zeroKick 审计计数；现存早退 FX fallback 6731-6750、PC 守卫 6752-6759、Memo skip 6760-6785(PS2X_VU1_FUNC_MEMO)；审计 env PS2X_VU1_AUDIT/PS2X_VU1_HIST 默认关；禁止复活 emptyKick 早退	zhz3项目完整技术档案.md 42660-42662
FINDING	VIF0 命中状态未验证：r7/r8/r9 日志 10008000 仅 44 份各 1 条 mod=1 链模式 qwc=0 madr=0；dmaaudit emptyChain(v0=0,v1=0,gif=0)，ch[] 索引口径待核实；函数体 660-852 无 ps2xSafeLog/printf 探针；absence of log ≠ absence of payload；MPG 路径 735-757 独立未发现同类缺陷	zhz3项目完整技术档案.md 42631-42635
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42680-42874	ok	B3 G1-S2 返工版 prompt_for_gpt_with_gemini：三层分级(已证实事实/条件性风险/待验证)、线程归属补生产者混合待核实、T1-T15 用例矩阵(oracle 支持/现状观测/暂不能判通过)、STCYCL 两套算例；末尾内联本批 Gemini 回执
DOC	_diag/r10_b3_g1-s2_prompt_for_gpt_with_gemini.md	42680-42873	Gemini conv c_ef2d5e8ff7ad3a34 requestId r_c55cd9089ac0baa9 裁定对/通过放行 G1 Gate 汇总；前次 4 项纠偏(cmd u32+LE、T2 零扩展、T10 移位、载荷/对齐字节)全部到位
FINDING	VIF0 风险分级：R1 窄格式不写目标+源字节仍消耗(条件性)；R2 打包 stride 4 字节错位(写块复用前须修)；R3 掩码语义缺失(取决于 maskEnable=1 命中未验证)；R4 USN 扩展缺失；R5 V4-5 位宽 776/781 为代码内部假设不得作 oracle；STMOD vif0_regs.mode 写于 698、STROW 723/STCOL 731 捕获但写块未用	zhz3项目完整技术档案.md 42722-42726, 42718-42719
FINDING	waitTicks 归属细化：索引 0/1/2 主归 EE 主线程(worker 守卫+调用链，未线程 ID 采样证实)；索引 3 gs_backpressure 生产者混合(EE PATH3 提交侧 memory:4370/4312/4341/4360 + Vif1Worker GIF 回调 interpreter:2792/2810/3262)，生产者待核实；索引 4/6 属 Vif1Worker；producer_blocks 构成同索引 3 待核实	zhz3项目完整技术档案.md 42749-42756
FINDING	测试矩阵分级：T1 S-32 广播/T2 S-16 零扩展/T3 S-16 符号扩展/T7 V4-16 符号 stride=2 为 oracle 支持；T4/T5 S-8、T6 V4-8、T8 V4-5、T12 TOPS 偏移为暂不能判通过；T9 mask/T10 STCYCL/T11 窄格式/T13 越界/T14 num=0/T15 STMOD/row/col 为现状观测+部分待 oracle；V4-5 本地 tools/unpack_simd_test.cpp 仅覆盖 VL=0/1/2 无 VL=3 分支	zhz3项目完整技术档案.md 42800-42817
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	42875-43023	ok	B3 G1-S2 prompt_v2：Gemini 单通道版（GPT 已停用），内容与返工版 prompt 同：三层分级、线程归属、T1-T15 矩阵；裁决通道说明 17:25 用户指令切换
DOC	_diag/r10_b3_g1-s2_prompt_v2.md	42875-43022	不索取不要求 GPT 回执，不以缺 GPT 回执阻塞或拒裁；G2 启动 LAZY_UNDO 须先满足全部等价条件并经裁决通道批准
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	43024-43065	ok	B3 G1-S2 reply_gemini.bak-s2v1：第 1 版 Gemini 回执备份；对/通过放行 G1 Gate 汇总；移交 B5 补充提示 V4-5/cl<wl/cl>wl/m=0/1 对照
DOC	_diag/r10_b3_g1-s2_reply_gemini.bak-s2v1.md	43024-43064	conv c_ef2d5e8ff7ad3a34 requestId r_cf11cc42947d30b2；T1-T14 规格覆盖核心语义未越权改写测试源/CMake；未对日志未见命中作反向推论
SUMMARY	unit_14	2026-12-20	range 35922-43065 (7144 lines)	read_bytes=690751	spec_total_bytes=697826	arcline=69	doc=81	finding=50	incomplete=0	notes=区间内多处为回执/证据重复副本，已按标题登记 DOC 不重复展开；条目 19 内含 5 份重复副本；spec 条目 65 标题在档案中为 g1-s1_report.md 另含两份 g1-s2_evidence 重复副本；spec 条目 68 在档案中为 prompt_v2.md，正式 Gemini 回执内联于条目 67 末尾

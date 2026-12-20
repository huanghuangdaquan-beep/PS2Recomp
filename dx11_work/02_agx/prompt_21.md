# 取码阶段 · 批次 10：补读同步（第 1 棒补篇新结论回灌，核对 + 必要补丁）

背景：第 1 棒补读了全部 665 份经验材料，产出补篇。现把其中与 DX11 后端 / 老电脑优化 / 全游戏适配 / 落点相关的新结论同步给你。请**逐条核对你前几轮已产出的代码**，区分三类：
- **已一致**：一句话说明当前代码哪一处已满足；
- **需补丁**：给出最小可落地代码片段（沿用既有命名/类型，缺口标 `【实现待定】`）；
- **一期不做/仅文档**：明确标注，不写实现。

## 补篇新结论（逐条）

### A. 上游环境变量全集（项目本地名为主，上游名作别名识别）

补篇记录上游 `sec_4.1.txt` / `sec_4.2.txt` 的开关（默认全关；未设/0 保持基线路径）：

| 上游变量 | 作用 | 你的现状/待办 |
|---|---|---|
| `PS2X_GS_DX11=1` | 启用 DX11 后端，优先级高于 Vulkan | 项目本地现为 `PS2X_GS_BACKEND=cpu|dx11`；请在配置加载器加别名：`PS2X_GS_DX11=1` 等价 `PS2X_GS_BACKEND=dx11` |
| `PS2X_GS_COMPARE=1` | 同时跑参考 CPU 后端，每 present 对比 VRAM | 现有 `PS2X_GS_COMPARE` 已识别；确认 compare 模式下 CPU 后端作为逐帧对照基准的接线点 |
| `PS2X_DX11_BATCH=0` | 关闭图元合批，回逐图元 Draw | 项目本地 `PS2X_GS_DX11_BATCH`；确认别名 |
| `PS2X_DX11_BATCH_MAX=N` | 批大小上限（1..kMaxBatchPrims，默认 256） | 现有 `PS2X_GS_DX11_CLUT_SLOTS` 之外请补批大小上限配置项（一期默认关、默认值 256） |
| `PS2X_DX11_STAT_EVERY=N` | 每 N 次 present 打一行 `[dx11]` 统计（默认 10；0/1=每 present） | 对应现有 `PS2X_GS_DX11_DIAG_INTERVAL=60`；核对默认值口径，补别名 |
| `PS2X_DX11_SKIP_EMPTY=1` | 跳过 CPU 回退中可证明零像素分支；位掩码 1..15：bit0=sprite-outside，bit1=sprite-empty，bit2=tri-degenerate，bit3=tri-bbox-empty；默认 0 | 现有 `PS2X_GS_DX11_CPU_ASYNC` 等无此位掩码；请补一个 skipEmpty 位掩码配置（一期默认 0），并在 eval/回退处注释哪些位一期只计数不剔除 |
| `PS2X_DX11_DYNAMIC_RING=1` | primsBuf 建 DYNAMIC，Map(WRITE_DISCARD) 上传，替代 UpdateSubresource；默认 0 | 对应现有 ring 设计；确认 ring 创建路径与该开关口径 |
| `PS2X_DX11_PERF_PROBE=0|1|2`（别名 `PS2X_DX11_NULL_PS=1`=probe1） | 0 正常；1 保留提交/绑定/Draw/上传但 VS/PS 早返回（不采样、不 Interlocked UAV）；2 保留 unpack/bbox/槽填充/统计但跳过实际 Draw；打 `[dx11:probe] mode=... avgFrameMs=` | 现有 `PS2X_GS_DX11_PERF_PROBE=0`；核对 0/1/2 三态语义是否齐备，不齐的标注【实现待定】 |
| `PS2X_DX11_FRAME_DIAG=1` | 每 present 增量（prims/draws/coveredPx/area/kicks）、前 64 图元哈希重复率、>500ms 帧尖刺快照 | 一期诊断开关，默认关；列出需要新增的计数字段（不要求完整实现） |
| `PS2X_DX11_PRIM_DIAG=1` | 每 60 present 帧图元数、Top-3(type,fb,zb,tex)、邻帧顶点哈希多重集重复率 | 同上，诊断字段清单 |
| `PS2X_DX11_COVERED_PX=1` | CPU 左上角几何覆盖估计（像素中心、scissor 裁剪；忽略 Z/alpha/ATST/FBMSK）计入 coveredPx_ | 诊断计数，默认关 |
| `PS2X_DX11_INST_SLOT=0|1` | 静态逐实例身份 VB（SLOTID）+ StartInstanceLocation 替代逐子批 slotCb Map；一期**不做**，标注 |
| `PS2X_DX11_HW_RT_SURVEY=1` / `SURVEY_EVERY=N` | 纯计数调研（不拒绝、不改渲染）；ZTST/zmask/ABE/ALPHA/ATST/AFAIL/fbpsm/zpsm/TEX0+PSM/页重叠/图元类型/独立拒绝计数 + 提交顺序解析切换预测 | 现有 HW_RT 调研口径；核对计数项清单 |
| `PS2X_DX11_UPD_DIAG=1` / `UPD_EVERY=N` | 上传路径 QPC 分解（uploadRunSlots/slotCb/legacy prim upload/other）+ 字节与次数；关闭时零 QPC | 诊断，默认关 |
| `PS2X_DX11_PRESENT_INTERVAL=N` | DXGI 同步间隔，默认 1（0=不等待） | 若一期后端自建交换链，补该配置；若一期 present 仍走 raylib，标注【实现待定】 |

### B. 合批（instanced batch）设计口径——一期默认 OFF，仅记录为未来路径

- 上游：图元块是多槽 StructuredBuffer（`kMaxBatchPrims` 槽）；屏幕包围盒**两两闭区间不相交**的连续图元累积进一次 `DrawInstanced(4, N)`，VS 用 `SV_InstanceID` 选槽；每槽带完整状态（含 CLUT 槽），状态切换不拆批；包围盒相交/批满/影响 VRAM 的调用先冲刷待批。
- 你当前实现：逐图元 `Draw(4,1)`，批处理默认 OFF（与上游 `BATCH=0` 基线一致）。请在后端/头文件注释里写明未来合批的槽位布局、冲刷触发条件与 instancing 预留位；不要求实现 instancing 路径。

### C. GPU 路径图元类型

- 上游 GPU 路径：三角形 + 精灵（sprite）；transfers、CLUT loads、lines、points、不支持格式全部回退被包裹的 CPU 后端。
- 请核对你的 eval 准入：精灵（sprite）一期是否被回退 CPU？给出明确口径——若一期 sprite 走 CPU，在 eval 拒绝原因注释里补一条 `sprite` 理由；若计划 GPU，说明依赖哪些未验特性。

### D. Present 生命周期状态机

- 上游状态机：`Never / Ok / PermanentFail`（shader/驱动拒绝、坏描述符，不重试）/ `TransientFail`（设备移除、窗口未就绪，有界重试）。旧版一次性 `tried` 锁存是缺陷：瞬态失败会整进程禁用 DX11 且不释放部分 swapchain。
- 请核对你设备层当前 `deviceLost_/dxReady_` 是不是一次性锁存；若是，给出最小状态机枚举（三态 + 有界重试次数/退避字段）的补丁；一期不接 DXGI 交换链时，标注哪些字段保留、Present 回退 raylib。

### E. VRAM 模型与读取口径

- 上游：LOCAL→HOST 不建模，`ConsumeLocalToHostBytes` 返回 0；`ReadVram/WriteVram/SnapshotVram` 仍直达纹理 store（供调试面板、GS recorder）。
- 核对你这三个方法 + `ConsumeLocalToHostBytes` 的实现是否符合；不一致给补丁。

### F. CLUT 自渲染目标取回退路径

- 上游安全路径：CLUT 源内存是一张已被画过的渲染目标（TEX0.CBP 落在活动目标内、之后无上传覆盖）时，store 从目标 GPU 取 CSM1/CSM2 源像素，经重解释 fetch 到 256×1 目标、返回 1KB 原始字，按目标版本缓存；实测各区域 1–4 无 CLUT 来自 RT。
- 你当前 CLUT 备忘录未比较 tbp0/tbw/psm；请把“CLUT 自 RT 取回退”标 `【实现待定】`，写清触发条件、256×1 目标与版本缓存字段；不要求实现。

### G. 自适应分辨率梯子口径冲突

- 上游梯子：`{0.35,0.4,0.5,0.6,0.7,0.8,0.9,1.0,1.15,1.3,1.5,1.75,2.0}`；占比 <92% 降档、>97% 升档，15s 锁定期防抖动。
- 你现有 perf_ladder 的档位/阈值/锁定期与之不同。请：把常量集中到一处配置注释；标注两份口径并列、**落地前以本机实测为准**，不预设 auto 可用；一期 `PERF_LADDER=0` 默认关。

### H. 老电脑优化补充项

1. 空图元/退化三角形/包围盒零像素先在 CPU 侧剔除（对应 `SKIP_EMPTY` 位掩码，见 A）；透明零贡献批次一期只计数。
2. Present 拷贝削减：`ConsumeLocalToHostBytes` 不建模；present 路径减少冗余拷贝（现有 latchHostPresentationFrame→memcpy→UpdateTexture 链不动）。
3. FINISH 同步：一期单次往返，不做重叠历史/GPU 时间戳（现有 GPU_TIMING=0）。
4. 线程生命周期红线：任何新增 GS/提交/探针线程必须有 stop 原子标志 + 条件变量 + join；停机顺序先封提交入口再 notify 全部 CV 再 join；禁止 detach；探针守护线程随运行时退出序列结束。一期 `CPU_ASYNC=0` 不新增后台线程；请在后端注释里写清这条红线。
5. 编译基线：x86-64-v2（SSE4.2/POPCNT）；禁 `/fp:fast`（保护 VU1 bit-exact）；AVX/AVX2 走运行时 CPUID 探测失败回退 SSE4.2。

### I. CMake 目标名更正（事实核对）

- 真实静态库目标：`ps2_runtime`（`ps2xRuntime/CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`，GS 源显式列在 378–399）。你上一轮片段里 `PS2X_RUNTIME_TARGET=ps2xRuntime` 是占位。请把 CMake 片段更正为：`target_sources(ps2_runtime PRIVATE ...)`、`target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler)`、include 目录挂 `ps2_runtime`；HLSL 拷贝 target 依赖 `ps2_runtime`。

## 交付格式

- 按 A–I 分节，每节先「核对结论」再「补丁/标注」；补丁给完整片段，不要省略号。
- 与前几轮既有命名/类型保持一致；不改 `GSRasterBackend` 纯虚签名；不破坏 CPU 路径。
- 若输出截断，结尾标注「未完成: <节/片段>」，下一轮 `-r` 续问。

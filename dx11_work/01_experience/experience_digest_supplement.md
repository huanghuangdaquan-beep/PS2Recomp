# 经验纪要补篇（第 1 棒续作）· experience_digest_supplement.md

> 配套主纪要：`experience_digest.md`；全量覆盖清单：`coverage_665.md`。
> 本补篇只收录本轮补读中**新提取**、主纪要尚未覆盖或需修订的结论；每条带逐字出处文件名。
> 口径：推断显式标注【推断】；未通读件未参与本补篇结论。

## 0. 本轮补读范围与诚实性说明

- 本轮确已通读全文的独立文档清单见 `coverage_665.md` 中“已读=是”的行；另有 `sec_4.1.txt`、`sec_4.2.txt` 仅通读头部注释段（架构/环境变量/生命周期说明），源码主体未逐行读。
- 其余蜂群过程回执（reply/prompt/evidence/attempt 等）、各轮 builder/critic 报告、q01–q37 教程分段、`zhz3项目完整技术档案.md`（21.7MB，内嵌 883 份文档副本）、`zhz3_dx11.md`（1.05MB）本轮未逐字通读；其结论如需引用，须先补读原文，不得据本补篇转述下结论。
- 本补篇不重复主纪要已固化的数字（UAV ~1.0 FPS、shadePx 1,851,700,305、漏斗 19 项、ABE=1 99.98%、FGE 96.94%、320B/512 槽/160KiB、环 fence 红线、HD4400 无 Vulkan、SSE4.2 基线、日志 2.7GB/7fps 等）。

---

## 1. DX11 GS 渲染后端（补充）

### 1.1 总体架构（来自上游 DX11 后端源码头部注释，逐字）

出处：`sec_4.1.txt`（r15_md_extract）。

- **包裹式架构**：DX11 后端 `Wraps GSCpuBackend`；GPU 只处理 **triangles + sprites**，HLSL 是 `vk/gs_draw.vert` + `vk/gs_draw.frag` 的移植；**transfers、CLUT loads、lines、points 以及不支持的格式全部回退到被包裹的 CPU 后端**。
  - 对 ps2recomp 的落点含义【推断】：可仿照“新建 `GSDx11Backend` 持有 `GSCpuBackend` 指针，按图元/格式在 GPU 路径与 CPU 后端间分发”，而不是先重写 GS 全量光栅。
- **VRAM 模型**：4MB GS 本地内存放在一个 structured UAV buffer；PS2 swizzle 通过共享页表 `GSMem::ExportPageTable` 导出（顺序与 GLSL `T_*` offset 一致）。
- **双副本 + 页粒度同步**：`gpuColor_/gpuZ_`（GPU 写过、待下载）、`hostNewer_`（CPU 写过、待上传）；**8KB 页粒度** PageSet；设计与 VK 版一致（`Same PageSet design as the VK file`）。
- **无 fragment interlock 的保序手段**：D3D11 无 `GL_ARB_fragment_shader_interlock` 等价物；靠“**每图元一次 Draw()**”——单图元对每个像素最多光栅化一次，draw 内普通 per-word RMW 无竞争；16-bit PSM 保留掩码原子半字 RMW。D3D11 单图形时间线：draw N 的 UAV 写对 draw N+1 可见，跨图元保序无需 barrier。
- **SM5 精度限制**：Gen9 之前 Intel 硬件 shader 无 double；GLSL 的 Z 插值（double）改写为 **double-single（两 float）** 算术；对所有 PS2 Z 幅值（<2^32）精确。
- **批处理槽位**：图元块是多槽 `StructuredBuffer`（`kMaxBatchPrims` 槽）；**屏幕包围盒两两闭区间不相交**的连续图元累积进一次 `DrawInstanced(4, N)`，VS 用 `SV_InstanceID` 选槽；每槽带完整状态（含 CLUT 槽），状态切换不拆批；包围盒相交/批满/影响 VRAM 的调用先冲刷待批。`PS2X_DX11_BATCH=0` 恢复旧的逐图元路径。

### 1.2 环境变量全集（逐字，出处 `sec_4.1.txt`、`sec_4.2.txt`）

GS 光栅后端（`sec_4.1.txt`，默认全关；未设/0 保持基线路径）：

| 环境变量 | 作用 | 出处 |
|---|---|---|
| `PS2X_GS_DX11=1` | 启用 DX11 后端，优先级高于 `PS2X_GS_VULKAN` | `sec_4.1.txt` |
| `PS2X_GS_COMPARE=1` | 同时跑参考 CPU 后端，每 present 对比 VRAM（`[dx11cmp]`，语义同 `[vkcmp]`） | `sec_4.1.txt` |
| `PS2X_DX11_BATCH=0` | 关闭图元合批，回到逐图元 Draw | `sec_4.1.txt` |
| `PS2X_DX11_BATCH_MAX=N` | 批大小上限（1..`kMaxBatchPrims`，默认 256） | `sec_4.1.txt` |
| `PS2X_DX11_STAT_EVERY=N` | 每 N 次 present 打一行 `[dx11]` 统计（默认 10；0/1=每 present）；析构时打末行 | `sec_4.1.txt` |
| `PS2X_DX11_SKIP_EMPTY=1` | 跳过 CPU 回退中可证明零像素的分支；位掩码 1..15：bit0=sprite-outside，bit1=sprite-empty，bit2=tri-degenerate，bit3=tri-bbox-empty；默认 0=旧行为 | `sec_4.1.txt`（引 `r7_b1_report.md`） |
| `PS2X_DX11_DYNAMIC_RING=1` | primsBuf 建为 DYNAMIC，Map(WRITE_DISCARD) 上传，替代 UpdateSubresource；默认 0 | `sec_4.1.txt` |
| `PS2X_DX11_RUNBATCH=1` | 覆盖 SubmitRun：整轮一把锁、一次 run 级槽位上传、逐批 DrawInstanced + 槽基 cbuffer；默认 0=基线 SubmitRun 循环 | `sec_4.1.txt` |
| `PS2X_DX11_PERF_PROBE=0|1|2`（别名 `PS2X_DX11_NULL_PS=1`=probe 1） | 0 正常渲染；1 保留 CPU 提交/绑定/Draw/上传但 VS/PS 早返回（不采样纹理、不 Interlocked UAV）；2 保留 unpack/bbox/槽填充/统计但跳过实际 Draw；打 `[dx11:probe] mode=... avgFrameMs=` | `sec_4.1.txt` |
| `PS2X_DX11_FRAME_DIAG=1` | 每 present `[dx11:present]` 增量（prims/draws/coveredPx/area/kicks）、前 64 图元哈希重复率、>500ms 帧尖刺快照 `[dx11:spike]` | `sec_4.1.txt` |
| `PS2X_DX11_PRIM_DIAG=1` | 每 60 present `[dx11:primdiag]`：帧图元数、Top-3(type,fb,zb,tex)、邻帧顶点哈希多重集重复率 | `sec_4.1.txt` |
| `PS2X_DX11_COVERED_PX=1` | CPU 左上角几何覆盖估计（像素中心、scissor 裁剪；忽略 Z/alpha/ATST/FBMSK）计入 coveredPx_ | `sec_4.1.txt` |
| `PS2X_DX11_INST_SLOT=0|1`（默认 0） | 用静态逐实例身份 VB（SLOTID）+ StartInstanceLocation 替代逐子批 slotCb Map(WRITE_DISCARD)/Unmap；不支持设备安全回退 slotCb 路径并一次性记录；slotCb 在 {first,probe,inst} 未变时跳过 Map | `sec_4.1.txt` |
| `PS2X_DX11_HW_RT_SURVEY=1` | 纯计数调研（不拒绝、不改渲染）；每 `PS2X_DX11_SURVEY_EVERY` present 打 `[dx11:hwrt_survey]`；覆盖 ZTST/zmask/ABE/ALPHA/ATST/AFAIL/fbpsm/zpsm/TEX0+PSM/FB-Z-TEX 页重叠/图元类型/独立拒绝计数 + 提交顺序 HW↔UAV 解析切换预测 | `sec_4.1.txt`（引 `r9_b1_report.md`） |
| `PS2X_DX11_SURVEY_EVERY=N` | 调研窗口 cadence（默认 60） | `sec_4.1.txt` |
| `PS2X_DX11_UPD_DIAG=1` | 上传路径 QPC 分解（uploadRunSlots/slotCb/legacy prim upload/other）+ 字节与次数；`[dx11:upd_diag]`，随 `PS2X_DX11_UPD_EVERY`（默认 60）；关闭时零 QPC 调用 | `sec_4.1.txt` |

Present 路径（`sec_4.2.txt`）：

| 环境变量 | 作用 | 出处 |
|---|---|---|
| `PS2X_DX11=1` | 启用 DX11 present（由 `ps2x_dx11_present_active` 判定） | `sec_4.2.txt` |
| `PS2X_DX11_PRESENT_INTERVAL=N` | DXGI 同步间隔，默认 1（0=不等待） | `sec_4.2.txt` |

### 1.3 Present 路径与生命周期（补充主纪要未覆盖的部分）

出处：`sec_4.2.txt`。

- 路径：RGBA 帧 → 动态纹理 → 信箱（letterboxed）全屏三角形 → `IDXGISwapChain::Present`；用于无 Vulkan 驱动的 GPU（HD4400），去掉软件 Vulkan（lavapipe）present 成本（**约 51 ms/帧**）。
- **上游现状**：窗口仍以 `SDL_WINDOW_VULKAN` 创建，Vulkan 设备保持初始化（rdgfx/fsr 路径不动）；只把经典帧 blit + Present 改道。D3D11 初始化失败时 `ps2x_dx11_present_rgba` 返回 0，调用方回退 Vulkan 路径。
- **生命周期状态机**：`Never / Ok / PermanentFail`（shader/驱动拒绝、坏描述符，不重试）/ `TransientFail`（设备移除、窗口未就绪，有界重试）。旧版一次性 `tried` 锁存是缺陷：瞬态失败会让 DX11 整个进程被禁用且不释放部分 swapchain；新状态机做有界重试。
- **对 ps2recomp 的关键差异（不能 1:1 接线）**：本项目窗口走 raylib 5.5，**既无 Vulkan 设备可保留，也无 Vulkan 回退路径**；`sec_4.2.txt` 依赖的 `ps2xSdlGetNativeWindowHandle()`、SDL_Vulkan 窗口、`ps2xSdlPresent()` 接线点在本项目不存在。【推断】本项目若做 DX11 present，需从 raylib 窗口取 HWND，自建 D3D11 设备/交换链，失败后只能回退 raylib/rlgl 现有 present，不能照搬上游“回退 Vulkan”。

### 1.4 哪些图元/格式走 GPU、哪些回退 CPU（补充清单）

出处：`sec_4.1.txt`；与主纪要第 4 章回退策略对齐。

- **GPU 路径**：三角形、精灵（sprite），HLSL 移植自 `gs_draw.vert/.frag`。
- **回退 CPU 后端**：图像传输（transfers）、CLUT 加载、线段（lines）、点（points）、不支持的格式；以及 `PS2X_DX11_SKIP_EMPTY` 未覆盖的空图元回退。
- **CLUT 自 RT 取回退安全路径**：当 CLUT 源内存是一张已被画过的渲染目标（TEX0.CBP 落在活动目标内、之后无上传覆盖），store 从目标 GPU 取 CSM1/CSM2 源像素，经重解释 fetch 到 256×1 目标、返回 1KB 原始字，按目标版本缓存；这是安全路径，实测各区域 1–4 无 CLUT 来自 RT。出处：`native-port.md`。
- **LOCAL→HOST 不建模**：`ConsumeLocalToHostBytes` 返回 0；`ReadVram/WriteVram/SnapshotVram` 仍直达纹理 store（供调试面板、GS recorder 使用）。出处：`native-port.md`。

### 1.5 已知缺陷与修复（补充主纪要台账）

- **R7 槽填充失败 abortAt**：修复前用 `runFailFirst_` 存在 off-by-batch；`fill-fail abortAt` 现改用 `runFailFirst_`；legacy flush 把 `g_slotBase` 复位 0；`frameWall` 在 `pullGpu` 之后盖时间戳；`[dx11:present]` 新增 `first64PrimOverlap`（真·逐图元多重集匹配），`hash10Repeat` 保留其聚合校验和语义。出处：`sec_4.1.txt`（R8-3 critic fixes）。
- **Present 生命周期锁存缺陷**：见 1.3 旧 `tried` 锁存；缺陷表现为瞬态失败后整进程禁用 DX11、部分 swapchain 泄漏。出处：`sec_4.2.txt`。
- **线程生命周期红线（critic 复核）**：vif1/copier/GS worker/探针与日志 daemon 必须有 stop 标志 + 条件变量 + join；停机顺序先封提交入口再 notify 全部 CV 再 join；禁止用 detach 替代 terminate（会把 terminate 缺陷换成悬空访问）；退出/关窗两条 VU1 线程都须结束，无半条命令挂缓冲；探针守护线程须随 PS2Runtime 退出序列一并结束。出处：`r16_critic_report.md`。
- **中断号不得凭 PS2Tek 表硬改**：`iop_memory.cpp` 守卫 `irq<32`，36/40 越界跳过锁存；证据不足前保持“越界诊断、不改常量”，禁止把 DMAC 完成与 SPU2 语音中断混为一类。出处：`r16_critic_report.md`。

---

## 2. 老电脑优化（补充 ROI 清单）

> 排序原则：先消 CPU 单核/内存拷贝/日志税，再谈 SIMD 与渲染。每条给出机制、预期收益、原文实测数据与硬件、在 ps2recomp 的落地位置。

### 2.1 消 IOP/EE 线程上的解释器与慢路径调用（高 ROI）

1. **IOP 混音器占用 EE 线程约 14%**
   - 机制/数据：IOP 声音混音器在 EE 线程侧占用约 14%；VU1 worker 关键路径 12.6–14.3ms。出处：`ps2-ports-review-2026-10-25.md`。
   - 落地【推断】：ps2recomp 的音频/GS 线程划分对齐上游——EE(GameThread)/VU1/GSThread/音频各司其职；先剖析 EE 线程在混音/日志/内存拷贝上的分布，再迁音频缓冲处理。
2. **COP0 Count 时钟停滞 → 时间相关死循环**
   - 机制/数据：COP0 Count 运行时从不更新，基于时钟的循环永不结束；修复经 `readCop0Count/writeCop0Count` 接 EE 调度器周期计数（低 32 位 + 偏置）。出处：`runtime-changes.md`、`ps2-ports-review-2026-10-25.md`。
   - 落地【推断】：ps2recomp 运行时若存在计数器/定时器慢路径，优先保证 guest 时钟单调推进，避免线程自旋空转烧 CPU。
3. **IOP 堆不复用（1.5MB）**
   - 机制/数据：旧 bump 分配器 0x120000–0x1F0000（832KB）从不回收空闲块，989snd 报“failed to allocate memory”；改为单池 0x10000–0x1F0000、first-fit 间隙分配、排序保序。出处：`iop-changes.md`、`ps2-ports-review-2026-10-25.md`。
   - 落地【推断】：ps2recomp 若有 guest 堆/IOP 池，避免只增不减；复用空闲块可降低内存压力与分配抖动。
4. **Scratchpad 快路径**
   - 机制/数据：scratchpad 16KB（0x70000000 与 0xF0000000 别名）按普通内存访问、无副作用；旧路径每次访问走 `runtime->Load/Store`，约 40M 访问/170s（Desert ~37M、slot4 ~156M）；改为访问宏内特判直读直写（对齐访问）。出处：`runtime-changes.md`、`native-port.md`。
   - 落地【推断】：运行时内存访问宏对 scratchpad/特殊地址做内联快路径，去掉每访问一次的函数调用开销。
5. **超块（superblocks）合并**
   - 机制/数据：原生块平均约 7 条指令对；超块合并可省 1–2ms/帧。出处：`ps2-ports-review-2026-10-25.md`。
   - 落地【推断】：重编译代码质量层面合并相邻基本块/减少分发点；属 JIT/重编译器工作，优先级在“消日志税/慢路径”之后。

### 2.2 渲染提交与分辨率（高 ROI，老电脑 GPU 瓶颈次之）

6. **窗口/内部分辨率是老机器显税大头**
   - 实测数据：1280×720 窗口 20.6Hz，640×360 窗口 32.7Hz（DWM 合成差异）；粒子场景 2320 图元/605 批；普通帧 119 批/445 图元（3.7 三角/批）；每批约 58 次 GL 调用、全帧约 6900 次驱动调用。出处：`gpu-performance-2026-10-30.md`。
   - 落地【推断】：低分辨率起步（640×448/360p），提供内部缩放档位；减少批次数与每批驱动调用比单纯降内部分辨率更关键。
7. **自适应分辨率梯子**
   - 机制/数据：梯子 `{0.35,0.4,0.5,0.6,0.7,0.8,0.9,1.0,1.15,1.3,1.5,1.75,2.0}`；占比 <92% 降档、>97% 升档，15s 锁定期防抖动。出处：`gpu-performance-2026-10-30.md`。
   - 【冲突并列】主纪要曾据 `任务书-老CPU性能优化.md` 把 `PS2X_GS_HW_SCALE=auto` 记为“坏”；`gpu-performance-2026-10-30.md` 显示该族已有落地的自动梯子。两份口径并列，以带实测占比/档位/锁定期的后者为更可信；落地前应在 ps2recomp 实测。
8. **丢弃不可见图元**
   - 实测：`PS2X_GS_DISCARD_DRAWS=1` 帧率达 59.6。出处：`gpu-performance-2026-10-30.md`。
   - 落地【推断】：空图元/退化三角形/包围盒零像素先在 CPU 侧剔除，不进 GPU 提交。
9. **环形/常量缓冲布局**
   - 机制/数据：uniform block 192B（`static_assert` 锁死），槽距按 256B 对齐（Intel 16 / AMD 64 / NV 256）；持久环 512KB。出处：`gpu-performance-2026-10-30.md`。
   - 落地【推断】：后端常量缓冲布局按设备对齐口径预留，避免每批重绑/重传。

### 2.3 编译与构建（中 ROI，影响迭代速度而非运行帧率）

10. **构建/工具链**
    - 数据：clang-cl 构建约 100s，MSVC 需 45–60min；`/fp:fast` 未发出 FMA；迭代用 RelWithDebInfo，PCH 头改动全量重建 20–40min，仅 `.cpp` 改动秒级~1min；不要叠加两次构建（曾 rc=1 被迫全量重编）。出处：`ps2-ports-review-2026-10-25.md`、`build-and-run.md`。
    - 落地：ps2recomp 迭代构建优先 Release 内带调试信息；头文件改动最小化；禁止并发构建。
11. **基线指令集（与主纪要一致，再确认）**
    - 数据：`-march=x86-64-v3`（AVX2）对 VU1 0% 收益；fast-math 破坏 VU1 bit-exact；冲突口径见主纪要摘要 11（以实测台账为准）。出处：`gow-native-pc-架构与老电脑流畅优化全解析.md`（EXP-07）。

### 2.4 日志/诊断税（最高 ROI，重申并补变量）

12. **调试日志默认关闭**：`PS2X_TRACE_IOP_IMPORTS=1` 约 40 万行/30s；各 `PS2X_TRACE_*`、`GOW_IO_HIST`、`GOW_GS_HW_*`、`GOW_MPEG_DIAG`、`GOW_AUDIO_*` 全开时显著拖慢；Release 必须编掉。出处：`diagnostics.md`。
13. **冷启动与统计窗口口径**：冷启动到统计窗口约 53s；冒烟日志需 `PS2X_LOG_SYNC=1` 才能及时看到完整输出；增量构建约 9min。出处：`2026-12-17.md`。

---

## 3. 全游戏适配（补充）

### 3.1 黑屏/停滞根因（补充主纪要根因族）

- **SREG 镜像地址映射错误（亚版 EE 自旋）**：亚版 `ae3_version_map.h` 把 US 的 IOP sreg 镜像块 0x0076A6C0 映射为 TENTATIVE 的 0x006DB8C0；亚版真实镜像块是 0x718FC0。HLE `sceSifSendCmd SETSREG/HANDSHAKE` 写错地址，游戏在 `sub_001DBF2C` 轮询 `getSreg(31)==0` 永远读到 0 → EE 自旋：修前 ee_ms≈481、FPS=4、kicks=0/prims=0/pixels=0、pmode=0x0；修后 28–30fps、kicks=1134/3324。出处：`r5_summary.md`。
- **RPC 绑定回退缺失**：握手后游戏 `SifBindRpc(0x11223344)`；LLE 不可绑定时 `canBindRpc=false`，HLE SG2_AUDIO 又被跳过 → bind 返回 server=0，游戏死循环重试刷屏（1GB/100s 日志，ee_ms≈917）；修法：LLE 不可绑定时注册 HLE SG2_AUDIO 回退。出处：`r5_summary.md`。
- **write128 缺 GS 特权寄存器分支**：`sq` 写 0x1200xxxx 被静默丢弃；需加 isGsPrivReg 分支拆两次 write64。出处：`r5_summary.md`。
- **渲染失败锁存可恢复**：标题从 `[RENDERER FAILURE: gs-display]` 恢复需平台侧 `ps2xRendererFailureRecovered()` + 后端在显示重新有效时回调；成功出帧后标题恢复为游戏名。出处：`r5_summary.md`。
- **SMODE2 偏移**（主纪要摘要 15 已列，根因族之一）：寄存器读错偏移 `0x0040` 应为 `0x0020`。出处：主纪要已引 `jp-boot-state-and-measurements-2026-10-30.md`。

### 3.2 花屏/闪烁/纹理/半透明（补充）

- **边缘条带（2x 内部分辨率）**：全屏后处理的 8 像素列条带拷贝、bloom/雾精灵在帧缓冲外采样或被 1 PS2 像素偏移；row0 黑线（GS 线图元）只覆盖半行缩放行。出处：`visual-audit.md`。
- **2x 采样点映射**：顶点按半宿主像素（0.5/scale）偏移而非半 PS2 像素，使覆盖 PS2 像素 [x0,x1) 的图元覆盖宿主像素 [scale·x0, scale·x1)，纹理坐标对齐 PS2 采样点；修复前目标首行/首列不被绘制、滤色拷贝把它抹糊（顶/左/右上亮条）。出处：`runtime-changes.md`。
- **逐精灵 UV 钳制（竖条/缺口字）**：全屏通道、标题 logo、字体以 32 像素条带绘制；逐条带钳制会重复末 texel，在两带间复制出宿主列、每 32 PS2 像素出一条竖线；修复：与前一带共享的边放开钳制（`openSharedSide`），外边缘（电影画面）保持钳制。出处：`runtime-changes.md`、`visual-audit.md`。
- **调色板缓存键缺 cbp**：`paletteFor` 键为 clutHash + cpsm/csm/csa、**无 cbp**，可能返回同哈希另一 CLUT 的缓存；复核后该蓝/绿切换是游戏正常行为，非缺陷。出处：`visual-audit.md`。
- **阴影楔形（墙面黑块）根因是 VU1，不是 GS**：阴影体积两遍（前向 G+=255、后向 G+=1，COLCLAMP=0 环绕），两半只差 VU1 裁剪循环写的 ADC 位；MAC/clip 标志须在写后 4 周期（`kFmacLatency`）跨块边界可见。旧模型在块退出时提交本块最新写标志，循环读到自己上一对标志，两半被同样裁剪，每像素净零（Desert 332/332 vs PCSX2 311/381）。出处：`vu1-native-flags.md`。
- **ZMSK 保序红线（主纪要已列，再确认）**：不得据“ZMSK=0 禁回退”说法直接放行；必须条件原生 + 强制保序回退 UAV（M2 rev2 裁定）。出处：主纪要已引 `ps2_dx11_gs_hw_rt_w2_ringbuffer*` 系列。

### 3.3 存档/记忆卡

- **格式事实**：`.ps2` 8MB = 16384 页 = 8,650,752B；页 528B（512 数据 + 16 ECC），簇 2 页；DBCMAN RPC 0x80001300，MC2 socket 0x8000131C（cmd1 读 31354 次、cmd4 轮询 975）。出处：`memory-card.md`。
- **4 个 IOP 相关修复**：`sceSifSetDmaIntr` 完成回调；`WaitEventFlag` 无线程跑时其余 IOP 线程仍需调度；LWL/LWR 延迟槽；`sceCdReadClock` BCD（UTC+9）。回归 555/555。出处：`memory-card.md`。
- **跨游戏共用记忆卡**：多语言/多翻译共用一个记忆卡目录（`data/<id>/mc0`）。出处：`translations.md`。

### 3.4 音频/FMV 不同步（补充根因与数字）

- **音频采样/缓冲**：989snd 经 LIBSD 原生；2MB 采样 RAM；ADMA 1KB 块 = 256L + 256R 16bit 48kHz；输出延迟目标 100ms，超目标 +5% 快放；菜单 guest 时钟领先约 3.7%；NAX 离环半即中止。出处：`sound.md`。
- **稳定偏差量级**：音频稳定落后画面约 0.1s（常量）；FMV 路径音频落后 PTS 约 90ms。两处口径一致（~0.09–0.1s）。出处：`detail.md`、`fmv.md`。
- **FMV 解码根因**：libmpeg2 0.5.1；序列结束 `0x000001B7`、程序结束 `0x000001B9`；`TEST.ZTE=0` 即无深度测试（曾被误判 ZTST NEVER 导致首帧后冻结）；640×480 流取上 448 行；逐顶点 `aUVClamp` UV 钳制；环回绕归一化；P04MP05 环写指针到端误判。出处：`fmv.md`。
- **音频饱和/音调**：patch24 主音量饱和（24 声 ×14bit 中间量回绕/极性反转）；重采样队列快 5% 同时抬高音调。出处：`audio-standalone-mods-2026-10-26.md`。

### 3.5 区域版本/翻译/其他游戏适配边界

- **代码门禁**：重编译程序只依赖 `.text`；`text_sha1` 相同的原版/民间翻译可跑；代码不同的区域盘（如欧版 SCES-53133）不支持；改动 `.text` 的翻译不支持。出处：`translations.md`。
- **版本移植工作量**：每版本独立 funcmap/template/overrides；6094/6258 函数同尺寸（97.4%）；位移漂移至 +4288B；工具 `build_edition.py/remap_edition.py/port_overrides.py`。出处：`jp-edition-port-2026-10-29.md`。
- **补丁不可跨版本照搬**：再发射指令补丁必须按目标构建重新推导；美版值逐字移植会跳进浮点常量 `0x45000000`（2048.0）死锁；`audit_patches.py` 分 equal/shifted/other。出处：`jp-widescreen-patch-desync-2026-10-29.md`。
- **通用加游戏流水线（8 步）**：识别光盘（boot ELF/CRC/`.text` SHA1）→ 函数表 → 重编译配置（stubs/MMIO/补丁）→ 按游戏注册 override（C++ 替换触硬件/依赖未建模时序的部分）→ 运行时修复（`engine/patches/NN-*.patch`，破坏另一游戏则按游戏分补丁集）→ 光盘布局 → 优化脚本（pad_script）→ `status=playable` 仅当脚本化流程在 AMD 与 NVIDIA 上都到达 gameplay 且画面正确。出处：`adding-a-game.md`。
- **禁止逐游戏硬编码 hack**：主纪要摘要 16 已列；上游红线：未在真机/全量构建验证等价的状态组合一律保序回退 CPU/软件路径。出处：`r10_gate_ledger.md`、`r11_gate_ledger.md`。

### 3.6 重编译器正确性坑（影响通用适配，非单游戏）

- 函数发现并集：已知起点 + 全部 JAL 目标 + J 目标 + `.data/.rodata` 指向 `.text` 的数据字 + 代码构造地址（`lui`+`addiu/ori` 内 8 条）；排除 ≥3 相邻跨 <4KB 的跳转表指针；当前 6482。出处：`elf-and-recompilation.md`。
- 已修翻译缺陷：COP1 `SQRT.S` 操作数是 ft（fs 未用，曾错用 fs）；`RSQRT.S` = fs/sqrt(|ft|)（曾错为 1/sqrt(fs)）；`DIV.S` 零/非规范除数 → sign·|FLT_MAX|（曾 ±INF）；VU0 `VDIV/VSQRT/VRSQRT` 同口径；`BLEZ/BGTZ/BLTZ/BGEZ(+L/+AL/+ALL)` 曾只测低 32 位，R5900 测全 64 位（软浮点 double 库被打坏），修为 GPR_S64。出处：`elf-and-recompilation.md`。
- 73 条“自修改代码”补丁 NOP 实为 `.data` 普通 `sw` 存储（`.data` 被标 WAX 才误判）；其中 0x26C808 一条破坏加载，禁止再加此类补丁。出处：`elf-and-recompilation.md`。

---

## 4. 对 ps2recomp 的落点建议（补充）

### 4.1 接口与后端落地（补充主纪要第 5 章）

- **现有 17 虚方法对照**（主纪要已列映射；补三条与纹理 store 相关）：`ReadVram/WriteVram/SnapshotVram` 在原生纹理 store 模型下仍直达 store，供调试面板与 GS recorder；`ConsumeLocalToHostBytes` 在“不建模 LOCAL→HOST”的后端可返回 0。出处：`native-port.md`。
- **后端形态建议【推断】**：新增 `GSDx11Backend` 实现 `GSRasterBackend`，内部持有 `GSCpuBackend` 作为回退；GPU 只接三角形/精灵，传输/CLUT/线/点/不支持格式走 CPU 后端。保持 `GSCpuBackend` 默认启用且作为逐像素对照基准（对应上游 `PS2X_GS_COMPARE` 思路）。
- **Present 落点**：raylib 窗口取 HWND 后自建 D3D11 设备/交换链；上游 `sec_4.2.txt` 的 SDL/Vulkan 保留与回退接线不可照搬；失败回退 raylib/rlgl 现有 present。
- **线程生命周期**：任何新增 GS/提交/探针线程，先实现 stop 原子标志 + CV + join，停机顺序先封提交入口；日志/诊断线程随运行时退出序列结束。出处：`r16_critic_report.md`。
- **运行时通用服务可参照上游原生化顺序**：scratchpad 快路径 → COP0 Count/EE 时钟 → 原生 DMA 请求 → GS 显示寄存器服务 → GS 中断 SIGNAL(IMR8)/FINISH(IMR9) 投递；这些与渲染后端解耦，可先行。出处：`runtime-changes.md`、`native-port.md`。

### 4.2 配置/开关默认值原则

- 所有 DX11/探针/调研/批处理开关默认 OFF，未设/0 保持基线路径；新开关不得使既有画面/存档/输入/渲染回归。出处：`sec_4.1.txt`、`diagnostics.md`。
- 诊断环境变量（`PS2X_TRACE_*`、`GOW_*`）Release 编掉；调试期可用 `PS2X_LOG_SYNC=1` 及时取日志。出处：`diagnostics.md`、`2026-12-17.md`。

---

## 5. 给 agx 取码子代理的新提问要点（在主纪要 20 条基础上补充）

1. 上游 DX11 GS 后端的源文件名/类名/方法清单；它如何持有并分发到被包裹的 CPU 后端，回退判定在哪个函数。
2. 上游后端的 VRAM UAV 结构：buffer 步长、swizzle 表、`GSMem::ExportPageTable` 导出格式与页粒度。
3. 双副本 PageSet：`gpuColor_/gpuZ_/hostNewer_` 各自置位/下载/上传时机，`pushGpu/pullGpu` 的脏页判定与字节拷贝路径。
4. 合批判定：包围盒闭区间不相交测试的具体实现；哪些事件触发冲刷（相交/批满/VRAM 影响调用）；槽位状态字节布局与 CLUT 槽如何携带。
5. 16-bit PSM 原子半字 RMW 的 HLSL 片段；double-single Z 插值的 HLSL 实现与精度边界。
6. Present 路径：设备/交换链如何从窗口句柄创建，`PermanentFail/TransientFail` 如何判定与重试，Present interval 与裁切/信箱矩形处理。
7. 设备特性检测：实例化、SLOTID 静态 VB、DYNAMIC 环等路径的能力检查与安全回退代码位置。
8. 拒绝原因码全集（含主纪要漏斗 19 项之外的 1/2/3/4/5/6/8/9）与各自判定条件；哪些组合可放开硬件路径。
9. CLUT 自渲染目标取回退路径：触发条件、256×1 目标 fetch、按目标版本缓存的代码位置与安全前提。
10. 线程生命周期实现：各 worker 的 stop 标志/CV/join 字段与停机顺序；探针/日志 daemon 的退出钩子。
11. 已知崩溃/UB/越界清单：ringbuffer、UAV 越界、悬空指针、中断号误用，以及对应修复 commit/代码段。
12. CPU 后端作为对照基准的接线：compare 模式如何逐 present 对比 VRAM、不一致帧如何记录。
13. GS 中断 SIGNAL/FINISH 从 GIF 包到 EE INTC 的投递链路；显示寄存器（PMODE/SMODE2/DISPFB/DISPLAY/BGCOLOR）原生服务接口。
14. 重编译器/运行时已修正确性缺陷清单（FPU 零/非规范、64 位分支、SQRT/RSQRT/DIV），避免在 ps2recomp 复踩。
15. 老电脑实测基线：各分辨率/档位下帧率、批次数、驱动调用数、VU1/EE/IOP 线程耗时，作为优化前后对照口径。

---

## 6. 与主纪要冲突或需修订处

1. **自适应分辨率口径**：主纪要据 `任务书-老CPU性能优化.md` 将 `PS2X_GS_HW_SCALE=auto` 记为“坏”；`gpu-performance-2026-10-30.md` 记录了已落地的自动梯子（占比阈值 92%/97%、15s 锁）。**处理**：两说并列；落地 ps2recomp 前以本机实测为准，不预设 auto 可用或不可用。
2. **音频偏差量级**：`detail.md` 记“音频稳定落后画面约 0.1s”，`fmv.md` 记“音频落后 PTS 约 90ms”；二者一致（~0.09–0.1s），不构成冲突，主纪要若只引其一可补全。
3. **AVX2/fast-math 冲突**：维持主纪要摘要 11 结论——以实测台账（v3/AVX2 对 VU1 0% 收益、fast-math 破坏 bit-exact）为准；`工程总结-性能优化与日版移植-2026-10-29.md` §1.3 的 native/AVX2 说法与之冲突，不改判。
4. **主纪要第 4 章回退清单补充**：CLUT 加载、lines、points、不支持格式在 DX11 包裹式架构中明确回退 CPU（出处 `sec_4.1.txt`）；主纪要若未单列，按本补篇 1.4 补入。

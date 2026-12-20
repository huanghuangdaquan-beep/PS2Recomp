# PS2 静态重编译项目 · DX11 / 老电脑优化 / 全游戏适配 经验纪要（第 1 棒：经验提取员交付物）

> 用途：供下游第 2 棒（向 agx 取码）与第 3 棒（写代码 + 送审）直接使用。本纪要自包含，不依赖原始资料目录即可读懂。
> 资料来源：`C:\Users\nb\Desktop\新建文件夹 (2)` 下 665 个 `.md` 与 `r15_md_extract` 子目录（20 个 `.txt/.cpp`）。只读提取，未改动任何资料。
> 目标项目：`C:\Users\nb\Desktop\ps2recomp`（上游 PS2Recomp 干净克隆，HEAD a25c97a；Windows x64，MSVC 14.44 + clang-cl + CMake + Ninja；渲染/窗口走 raylib 5.5 FetchContent；**当前无 Vulkan、无 D3D 代码**；GS 在 `ps2xRuntime/src/lib/gs/`，抽象接口 `include/runtime/gs/gs_backend.h` 的 `GSRasterBackend` 17 个纯虚方法，当前唯一实现为 `GSCpuBackend`）。

> **【终稿状态】（2026-12-20 第二轮补读收尾）** 全量覆盖已完成并经机器校验：**md 665/665、r15_md_extract 20/20、未读 0**（45/45 分片 done，见 `_work\read2\validation.json`）。覆盖清单见同目录 `coverage_665.md`（校验版 `coverage_665_verified.md`，两份一致，逐件一行含要点）；本轮新增/修订的终稿结论见 **`experience_digest_v2.md`**（A 节对初版结论的修订/确认、B 节新增可落地条目、C 节上游真源码可用说明、D 节未确认项）。本初版正文按要求保留不动；凡 v2 A 节与本纪要冲突处，**以 v2 为准**。

> **【补读说明】（2026-12-20 续作）** 本轮补读产物见同目录：`experience_digest_supplement.md`（补篇：新提取的 DX11 后端/老电脑/适配结论、落点建议、agx 新提问要点、冲突修订）与 `coverage_665.md`（665 个 .md + 20 个 extract 文件全量覆盖清单，逐件标注已读/未通读）。本主纪要中标注 **【补读修订】** 的条目，以补篇第 6 章并列口径为准；未在两份纪要中带出处的结论，不得用于下游实现。

## 0. 口径与阅读约定

- **出处文件名逐字引用**；数字、硬件型号、环境变量名、函数名/类名按原文保留。凡原文没有直接支撑、由本次整理推断得出的内容，一律标注 **【推断】**。
- **矛盾处理**：不同文档结论冲突时并列写出，并指出哪份更新/更可信（实测 A/B 台账优先于单份设计文档；报告日期新者优先）。
- **三档资料来源项目（不要混淆）**：
  1. **zhz3 / ApeEscape3_Recomp 族**：SDL3 平台 + Vulkan 渲染器 + 可选 D3D11 GS 光栅后端（`GSDx11Backend` / `ps2x_dx11_make_backend`）。DX11 相关结论主要来自这一族。
  2. **gow-native-pc 族（《战神》Native PC 移植）**：OpenGL 4.3 渲染器 + GLFW/raylib 风格窗口，CPU GS + GL 硬件后端。老电脑优化与兼容排查结论主要来自这一族。
  3. **ps2recomp 本项目**：上游干净克隆，raylib 前端，只有 CPU 后端。本纪要第 5 章负责把前两族经验映射到这里。
- **关键红线（贯穿全部资料）**：未在真机/全量构建上验证等价的状态组合，一律保序回退 CPU/软件路径；禁止按单个游戏硬编码 hack 掩盖通用问题；所有新开关默认行为不得使既有画面/存档/输入/渲染回归（出处见第 4、5 章索引）。
- 资料中提到的 `ps2_dx11_gs_backend.cpp`、`gs_hw_backend.cpp`、`ps2_sdl_platform.cpp` 等文件**在本项目中不存在**；它们只作为"上游同源实现的接线参照"引用，不能写成本项目已有代码。

---

## 1. 核心结论摘要（20 条）

1. Intel HD 4400（Haswell Gen7.5）官方无 Vulkan ICD（Vulkan 驱动从 Gen9/Skylake 起步），只有完整 DX11.1；上游族正是因此把 GS 光栅后端从 Vulkan 搬到 D3D11。出处：`DX11渲染后端技术文档.md`、`亚洲版适配与构建技术文档.md`、`zhz3_dx11.md`。
2. 上游 D3D11 后端最初是"instanced prim-block + bbox 四角 VS + UAV PS 软光栅"：每图元完整状态压入 80-uint 槽位 StructuredBuffer，三角形裁剪/ATST/混合/Z 比较全在像素着色器里软件完成；在 HD 4400 上 UAV 软件路径实测仅 ~1.0 FPS（p50 895 ms，draw 259 ms，upd 53 ms）。出处：`zhz3_dx11.md`、`参考MD与项目差异审查.md`。
3. UAV 路径的灾难是 40× 过绘：全帧 `shadePx=1,851,700,305`（约 930 万像素 = 512×448 的 40 倍）；Survey 口径 55,186 prims/帧，W2 覆盖 96.73%，Early-Z 合格率 99.42%——理论上硬件 RTV/DSV + Early-Z 可砍掉绝大部分过绘，但上游 M1 硬件深度被刻意禁用（VS z=0.0、PS 不写 SV_Depth、DepthEnable=FALSE/ALWAYS）。出处：`zhz3_dx11.md`、`参考MD与项目差异审查.md`。
4. DX11 没有 `GL_ARB_fragment_shader_interlock` 等价物，也无 fp64 shader 硬件；上游解法是"一图元一次 Draw（bbox 四边形 TRIANGLESTRIP）"保证同像素单 fragment 无竞争，16-bit PSM 继续用 `InterlockedAnd/Or` 原子半字 RMW；Z 重心插值用 double-single（双 float，48-bit 尾数）替代 double。出处：`DX11渲染后端技术文档.md`。
5. 上游 M1 硬件路径准入漏斗（`hwEvaluate`）19 项 reason 中，0% 命中的根因实测是 ABE：step8 要求 `abe==0`，而实测 99.98% 图元 `abe=1`；FGE 占 96.94%、atstAfail 3.17% 也是主要排斥项。出处：`参考MD与项目差异审查.md`、`新版参考MD与项目差异审查.md`。
6. 硬件混合白名单只允许可精确映射到 D3D11 BlendOp/BlendFactor 的组合；`As>128`、`FIX>0x80`、`Ad`（DestAlpha）、选择子 3、PABE 必须回退 UAV；Dual-Source Blending 是放开 ABE 的唯一路径，但 HD 4400 双源支持度与 `As>128` 缺口需设备实测。出处：`修复说明.md`、`新版参考MD(v2)审查报告.md`、`新版参考MD与项目差异审查.md`。
7. 上游既有完整的"GPU↔host VRAM 双副本 + 8KB 页粒度 PageSet 同步"：`gpuColor_/gpuZ_`（GPU 写过待下载）、`hostNewer_`（CPU 写过待上传）；`pushGpu()` 光栅前上传、`pullGpu()` CPU 访问前脏页回拷；D3D11 单图形时间线，Draw 之间 UAV 写有序可见，无需 VK 版那种 fragment barrier。出处：`DX11渲染后端技术文档.md`、`opt_dx11_report.md`。
8. 批处理优化（`PS2X_DX11_BATCH`，默认开，`=0` 回退逐图元）：同模板（memcmp 320B）+ 两两 bbox 闭区间不相交才合批，单批上限 64 槽；基线每图元 ~16 次 D3D11 调用、61.6–70.4 µs/图元；合批后每批 1 次 `UpdateSubresource`(20KB) + 1 次 `DrawInstanced(4,count)`。现状实测 `avgBatch=1.044`（几乎没合上），D1D2 瓦片/页集冲突判定实测 `avgBatch=1.019` 无增益已封存默认 OFF。出处：`opt_dx11_report.md`、`参考MD与项目差异审查.md`。
9. 环缓冲红线：上游未建 `ID3D11Fence`/GPU fence，环回绕只靠软件标志 `ringDiscardPending_`；未实现 fence 前保守做法是每帧 `D3D11_MAP_WRITE_DISCARD` 重置、不跨帧复用；`MapNoOverwriteOnDynamicBufferSRV` 能力与 `MISC_BUFFER_STRUCTURED+DYNAMIC` 兼容性必须设备实测，不支持则干净回退 DISCARD。出处：`修复说明.md`（FIX-10）、`r10_gate_ledger.md`、`r11_gate_ledger.md`（Q4）。
10. 老电脑第一瓶颈通常是 CPU 单核/VU1，不是 GPU；i3-4170（2C4T 3.7GHz）画像下带宽与 L3 是第一瓶颈，消除多余内存拷贝收益普遍高于加 SIMD；4 个硬件线程刚好被 GameThread(EE)/VU1/GSThread/音频占满。出处：`performance-audit-i3-4170.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`。
11. 编译基线应保持 `x86-64-v2`（SSE4.2/POPCNT）：实测 `-march=x86-64-v3`（AVX2）对 VU1 代码 0% 收益（VU1 是 4×32 位浮点，生成器/JIT 已用 SSE 逐分量处理，SIMD 宽度不是瓶颈）；不要开 fast-math（会破坏 VU1 浮点 bit-exact 校验）。出处：`gow-native-pc-架构与老电脑流畅优化全解析.md`（EXP-07）、`战神原生PC移植-技术详解.md`（§6.4）。注意冲突：`工程总结-性能优化与日版移植-2026-10-29.md` §1.3 称"Haswell 支持 AVX2、以 -march=native 编译"，与实测台账矛盾；**以实测台账为准**。
12. 日志/诊断开关是老机器最大的隐性税：fresh configure 默认把 `PS2X_ENABLE_RUNTIME_LOGS / PS2X_ENABLE_AGRESSIVE_LOGS / IOP_RPC_TRACE / DEBUG_UI` 开 ON，曾把 `ps2_log.txt` 写到 2.7GB、函数进出逐行 flush，44% 游戏线程在 `WriteFile`，帧率压到 ~7 fps；关掉后同机 13.6–14.6 fps。Release 必须编掉这些日志。出处：`performance.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`、`zhz3项目完整技术档案.md`。
13. 黑屏排查最有价值的经验是"对比正常画面与黑画面的状态差异"，而不是逐个猜黑批次：日版战神黑屏根因是 `drawShuffle()`/`presentFrame()` 切换 program 后没更新 `boundProgram` 去重缓存，导致后续批次全用错 shader；同病在 shuffle、present 两处。出处：`gow1-visual-bugs-postmortem-2026-10-30.md`、`black-screen-battle-plan-2026-10-30.md`。
14. 渲染状态去重缓存是"第二个真相"：任何旁路改同一状态（换 program、换纹理、换混合态）都必须维护缓存，否则静默回归；新增渲染通道先过一遍 program/状态生命周期审计清单。出处：`gow1-visual-bugs-postmortem-2026-10-30.md`（§11 规则 1–2）。
15. 已知黑屏根因族（按层）：SIF RPC 完成信号量从未创建（卡在开机画面，记忆卡客户端）；shuffle/present program 泄漏；顶点环回绕无栅栏（撕裂/重复/黑块）；shuffle 队列裸指针悬垂（vector 搬迁）；TFX HIGHLIGHT 加性项写错（`+v.a` 应为常量 `+0x80`）；日版/亚版 override 残留美版地址；VIF1 待续 IMAGE 数据误吞指令流（R16-D）；SMODE2 寄存器读错偏移（`0x0040` 应为 `0x0020`）。出处：`jp-boot-state-and-measurements-2026-10-30.md`、`gow1-visual-bugs-postmortem-2026-10-30.md`、`ApeEscape3_R16黑屏排查与修复报告.md`。
16. 兼容修法必须走通用回退/降级策略，禁止逐游戏硬编码：未证安全的状态（ZMSK=0、FBA、DTHE、非常规 PSM、TEX-FB/TEX-Z 页重叠、非法 scissor、atstAfail、纹理反馈页冲突）一律保序回退 CPU/UAV；CPU 后端同时承担"硬件路径逐像素对照基准"职责。出处：`r10_gate_ledger.md`、`r11_gate_ledger.md`、`参考MD与项目差异审查.md`（§5.5）。
17. FMV/音频不同步根因多在 IOP/SPU2/MPEG 解包层，不在 GS：回调重复注册导致音频环双倍填包拒包；ADMA DMA 被 SPU2 拒绝空跑；`sceSifGetOtherData` 没拷贝 EE→IOP 声音 bank；`WaitSema` 无线程时假成功；首段 MPEG-2 序列头在 `sceMpegCreate` 前被解包导致解码器等不到头；`GOW_FAST_BOOT=1` 跳过开场语音等待。出处：`FMV_Y_AUDIO.md`、`cutscene-audio-2026-10-26.md`。
18. 区域版本差异：美版→日版/亚版需要地址映射表（SDK stub 对齐 + 分段 delta profile + 函数级全量对齐 + RPC 结构扫址）；帧停顿/诊断帧 PC 按版本 profile 取不同地址；美版专属补丁必须门控，误装到亚版会写坏内存崩溃。出处：`亚洲版适配与构建技术文档.md`、`jp-boot-state-and-measurements-2026-10-30.md`、`gow1-visual-bugs-postmortem-2026-10-30.md`（§6 日版 overrides）。
19. 验收门禁（上游族）：独立干净进程 `PS2X_GS_COMPARE=0` 测三元组（new_fps↑ + `[ft]` p50/p95/p99/max + 最长停顿）；独立进程 `COMPARE=1` 验 `[dx11cmp]` 零新增不一致帧；G3 做 3× 配对 A/B + ctest 全绿；基线冻结（exe 字节数/mtime/SHA256）前禁止跑分。出处：`参考MD与项目差异审查.md`（§4.3、§5.7）、`r11_gate_ledger.md`（5.7、洁净基线条）。
20. 上游 D3D11 交换链尚未做完：DX11 后端最初只做 GS 光栅，Present 仍靠 Vulkan（lavapipe）；D3D11 交换链路线图是拿窗口 HWND → `D3D11CreateDevice + CreateSwapChainForHwnd`，最终帧走 DX11 动态纹理 + 全屏三角 blit。**本项目前端是 raylib，没有这些 SDL/Vulkan 接线点，不能 1:1 照搬**。出处：`DX11渲染后端技术文档.md`（§7）、`zhz3_dx11.md`。

---

## 2. DX11 GS 渲染后端

### 2.1 总体架构（上游同源实现的结构，作为参照）

上游 zhz3 族 `GSDx11Backend` 照抄 `GSVulkanBackend` 的包装模式（出处：`DX11渲染后端技术文档.md` §2）：

```
GS (gs_frontend.cpp)
 └─ GSRasterBackend 抽象接口（gs_backend.h，17 个虚方法）
     └─ GSDx11Backend（ps2_dx11_gs_backend.cpp）   ← 新增参照类
         ├─ 包装 GSCpuBackend（cpu_）：传输 / CLUT / 线·点 / 不支持格式全部回落 CPU
         ├─ 可选 ref_（PS2X_GS_COMPARE=1）：CPU 参考后端逐帧比对
         └─ DX11 设备（进程级单例 Dx11Ctx）
             ├─ vramBuf  ：4MB GS local memory（structured UAV，精确 PS2 swizzle）
             ├─ tablesBuf：8 张页表（GSMem::ExportPageTable 导出，共 1,441,792 u16）
             ├─ clutBuf  ：CLUT 环形槽（每槽 1024B = 512×u16）
             ├─ primsBuf ：单图元 80×u32 块（与 GLSL 版字段布局逐字段一致）
             └─ vs/ps    ：gs_draw.vert / gs_draw.frag 的 HLSL SM5.0 移植（D3DCompile 运行时编译）
```

- 接线点（上游）：`gs_frontend.cpp` 的 `makeDefaultRasterBackend()` 新增 `PS2X_GS_DX11=1` 分支（优先级高于 `PS2X_GS_VULKAN`），调工厂 `ps2x_dx11_make_backend()`。出处：`DX11渲染后端技术文档.md` §2、`参考MD与项目差异审查.md` §3.1。
- 两种光栅架构不可混用（出处：`参考MD与项目差异审查.md` §3.2）：
  - **工程现有（上游）模型**：实例化 prim-block + bbox 四角 VS + UAV PS 软光栅；VS 不读图元顶点坐标/UV/色（bbox 四角来自槽位 BBOX），边裁剪/ATST/混合/Z 在 PS `shade()/rmw()` 内软件完成；一个 `DrawInstanced(4,N)` 覆盖 N 个互不相交 bbox 的图元，靠"同 Draw 内每像素至多被一个图元写"保证无竞争。
  - **参考 MD 的新模型**：逐图元展开 TriangleList 顶点流（`GsHwVertex{pos,uv,color}`），硬件插值 UV/色，ROP/Early-Z 硬件剔除。两套模型代码不能直接互贴。
- 着色器现状（上游 M1，出处：`参考MD与项目差异审查.md` §1.6）：`kVsSrc`（bbox 四角展开 VS，cbuffer{slotBase, probeMode, instMode}，输出 NDC，z=0.0）；`kPsSrcA`（UAV/页表/CLUT/prim 声明 + 双精度 Z 插值 ds 结构 + sampleTexture 解码）；`kPsSrcB`（combineTexture TFX/TCC + rmw DATE/Z 比较/ABE 混合/FBMSK/16bit）；`kPsSrcC`（shade 图元遍历、IIP/纹理/Fog、ATST/AFAIL 写掩码分类 + PS main）。HW PS 未拆分 EarlyZ/AlphaTest 两版，未用 `[earlydepthstencil]`，PS 不写 `SV_Depth`（刻意保留 Early-Z）；硬件深度状态 `DepthEnable=FALSE / DepthWriteMask=ZERO / DepthFunc=ALWAYS`，DSV 仅 M2 预留。

### 2.2 VRAM 双副本 / 页表同步

- 双副本 PageSet（8KB 页粒度，与 VK 后端同设计，出处：`DX11渲染后端技术文档.md` §2）：
  - `gpuColor_/gpuZ_`：GPU 写过、待下载到 host；每次 GPU 光栅后按 bbox 记页。
  - `hostNewer_`：CPU 写过、待上传到 GPU；传输上传/回退光栅/WriteVram 等后记页。
  - `pushGpu()`：GPU 光栅前把 hostNewer 页 `UpdateSubresource` 上传。
  - `pullGpu()`：CPU 访问（回退绘制/Present/ReadVram/Snapshot）前 `CopyResource` 到 staging，只拷脏页回 host_。
  - 同步顺序（`opt_dx11_report.md` §4.4）：`pushGpu()` 每批只执行一次（有 `hostNewer_` 才上传）；`vramBuf` 被 UAV 绑定时先 `unbindGpuState()` 再做 `UpdateSubresource/CopyResource`，之后懒重绑；`cpuDraw()` 开头 `flushPending()`，保证 GPU 图元先于 CPU 回退绘制落地。
- 脏页等价（`opt_dx11_report.md` §4.4）：`pagesForRect` 纯集合操作，逐图元累计进 `batchColor_/batchZ_`，flush 时一次 `orWith` 进 `gpuColor_/gpuZ_`；Z 页在 `zmask` 时跳过，与 CPU 回退一致。
- D3D11 只有一条图形时间线：Draw 之间 UAV 写有序可见，无需显式 barrier（VK 版 fragmentBarrier 在 D3D11 下不需要）。出处：`DX11渲染后端技术文档.md` §2。
- 纹理反馈页 / VRAM 一致性红线（`参考MD与项目差异审查.md` §3.6）：纹理页与 `hwOwned_`（本激活期 RTV 占用）/`batchColor_`/`batchZ_`（批内）页集相交即拒；FBP/ZBP 切换时 `resolveHwRt()` + `pushGpu()` 把旧 RTV 写回 VRAM UAV。`TransitionHwRtToUav/TransitionUavToHwRt` 在参考 MD 里只是钩子占位、未实现页集回写与反馈隔离；落地必须复用/对接既有 resolve + 页集初始化对象，不能被占位钩子替换。
- 上游 GT 级风险：HW_RT 路径仍把只读 `vram` 当 UAV 绑在 `OMSetRenderTargetsAndUnorderedAccessViews` 上，在 HD 4400（Haswell Gen7.5）触发 RTV+DSV+Dual-Source+UAV 驱动慢路径，废掉 Hi-Z 与纹理 L1/L2 缓存；修法是建只读 `vramSrv`，改 `t1/t3` 只读 SRV + 标准 `OMSetRenderTargets`。出处：`zhz3_dx11.md`（DX-02）。

### 2.3 HLSL / 着色器与 SM5 限制

**无 fragment shader interlock（出处：`DX11渲染后端技术文档.md` §3.1）**：GLSL 版靠 `pixel_interlock_ordered` 保证像素 RMW 顺序；DX11 无对应机制。解法：每次 `Draw(4,1)` 只画一个图元（bbox 四边形 TRIANGLESTRIP），单图元光栅化每像素至多一个 fragment，普通 32-bit 读改写天然无竞争；16-bit PSM 继续用原子半字 RMW（`InterlockedAnd/Or`，两像素共享一个 u32 时安全）；跨 Draw 顺序由 D3D11 单队列串行语义保证。代价：每图元一次 Draw，千级图元/帧 ≈ 数 ms 驱动开销；后续优化方向是按不相交 bbox 批量 instance 化。

**SM5 无 fp64（出处：`DX11渲染后端技术文档.md` §3.2）**：GLSL 的 Z 重心插值用 double；Haswell 无 shader double 硬件（FL11.0 无 `DoublePrecisionFloatShaderOps`，fxc double 会生成真 double 指令被拒）。移植为 double-single（双 float，48-bit 尾数）：`dsFromDoubleBits`（IEEE double 位段 → 24+24 bit 双 float）；Knuth two-sum / Dekker two-product 做 ds 加法、ds×f32 乘法；`zd = z0 + (z1−z0)·w1 + (z2−z0)·w2`，`zv = uint(float(zd + 0.5))`。48-bit 尾数 vs double 53-bit；PS2 Z 幅度 < 2^32 时结果精确到整数边界，已与 CPU 参考逐帧比对验证等价。

**HLSL 移植踩坑记录（出处：`DX11渲染后端技术文档.md` §3.3，逐字保留）**：

| GLSL | HLSL | 备注 |
|---|---|---|
| `layout(std430) buffer Vram` | `RWStructuredBuffer<uint> vram : register(u0)` | |
| `atomicAnd/atomicOr` | `InterlockedAnd/InterlockedOr`（带 out 原值参数） | |
| `gl_FragCoord` | `main(float4 pos : SV_Position)` 的 `pos.xy` | 两者都是像素中心坐标 |
| `gl_VertexIndex` | `SV_VertexID` | Draw(4,1) triangle strip |
| 顶点 Y：NDC=y/1024−1 | **NDC=1−y/1024** | GL 靠负视口翻转；D3D11 视口本身 y 向下 |
| `ivec4/int[3](...)` | `int4/int cs[3]; ...` | HLSL 无构造式数组初始化 |
| `double` | double-single | 见上 |
| **`linear` 是保留字** | 改名 `linF` | HLSL 插值修饰符关键字，`const bool linear` 直接 X3000 语法错 |
| **`pass` 是保留字** | 改名 `okPass` | technique/pass 状态块关键字 |
| 全局 `const uint X=..` | 必须 `static const uint` | 否则 X3207：按外部常量处理、值不生效 |
| 单条字符串字面量 >24KB | 拆 3 段运行时拼接 | MSVC C2026 "string too big"（本机实测 24,081 字符即触发） |
| `windows.h` min/max 宏 | `#define NOMINMAX` | 否则 `std::max(...)` 全炸 C2589 |

**HLSL cbuffer 对齐致命 Bug（出处：`zhz3_dx11.md`）**：`HwAux` 常量缓冲 `uint g_mask[16]` 违反 HLSL 16 字节数组步长规则，导致 `hwInitVs/hwInitPs/hwResolveCs` 里 `g_fbp/g_fbw/g_zbp/g_zmask` 全部读成 0；修法是改 `uint4[4]` + `uint4 g_pages[128]`。

**待实测确认的着色器口径风险（出处：`修复说明.md` FIX-12/13/14/15/16、`新版参考MD(v2)审查报告.md` §5）**：
- INV_SRC_ALPHA 与翻倍 alpha 共存：`srcAlphaDoubled=1` 时 PS 输出 `2*a/255`，D3D11 `INV_SRC_ALPHA=1−输出alpha` 与 PS2 `1−As/128` 存在非线性偏差；高 alpha 半透明场景需像素 A/B，可能需顶点侧保留未翻倍 alpha 供 INV 因子使用。
- ZTST→D3D11 比较方向依赖反深度前提：PS2 Z 越大越近；若后端未做反向深度，比较函数应反转（2=GEQUAL/3=GREATER 还是 LESS/LEQUAL 须按实际深度约定核对）。上游 M1 仅放行 `ZTST=ALWAYS(1)`，无既有硬件映射可对照。
- VS 丢弃 `invW(Q)`：VS 输出 `o.pos = float4(input.pos.xyz, 1.0f)` 未做齐次除法；若上游顶点携带透视 Q，透视校正插值与裁剪 w 不正确，需 `pos.xyz / pos.w`。
- TEX1 线性过滤：参考 MD 只取 bit5（mmag），遗漏 mmin（bits 6–8）；上游口径 `mmag=bit5; mmin=bits6-8; linearFilter = mmag!=0 || mmin==1 || (mmin&4)!=0`。
- HIGHLIGHT/HIGHLIGHT2 叠加项归一化：上游 8-bit 域 `((tex*vtx)>>7)+vtx.a`，参考 MD 在 float 域加归一化 `c.a`，亮度幅度口径不同；高亮叠加场景需像素 A/B 统一。
- 深度管线是最大缺口：上游 VS z=0.0、PS 不写 SV_Depth、DepthEnable=FALSE/ALWAYS、整数 Z 比较（`zv >= storedZ` / `zv > storedZ`，未 0..1 归一化、未反深度翻转）；参考 MD 的 ZTST→D3D11 比较表无此基础，直接套用会反剔除。出处：`参考MD与项目差异审查.md` §3.3、`新版参考MD与项目差异审查.md` §6 第 6 条。

### 2.4 每图元一次 Draw 的原因与批量优化

- 原因见 §2.3 interlock 缺失。基线提交成本（`opt_dx11_report.md` §1，i3-4170 + HD 4400，`PS2X_GS_DX11=1`）：`[gsq2] draws=288573 build_ms=0 submit_ms=17796`（窗口 18049 ms），上一窗口 `draws=432980 submit_ms=21749`、`310492 / 18939ms` → 每图元 61.6–70.4 µs，GS worker 100% 忙；`[wait] window_ms=18049 ... vif1_fence=17819 ... gs_backpressure=17736`，EE/VIF1 全堵在 GS fence 上，fps=3–4。
- 原逐图元路径每图元约 16 次 D3D11 调用：`UpdateSubresource(primsBuf)`（只写 1 个 80-uint 槽）→ 9 次状态调用（VSSetShader/VSSetShaderResources/PSSetShader/PSSetShaderResources/OMSetRenderTargetsAndUnorderedAccessViews/IASetInputLayout/IASetPrimitiveTopology/RSSetViewports，含管线重校验）→ `Draw(4,1)` → 3 次解绑 → 每图元 `pushGpu()` + 独立 PageSet + 脏页 `orWith`。
- 批量方案（`opt_dx11_report.md` §2.1）：`kMaxBatchPrims=64`，prims buffer = 64×80×4 = 20480 B；VS `main(uint vid : SV_VertexID, uint iid : SV_InstanceID)`，`base = iid*STRIDE + BBOX`；PS `b = iid*STRIDE` → `shade(b,..)`/`rmw(b,..)`；合批条件 = 同模板（`memcmp` 320B，含 scissor/FB/Z/PSM/TEX/CLUTSLOT/FLAGS）+ 两两 bbox 闭区间不相交（`bx0<=ox1 && ox0<=bx1 && by0<=oy1 && oy0<=by1`）；flush 条件 = 模板不同 / bbox 相交 / 批满 64 / `PS2X_DX11_BATCH=0`。
- 正确性论证（`opt_dx11_report.md` §4）：同批图元光栅足迹 ⊆ bbox（三角重心剔除容差 `w<-1e-4`，sprite 足迹即 bbox，bbox 已 clamp 到 scissor），故同像素最多被一个图元覆盖，32-bit CT32/CT24/Z32 RMW 无竞争；16-bit PSM(2/10/50/58) 保留 `InterlockedAnd/Or` 原子半字；跨批/跨图元顺序保持；所有读写 VRAM/CLUT/页集的入口（`Initialize/Reset/Submit(RD)/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram/cpuDraw` 及 `runBegin` 回退、`fillPrimFields` 失败、CLUT 槽上传）都先 `flushPending()`。
- 打包 24 位格式前提（`opt_critic_report.md` §1.2(2)，待真机验证）：CT24/Z24 写是"保留高字节"的非原子 32-bit RMW；无竞争依赖"每个 CT24/Z24 像素在本后端 VRAM 模型中占一个 32 位字（像素→字单射）"。若存在"两不同屏幕像素共享同一 32 位字"的打包布局，同批跨实例会丢高字节；这是唯一需 `PS2X_GS_COMPARE=1` 帧对比关闭的正确性假设。
- 现状实测：`avgBatch=1.044`，`ovl=7,680,258`，`full=0`；D1D2（G2-1）页集/瓦片冲突判定实测 `avgBatch=1.019` 无增益，已封存默认 OFF。出处：`参考MD与项目差异审查.md` §1.4。
- 预期收益（`opt_dx11_report.md` §5）：若平均批大小达到 8–32，提交调用数量降 8–32 倍；真实数值以整树构建 + 140s 实跑 `[fps]/[prof]/[gsq2]/[wait]` 为准（该战区未启动游戏、未整树构建，收益为静态预估 **【推断：未实测】**）。

### 2.5 CLUT / 页表导出

- CLUT 环：`clutBuf` 每槽 1024B = 512×u16；`LoadClut` 先 flush；`runBegin` 在 CLUT 槽变化/环形回卷前先 flush 再上传/回卷，杜绝排队批次引用被覆盖的 CLUT 槽。出处：`DX11渲染后端技术文档.md` §2、`opt_dx11_report.md` §2.1。
- CLUT 合批键必须纳入 CLUT slot 与失效序号（`修复说明.md` FIX-9）：`texCacheKey = tex0Reg & 0x3FFF...` 只编码 TEX0 地址/PSM/CLUT 地址位；CLUT 表内容在两次图元之间被刷新后键不变，已刷新 CLUT 的图元会与旧 CLUT 图元错误合批到同一 Draw。修法：键值混入 `clutSlot` 与 `clutVersion`（失效序号）；上游现状只有 bool 脏标记 + 槽位号，`clutCacheGen` 版本号需自研（`新版参考MD与项目差异审查.md` §4.4）。
- 页表：`tablesBuf` 8 张页表由 `GSMem::ExportPageTable` 导出，共 1,441,792 u16（`DX11渲染后端技术文档.md` §2）。
- 环境变量：`PS2X_DX11_MAXCLUT=N`（默认 2048 槽）可调 CLUT 环大小（`DX11渲染后端技术文档.md` §7.4、§8）。
- CLUT 去重（老电脑相关，`performance-audit-i3-4170.md` S7）：GoW GIF 包频繁重写 TEX0/TEX2 且值常相同；每次写入无条件 `LoadClut → flushPending`（把可合并顶点批切碎）→ 全量重读 256 项 CLUT + FNV 遍历 512 项重算 `clutHash`。前端按寄存器备忘录去重：相同且无传输即跳过 flush 与 256 项重读。

### 2.6 哪些图元/格式直接用 GPU、哪些回退 CPU

**上游 M1 准入谓词 `hwEvaluate`（19 项 reason，按顺序短路，出处：`参考MD与项目差异审查.md` §1.3.2）**：

| 序 | 条件（失败 reason） |
|---|---|
| 1 | 必须三角形族（TRI/TRISTRIP/TRIFAN），否则 `HW_R_NOT_TRI` |
| 2 | `frame.psm == 0`（CT32），否则 `HW_R_FBP_PSM` |
| 3 | 深度必须 `zmask==1` 且 `ZTST==ALWAYS(1)`，否则 `HW_R_Z_WRITE` |
| 4 | 禁 DATE（test bit14），否则 `HW_R_DATE` |
| 5 | 禁 ABE（`prim.abe`），否则 `HW_R_ABE` |
| 6 | 禁 PABE，否则 `HW_R_PABE` |
| 7 | 禁 FBA，否则 `HW_R_FBA` |
| 8 | 禁 ATE（test bit0），否则 `HW_R_ATE` |
| 9 | 禁 FGE，否则 `HW_R_FOG` |
| 10 | 禁 DTHE，否则 `HW_R_DTHE` |
| 11 | 禁 COLCLAMP（`st.colclamp != 0`），否则 `HW_R_COLCLAMP` |
| 12 | 禁 FBMSK（`frame.fbmsk != 0`），否则 `HW_R_FBMSK` |
| 13 | 合法 scissor，否则 `HW_R_SCISSOR` |
| 14 | TME 时纹理 PSM 合法 + 纹理页不得与已占用/批内 FB/Z 页相交（`HW_R_TEX_PSM` / `HW_R_TEX_OVERLAP`） |

批级二次校验 `noteHwEligibility()`：同一 HW Draw 只能共享一个 FBP/FBW/PSM 与一个 scissor，混合即 `HW_R_MIXED_STATE`。

**Survey 漏斗 step1→step9（纯观测，出处：`参考MD与项目差异审查.md` §1.3.3）**：s1=tri；s2=fbpsm==0；s3=zpsm∈{48,49}；s4=!z32hi；s5=!texFbOvl/!texZOvl；s6=!texCfgBad；s7=`surveyAtstRule`（ATE=0 或 ATST=ALWAYS 或 AFAIL=KEEP）；s8=`abe==0`；s9=`surveySafety`（禁 DATE/PABE/FBA/DTHE/FBMSK/scissorBad/texCfgBad；FGE/COLCLAMP 已在 G1.5 放开）。

**回退 CPU/UAV 的图元/格式（综合 `修复说明.md` FIX-8、`新版参考MD(v2)审查报告.md` V2-I4/I5/I6、`r11_gate_ledger.md` §5.7）**：
- PABE、FBA、FGE(FOG)、DTHE、非常规帧缓冲 PSM、Z PSM 非 {48,49}、TEX-FB/TEX-Z 页重叠、texCfgBad（索引 PSM/CLUT 配置非法）、非法/倒置 scissor、DATE、ATE、atstAfail 非 KEEP、COLCLAMP=0（MASK 而非 CLAMP）、FBMSK、ZMSK=0（未证安全）。
- 混合：`As>128`、`FIX>0x80`、`Ad`（DestAlpha）、选择子 3、Dual-Source 设备不支持时 → 回退 UAV。
- 图元族：线、点、精灵（sprite）在 M1 漏斗中不进硬件路径；传输/CLUT/线点/不支持格式由 `GSCpuBackend` 包装回落（`DX11渲染后端技术文档.md` §2）。
- 运行时回退触发：`fillPrimFields` 失败（退化/culled 图元）、设备丢失（`!dxReady_`）、`PS2X_GS_FAIL_TEST=context|shaders`、设备能力不足。
- 注意：`surveySafety` 在 G1.5 已放开 FGE/COLCLAMP，但 M1 谓词仍拒 FGE/DTHE 等；两档口径不要混写（`参考MD与项目差异审查.md` §3.5）。

### 2.7 交换链 / Present 路径

**上游现状（出处：`DX11渲染后端技术文档.md` §7、`zhz3_dx11.md`）**：
- DX11 后端最初只做 GS 光栅；显示交换链当前仍需 Vulkan（lavapipe）出帧，lavapipe present 约 45ms/帧（`DX11渲染后端技术文档.md` §7.1）。
- 上游 Present 快路径（`ps2_dx11_present.cpp`，`opt_dx11_report.md` §2.2）：源 stride == w*4 且 `mp.RowPitch == w*4` 时单次连续 `memcpy(dst, rgba, rowBytes*h)`，否则保留逐行拷贝；裁剪 `validW/validH`、letterbox、`PS2X_DX11_PRESENT_INTERVAL` 未动。
- 交换链路线图（未做）：平台层 `ps2_sdl_platform.cpp` 的 Vulkan 硬编码点 `SDL_Vulkan_GetInstanceExtensions`(:1272)、`SDL_Vulkan_CreateSurface`(:1363)、`SDL_Vulkan_DestroySurface`(:2720)；DX11 模式改为拿 SDL 窗口 HWND → `D3D11CreateDevice + CreateSwapChainForHwnd`；最终帧出口：`gs_frontend.cpp m_hostPresentationFrame`（行 3007 写入 / 4458-4506 读出）与 `ps2x_cpu_present_from_local`（`gs_cpu_backend.cpp` 5450）产出的 `PresentationFrame` RGBA → DX11 动态纹理 + 全屏三角 blit。`rd_gfx_vk/rd_enhance_vk/rd_fsr_vk/rd_water_vk` 各有 Vulkan 用法（TAKEOVER/水效/FSR），DX11 呈现先覆盖经典帧路径即可。
- 已知 Present 缺陷（`zhz3_dx11.md`）：`ps2_dx11_present.cpp` 用 Win7 时代 `DXGI_SWAP_EFFECT_DISCARD`（Win10 DWM 下强制多一次位块拷贝）；`isDeviceRemovedHr()` 遗漏 `DXGI_ERROR_DEVICE_HUNG` 和 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`；设备丢失需粘性关 `dxReady_` 并通知，回退 CPU 且不崩溃。
- **对 raylib 前端的可移植性判断【推断】**：本项目窗口/渲染由 raylib 5.5 接管（GL 后端），上游 `ps2_sdl_platform.cpp` 的 SDL/Vulkan 接线点在本项目不存在；D3D11 交换链无法 1:1 搬过来。两条可行路径：(a) 一期只做"DX11 GS 光栅 → staging 回拷 host VRAM → 交回 raylib 纹理 Present"，Present 仍走 raylib；(b) 二期用 Win32 窗口自建 D3D11 交换链，替换 raylib 平台层（大改，需单独立项）。

### 2.8 环境变量 / 配置开关清单（上游 DX11 族，出处逐字）

| 变量 | 作用 | 出处 |
|---|---|---|
| `PS2X_GS_DX11=1` | 启用 DX11 GS 后端，优先于 `PS2X_GS_VULKAN` | `DX11渲染后端技术文档.md` §8 |
| `PS2X_GS_COMPARE=1` | 参考 CPU 后端逐 present diff（`compare_/ref_`），`[dx11cmp]` 输出到 stderr | `DX11渲染后端技术文档.md` §5.1、`参考MD与项目差异审查.md` §1.3.1 |
| `PS2X_DX11_BATCH` / `PS2X_DX11_BATCH_MAX` | 批处理开关 / 批上限（默认 256；max 夹 1..64），`=0` 回逐图元路径 | `参考MD与项目差异审查.md` §1.3.1、`opt_dx11_report.md` §6 |
| `PS2X_DX11_MAXCLUT=N` | CLUT 槽数（默认 2048） | `DX11渲染后端技术文档.md` §7.4 |
| `PS2X_DX11_RING` / `PS2X_DX11_RING_BYTES` | 帧级 DYNAMIC 环（默认关；容量钳 16–64MiB，默认 32MiB；`ringActive_ = wanted && runBatch_`） | `参考MD与项目差异审查.md` §1.3.1 |
| `PS2X_DX11_RUNBATCH` | SubmitRun 整段上传 + slot 偏移 Draw（默认 0） | 同上 |
| `PS2X_DX11_DYNAMIC_RING` | primsBuf DYNAMIC + Map DISCARD（默认 0） | 同上 |
| `PS2X_DX11_HW_RT` | M1 硬件 RTV/DSV 快速路径（默认 0） | 同上 |
| `PS2X_DX11_PERF_PROBE` / `PS2X_DX11_NULL_PS` | 探针 0/1/2（空 PS / 跳 Draw）；P1/P2/P3 实测见 §2.9 | 同上、`zhz3_dx11.md` §1.1 |
| `PS2X_DX11_CMP_DECOUPLE` / `_CMP_DETAIL` | 参考后端解耦 / 详细 compare 诊断 | 同上 |
| `PS2X_DX11_INST_SLOT` | 实例身份 VB + StartInstanceLocation 替代 slotCb Map | 同上 |
| `PS2X_DX11_D1D2` / `_MODE` | G2-1 瓦片/页集冲突证明（默认 OFF） | 同上 |
| `PS2X_DX11_STAT_EVERY` | 统计行节奏（默认 10） | 同上 |
| `PS2X_DX11_SKIP_EMPTY` | 零像素分支跳过位掩码（默认 0） | 同上 |
| `PS2X_DX11_UPD_DIAG` / `_UPD_EVERY` | 上传 QPC 拆分 | 同上 |
| `PS2X_DX11_PS_STATS` | PS/UAV 属性普查（默认关） | 同上 |
| `PS2X_DX11_HW_RT_SURVEY` / `_SURVEY_EVERY` | 纯计数漏斗普查（默认关） | 同上 |
| `PS2X_DX11_FRAME_DIAG` / `_PRIM_DIAG` / `_COVERED_PX` | 帧/图元/覆盖率诊断 | 同上 |
| `PS2X_GS_FAIL_TEST=context\|shaders` | 设备/shader 失败显式通知，不静默错渲染 | `opt_dx11_report.md` 风险 1、`gow-native-pc-架构与老电脑流畅优化全解析.md` 附录 B.4 |
| `PS2X_GS_RENDERER=hw\|sw` | 渲染器选择；`sw`=CPU 软光栅兜底/对照基准 | `gow1-visual-bugs-postmortem-2026-10-30.md` §9、`任务书-老CPU性能优化.md` |
| `PS2X_DX11_PRESENT_INTERVAL` | Present 间隔（未改动） | `opt_dx11_report.md` §2.2 |
| `PS2X_DX11_GPU_TS` / `PS2X_DX11_OVL_HIST` | P4 时间戳/重叠历史（默认 OFF） | `r11_gate_ledger.md`（B1R 红线） |

### 2.9 已知 Bug 与修复（含环缓冲崩溃、UB/越界）

**环缓冲 / 生命周期**：
- RingBuffer 对齐量非 2 的幂：`sizeof(GsHwVertex)`=40 不是 2 的幂，对齐掩码 `(m_offset + alignment - 1) & ~(alignment - 1)` 失效；非 2 幂对齐回退 16B。出处：`修复说明.md` FIX-3。
- RingBuffer 生命周期无 fence/Query 跟踪：`ResetFrame` 为空、注释称跨帧继续利用环空间；D3D11 `MAP_WRITE_DISCARD` 重命名整段资源、`MAP_WRITE_NO_OVERWRITE` 要求该区间不被 GPU 占用；未做 fence 跟踪时回绕 DISCARD 可能让排队 Draw 引用旧数据，NO_OVERWRITE 覆盖仍在被读取的旧区间，构成数据破坏。修复：未实现 fence 前每帧 `ResetFrame` 置 `m_offset=0` 并帧首 DISCARD，不跨帧复用；待实测 fence 方案后再开环复用。出处：`修复说明.md` FIX-10、`新版参考MD(v2)审查报告.md` V2-I12。
- 顶点环回绕无栅栏撕裂（GL 族同类问题，`gow1-visual-bugs-postmortem-2026-10-30.md` §4）：4MB 环 = 65,536 顶点，场景每帧 30 万+ 顶点，回绕 ~5 次/帧且无栅栏；GPU 还在读 CPU 已覆盖。修法：环 16MB（约 0.8 帧顶点量）+ 4 块 × 4MB，每块一个 GLsync，跨块对离开块 fence、进入块先等上一轮栅栏。参数教训：第一版 4MB×8 块（512KB）每帧 37 次跨界，Intel 驱动每次 sync 1–3ms，帧率从 7fps 崩到 1.4fps；16MB×4 块后跨界 ~1.2 次/帧，10.4–13fps。规则：块要大（4MB 级），环装得下 ~0.8 帧顶点量，跨界降到 ≤1–2 次/帧。
- 状态对象创建忽略 HRESULT：`CreateBlendState/CreateDepthStencilState` 返回值未检查，失败时空指针绑到 OM。修复：先取 HRESULT，`FAILED` 返回 `nullptr`，调用方回退默认状态。出处：`修复说明.md` FIX-4、`新版参考MD(v2)审查报告.md` V2-I2。
- 状态机切换漏 Transition（`修复说明.md` FIX-6/7、`新版参考MD(v2)审查报告.md` V2-I3）：HW_RT→UAV 切换漏调 `TransitionHwRtToUav`；条件应以"上次实际执行路径"为准；UAV 路径必须回写 `m_lastExecutedPath = Uav_Software`，否则下次 HW_RT 图元切换永不触发、UAV 待提交内容与绑定状态残留。

**UB / 越界 / 未初始化**：
- `GsHwDrawCB.invTexSize` 未初始化；CB 残留未初始化字段，纹理倒数尺寸计算结果不可预期。修复：输入结构补 `texW/texH`，提交前显式填充 `invTexSize`，无纹理置 0。出处：`修复说明.md` FIX-5。
- 头文件缺标准库头：`std::memcpy` 需 `<cstring>`、`std::min` 需 `<algorithm>`（FIX-1）；`UpdateDrawConstantBuffer` 未闭环、`m_cbRing` 死资源（FIX-2）；DX11.0 无 `ConstantBufferOffsetting` 特性时 CB 环形偏移绑定不可用，需专用 CB Map DISCARD/UpdateSubresource 兜底。
- 准入漏斗遗漏拒绝条件（FIX-8 / V2-I4/I5/I6）：PABE 检查位置错误（`!abe` 早返在 PABE 检查之前，ABE=0 && PABE=1 被放行）；漏 frame PSM / Z PSM / 页重叠 / texCfgBad / scissorBad；DTHE 既不拒绝也不实现。
- cbuffer 对齐 Bug（见 §2.3）；HLSL 未初始化 X4000 警告（readPsm/samplePoint/col/zv/fogv/shade/pin），既有警告非确定性缺陷（`opt_critic_report.md` §1.2(8)）。
- 其他上游审计缺陷（`zhz3_dx11.md` §1.2）：`bindHwState()` 每帧数百批次产生数千次冗余 D3D11 状态校验与上下文锁（需 `HwBoundCache` 差量状态缓存）；脏页初始化/回写用 512 退化四边形实例或 32,768 计算线程逐一检查 bitmask（每帧 ~25 次 HW/UAV 切换，近百万次无用线程调度）；HLSL 源码每次用 `D3DCOMPILE_OPTIMIZATION_LEVEL3` 编译，i3-4170 上 1–2 分钟且产物不落盘缓存（需 FNV-1a 64-bit DXBC 磁盘缓存）；默认启动未开 `HW_RT`/`HW_RT_W2` 导致回落最慢 UAV 路径。
- 调试 UI / 诊断热路径（`performance.md`、`performance-audit-i3-4170.md`）：`GOW_PERF_DIAG` 每帧写日志、`QueryPerformanceCounter` 每 checkpoint 两次时钟读；诊断计数窗口帧数未除真实秒数；未测指标恒 0。这些在 Release 必须关。

### 2.10 实测硬件与帧率数字（逐字）

**目标硬件（`zhz3_dx11.md` §1.1、`DX11渲染后端技术文档.md` §1）**：Intel Core i3-4170（2C4T / 3.7 GHz）+ 12 GB RAM + Intel HD Graphics 4400（Haswell Gen7.5，仅原生 DX11.1，无硬件 Vulkan 驱动，Feature Level 11.1 实测确认）。

**R11 build-r11 三组 120 秒单变量隔离实测（`zhz3_dx11.md` §1.1）**：

| 实测分组 | 核心配置 | `new_fps` | `[ft] p50` | `draw / present` | `upd / present` | 结论 |
|---|---|---|---|---|---|---|
| P1 基线 | 正常渲染（UAV 路径） | ~1.0 FPS | 895 ms | 259 ms | 53 ms | GPU 像素着色器与 UAV 原子/读写墙打满 |
| P2 Null-PS | `PERF_PROBE=1`（剥离 PS 计算） | 3–4 FPS | 212–240 ms | 36 ms | 22 ms | 剥离 PS 负载，帧耗时 895→212 ms（**-76%**） |
| P3 Skip-Draw | `PERF_PROBE=2`（跳过驱动 Draw） | 8.0 FPS | 122–159 ms | 0.22 ms | 28 ms | 跳过全部 Draw，CPU 侧仍 ~120 ms（EE/VIF1/GS 前端/上传） |

- R11 PS_STATS：`shadePx=1,851,700,305`（每帧 ~930 万像素 = 512×448 的 40 倍过绘）。
- R12 Survey：55,186 prims/帧；W2 覆盖 96.73%；Early-Z 合格率 99.42%。
- 软件 Vulkan 对照（`亚洲版适配与构建技术文档.md` §9.3）：llvmpipe 在 i3-4170 上 3–4 FPS @1600×900；`[vk] GS backend ready on llvmpipe (LLVM 23.1.6, 256 bits)`。
- 冒烟实测（`DX11渲染后端技术文档.md` §5，Windows 10 / HD 4400 / 亚洲版 SCAJ_201.44）：`PS2X_GS_DX11=1 PS2X_SDL_RD=1` 75s：`[dx11] GS raster backend created` + `device ready (feature level 11.1)`，HLSL 运行时编译通过，游戏装载/audio started/无崩溃；280s 长跑：`[fxc] classicFrames=895 rgbaOk=895`，开机 FMV/厂商 logo 由 FXC 经典帧捕获路径直接呈现，绕过 `GSRasterBackend::Present`；播片阶段 guest 从不发 GS 几何 kick（FMV 是 EE 直写帧缓冲），`gpuDraw` 一次未触发；`[prof] ee_ms≈505 / present_ms≈51 / fps=3`，瓶颈仍是 EE 侧。
- 其他硬件画像（`tested-hardware.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md` §24.2/24.4）：i3-10110U（2C4T 15W）+ UHD：菜单 40–48 fps，船上战斗约 20 fps，VU1 线程 90%+；i5-8265U + UHD 620；Xeon E5 v3 / i5-7400 + GTX 1060 / RX 580：均衡档 2× 重战斗 50–53、平均 55、30 分钟会话 48；HD 4400 上 0.5× 约 24→40 guest fps，标题画面 Fast VU 下 59.6–60.1。

---

## 3. 老电脑优化（按 ROI 排序）

> 排序依据：`performance-audit-i3-4170.md` 的 S/A/B 分级与实施顺序表，辅以 `performance.md`、`gow-native-pc-架构与老电脑流畅优化全解析.md`、`opt_codegen_report.md`、`opt_extra_report.md`、`opt_ee_report.md`、`opt_vu_report.md`。
> 测试硬件口径：主要是 i3-4170（2C4T 3.7GHz，AVX2/FMA/SSE4.2，无 AVX-512，3MB L3，DDR3-1600 双通道 ~25.6GB/s）+ HD 4400；次要为 i3-10110U / i5-8265U。凡"预期收益"在原报告中标注为预估、未在真机复核的，本纪要标 **【推断：待实机】**。
> 落地映射：本项目 GS 源码为 `ps2xRuntime/src/lib/gs/{gs_frontend.cpp, gs_cpu_backend.cpp, ps2_gif_arbiter.cpp, ps2_gs_memory.cpp}`；审计报告里的 `gs_hw_backend.cpp`（GL 族）、`EeScheduler.cpp`、`ps2_vu1_*.inl`、`sound_engine.cpp`、`MPEG.cpp` 等是同源上游文件，落地时按对应模块映射，不要在本项目新建同名文件前先核实上游对应位置。

### P0（最高性价比：关闭日志/诊断/调试 UI，先把隐性税切掉）

**P0-1 Release 关闭运行时日志、激进日志、函数追踪、调试 UI**
- 机制：fresh configure 默认把 `PS2X_ENABLE_RUNTIME_LOGS / PS2X_ENABLE_AGRESSIVE_LOGS / IOP_RPC_TRACE / DEBUG_UI` 开 ON；`ps2_log.txt` 把每个函数进/出逐行 `fprintf` + flush，写满一个日志窗口再换文件。
- 原文实测：同机对比——日志 ON 时 ~7 fps，`WriteFile` 占游戏线程 44%，`ps2_log.txt` 曾达 2.7GB；日志 OFF 后 13.6–14.6 fps。出处：`performance.md`（§4.1/4.2/§5 配置开关表）、`gow-native-pc-架构与老电脑流畅优化全解析.md`（§14.1）、`zhz3项目完整技术档案.md`（§1.11）。
- 落地：ps2recomp 的 CMake（`ps2xRuntime/CMakeLists.txt`）加 Release 预设：默认关闭 `AGRESSIVE_LOGS` / `PS2_FUNCTION_LOG_TRACKER` / 调试面板；诊断计数只在显式环境变量（如 `GOW_PERF_DIAG=1`）下启用；日志写盘走批量缓冲 + 异步，不在热路径逐条 flush。【推断：本项目当前日志宏名需对照源码确认】

**P0-2 诊断探针时钟读与帧统计节流**
- 机制：`GOW_PERF_DIAG` 每帧 `QueryPerformanceCounter` 两次；诊断计数窗口帧数未除真实秒数；未测指标恒 0。
- 原文：`performance-audit-i3-4170.md` S 级附注、`performance.md` §4.3。
- 落地：诊断开关默认关；开了也按 N 帧（如 60）聚合一次时钟读与日志输出。

### P1（GS 提交/驱动 CPU 开销，审计 Stage 1：帧率 +10–25%，方差同步下降）

**P1-1 顶点环分段 + orphan/MapBufferRange，禁止每批 `glBufferData` 全量重分配**
- 机制：GL 族旧路径每批 `glBufferData` 全量重入库（Windows ICD 无 orphan 保证，触发后备存储分配/回收）；同一批 `TexParameteri` 无条件重复 4–10 次，使驱动纹理状态校验缓存失效。GoW 每帧数百到数千批，单批 2–6µs 累计 4–25ms/帧。
- 原文实测/硬件：`performance-audit-i3-4170.md` S1，i3-4170；预期 GS 线程每帧省 3–15ms 驱动 CPU 时间，**+5–15 fps**（CPU 受限场景收益最大）。已落地补丁 `32-gs-draw-overhead.patch`（环形 VBO 每批一次 MapBufferRange，回绕才 orphan；超大批次后恢复环容量；纹理参数按对象去重）。
- 落地 ps2recomp：本项目 GS 当前是 CPU 软光栅，无 GL VBO；此条对应到 CPU 侧是"避免每批重建顶点/状态向量、复用缓冲"。未来接 DX11 后端时，对应 D3D11 dynamic buffer + `MAP_WRITE_NO_OVERWRITE`/环偏移（见 §2.4、§2.9 环缓冲红线）；纹理参数/混合状态按对象缓存去重，跨通道改动必须维护缓存（§4 规则）。

**P1-2 错误检查预算制，禁止每批 `GetError`**
- 机制：GL 族 `glGetError()` 只在出错时自增错误计数，无错时计数恒 0 → 每批都调用；Windows ICD 单次 0.5–2µs（上下文锁 + 错误队列检查），2000–5000 批/帧 = 1–8ms/帧。
- 原文：`performance-audit-i3-4170.md` S2，**+2–8 fps**，"全库性价比最高的 5 行改动"；已落地补丁 `32-gs-draw-overhead.patch`（错误预算 2000 批，出错后追加预算）。
- 落地：DX11 后端同理，不要每帧/每批调 `ID3D11Device::GetDeviceRemovedReason` 或抛错检查；仅在 N 批预算内检查，设备丢失走粘性 `dxReady_` 回退（§2.9）。

**P1-3 上传日志/页集查询从 O(4096) 线性扫描降到 O(近期上传数)**
- 机制：`uploadedSinceDraw` 对最长 4096 条 `uploadLog` 每 draw 全量线性扫描；日志满时 2000–5000 draw × 4096 ≈ 2000 万次比较/帧，2–6ms/帧。
- 原文：`performance-audit-i3-4170.md` S6，**+3–8 fps**；修法：按单调递增 `seq` 反向扫描提前终止，BeginTransfer 末尾裁剪旧记录。已落地补丁 `32-gs-draw-overhead.patch`。
- 落地：`ps2xRuntime/src/lib/gs/` 中任何"按目标/纹理页查最近上传版本"的结构，都要保证按序号有序、可提前终止、可裁剪；对应本项目 `ps2_gs_memory.cpp` 的脏页/版本簿记。

**P1-4 CLUT 重载备忘录：TEX0/TEX2 相同且无传输时跳过 flush 与 256 项重读**
- 机制：GIF 包频繁重写 TEX0/TEX2 且值常相同；每次写无条件 `LoadClut → flushPending`（切碎可合并批）→ 全量重读 256 项 CLUT + FNV 遍历 512 项重算 `clutHash`；每帧 TEX0 写 1000–3000 次 → 25–75 万次多余 readPixel + 批次碎片。
- 原文：`performance-audit-i3-4170.md` S7，消除 60–90% 无效 CLUT 重载与批次碎片，与 S1 合计 **+3–8 fps**；已落地补丁 `32-gs-draw-overhead.patch`（寄存器相同且无传输即跳过 flush 与重读）。
- 落地：`gs_frontend.cpp` 的 TEX0_1/TEX0_2/TEX2_1/TEX2_2 写入分支加 `m_lastClutTex0[2]/m_lastClutTexclut/m_clutLoaded[2]` 备忘录；CLUT 版本号纳入合批键（§2.5）。

**P1-5 全透明/零贡献批次跳过（先证明条件，不确定只统计不收收益）**
- 机制：ABE 开启、所有顶点 alpha 为 0、混合公式贡献为 0、非 FBMSK 必要、非 display copy 时，批次可跳过；跳过时仍维护 `writeSeq/目标版本` 等顺序语义。
- 原文：`任务书-老CPU性能优化.md` §3 Builder 2；`gow-native-pc-架构与老电脑流畅优化全解析.md` §7.3 列为正收益方向；现已有 `skippedTransparent` 统计位。
- 落地：`gs_frontend.cpp` `submitDraw/flushRun` 热路径加 `gs_draw_filter` 判定；未证安全的场景只计数（`PS2X_DX11_SKIP_EMPTY` 默认 0，见 §2.8）。

### P2（GS 前端/批合并/状态热路径，审计 Stage 1 配套）

**P2-1 同状态 run 合并 + 批级二次状态校验去重**
- 机制：同状态连续图元合并成一个 SubmitRun；已有 `SubmitRun`、`PS2X_GS_RUN` 机制（`任务书-老CPU性能优化.md` §1.2 已落地能力）。
- 原文：`参考MD与项目差异审查.md` §1.3.1 上游 `PS2X_DX11_RUNBATCH`；`opt_dx11_report.md` §2.1 合批条件（同模板 memcmp 320B + bbox 不相交，64 槽上限）。
- 落地：前端先把"模板相同"（scissor/FB/Z/PSM/TEX/CLUTSLOT/FLAGS）聚合；硬件后端合批必须保留 bbox 相交检查，不能只按状态相同就合批（§2.4 正确性论证）。

**P2-2 前端热路径重复计算/冗余清零/状态拷贝削减**
- 机制：逐图元重复计算、冗余清零、重复状态拷贝、分支误预测；优先 range/fast path。
- 原文：`任务书-老CPU性能优化.md` §3 Builder 2；`performance-audit-i3-4170.md` A9（JIT 侧重复解码两遍，见 P5）。
- 落地：`gs_frontend.cpp` `processGIFPacket/submitDraw/flushRun/sameState` 热路径逐行审；不改混合语义。

**P2-3 已证伪、禁止重做的"优化"（Intel 老驱动实测负收益/无收益）**
- 出处：`任务书-老CPU性能优化.md` §1.1 第 3 条；`gow-native-pc-架构与老电脑流畅优化全解析.md` §7.4 表。
- 清单：每批次 std140 UBO；GL 状态去重缓存（注意：这是 GL 状态缓存被证伪，不等于禁止 D3D11 绑定状态差量缓存——`zhz3_dx11.md` DX-03 仍要求 `HwBoundCache` 差量缓存，两者场景不同，不要互相套用）；调色板图集跨 CLUT 合批；canonical 状态宽松比较；把 TEXFLUSH 当 no-op；简单复用 TexSubImage2D；提高 GS worker 线程优先级。

### P3（宿主呈现/拷贝路径）

**P3-1 Present 路径消除整缓冲 fill + 逐行 memcpy + 整张 UpdateTexture**
- 机制：`gs_host_present.cpp` 每帧 `std::fill(upload)` + 逐行 `memcpy` + 整张 `UpdateTexture`；窗口放大时走双三次/锐化全屏 shader；重复 `BeginDrawing/DrawTexturePro`。
- 原文：`任务书-老CPU性能优化.md` §1.2 第 3 条；`jp-boot-state-and-measurements-2026-10-30.md`：`GOW_SCALER=bilinear` 去掉放大时的双三次+锐化 pass，host 57.4 Hz、guest 42.1 Hz（对照 55.2 / 40.8）。
- 落地：本项目 Present 走 raylib 纹理；先确认是否每帧整张重传、整缓冲清零；只在内容变化时上传/复制；共享纹理路径避免不必要格式转换；核对翻转/行 stride/resize/空白帧处理。

**P3-2 GS worker 线程开关：老机器上 GS 回主线程可能更便宜**
- 机制：异步 GS 线程有入队 + condvar 睡眠/唤醒的移交等待；`PS2X_GS_WORKER=0`（GS 跑主线程）移除移交等待。
- 原文实测：`jp-boot-state-and-measurements-2026-10-30.md`（i3-4170 + HD 4400，日版盘 25–30s）：默认（scale 2，worker 线程）host 41.8 / guest 33.6 / GS 4027ms / upload 3749ms；`--scale 1` 55.2 / 40.8 / 3770 / 3221；`--scale 1 --env PS2X_GS_WORKER=0` 58.2 / 37.7 / 3274 / **2129**；再加 bilinear 57.4 / **42.1** / 3052 / 2220。GS 线程占墙钟 61–65%；分辨率 scale 只动光栅化部分（`gs_ms` 在 scale 2→1 几乎不变），剩余成本是每 draw 工作与纹理流量。
- 落地：保留 `PS2X_GS_WORKER` 类开关；本项目 `GSCpuBackend::SetAsync` / `SetRasterThreads` 已有异步与线程数接口，老机器允许把异步关掉、把 raster participants 调到与核数匹配。

**P3-3 `GS_REG_FINISH` 去掉一次冗余跨线程往返**
- 机制：`Flush()` + `Sync()` 各自 RunOnWorker（入队 + condvar 睡眠/唤醒）；`GSHwBackend::Sync` 内部本来就调 `flushPending()`，第一次 `Flush()` 纯冗余。
- 原文：`performance-audit-i3-4170.md` A6，每帧省 20–100µs 往返，**+1–3 fps** 并去毛刺；异步路径 `GOW_GS_FINISH_ASINCRONO` 默认关闭。
- 落地：`gs_frontend.cpp` FINISH 分支只调一次 `Sync(GSSyncReason::Finish)`；异步后端可配置默认。

### P4（EE 调度 / DMA / IOP 热路径，审计 Stage 5：再 +3–8%）

**P4-1 调度快照脏标记延迟发布**
- 机制：`publishSnapshot()` 每次内核状态变化全量重建 + 排序 + 加锁（38 处调用点，每帧数百次）；快照只服务调试面板。
- 原文：`performance-audit-i3-4170.md` A1，每帧消除 200–500 次 vector 构建/sort/锁，0.3–1ms/帧，**+2–5%**；未实施（截至 2026-10-29 报告状态）。
- 落地：EE 调度器加 `m_snapshotDirty`，主循环末尾统一发布；调试面板关闭时完全跳过快照。

**P4-2 pacing no-op 事件跳过线程扫描与快照**
- 机制：pacing 事件 `id=0xFFFFFFFF` 本是无操作 token，但每个仍拿锁、遍历全部 EE 线程、分配 vector、sort、`publishSnapshot()`、置 `checkpointPending`；60Hz 每秒约 960 次。
- 原文：`performance-audit-i3-4170.md` A4，**+0.5–1.5%**；已落地补丁 `38-pacing-noop-skip.patch`。

**P4-3 GIF 包数据移动语义零拷贝**
- 机制：worker item → arbiter 队列多拷一次，全程 2–3 次整包 memcpy。
- 原文：`performance-audit-i3-4170.md` A7，每帧省 1 次全量包拷贝（2–8MB → 200–800µs 摊在双线程），**+0.5–1.5%**；未实施。
- 落地：`ps2_gif_arbiter.cpp` 加 `submitBuffer(GifPathId, std::vector<uint8_t>&&, bool)` 移动语义重载；worker 路径 `std::move(item.data)`。

**P4-4 IOP 每条指令一次取指 + nativeRanges last-hit 缓存**
- 机制：IOP 37.5MHz R3000A，每条指令两次 `fetch32`（含 memcpy 与分支）+ N 次 range 比较 + 包装调用，占 0.1–0.4 整核。
- 原文：`performance-audit-i3-4170.md` A5，IOP CPU 时间 **-10–20%**，**+1–3 fps**；未实施。
- 落地：`ps2xIOP` 侧 step() 只取一次指令字；nativeRanges 加 last-hit 缓存（模块加载/卸载处置空）。

**P4-5 GIF_STAT 双哈希改单次 find**
- 机制：同一 key 两次独立哈希查找，三个寄存器共 6 次（60–120ns）；DMA 完成等待里轮询。
- 原文：`performance-audit-i3-4170.md` A3，**+0.5–1.5%**；已落地补丁 `37-gif-stat-single-lookup.patch`。

**P4-6 SIF 命令分块 memcpy、Pad 输入快照缓存**
- 机制：`sceSifSendCmd` 逐字节地址解析 + 逐字节拷贝；`scePadRead` 每帧 3 次互斥锁 + 2 次 32B 状态拷贝 + 30–40 次输入轮询。
- 原文：`performance-audit-i3-4170.md` B3（传输提速 5–20 倍，+0.2–0.5%）、B4（按主机帧缓存输入快照，+0.2–0.5%）。
- 落地：SIF 分块 memcpy（处理 RAM 回绕）；Pad 按帧号缓存输入快照。

### P5（VU1 / JIT 代码质量，审计 Stage 4：JIT 编译 -30–50%，回退区帧率 +5–10%）

**P5-1 去掉 `nativeTiming` 每 block 全量拷贝 ~260KB 解释器对象**
- 机制：`VU1Interpreter t(*this)` 拷贝约 260KB（2048 对解码缓存 ~180KB + 64KB XGKICK 包缓冲），随后全部清零覆盖，被拷贝数据没被读；`decodeInstructionPair`（const）不读流水线状态，默认构造即可。每首次使用 block 在游戏线程运行，JIT 首访爆发期数百 block × 读写 ~520KB，冲掉 i3-4170 约 1/6 L3。
- 原文：`performance-audit-i3-4170.md` S5，每 block 省一次 ~260KB memcpy（15–25µs）+ L3 大半冲刷，单 block JIT 编译 **-30–50%**；已落地补丁 `35-vu1-nativetiming-nocopy.patch`。

**P5-2 微码换代惰性解码 + 原始字扫描**
- 机制：每次微码换代全量急切解码 2048 指令对（55–160µs/次 × 约 650 次/秒，最高 10% VU1 核心时间），恰发生在最慢回退区；`m_statusUnread/m_statusQuiet` 扫描只需读原始指令字 5 位 opcode。
- 原文：`performance-audit-i3-4170.md` A2，每次换代 55–160µs → 3–5µs，回退热点 VU1 线程 **-5–10%**；未实施。

**P5-3 JIT 翻译用栈上定长数组 + 复用主循环已算的 pairEffect**
- 机制：`translate()` 每 block 10–140 次堆分配 + 全块重复解码两遍；n≤64 硬上限可用栈数组；`pairEffect` 在主循环已算，summary 又整块重算。
- 原文：`performance-audit-i3-4170.md` A9，JIT 翻译阶段 **-25–40%**；未实施。

**P5-4 AVX2 探测必须查 CPUID.7 EBX.AVX2 + xgetbv，修 SIGILL 地雷**
- 机制：旧探测只查 CPUID.1:ECX bit28（AVX1），但生成代码含 AVX2-only 指令（`pmaxsd` VEX.128 0F 38 3D，仅 AVX2 存在）；任何 AVX1-only 机器（Sandy/Ivy Bridge）自动开启后 MADD 路径直接 SIGILL。
- 原文：`performance-audit-i3-4170.md` A8，i3-4170 行为不变，消除跨机器必崩地雷；已落地补丁 `36-vu1-jit-avx2-probe.patch`。探测要点：CPUID.1 检查 OSXSAVE(bit27)/AVX(bit28) + `_xgetbv(0)&6`，再 CPUID.7:EBX bit5（AVX2）；clang/gcc 用 `__builtin_cpu_supports("avx2")`。
- 落地：ps2recomp 若引入任何 SIMD tier，运行时分发必须同时验 AVX2 位与 OS 保存位；无 AVX2 的老 CPU 落到 SSE4.2 基线 tier。

**P5-5 换代检测 uint64 直读比较**
- 机制：`codeChanged` 每次换代 2048 次 8 字节 `memcmp` 函数调用；`std::memcpy` 读 uint64 直接比较编译为单条 64 位 load。
- 原文：`performance-audit-i3-4170.md` B9，换代 6–11µs → 2–4µs，**+0.3–0.6%**。

**P5-6 快模式开关不得默认冒充性能修复**
- 机制：`GOW_VU1_FAST` 语义近似（不逐比特一致）；`任务书-老CPU性能优化.md` §2.2 明文禁止把 `GOW_VU1_FAST` 等语义近似开关改成默认开启来冒充性能修复。
- 落地：所有"语义近似/快路径"默认关闭，需显式环境变量 + 等价性测试。

### P6（重编译器 / 构建链，审计 Stage 2/3：构建 -40–60%，重编译阶段 -60–80%）

**P6-1 函数表初始化游程压缩**
- 机制：`register_functions.cpp` 13MB 单 TU、156,947 行、156,934 条逐槽赋值，静态构造函数全串行；函数在表中占连续槽位，逐条赋值 100% 可压缩为 6,507 段循环。
- 原文：`performance-audit-i3-4170.md` S3，TU 从 13MB 降到约 0.3–0.5MB（**-97%**），单文件编译分钟级→秒级，`.text` 静态初始化缩小 30 倍；已落地补丁 `33-function-table-run-length.patch`（需重跑 recomp 阶段）。
- 落地：`ps2xRecomp` 函数表生成器按连续相同值段发 for 循环，不发逐槽赋值。

**P6-2 外部入口包含函数查询建区间索引 + 二分**
- 机制：`findContainingExternalFunction` 对全部函数 O(F) 线性扫描，被每个外部跳转目标、每个分析遍反复调用；同一份分析在 3–4 个 pass 重复执行。
- 原文：`performance-audit-i3-4170.md` S4，单次查询 O(F)→O(log F)，分析遍数 3–4→1–2，重编译器运行时长 **-40–70%**；已落地补丁 `34-cfa-external-entry-index.patch`。配套：`collectInternalBranchTargets` 结果按 `function.start` 缓存；删除恒真的 `any_of` 逐指令验证（入口发现 pass 提速约一个数量级）。

**P6-3 关闭指令注释/反汇编字符串，瘦身生成代码**
- 机制：指令注释被硬编码开启，生成代码膨胀 30–40%，每条指令反汇编字符串常驻内存（约 43 万条 × ~100B ≈ 40–50MB 无用内存）。
- 原文：`performance-audit-i3-4170.md` A10，128MB runner 源码 **-30–40%**，runner 编译时长等比下降，重编译器内存 -40–50MB；未实施。
- 落地：`RecompilerConfig` 加 `emitInstructionComments=false`；`includeDisassembly` 默认 false，lowMemoryMode 下强制 false。

**P6-4 大 TU 排除出 unity build；输出 worker 共享只读表**
- 机制：unity build（批 32）把 13MB 文件与 31 个文件拼成超大 TU；输出 worker 按值拷贝 `CodeGenerator`（符号/改名/重定位映射深拷贝 ×3 worker）。
- 原文：`performance-audit-i3-4170.md` A11（runner 整体编译 **-10–25%**，文件 >256KB 标 `SKIP_UNITY_BUILD_INCLUSION`）、B12（峰值内存 **-100–200MB**，共享只读表抽 `shared_ptr`）。

**P6-5 编译选项与 arch 基线（含无 AVX2 老 CPU 陷阱）**
- 基线结论：保持 `x86-64-v2`（SSE4.2/POPCNT）；`-march=x86-64-v3`（AVX2）对 VU1 代码实测 **0% 收益**（VU1 是 4×32 位浮点，生成器/JIT 已用 SSE 逐分量，SIMD 宽度不是瓶颈）；不开 fast-math（破坏 VU1 浮点 bit-exact 校验）。出处：`gow-native-pc-架构与老电脑流畅优化全解析.md` EXP-07、`战神原生PC移植-技术详解.md` §6.4、`opt_vu_report.md`。
- 冲突标注：`工程总结-性能优化与日版移植-2026-10-29.md` §1.3 称"Haswell 支持 AVX2，运行时以 -march=native 编译"，与 EXP-07 实测台账矛盾；**以实测台账为准**（v3 0% VU1 收益，且 `-march=native` 会把本机指令集泄漏到其他老机器）。
- 运行时分发：编译期基线 v2；AVX/AVX2/BMI 路径走运行时 CPUID 探测（P5-4），探测失败回退 SSE4.2；portable 构建下不得误用非 portable 指令（`任务书-老CPU性能优化.md` §3 Builder 3）。
- 构建相关环境变量：`PS2X_CODEGEN`、`PS2X_CPU_ARCH`、`PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE`（`gow-native-pc-架构与老电脑流畅优化全解析.md` 附录 B）。

### P7（音频 / FMV 线程与缓冲）

**P7-1 音频输出队列改环形缓冲 + SSE4.1 终混**
- 机制：输出队列 vector 前端 `erase`，每次回调 O(剩余) memmove，停顿期最高 400KB；终混 int64 标量乘。
- 原文：`performance-audit-i3-4170.md` B5，音频路径 CPU **-30–60%**，等效 **+0.1–0.5%**；修法：环形缓冲（索引代替搬迁）+ SSE4.1 终混（`_mm_mullo_epi32`/`_mm_min_epi32`，8 帧/迭代）。

**P7-2 FMV YUV→RGBA 向量化 + 复用 rgba 缓冲**
- 机制：MPEG FMV 逐像素标量（28.7 万像素/帧 × 两遍）+ 每帧 1.1MB 堆分配。
- 原文：`performance-audit-i3-4170.md` B6，FMV 期间 **-2–5ms/帧**；修法：AVX2 内层（一次 8 像素）+ 复用 rgba 缓冲 + 宏块条带 memcpy。注意：AVX2 内层必须配运行时回退（P5-4），老 CPU 走标量路径。

**P7-3 音频/FMV 线程与同步**
- 机制：音频回调环溢出、回调重复注册双倍填包（§4.5）；FMV 期间 EE 直写帧缓冲、GS 无几何 kick（§2.10）。
- 原文：`FMV_Y_AUDIO.md`、`cutscene-audio-2026-10-26.md`。
- 落地：音频环按 SPU2 采样率留足余量；回调注册幂等；FMV 解码与播放节奏对齐，不阻塞 GS/EE。

### P8（帧率限制与帧 pacing）

**P8-1 分辨率工作点阶梯（auto scale 滞回/冷却/锁定）**
- 机制：内部渲染分辨率与每批次提交成本分别卡住 GPU 和 CPU；一味降分辨率到 0.35× 不会继续变快。
- 原文实测（`任务书-老CPU性能优化.md` §1.1，i3-4170 + HD 4400）：1.00× 24.3 fps、0.50× 40.4 fps、0.35× 41.9 fps；重过场叠加 VU1 与纹理重解码（`upload_ms` 可达 777 ms/5s）。
- 已知缺陷：`PS2X_GS_HW_SCALE=auto` 实际是坏的——`atof("auto")=0.0` 后 clamp 成 0.25，与"自动分辨率阶梯"设计不符；该任务书口径下源码无 `WorkPointLadder`/动态尺度实现。出处：`任务书-老CPU性能优化.md` §1.2 第 1 条。**【补读修订】** 另据 `gpu-performance-2026-10-30.md`，该族另有已落地的自动梯子（档位 `{0.35,0.4,0.5,0.6,0.7,0.8,0.9,1.0,1.15,1.3,1.5,1.75,2.0}`，占比 <92% 降、>97% 升、15s 锁）；两说并列，ps2recomp 落地前以本机实测为准，详见补篇 §2.2 第 7 条与 §6 第 1 条。
- 阶梯参数（`任务书-老CPU性能优化.md` §3 Builder 1）：档位 `{0.35, 0.45, 0.55, 0.70, 0.85, 1.00}`，默认起始 0.70 或安全值；降档 `<target-2`、升档 `>target+1`、3 帧死区；降档冷却 2s、升档冷却 6s；稳定 3 秒锁 10 秒；60 帧上限饱和时不误升/降；只在安全点（Present 边界、GPU 队列已同步）调 scale；热重建 RT/depth/临时资源不能丢当前画面或用已释放纹理；无法可靠热重建就 drain + 重建 + 从安全状态重绘；保留日志 `[gs-hw] workpoint old -> new (fps ...)`；可用 `GOW_GS_AUTO_SCALE=0` 关闭。

**P8-2 帧率上限与帧间隔测量口径**
- 机制：对比测量必须区分普通性能与 COMPARE；记录帧间隔 p50/p95/p99/max、最长无帧、每对差值 + 原始日志。
- 原文：`165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md`（§测量冻结口径）、`参考MD与项目差异审查.md` §5.7。
- 落地：帧 pacing 不锁死 60 时也要有稳定 vsync 行为；诊断输出 p50/p95/p99/max，不只看平均 fps。

### P9（内存 / 缓存占用）

- 纹理调色板缓存超 4096 一次性删除全部纹理 → 之后全部冷启动，数百 ms 单帧尖峰；修法：每次只淘汰 1/4（LRU 语义同 `evictOld`），消除 10–200ms 尖峰。出处：`performance-audit-i3-4170.md` B8。
- 设备丢失/回读同步：`clutFromTarget` 的 `glReadPixels` 同步回读（缓存键含 `rt->version`，动画目标几乎每帧失效 → 全管线 flush）；修法：PBO + `FenceSync` 异步收割（GL 3.0+，4.3 兼容），调色板密集场景 +2–6 fps。出处：`performance-audit-i3-4170.md` B7。**【推断：D3D11 对应为 staging texture +  fence/query 异步收割】**
- VU1 代码区/块表永不释放是注释声明的设计，不计泄漏；已核查 GL 纹理/FBO 删除配对、worker 析构 Drain+join、DMA 缓冲池复用均无实质泄漏。出处：`performance-audit-i3-4170.md` §资源泄漏核查。
- 1GB RWX 代码区常驻、后台编译线程永久 detach 无退出条件：加 `std::atomic<bool> m_quit` 可 join 退出；写入完成后 `VirtualProtect(..., PAGE_EXECUTE_READ)`（W^X）。出处：`performance-audit-i3-4170.md` B10。

### P10（JIT/重编译代码质量，汇总）

- 综合：`opt_codegen_report.md`（代码生成热路径）、`opt_extra_report.md`（额外热点）、`opt_ee_report.md`（EE 侧）、`opt_vu_report.md`（VU 侧）、`recompiler-optimization-review-2026-10-29.md`、`recompiler-speed-review-2026-10-28.md`。
- 要点：消除热路径堆分配/重复解码/重复状态计算；保持 bit-exact 或既有测试允许范围；快路径必须可关闭并有等价性测试；不改变 VU 浮点/标志位语义来"提帧"。
- 审计 S 级之外，B 级合计 +1–3%（B1 dispatchIrq scratch 复用、B2 调度循环去重与 deadlines 空判、B9/B10/B12 见上）。

### 3.x 优化落地顺序（上游审计建议，供 ps2recomp 参考）

| 阶段 | 内容 | 预期 | 出处 |
|---|---|---|---|
| 1 | P1-1/2/3/4（GS 纯局部改动，互不依赖） | 帧率 +10–25%，帧时间方差下降 | `performance-audit-i3-4170.md` §实施顺序 |
| 2 | P6-1/3/4 + B12（构建链） | 全量构建 -40–60%（约 15min → 6–10min @4 线程） | 同上 |
| 3 | P6-2 + any_of 删除 | 重编译阶段 -60–80% | 同上 |
| 4 | P5-1/4/5 + P5-3（VU1 JIT） | JIT 编译 -30–50%，回退区 +5–10% | 同上 |
| 5 | P4-1…P4-5（EE 调度/DMA/IOP） | 再 +3–8% | 同上 |
| 6 | B 级按需 | 合计 +1–3% | 同上 |

> 综合预期（上游 README 实测机器 A 基准 55–60 fps 折算 2C/4T）：战斗场景 44–55 fps 推向稳定 55–60 fps；JIT 首访爆发卡顿基本消失；全流程构建约减半。该数字为上游预估，**【推断：ps2recomp 需自测】**。

---

## 4. 全游戏适配（通用兼容性根因、修法与回退策略）

### 4.1 通用排查方法论（上游反复验证有效的路径）

1. **对比正常画面与黑/花画面的状态差异**，不要逐个猜黑批次：抓正常帧与问题帧的 draw 流、program 绑定、纹理/CLUT/混合状态、目标版本，逐位 diff。出处：`gow1-visual-bugs-postmortem-2026-10-30.md` §1、`black-screen-battle-plan-2026-10-30.md`。
2. **分层定位**：先判 EE 有没有发 GS 几何 kick（`gpuDraw` 计数 / `[gsq2] draws`），再判 GS 线程有没有画，再判 Present 有没有上屏；FMV 阶段 EE 直写帧缓冲、guest 从不发 GS 几何 kick 属正常（`DX11渲染后端技术文档.md` §5 冒烟实测）。
3. **健康检查脚本口径**：独立进程跑 N 秒，只看三件事——有没有进得去、时间花在哪、卡在哪；读 runner 路径、ELF、帧 PC（按版本 profile 取）；退出码 1 = 运行时从未上报或函数映射缺分支目标。出处：`jp-boot-state-and-measurements-2026-10-30.md`。
4. **基线冻结**：记录主仓/子模块 commit、完整 diff、exe 完整 SHA-256、编译类型/编译器、驱动、分辨率、VSync、镜像标识、所有生效开关、存档、输入轨迹、场景标记；对比测量至少 3 对配对 A/B（交替/随机顺序），区分普通性能与 COMPARE。出处：`165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md` §测量冻结口径。

### 4.2 黑屏（Black Screen）根因族与修法

| # | 根因（原文表述） | 层 | 修法 | 出处 |
|---|---|---|---|---|
| B1 | SIF RPC 完成信号量从未创建：`SifBindRpc` 把 `client->hdr.sema_id = -1`，客户端拿不到完成信号量；`SifCallRpc` 回退 `endParameter(0)`，`signalRpcCompletionSema(...,0)` 因 semaId==0 返回 false，阻塞调用永不完成；记忆卡（libmc2）客户端卡在开机画面 | EE/SIF | `RpcClientState` 加 `int semaId=0;`，`SifBindRpc` 通过调度器创建完成信号量（初值 0，上限 1）并写入 `client->hdr.sema_id`；修复默认开启，`GOW_SIF_RPC_SEMA=0` 仅作对比回退 | `jp-boot-state-and-measurements-2026-10-30.md` |
| B2 | shuffle/present 路径切换 GL program 后没更新 `boundProgram` 去重缓存，帧内第一次 shuffle 之后所有批次仍按旧 program 光栅；同病在 `drawShuffle()` 与 `presentFrame()` 两处 | GS 后端 | 切换 program 处同步刷新去重缓存；新增渲染通道先过 program/状态生命周期审计 | `gow1-visual-bugs-postmortem-2026-10-30.md` §1、`black-screen-battle-plan-2026-10-30.md` §10 |
| B3 | 顶点环回绕无栅栏：GPU 还在读，CPU 已覆盖；撕裂/重复/黑块 | GS 后端 | 环 16MB（~0.8 帧顶点量）+ 4 块 ×4MB + 每块 fence；跨块对离开块 fence、进入块等上一轮栅栏（参数教训见 §2.9） | `gow1-visual-bugs-postmortem-2026-10-30.md` §4 |
| B4 | shuffle 队列裸指针悬垂：vector 搬迁后旧指针失效 | GS 后端 | 用索引/迭代期稳定句柄，禁止裸指针跨重入持有 | `gow1-visual-bugs-postmortem-2026-10-30.md` §3 |
| B5 | TFX HIGHLIGHT 加性项写错：应为常量 `+0x80`，误写成 `+v.a` | GS 着色器/混合 | 按 PS2 公式修正高亮叠加项；注意与参考 MD float 域归一化口径差异（§2.3） | `gow1-visual-bugs-postmortem-2026-10-30.md` §5 |
| B6 | 日版/亚版 override 残留美版地址：SDK stub 对齐 + 分段 delta + 函数级对齐 + RPC 结构扫址错位 | EE/重编译 | 区域映射表按版本 profile 重新对齐；美版专属补丁门控，误装亚版会写坏内存崩溃 | `gow1-visual-bugs-postmortem-2026-10-30.md` §6、`亚洲版适配与构建技术文档.md` |
| B7 | VIF1 待续 IMAGE 数据误吞指令流：R16-D 待续包解析把后续 IMAGE 数据当指令流，导致 VU1/EE 状态错位、黑屏 | VIF/VU1 | 待续包长度/边界严格按 VIF tag 续包语义解析；补 VIF1 pending-image 状态机 | `ApeEscape3_R16黑屏排查与修复报告.md` |
| B8 | SMODE2 寄存器读错偏移：`0x0040` 应为 `0x0020` | GS 寄存器 | 按 GS 寄存器映射修正偏移 | `ApeEscape3_R16黑屏排查与修复报告.md` |
| B9 | 设备丢失/ shader 编译失败未显式通知，静默错渲染或崩溃 | DX11 后端 | `!dxReady_` 时粘性回退 CPU；`PS2X_GS_FAIL_TEST=context|shaders` 失败即上报；设备丢失识别补 `DXGI_ERROR_DEVICE_HUNG` / `DXGI_ERROR_DRIVER_INTERNAL_ERROR` | `opt_dx11_report.md` 风险 1、`zhz3_dx11.md`、`修复说明.md` |
| B10 | 假信号掩盖真 bug：`GOW_POKE_SEMA=6` 每秒打信号量满足 guest 等待，而记忆卡握手仍未应答；看起来进画面，实际问题被藏 | 调试探针 | 探针只用于复现旧行为对比；修复必须落到信号量本身，不靠外部 poke | `jp-boot-state-and-measurements-2026-10-30.md` |

### 4.3 闪烁 / 花屏 / 纹理与深度格式问题

- **闪烁（flicker）**：program/状态去重缓存旁路泄漏（同 B2）；display buffer 顺序错乱（stale display fbp 未替换、present 序列用了旧帧）；SHIFTLOG 记录错位。修法：帧缓冲按 vblank 流序捕获，Present 展示 guest 已完成的帧；stale fbp 替换 + present 序列防旧帧（`任务书-老CPU性能优化.md` §1.2 已落地能力）。
- **花屏/纹理错乱**：
  - 纹理 swizzle / CLUT 索引错误：索引格式（4/8/16/32）与 CLUT 槽、CBP/CSM/CSA/CLD 解码不一致；CLUT 内容刷新后合批键未失效（§2.5）。
  - UV/页码错误：TEX0 的 TBW、页码换算、wrap/region 边界；TEX-FB / TEX-Z 页与帧缓冲/深度页重叠（`HW_R_TEX_OVERLAP`）。
  - 半透明混合错误：ABE 开启但混合态映射到错误 BlendOp/BlendFactor；`As>128`、`FIX>0x80`、`Ad`、选择子 3、PABE 未回退（§2.6）。
  - 深度格式：Z PSM 非 {48,49}、ZMSK=0、ZTST 非常规；深度未做 0..1 归一化与反深度翻转前不要套用参考 MD 的 ZTST→D3D11 比较表（§2.3 风险）。
- **半透明**：上游 M1 漏斗拒绝 ATE/PABE/FBA/ABE/FGE/DTHE/FBMSK/COLCLAMP；这些必须保序回退 CPU/UAV，不要在硬件路径上猜映射。INV_SRC_ALPHA 与翻倍 alpha 共存时存在非线性偏差，高 alpha 半透明场景需像素 A/B（§2.3）。
- **分辨率**：内部分辨率只动光栅化部分，提交成本（每 draw 工作 + 纹理流量）不随 scale 下降（`jp-boot-state-and-measurements-2026-10-30.md`）；降分辨率收益有拐点（0.50× 40.4 vs 0.35× 41.9），需工作点阶梯（§3 P8-1）。
- **深度/纹理格式可直接 GPU vs 必须回退**：见 §2.6 准入漏斗表。

### 4.4 存档 / 记忆卡 / 区域版本

- 记忆卡卡住开机 = SIF RPC 信号量问题（B1），不是 GS 画面问题。
- 区域差异：美版→日版/亚版需要地址映射（SDK stub 对齐 + 分段 delta profile + 函数级全量对齐 + RPC 结构扫址）；帧停顿/诊断帧 PC 按版本 profile 取不同地址（美版 `0x1837B8`，日版 `0x183760`，`jp-boot-state-and-measurements-2026-10-30.md`）；美版专属补丁必须门控到对应版本，误装写坏内存。
- 存档/输入/渲染外部行为不得因优化改变；禁止为过编译引入未声明外部依赖或改变运行时 ABI（`任务书-老CPU性能优化.md` §2.2）。
- 【推断】资料中没有专门的"记忆卡文件读写损坏"故障报告；记忆卡路径在本项目若出现问题，先按 SIF/RPC 握手层排查，而非 GS 层。

### 4.5 音频不同步 / FMV 问题（根因多在 IOP/SPU2/MPEG，不在 GS）

| # | 根因 | 修法 | 出处 |
|---|---|---|---|
| A1 | 音频回调重复注册，回调环双倍填包、拒包 | 回调注册幂等；环容量按采样率留余量 | `FMV_Y_AUDIO.md` |
| A2 | ADMA DMA 被 SPU2 拒绝，空跑 | 核对 SPU2 ADMA 通道/地址/长度接受条件 | `FMV_Y_AUDIO.md` |
| A3 | `sceSifGetOtherData` 没把声音 bank 从 EE 拷到 IOP | 补 SIF 数据拷贝（对齐 §P4-6 分块 memcpy） | `FMV_Y_AUDIO.md` |
| A4 | `WaitSema` 在无线程等待时假成功 | 信号量等待/唤醒语义修对，不靠假成功 | `FMV_Y_AUDIO.md` |
| A5 | 首段 MPEG-2 序列头在 `sceMpegCreate` 前被解包，解码器等不到头 | 按 MPEG 会话顺序创建解码器再喂数据 | `FMV_Y_AUDIO.md` |
| A6 | `GOW_FAST_BOOT=1` 跳过开场语音等待 | 快启动路径不得跳过语音/FMV 就绪等待 | `FMV_Y_AUDIO.md` |
| A7 | SPU2 channel-block 输入混合错位；MPEG 回调重复投递；回调环溢出；IOP SIF 拷贝；WaitSema 假成功；FAST_BOOT 跳语音（同组根因在 cutscene 报告中复核） | 按条目逐项修；音频同步以 SPU2 采样时钟为准，不随 GS 帧 pacing | `cutscene-audio-2026-10-26.md` |

### 4.6 可泛化的回退 / 降级策略（通用，不绑游戏）

1. **双通道架构**：硬件后端（DX11）+ 包装的 CPU 后端（`GSCpuBackend`）；传输 / CLUT / 线·点 / 不支持格式回落 CPU；CPU 后端同时是逐像素对照基准（`PS2X_GS_COMPARE=1`）。出处：`DX11渲染后端技术文档.md` §2、`参考MD与项目差异审查.md` §5.5。
2. **准入谓词短路**：图元进入硬件路径前逐项过 `hwEvaluate` 19 项 reason；任一不满足即 `HW_R_*` 回退；批级二次校验 FBP/FBW/PSM/scissor 一致性。出处：`参考MD与项目差异审查.md` §1.3.2。
3. **未证安全的状态一律回退**：ZMSK=0、FBA、DTHE、非常规 PSM、TEX-FB/TEX-Z 页重叠、非法 scissor、atstAfail、纹理反馈页冲突；即使 Survey 显示占比低，也不先上硬件赌正确性。出处：`r10_gate_ledger.md`、`r11_gate_ledger.md`、`参考MD与项目差异审查.md` §5.5。
4. **设备能力分级**：设备能力不足（无双源混合、无所需 FL、不支持环映射能力）干净回退 DISCARD / CPU，不静默错渲染；shader/context 失败通过 `PS2X_GS_FAIL_TEST` 显式通知。出处：`修复说明.md` FIX-10/11、`opt_dx11_report.md` 风险 1。
5. **降级不丢顺序语义**：跳过零贡献批次时仍维护 `writeSeq/目标版本`；回退绘制前 `flushPending()` 保证 GPU 图元先落地；CLUT 槽上传前先 flush，杜绝排队批次引用被覆盖槽位。出处：`opt_dx11_report.md` §4、`任务书-老CPU性能优化.md` §3 Builder 2。
6. **分辨率/性能降级走阶梯**：自动工作点带滞回/冷却/锁定，避免切换闪屏；热重建资源不能悬空。出处：`任务书-老CPU性能优化.md` §3 Builder 1。
7. **对比验证闸门**：`COMPARE=1` 独立进程逐 present diff，`[dx11cmp]` 零新增不一致帧才允许合入；A/B 配对测帧间隔分布。出处：`参考MD与项目差异审查.md` §4.3/§5.7。

### 4.7 明确反对的边界（禁止按单个游戏硬编码 hack）

- 禁止逐游戏地址/状态特判掩盖通用问题：日版/亚版地址错位必须走区域映射表与版本 profile，不靠给单个游戏打补丁。出处：`gow1-visual-bugs-postmortem-2026-10-30.md` §6。
- 禁止静默降级、删除已有功能、写死假数据、跳过异常捕获、注释掉测试来"通过"；禁止把语义近似开关（`GOW_VU1_FAST` 类）默认开启冒充性能修复。出处：`任务书-老CPU性能优化.md` §2.2。
- 禁止把已证伪方向（§P2-3）作为"优化"重做；禁止编造实测结果、日志、FPS、文件变更；所有"通过"必须附命令与真实输出。出处：`任务书-老CPU性能优化.md` §2.2、§6。
- 正确性未证的优化（打包 24 位 RMW 假设、INV_SRC_ALPHA 偏差、ZTST 比较方向、VS 齐次除法）在像素 A/B 验证前，相关路径保持回退，不默认开启。出处：`opt_critic_report.md` §1.2(2)、`新版参考MD(v2)审查报告.md` §5。
- 门禁红线：`r10_gate_ledger.md`、`r11_gate_ledger.md` 要求——未在真机/全量构建验证等价的状态组合保序回退；干净基线条（基线冻结前禁止跑分）；B1R 红线：DX11 改动不得默认开启未验功能（`PS2X_DX11_GPU_TS`/`PS2X_DX11_OVL_HIST` 默认 OFF）。

---

## 5. 对 ps2recomp 的落点建议

> 现状（已逐文件核实，2026-12-20）：
> - 接口 `ps2xRuntime/include/runtime/gs/gs_backend.h`：`GSRasterBackend`，17 个纯虚方法——`Initialize(uint8_t*,uint32_t)`、`Reset()`、`Submit(const GSPrimitiveBatch&)`、`LoadClut(const GSTex0Reg&,const GSTexClutReg&)`、`BeginTransfer(const GSTransferCommand&)`、`UploadImage(const uint8_t*,uint32_t)`、`Flush()`、`TextureFlush()`、`Sync(GSSyncReason)`、`Present(const GSPresentationRequest&)`、`ClearFramebuffer(const GSContext&,uint32_t)`、`ConsumeLocalToHostBytes(uint8_t*,uint32_t)`、`ReadVram(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) const`、`WriteVram(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t)`、`SnapshotVram(std::vector<uint8_t>&) const`、`GetTransferSnapshot() const`。
> - 唯一实现：`GSCpuBackend`（`include/runtime/gs/gs_cpu_backend.h` + `src/lib/gs/gs_cpu_backend.cpp`），自带异步队列、RasterWorkers 多线程行带、TexturePageCache、CLUT 代际、undo 日志。
> - 接线点：`src/lib/gs/gs_frontend.cpp:109` 默认 `std::make_unique<GSCpuBackend>()`；`:120` 重置；`:1636` `setRasterBackend(std::unique_ptr<GSRasterBackend>)`，`:1639` 空参回退 CPU。
> - 构建：`ps2xRuntime/CMakeLists.txt` 380–386 列 GS 源文件；raylib 5.5 FetchContent（78–84）；`ps2_host_backend` 链接 raylib（238）；无任何 D3D/Vulkan 链接项。
> - 下列文件名/路径为建议 **【推断：落地时以源码符号为准】**；上游 `ps2_dx11_gs_backend.cpp`、`ps2_dx11_present.cpp`、`ps2_sdl_platform.cpp` 在本项目不存在，只作参照。

### 5.1 新增文件（建议，放 `ps2xRuntime/src/lib/gs/dx11/` 与 `include/runtime/gs/dx11/`）

| 建议文件 | 职责 | 参照出处 |
|---|---|---|
| `include/runtime/gs/dx11/gs_dx11_backend.h` | `GSDx11Backend final : public GSRasterBackend`，包装一个 `GSCpuBackend`（回退），可选挂参考后端 | `DX11渲染后端技术文档.md` §2 包装模式 |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` | 17 方法实现；准入谓词 `hwEvaluate`；批聚合；双副本页集；CLUT 槽环；回退分发 | `参考MD与项目差异审查.md` §1.3.2、`opt_dx11_report.md` §4 |
| `src/lib/gs/dx11/dx11_context.{h,cpp}` | 进程级 D3D11 设备/上下文单例；Feature Level 探测；设备丢失粘性标记；能力查询（双源混合、环映射能力、FL） | `DX11渲染后端技术文档.md` §1、`修复说明.md` FIX-10/11 |
| `src/lib/gs/dx11/dx11_vram_sync.{h,cpp}` | GPU↔host 双副本 PageSet（gpuColor_/gpuZ_/hostNewer_）；pushGpu/pullGpu；脏页等价；SRV/UAV/RTV 绑定切换 | `opt_dx11_report.md` §4.4、`DX11渲染后端技术文档.md` §2 |
| `src/lib/gs/dx11/dx11_shaders.{h,cpp}` | HLSL SM5.0 源码串（VS/PS 三段）；`D3DCompile` 运行时编译；DXBC 磁盘缓存（FNV-1a 64-bit 键）；编译失败回退 | `zhz3_dx11.md` §1.2（DXBC 缓存）、`DX11渲染后端技术文档.md` §3.3 |
| `src/lib/gs/dx11/dx11_ring.{h,cpp}` | 动态缓冲环（无 fence 前每帧 DISCARD，不跨帧复用）；对齐 16B；DISCARD/NO_OVERWRITE 双路径按能力回退 | `修复说明.md` FIX-2/3/10、`参考MD与项目差异审查.md` §1.3.1 |
| `include/runtime/gs/gs_workpoint_ladder.h` | header-only 自动分辨率阶梯状态机（档位/滞回/冷却/锁定/非法 fps 防护） | `任务书-老CPU性能优化.md` §3 Builder 1 |
| `include/runtime/gs/gs_draw_filter.h` | 全透明/零贡献批次判定 + 统计（未证安全只计数） | `任务书-老CPU性能优化.md` §3 Builder 2 |

### 5.2 修改文件（最小侵入）

| 文件 | 改动 | 注意 |
|---|---|---|
| `src/lib/gs/gs_frontend.cpp` | `:109/:120/:1636` 接线点加后端选择分支：`PS2X_GS_DX11=1` 且设备初始化成功 → `GSDx11Backend`，否则回退 `GSCpuBackend`；TEX0/TEX2 写入加 CLUT 备忘录（P1-4）；`setRasterBackend` 保留空参回退 | 不改动 GS 前端命令语义；后端选择在 `setRasterBackend` 收口 |
| `ps2xRuntime/CMakeLists.txt` | 380–386 源文件列表按需加入 dx11 源；Windows 下链接 `d3d11.lib`、`dxgi.lib`、`d3dcompiler.lib`；`PS2X_ENABLE_DX11` 选项默认 OFF；非 Windows 不编 DX11 源 | D3D11 走 Windows SDK，不需 FetchContent；保持 raylib 为唯一前端窗口/呈现入口（一期） |
| `include/runtime/gs/gs_backend.h` | 原则上不改接口；若需暴露后端能力探测（如双源混合支持），优先加非虚辅助方法或工厂返回值，不动 17 个纯虚签名 | 现有 `GSCpuBackend` 必须继续满足原接口 |
| `src/lib/gs/gs_cpu_backend.cpp` | 作为回退/参考基准保持不动；若接 `PS2X_GS_COMPARE=1`，由 DX11 后端内部挂第二个 CPU 实例做逐帧 diff | CPU 后端行为不得因 DX11 加入而改变 |

### 5.3 17 个虚方法在 DX11 后端内的职责映射（建议）

| 虚方法 | DX11 后端职责 | 回退 |
|---|---|---|
| `Initialize` | 创建设备/上下文、VRAM UAV/页表/CLUT 环/批缓冲；设备失败置 `!dxReady_` | 失败即整条后端回退 CPU |
| `Reset` | 释放 GPU 资源、清页集/CLUT 代际/环偏移；无 fence 时帧首 DISCARD | — |
| `Submit` | `flushPending()` → `hwEvaluate` 准入；合格进批聚合，不合格记 reason 回退 | 不合格图元转 `cpu_->Submit` |
| `LoadClut` | flush 后更新 CLUT 槽环；CLUT 版本号进合批键 | 槽位不足/失败转 CPU |
| `BeginTransfer` | 记录传输命令；标记 hostNewer 页；GPU 占用页冲突则回退 | `cpu_->BeginTransfer` |
| `UploadImage` | host→local 上传字节流（含跨像素 carry 拼接） | `cpu_->UploadImage` |
| `Flush` | 提交当前批（DrawInstanced）；flush CPU 回退队列 | — |
| `TextureFlush` | 纹理脏页/版本簿记裁剪；等价上游 TEXFLUSH 语义 | `cpu_->TextureFlush` |
| `Sync` | 等待 GPU/CPU 队列落地；FINISH 只做一次往返（P3-3） | — |
| `Present` | 一期：把当前帧从 host VRAM 拷成 RGBA `PresentationFrame`，交回 raylib 纹理；二期再议 D3D11 交换链 | `cpu_->Present` |
| `ClearFramebuffer` | 清色/清深度；ZMSK/PSM 不合格回退 | `cpu_->ClearFramebuffer` |
| `ConsumeLocalToHostBytes` | 本地→主机字节流消费 | `cpu_->ConsumeLocalToHostBytes` |
| `ReadVram` | `pullGpu()` 脏页回拷后走 CPU 读 | `cpu_->ReadVram` |
| `WriteVram` | 标记 hostNewer 页；必要时回退 CPU 写 | `cpu_->WriteVram` |
| `SnapshotVram` | 回拷脏页后快照 | `cpu_->SnapshotVram` |
| `GetTransferSnapshot` | 传输状态快照 | `cpu_->GetTransferSnapshot` |

### 5.4 前端呈现（raylib）接线判断

- 上游 D3D11 交换链依赖 SDL/Vulkan 窗口接线（`SDL_Vulkan_GetInstanceExtensions`/`CreateSurface`/`DestroySurface`），**这些接线点在 raylib 前端不存在，不能 1:1 移植**（§2.7）。
- 一期推荐：DX11 只做 GS 光栅与 GPU VRAM 簿记，最终帧仍走现有 CPU Present 路径产出 `PresentationFrame` RGBA，由 raylib 纹理上屏；DX11 后端内部保证 Present 前 `pullGpu()` 回拷一致。
- 二期若要 D3D11 直出交换链：需脱离 raylib GL 后端，自建 Win32 窗口 + `D3D11CreateDevice` + `CreateSwapChainForHwnd` + 全屏三角 blit；这是独立立项，不在一期范围。
- raylib 侧注意：现有 `CloseWindow` 符号冲突已用 `/FORCE:MULTIPLE` 处理（CMakeLists 577–579）；引入 Win32/D3D11 头时避免再次冲突。

### 5.5 默认行为与不回归红线

1. **DX11 默认关闭**：`PS2X_GS_DX11` 未设/解析失败/设备初始化失败/Feature Level 不足 → 自动走 `GSCpuBackend`，现有行为零变化。
2. **未验功能默认 OFF**：HW_RT、批处理、环复用、D1D2、GPU 时间戳/重叠历史等未在真机验证的路径，环境变量默认 0（对齐上游 B1R 红线）。
3. **回退保序**：任何未证安全的状态组合保序回退 CPU；回退前后顺序语义（writeSeq/目标版本/CLUT 代际）不变。
4. **对比验证**：合入前用 `PS2X_GS_COMPARE` 类双通道做逐 present diff，零新增不一致帧；A/B 配对测 p50/p95/p99/max。
5. **不改外部行为**：存档/输入/渲染/ABI 不变；语义近似快路径不默认开启。
6. **日志默认关**：Release 编掉 `AGRESSIVE_LOGS` / `PS2_FUNCTION_LOG_TRACKER` / 调试 UI（§P0-1）。

---

## 6. 给 agx 取码子代理的提问要点（10–20 条，可直接拼进给 Gemini 4 Neon 的提示词）

> 每条对应上游同源实现的具体取码目标；提示词应要求"给出文件路径、符号名、关键代码段、环境变量/开关、数据结构定义，以及与 ps2recomp 17 虚方法接口的对接点"。

1. 取上游 PS2Recomp 族 `GSRasterBackend`（17 纯虚方法）的完整定义：每个方法签名、参数结构体（`GSPrimitiveBatch/GSTex0Reg/GSTexClutReg/GSTransferCommand/GSContext/GSSyncReason/GSPresentationRequest/PresentationFrame/GSTransferSnapshot`）字段与位含义。
2. 取上游 D3D11 GS 后端类（`GSDx11Backend`/`ps2_dx11_gs_backend.cpp`）的整体结构：成员变量、设备/上下文单例包装、初始化与设备丢失处理流程、`dxReady_` 粘性回退逻辑。
3. 取准入谓词 `hwEvaluate` 完整实现：19 项 `HW_R_*` reason 的判定顺序、每条对应的寄存器/位域条件、批级二次校验（FBP/FBW/PSM/scissor 一致性）代码。
4. 取双副本 VRAM 同步实现：`gpuColor_/gpuZ_/hostNewer_` PageSet 定义、`pushGpu()/pullGpu()` 脏页上传/回拷、`pagesForRect` 页集运算、SRV/UAV/RTV 绑定切换顺序（`unbindGpuState/TransitionHwRtToUav/TransitionUavToHwRt`）。
5. 取 HLSL 着色器三段（VS/PS-A/PS-B/PS-C）完整源码与 cbuffer/StructuredBuffer 布局：80-uint 槽位字段偏移、双精度 Z 插值 ds 结构、`sampleTexture`/`combineTexture`/`rmw` 的 PS2 公式映射。
6. 取 CLUT 处理：CLUT 槽环结构与大小、`LoadClut` 去重/版本代际、合批键如何混入 `clutSlot` 与 `clutVersion`、索引格式（4/8/16/32）解码路径。
7. 取批聚合实现：同模板 memcmp 字段范围、bbox 不相交判定、`kMaxBatchPrims=64`、flush 条件、VS 实例化 `SV_InstanceID` 槽位偏移、PS `b=iid*STRIDE` 遍历。
8. 取动态缓冲环实现：`m_cbRing`/顶点环/prim 环的对齐（16B）、`MAP_WRITE_DISCARD` vs `NO_OVERWRITE` 路径、能力查询（`MapNoOverwriteOnDynamicBufferSRV`）、fence/Query 跟踪现状与回退。
9. 取混合状态映射表：PS2 ABE/ALPHA/AFAIL/AD/FBMSK/COLCLAMP/FBA/PABE/DTHE/FGE → D3D11 BlendOp/BlendFactor/BlendState 的可映射组合与回退条件；双源混合（Dual-Source Blending）用法与设备能力探测。
10. 取深度/模板状态映射：ZTST 比较函数 → D3D11 比较方向、ZMSK/DepthWriteMask、DepthEnable/DepthFunc、DSV 创建与 Early-Z/`[earlydepthstencil]`/`SV_Depth` 现状；指出反深度归一化假设。
11. 取 Present 路径：`ps2_dx11_present.cpp` 源/目标 stride、行拷贝裁剪、letterbox、`PS2X_DX11_PRESENT_INTERVAL`；上游 Vulkan 交换链接线点清单（`ps2_sdl_platform.cpp` 行号）与 D3D11 交换链路线图代码位置。
12. 取环境变量解析与默认值表：`PS2X_GS_DX11/PS2X_GS_COMPARE/PS2X_DX11_BATCH(_MAX)/PS2X_DX11_RING(_BYTES)/PS2X_DX11_HW_RT/PS2X_DX11_PERF_PROBE/PS2X_GS_FAIL_TEST` 等的解析、clamp 范围、诊断输出格式（`[gsq2]/[wait]/[dx11cmp]/[prof]`）。
13. 取 CPU 回退/包装层：DX11 后端如何持有并调用包装的 `GSCpuBackend`；传输/CLUT/线·点/不支持格式回退分发点；`fillPrimFields` 失败、设备失败、shader 编译失败的回退路径。
14. 取已修复缺陷清单对应代码：`修复说明.md` FIX-1…FIX-16 每条在源码中的落点（头文件补齐、CB 闭环、对齐、HRESULT 检查、invTexSize 初始化、PABE 位置、漏拒条件、CLUT 键、fence 回退、状态缓存、路径执行标记）。
15. 取老电脑优化在 GS/前端的落地代码：顶点环分段 orphan/MapBufferRange、错误检查预算制、`uploadLog` 按 seq 反向扫描裁剪、CLUT 备忘录去重、透明批次过滤、Present 拷贝削减、`GS_REG_FINISH` 单次往返。
16. 取工作点阶梯 `WorkPointLadder` 状态机：档位表、降/升阈值、死区、冷却、稳定锁定、NaN/负值防护、热重建 RT/depth 的 drain+重绘流程、日志格式。
17. 取兼容性排查工具与数据结构：帧/图元诊断计数器、Survey 漏斗 step1–step9 计数、PS_STATS shadePx/覆盖率统计、健康检查脚本如何读 runner/ELF/版本帧 PC。
18. 取区域版本适配代码：美版/日版/亚版地址映射表结构、分段 delta profile、函数级对齐、RPC 结构扫址、版本帧 PC 选择、美版补丁门控条件。
19. 取 SIF/RPC 信号量修复代码：`SifBindRpc` 完成信号量创建、`RpcClientState.semaId`、`signalRpcCompletionSema` 空信号量防护、`GOW_SIF_RPC_SEMA` 回退开关；以及音频 FMV 各根因（回调幂等、ADMA、SIF GetOtherData、WaitSema、MPEG 序列头顺序、FAST_BOOT 等待）对应代码位置。
20. 取构建/编译选项：上游 CMake 中 DX11 源文件/链接库/特性开关、arch 基线（x86-64-v2）、AVX2 运行时探测（CPUID.1 + xgetbv + CPUID.7 EBX）、指令注释/反汇编开关、unity build 大 TU 排除规则。

---

## 7. 原文出处索引表

| 主题 | 出处 .md 文件名（逐字） | 关键数字/结论 |
|---|---|---|
| DX11 后端总体架构/包装/双副本/CLUT 环/页表 | `DX11渲染后端技术文档.md` | vramBuf 4MB；tablesBuf 1,441,792 u16；CLUT 槽 1024B=512×u16；PRIM 槽 80×u32；D3D11 单时间线无 barrier；HLSL 移植踩坑表 |
| DX11 编译/着色器/HW 状态/已知缺陷 | `zhz3_dx11.md` | P1 ~1.0 FPS/895ms；P2 3–4 FPS/212–240ms；P3 8.0 FPS/122–159ms；shadePx 1,851,700,305；55,186 prims；W2 96.73%；Early-Z 99.42%；7 项 DX11 缺陷；cbuffer 对齐 Bug；1–2 分钟 shader 编译无 DXBC 缓存；HD 4400 DX11.1 无 Vulkan |
| DX11 批处理/回退/同步正确性 | `opt_dx11_report.md` | draws=288573 submit_ms=17796；61.6–70.4 µs/图元；kMaxBatchPrims=64；20480B 槽；基准 ~16 次调用/图元；4 类无竞争论证；风险 1 设备失败通知 |
| 准入漏斗/Survey 步骤/环境变量/合批现状 | `参考MD与项目差异审查.md` | 19 项 HW_R_* reason；s1–s9；avgBatch=1.044；ovl=7,680,258；full=0；D1D2 avgBatch=1.019 封存；FE 节；A/B 门禁 |
| 准入漏斗复核/混合回退/深度缺口 | `新版参考MD与项目差异审查.md` | ABE=1 99.98%；FGE 96.94%；atstAfail 3.17%；colclamp=0 MASK；Z 比较方向/齐次除法/TEX1 mmin/高亮归一化风险 |
| 待实测风险/INV_SRC_ALPHA/状态缓存 | `新版参考MD(v2)审查报告.md` | §5 六项待实测；V2-I4/I5/I6 漏拒条件；V2-I12 环无 fence；V2-I2 HRESULT；V2-I3 路径标记 |
| 环缓冲/HLSL/逻辑修复清单 | `修复说明.md` | FIX-1…FIX-16；对齐 16B；DISCARD 回退；CB 双路径；PABE 检查位置；CLUT 键版本号；Transition 路径标记 |
| HW_RT W2 设计 + 修复版 | `ps2_dx11_gs_hw_rt_w2_ringbuffer_修复版.md` | W2 硬件光栅漏斗；ABE 白名单精确 BlendState；AFAIL≠KEEP 回退 UAV；EarlyZ/AlphaTest 拆分 PS；ringbuffer 对齐/fence 修复 |
| HW_RT W2 原始版（有缺陷参照） | `ps2_dx11_gs_hw_rt_w2_ringbuffer.md` | 三大瓶颈：UAV 40× 过绘、HW_RT 漏斗卡 ABE=0、保守 bbox 拆批 avgBatch=1.044 |
| HW_RT M1 实现设计（只读草稿） | `r8_hwrt_m1_design.md` | 单文件策略；冻结 `ps2_dx11_gs_backend.cpp`；行号按符号重定位 |
| 打包 24 位 RMW 正确性/警告口径 | `opt_critic_report.md` | CT24/Z24 非原子 32-bit RMW；像素→字单射假设；HLSL X4000 未初始化警告非确定性缺陷 |
| 老 CPU 性能审计 S/A/B 级清单 | `performance-audit-i3-4170.md` | i3-4170 画像；S1 +5–15fps；S2 +2–8；S6 +3–8；S7 +3–8；S3 TU -97%；S4 -40–70%；S5 -30–50%；A8 AVX2 探测 SIGILL；Stage 1–6 顺序表 |
| 日志/诊断开销实测 | `performance.md` | 日志 ON ~7 fps / WriteFile 44% / ps2_log 2.7GB；OFF 13.6–14.6 fps；worker5 20.0 fps；配置开关表 |
| 老电脑流畅优化全解析/实验台账 | `gow-native-pc-架构与老电脑流畅优化全解析.md` | EXP-07 v3(AVX2) 0% VU1 收益；0.50× 40.4 / 0.35× 41.9 / 1.00× 24.3；附录 B 环境变量；G.1 数字速查；已证伪方向表 |
| 老 CPU 优化任务书/门禁/边界 | `任务书-老CPU性能优化.md` | `PS2X_GS_HW_SCALE=auto` 坏（atof=0.0→0.25）；阶梯参数；4 Builder + Critic 边界；禁止硬编码/静默降级/编造实测；`GOW_VU1_FAST` 不得默认开 |
| 已测硬件画像 | `tested-hardware.md` | i3-4170+HD4400；i3-10110U 菜单 40–48/船上 ~20；i5-8265U；GTX1060/RX580 50–55/30min 48；HD4400 0.5× 24→40；标题 59.6–60.1 |
| EE 调度/DMA/IOP 热点 | `opt_ee_report.md` | 快照脏标记；pacing no-op；GIF 移动语义；IOP 取指/range 缓存；GIF_STAT 单查找 |
| VU1/JIT 热点 | `opt_vu_report.md` | nativeTiming 260KB 拷贝；惰性解码；栈上数组；AVX2 探测；codeChanged uint64 比较 |
| 代码生成/构建链热点 | `opt_codegen_report.md`、`opt_extra_report.md` | 函数表游程压缩；区间索引二分；指令注释瘦身；unity 大 TU；worker 深拷贝；音频环形缓冲+SSE4.1；FMV 向量化 |
| 重编译器优化复核 | `recompiler-optimization-review-2026-10-29.md`、`recompiler-speed-review-2026-10-28.md` | 分析遍重复；any_of 恒真删除；pairEffect 重算；死重成员 |
| 编译基线冲突记录 | `工程总结-性能优化与日版移植-2026-10-29.md`、`战神原生PC移植-技术详解.md` | 冲突：§1.3 称 -march=native/AVX2；§6.4 与 EXP-07 实测 v3 0% 收益；以实测台账为准 |
| 黑屏/视觉 bug 复盘 | `gow1-visual-bugs-postmortem-2026-10-30.md` | B2 program 缓存泄漏；B3 环回绕栅栏；B4 裸指针；B5 HIGHLIGHT `+v.a`→`+0x80`；B6 区域 override；§11 状态生命周期规则 |
| 黑屏作战计划 | `black-screen-battle-plan-2026-10-30.md` | §10 shuffle/present program 绑定；分层定位方法 |
| ApeEscape3 R16 黑屏报告 | `ApeEscape3_R16黑屏排查与修复报告.md` | B7 VIF1 待续 IMAGE 误吞指令流；B8 SMODE2 偏移 0x0040→0x0020 |
| 开机黑屏/记忆卡信号量/硬件测量 | `jp-boot-state-and-measurements-2026-10-30.md` | B1 SifBindRpc 信号量；GOW_POKE_SEMA 假信号；版本帧 PC 0x1837B8/0x183760；GS 61–65%；WORKER=0 upload 3221→2129；bilinear 42.1 Hz |
| 音频/FMV 根因 | `FMV_Y_AUDIO.md`、`cutscene-audio-2026-10-26.md` | A1–A7 回调重复/ADMA/SIF 拷贝/WaitSema/MPEG 序列头/FAST_BOOT；SPU2 channel-block 错位 |
| 区域/构建/HD4400 无 Vulkan | `亚洲版适配与构建技术文档.md` | §9.3 llvmpipe 3–4 FPS @1600×900；§9.4 帧缓冲捕获；§7.2 编码；美版→亚版映射 |
| 兼容问题台账 | `r10_issue_ledger.md`、`r10_gate_ledger.md`、`r11_gate_ledger.md` | 未验状态保序回退；干净基线条；B1R 未验功能默认 OFF；COMPARE 零新增不一致帧 |
| 蜂群任务书/测量口径 | `165105_46a511_1_第10轮蜂群优化任务书（G0修订2版）.md` | 基线冻结字段；3 对配对 A/B；p50/p95/p99/max/最长无帧 |
| 完整技术档案（日志/配置旁证） | `zhz3项目完整技术档案.md` | §1.11 日志 2.7GB 旁证；工程上下文 |

### 附：未展开资料说明

- `r15_md_extract/` 子目录 20 个文件（`sec_4.1*.txt`、`sec_4.2*.txt/.cpp`、`sec_4.3*.txt`、`sec_4.13/4.16.txt`）为 `zhz3项目完整技术档案.md` §4 各节抽取，已被主文档结论覆盖；本次未逐段重读，**【推断：如需逐行代码旁证可再查该目录】**。
- 本纪要未引用任何 `ps2recomp` 项目源码之外的未核实数字；标注 **【推断：待实机】** 的收益/落点需在本项目真机与全量构建上复核。


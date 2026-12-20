# 02_agx v2 同步摘要（第二轮补读 → 代码包 v2）

- 会话：`c_3f8e1cee3bcf9228`（v1 26 轮 + v2 4 轮续问，`-r` 复用同一对话）
- 时间：2026-12-20（UTC+8）
- 触发：第 1 棒补读完成（665/665 md、20/20 extract、45/45 分片、未读 0、1782 条 FINDING）；上游真源码抽出至 `dx11_work/ref/zhz3_src/`（303 文件）。
- 产出目录：`02_agx/code_v2/`（v1 `code/` 基线复制后按 v2 结论修订）。

## 一、模型回执核对（每轮均确认 4 Neon，非 Hydrogen）

| 轮次 | requestId | responseId | 配置 | 状态 | 回执字节/tok |
|---|---|---|---|---|---|
| 27 | r_039519957a854ba2 | rc_b5c441b1900dd82b | 4 Neon pro / effort=max / webchannel / remy | COMPLETED | 6270B / 1.6K tok |
| 28 | r_4f776ab275cdcc75 | rc_413583af57dbb531 | 4 Neon pro / effort=max / webchannel / remy | 片段拼接（上半部） | 8388B / 2.0K tok |
| 29 | r_c5f0a34c1f2f41a6 | rc_a37b293a1fad4530 | 4 Neon pro / effort=max / webchannel / remy | 片段拼接（尾部） | 5544B / 1.3K tok |
| 30 | r_8cef23fdbaf9eee3 | rc_c3ac688870acfa43 | 4 Neon pro / effort=max / webchannel / remy | COMPLETED | 5418B / 1.3K tok |

- 网关：27/29 首轮 SSL(35) schannel 握手失败，等待 20s 后重试成功；无空载荷轮次。
- 调用命令沿用：`agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -r c_3f8e1cee3bcf9228 -`；中文提示词 UTF-8 无 BOM 文件走 stdin。

## 二、结论决策表（第 27 轮 agx 回执，10 条）

| # | 补读结论 | 决策 | 理由 / 落地 |
|---|---|---|---|
| 1 | HD4400 实测性能墙：UAV ~1fps、uber-PS ~670ms/帧（~9.3M px/present）、null-PS 34k draws→3.5fps、逐图元 UAV draw 10.8µs、3.2% 非 W2 占 95% draw、tile 批无效、HW_RT 被 ABE=0 拒 95%+ | **采纳** | 一期锁 M1 UAV 基线；HW_RT/合批/双通道/D1D2 默认全 OFF；注释如实标注实测墙，不做乐观性能假设。 |
| 2 | 设备能力门槛：FL 列表虽含 11_1..10_0，但 shader 硬编码 vs_5_0/ps_5_0 且 PS UAV 写 VRAM，FL10.x 能建设备建不成 shader | **采纳** | device 仅要求 11_1/11_0；`<11_0` PermanentFail 回退 CPU；探测 SM5/UAV/双源/NoOverwrite/结构化动态缓冲。 |
| 3 | COMPARE=1 绕开快路径；ref_ 漏转发 LoadClut/BeginTransfer/UploadImage/Flush 致 CPU 帧全黑；compare stride 误取 512（实际 640） | **采纳（部分）** | 转发接口与 640 宽 stride 修正列入【实现待定】；compare 模式 refCpu_ 接线留第 3 棒。 |
| 4 | M2/HW_RT Z 正确性：DepthEnable=TRUE 时 PS 须写 `SV_Depth=float(zv)/16777216.0`；VS bbox z=0 致整批错拒；M1 门仅放 ZMSK=1 且 ZTST=Always | **采纳** | eval 门收窄 `zmask && ztst==1`；M1 不写深度；SV_Depth/VS z 修法标注二期 HW_RT。 |
| 5 | 环形/槽位：256/512、槽 320B、单 run 163,840B；ring 默认 32MiB（16–64MiB，320B 对齐）；DISCARD rename；无 fence 不复用；禁动态缓冲 UpdateSubresource | **采纳** | 小批量环复用默认 OFF、Map 写 DYNAMIC；大 run-buffer 环复用二期；`ringBytes` 配置已解析。 |
| 6 | DXBC 磁盘缓存：`%TEMP%\zhz3_dx11_cache`、FNV-1a 64、冷启 120s→<0.5s | **采纳（设计，默认 OFF）** | 一期留开关与路径规范；Blob 落盘/命中回读二期；损坏文件回退即时编译。 |
| 7 | Present/设备丢失：PRESENT_FALLBACK、SKIP_VK；DX11 有界重建 vs VK 永久锁存；`present_active()` 只读 env 失真 | **部分采纳 / 拒绝 VK** | 采纳 `IsDxReady()` 看真实设备态、DX11 有界重试、回退帧开关；拒绝接入 VK/SKIP_VK（本项目无 Vulkan）；Present 仍回 raylib CPU 帧。 |
| 8 | 构建/老电脑：`/fp:fast` 破坏 VU1 bit-exact；`/arch:AVX2` 老 CPU SIGILL | **采纳** | CMake 选项 `PS2X_FAST_MATH`（默认 OFF→`/fp:precise`）、`PS2X_AVX2`（默认 OFF→`/arch:AVX`）；基线 x86-64-v2。 |
| 9 | VRAM swizzle（A4/A6）最大正确性缺口；上游 4MB UAV structured stride 4u、8KB 页同步；swizzle 表 u16 [block][y][x] | **采纳（部分）** | Read/Write 委托 cpu_ swizzle 并标 HostNewer；swizzle 表对齐移植【实现待定】。 |
| 10 | 其余：cbuffer 16B 对齐、16-bit 半字原子 RMW、dual-source 单 RTV、ATST 整数比较、RT-CLUT 一期不做、LOCAL→HOST 不建模、日志税 | **采纳** | 注释/约束落地；诊断日志默认全关。 |

## 三、v2 代码影响（相对 v1）

- **device**：重构为默认构造 + `Initialize(cfg)`；4 态状态机；有界重试 `kMaxInitRetries=10` / 退避 `kRetryBackoffCalls=120`；ProbeCaps 全量；`LastError()` 访问器。
- **eval**：深度门收窄；`alphaOver128` 初值修复；M1 不写深度；SV_Depth 二期规则注释。
- **backend**：设备构造/初始化对接 v2；`hasZ` 同步；深度页随 zmask 跟踪；A4 读写委托 cpu_；A7 CLUT 备忘录补比；`MarkLost` 签名对接。
- **vram**：A1 步长 4u 保留；A4/A6 占位与委托口径标注。
- **shaders**：SM5/UAV 兜底拒绝；DXBC 缓存开关与 FNV-1a 规范注释。
- **config**：新增 `enableShaderCache/presentFallback/skipVk/ringBytes` 解析。
- **patches**：新增 `ReleaseMode.cmake.patch.md`；CMakeLists 补丁追加 v2 说明；前端接线 v2 核对无新增 VK/SwapChain。

## 四、遗留项（交第 3 棒）

1. **A4 swizzle 表移植**：PS2 页/块 swizzle 与 `GSCpuBackend` 对齐（含 A4/A6 地址口径、ColumnTable32/16 共享），当前为 cpu_ 委托 + 线性占位。
2. **A7 compare 路径**：`refCpu_` 接线；LoadClut/BeginTransfer/UploadImage/Flush 全转发；compare 帧步长按 640 宽修正；容差比对。
3. **A9 双路径收敛**：`zDs/vZBits` 二选一；Device/Shaders 层 D3D11 枚举映射现状由 switch 承担，待统一。
4. **A10 待实测放开**：INV_SRC_ALPHA、反深度、TEX1.mmin、HIGHLIGHT、双源 RT 格式探测——一期漏斗拦截回退 CPU。
5. **二期 HW_RT**：PS 写 SV_Depth、VS bbox z 非 0、整数 Z 归一化/反深度翻转；大 run-buffer 环与 fence 复用；AVX 运行时 CPUID 探测回退 SSE4.2；DXBC Blob 落盘/回读。
6. **编译验证未做**：本包为源码/补丁交付，未在本机跑 CMake 编译；HLSL 待 d3dcompiler 实编验证。

## 五、补篇补充约束（第二轮补读 1.3/1.4/3.2/4.1 节）

- **线程红线**：任何新增 GS/提交/探针/日志线程必须 stop 原子标志 + 条件变量 + join；停机先封提交入口再 notify 全部 CV 再 join；禁止 detach 替代 terminate。本包当前后端为单线程，后续加线程须遵此线。
- **ZMSK 保序红线**：不得据“ZMSK=0 禁回退”说法直接放行；未验证等价的状态组合必须条件原生 + 强制保序回退 CPU/UAV（M2 rev2 裁定）。
- **图元覆盖**：上游 GPU 接 triangles + sprites；本包 eval 仅放行三角/条带/扇形，sprite、line、point、transfers、CLUT loads、不支持格式全部回退 CPU。
- **cbuffer/环布局口径**：上游 uniform block 192B `static_assert` 锁死、槽距 256B 对齐、持久环 512KB；本包 `GsDrawCbCpu` 布局须与 HLSL `GsDrawCB` 逐字段 1:1 对齐并 `static_assert` 校验。
- **红线**：禁止逐游戏硬编码 hack；未在真机/全量构建验证等价的状态组合一律保序回退 CPU/软件路径。

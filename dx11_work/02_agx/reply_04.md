生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补充剩余准入判定与映射逻辑实现方案
[Agent 状态] 补全准入谓词与状态映射实现方案
[思考] 检查对话阶段的截断阈值限制
模型输出:
接续上一轮 §6.1 第 11 行（`ATE` 之后），补全 **§6.1 剩余项、§6.2、§6.3、§7、§8**。

---

## 6. 准入谓词 `hwEvaluate` 与状态映射（续）

### 6.1 `hwEvaluate` 剩余拒绝码（按短路顺序，严格使用 `gs_types.h` 字段）

*(注：`tex0` 位于 `state.context.tex0`，`pabe`/`dthe`/`colclamp`/`scanmsk` 位于 `state` 直接成员。)*

| 顺序 | 拒绝码 | 真实字段 / 位域条件 | M1 UAV vs HW_RT 差异 |
|---|---|---|---|
| 11 | `HW_R_AFAIL_NOT_KEEP` | `((state.context.test >> 12) & 3ull) != 0` | 两条路径一期均拒（M1 UAV 后续可在 PS 分支支持）。 |
| 12 | `HW_R_PABE` | `state.pabe == true` | 均拒，回退 CPU。 |
| 13 | `HW_R_FBA` | `(state.context.fba & 1ull) != 0` | 均拒，回退 CPU。 |
| 14 | `HW_R_FGE` | `state.prim.fge == true` | 均拒，回退 CPU。 |
| 15 | `HW_R_DTHE` | `(state.dthe & 1ull) != 0` | 均拒，回退 CPU。 |
| 16 | `HW_R_COLCLAMP_MASK` | `(state.colclamp & 1ull) == 0` | 均拒，回退 CPU。 |
| 17 | `HW_R_AA1` | `state.prim.aa1 == true` | 均拒，回退 CPU。 |
| 18 | `HW_R_ABE_UNSUPPORTED` | `state.prim.abe == true` 且 `state.context.alpha` 不满足 §6.2 | 一期均保守回退；HW_RT 放开时需过 §6.2 校验。 |
| 19 | `HW_R_TEX_PSM` | `state.prim.tme` 且 `state.context.tex0.psm` 非受支持纹理格式 | 均拒，回退 CPU。 |
| 20 | `HW_R_TEX_CFG_BAD` | `tme` 且 `tex0.tbw==0 \|\| textureWidth==0 \|\| textureHeight==0` 或 `linearFilter` 与 `TEX1.mmin` 风险未对齐 | 均拒，回退 CPU。 |
| 21 | `HW_R_TEX_HW_OWNED_OVERLAP` | `tme` 且 `texPages` 与 `gpuColor_ \| gpuZ_` 相交 | 均拒，回退前 `flushPending()` + `pullGpu(texPages)`。 |
| 22 | `HW_R_TEX_BATCH_OVERLAP` | `tme` 且 `texPages` 与当前批 `batchColorPages \| batchZPages` 相交 | 均拒（或先 flush 切批再重判）。 |
| 23 | `HW_R_DEGENERATE_OR_CULLED` | 经 `xyoffset` 变换后面积为 0 或 bbox 与 `scissor` 无交 | 均拒，不发 GPU Draw。 |
| 24 | `HW_R_CAPABILITY_MISSING` | 所需设备能力（如双源混合）探测为 `false` | 均拒，回退 CPU。 |

**批级二次校验**：同一 HW Draw 必须共享 `(frame.fbp, frame.fbw, frame.psm, scissor)`（开 Z 时含 `zbuf.zbp, zbuf.psm`），混合即拒 **`HW_R_MIXED_STATE`**；合批开启（`BATCH=1`）时若新图元 bbox 与批内已有图元相交，拒 **`HW_R_BBOX_OVERLAP`**，触发先 `flushPending()` 再开新批。

### 6.2 混合状态映射表与 `AFAIL` / 双源混合口径

PS2 `ALPHA`（`state.context.alpha`）：`A=(alpha&3)`, `B=(alpha>>2&3)`, `C=(alpha>>4&3)`, `D=(alpha>>6&3)`, `FIX=(alpha>>32&0xFF)`；公式 $C_{out} = \frac{(A - B) \times C}{128} + D$。

| PS2 状态 / 组合 | D3D11 `BlendOp` / `SrcBlend` / `DestBlend` | 准入与强制回退条件 |
|---|---|---|
| `ABE=1`, `(0,1,0,1)` | `ADD` / `SRC_ALPHA`(或 `SRC1_ALPHA`) / `INV_SRC_ALPHA`(或 `INV_SRC1_ALPHA`) | **一期默认回退**：`As>128` 及翻倍 alpha 与 `INV_SRC_ALPHA` 非线性偏差未实测闭环前不放行。 |
| `ABE=1`, `(0,2,0,1)` | `ADD` / `SRC_ALPHA` / `ONE` | `As > 128` 强制回退。 |
| `ABE=1`, `(0,2,2,1)` | `ADD` / `BLEND_FACTOR` / `ONE` | `FIX > 0x80` 强制回退（`BlendFactor = FIX/128.0f`）。 |
| `ABE=1`, `(0,1,2,1)` | `ADD` / `BLEND_FACTOR` / `INV_BLEND_FACTOR` | `FIX > 0x80` 强制回退。 |
| `ABE=1`, `(2,0,0,1)` | `REV_SUBTRACT` / `SRC_ALPHA` / `ONE` | `As > 128` 强制回退。 |
| `ABE=1`, `(2,0,2,1)` | `REV_SUBTRACT` / `BLEND_FACTOR` / `ONE` | `FIX > 0x80` 强制回退。 |
| `C==1 (Ad)` 或任一选择子 `==3` | 无精确映射 | **强制回退 CPU**。 |
| `FBMSK!=0` / `COLCLAMP=MASK` / `FBA` / `PABE` / `DTHE` / `FGE` | 固定管线无法等价表达 | **一期强制回退 CPU**。 |

- **双源混合（`SRC1_ALPHA` / `SRC1_COLOR`）**：PS 输出 `SV_Target0`（源色）与 `SV_Target1`（`As/128` 混合因子，隔离 alpha 缩放与颜色写入）。设备初始化时以 `D3D11_BLEND_SRC1_ALPHA` + `D3D11_BLEND_INV_SRC1_ALPHA` 实测 `CreateBlendState`，失败置 `supportsDualSourceBlend = false` 并自动回退 CPU。
- **`AFAIL`（`0=KEEP, 1=FB_ONLY, 2=ZB_ONLY, 3=RGB_ONLY`）**：D3D11 固定管线无法按逐像素 Alpha 测试结果切换色/深写掩码；`0(KEEP)` 可配合 `discard`（一期 ATE 整体回退），`1/2/3` 在 HW_RT 下**永久回退 CPU/UAV**。

### 6.3 深度状态映射与待实测风险

- **`ZTST` → `D3D11_COMPARISON_FUNC`**：`0(NEVER)→NEVER`、`1(ALWAYS)→ALWAYS`、`2(GEQUAL)→GREATER_EQUAL`、`3(GREATER)→GREATER`；**强依赖反深度前提**（PS2 Z 越大越近），在未完成 0..1 归一化与反深度翻转前，HW_RT 严禁套用。
- **`ZMSK` → `DepthWriteMask`**：`zbuf.zmask == true`（禁写）→ `D3D11_DEPTH_WRITE_MASK_ZERO`；`false` → `ALL`。
- **DSV 与 Early-Z / `SV_Depth`**：HW_RT 实验路径按需创建 `D32_FLOAT` DSV；M1 UAV 路径不走 DSV，由 PS 内双单精度 `ds` 整数 Z 比较直接读写 `vramBuf`（不依赖 `[earlydepthstencil]` 或 `SV_Depth`）。
- **一期保持回退的待实测风险清单**：① `INV_SRC_ALPHA` 与翻倍 alpha 非线性偏差；② `ZTST` 反深度前提；③ VS 是否需齐次除法；④ `TEX1.mmin` 线性过滤遗漏；⑤ HIGHLIGHT 叠加归一化口径；⑥ HW_RT 深度管线缺口（VS `z=0.0`、PS 不写 `SV_Depth`、`DepthEnable=FALSE/ALWAYS`、整数 Z 精度）。

---

## 7. 与真实接口的对接点清单与差距

1. **直接实现**：`GSDx11Backend` 完整 `override` `gs_backend.h` 的 16 个纯虚方法 + 1 个虚析构，**零签名变更**。
2. **非虚扩展**：`CreateGSRasterBackendFromEnv(const GSRegisters*)`、`SetDisplayRegisters`、`SetCpuRasterThreads`、`IsDxReady`、`IsDeviceLost`、`GetCapabilities`、`GetStats`。
3. **`GS` 前端三处接线（`gs_frontend.cpp`）**：
   - `GS::GS()`（line 108–112）：改为 `CreateGSRasterBackendFromEnv(&m_regs)`（默认返回 `GSCpuBackend`；仅 `PS2X_ENABLE_DX11=1` 且 `PS2X_GS_BACKEND=dx11` 建 `GSDx11Backend`）。
   - `GS::init()`（line 114–123）：保持空指针回退 `GSCpuBackend` 与 `m_backend->Initialize(vram, vramSize)`；DX11 初始化失败自动在内部回退 `cpu_`。
   - `GS::setRasterBackend()`（line 1636–1663）：**原逻辑零修改**（已含 `Flush` → `Sync(Reset)` → `SnapshotVram` → 新后端 `Initialize`）。
4. **真实接口与上游设计差距**：
   - 无 SDL/Vulkan/D3D 交换链（raylib 5.5 GL 呈现）→ 一期走 `cpu_.Present`，二期另扩 `AttachNativeWindow`【待二期设计】。
   - `GSCpuBackend` 自带异步队列/行带/纹理页缓存/CLUT 代际但不暴露脏页位图 → DX11 内部关闭 `cpu_.SetAsync(false)`（默认）并自行维护 `hostNewer_` 8 KB 页集。
   - `GSRasterBackend` 无 `SetDisplayRegisters` 虚函数与 `BeginFrame` 钩子 → 分别用非虚注入与 `Present()`/`Reset()` 锚点解决。
   - `GSPrimitiveBatch` 单次仅 1 图元、`GSVertex::z` 为 `double`、`ReadVram`/`SnapshotVram` 为 `const`、多个 GS 寄存器为未解码 `uint64_t` → 分别通过内部队列聚合、`ds` 双单精度拆分、`mutable` 同步通道与 `gs_dx11_regs.h` 解决。

---

## 8. 老电脑优化与全游戏适配落地清单

### 8.1 一期按 ROI 落地项

- **P0**：Release 默认关闭运行时日志 / 激进日志 / 函数追踪 / 调试 UI；`PERF_PROBE` 默认 OFF，开启时按 `DIAG_INTERVAL`（默认 60 帧）聚合读时钟。
- **P1**：错误检查预算制（每 `64` 次 flush 查一次 `GetDeviceRemovedReason`）；页集/上传查询按序号有序可提前终止；CLUT 重载备忘录跳过重复 flush 与 256 项重读；全透明/零贡献批次一期**只计数不跳过**（`zeroContribCount++`）。
- **P2**：削减热路径重复计算与状态拷贝；实验性合批强制保留 bbox 相交检查。
- **P3**：`Present` 仅回读显示脏页（不拉深度页）；`GS_REG_FINISH` 仅做一次 GPU 冲刷往返；默认 `PS2X_GS_DX11_CPU_ASYNC=0` 允许老机器关闭 CPU 异步线程开销。
- **构建与阶梯**：保持 x86-64-v2（SSE4.2/POPCNT），**不开 fast-math**；可选 header-only 工作点阶梯 `{0.35, 0.45, 0.55, 0.70, 0.85, 1.00}`（降 `<target-2` / 升 `>target+1` / 3 帧死区 / 2s 降冷 / 6s 升冷 / 稳 3s 锁 10s / NaN 防护 / 仅在 Present 安全点调 scale）。

### 8.2 一期明确不做项（超出 GS 后端范围）

EE 调度、DMA 通道、IOP 子系统、VU1 微码、JIT / 静态重编译器、音频解码与 FMV 播放优化均不在 DX11 GS 后端范围内，一期严禁跨边界改动。

### 8.3 全游戏通用回退与验证闸门

- **禁止单游戏 hack**、禁止静默降级或默认开启语义近似快路径；所有未验开关默认 `0`。
- **对比验证闸门**：开启 `PS2X_GS_COMPARE=1` 逐 Present 与参考 `GSCpuBackend` 比对，以**零新增不一致帧（`compareMismatchFrames == 0`）**作为任意优化或新状态放行的唯一通过门槛。

---

第 1 轮架构与接口设计已全部完成。下一轮可直接指定要生成完整可编译 C++20 源码的模块（建议顺序：配置/寄存器/页表/阶梯 → `hwEvaluate` → Device/VRAM/Ring → HLSL Shaders → `GSDx11Backend` 与 CMake/前端接线）。
WebChannel 会话已建立并关闭 (SID=_JvN4F...C7KA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_bd3674c7e5ec806d responseId=rc_878ceaa84de99781
生成遥测: 出 2.8K tok · 解码 127.8 t/s (峰值 175) · 端到端 53.3 t/s · 首字 22.6s · 总 51.6s

# agx 取码会话记录（第 2 棒）

- 项目：`C:\Users\nb\Desktop\ps2recomp`（上游 PS2Recomp 干净克隆 HEAD a25c97a；raylib 5.5 前端；仅 GSCpuBackend）
- 工具：`C:\Users\nb\.local\bin\agx.cmd`
- 调用模板（主控核实过的唯一可靠方式）：
  `agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -`
  长中文提示词写成 UTF-8 无 BOM 文件，经 `cmd /c "... < prompt.md > reply.md"` 重定向传入。
- 回执核对：必须出现「实际响应模型: 4 Neon / Neon」；出现 4 Hydrogen 不得当 Neon 结果使用。
- 截断规则：回复被截断则 `-r <conversationId>` 续问并拼接，保留所有片段；code\ 目录每个文件要么完整要么在 manifest.md 标注【截断/仅片段】。

## 轮次记录

### 轮次 1
- 时间：2026-12-20 17:36 (UTC+8)
- 命令：`cmd /c "<agx> chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw - < prompt_01.md > reply_01.md"`
- 提示词：prompt_01.md（项目现状 + 0.2/0.3/0.4 逐字接口 + 经验结论 + 本轮交付要求：文件清单 / 架构 / 17 方法职责 / 环境变量 / 呈现边界 / hwEvaluate / 对接点）
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_a40acf4807941879`
- responseId：`rc_3b645c3266d87afc`
- 回执模型：生效配置行 `模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY`；回执正文行 `实际响应模型: Neon`。→ 判定为 **4 Neon**，非 Hydrogen。
- 是否截断：**是**。遥测行 `出 2.0K tok · 端到端 26.1 t/s · 首字 77.1s · 总 52.3s`；正文在 `gs_dx11_backend.h` 头文件 `#include` 处中断（reply_01.md 第 75 行），§2.1 之后的设计内容未产出。
- 续问拼接：见轮次 2（`-r c_3f8e1cee3bcf9228`）。
- 产物：prompt_01.md、reply_01.md（原始回执保留，未补写）。

### 轮次 2（首次尝试失败，重试成功）
- 时间：2026-12-20 17:41–17:44 (UTC+8)
- 命令：`cmd /c "<agx> chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -r c_3f8e1cee3bcf9228 - < prompt_02.md > reply_02.md"`
- 首次尝试：exit 1，`curl: (35) schannel: failed to receive handshake, SSL/TLS connection failed`（仅写出生效配置行 126B）；等待 10s 后重试成功。
- 提示词：prompt_02.md（续问补完 §2.1 头文件 / §2 架构 / §3 17 方法职责 / §4 环境变量 / §5 呈现边界 / §6 hwEvaluate / §7 对接点）。
- conversationId：`c_3f8e1cee3bcf9228`（沿用轮次 1）
- requestId：`r_7c605c00d57ea972`
- responseId：`rc_c4f1300026a63344`
- 回执模型：生效配置行 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；回执正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 4.0K tok · 端到端 85.2 t/s · 首字 16.8s · 总 47.5s`；正文在 §3 表格第 15 行 `SnapshotVram`（`转 cpu_.`）处中断，§3 剩余行、§4、§5、§6、§7 未产出。
- 已发现的不一致点（交办第 3 棒，勿照单全收）：
  1. 头文件注释写「GSRasterBackend 16 个纯虚方法」，但 `gs_backend.h` 实际为 **17** 个纯虚方法；override 声明列表实际列了 17 个，注释数字错误。
  2. 模型自拟类型 `GSDx11Config` / `LoadGSDx11ConfigFromEnv()`、`GSDx11Capabilities`、`GSDx11RuntimeStats`、`CreateGSRasterBackendFromEnv()` 均为【新增】，需在真实前端 `GS` 接线时对接，不能假定上游已有。
- 续问拼接：见轮次 3（`-r c_3f8e1cee3bcf9228`）。
- 产物：prompt_02.md、reply_02.md（原始回执保留）。

### 轮次 3
- 时间：2026-12-20 17:46 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_03.md > reply_03.md"`
- 提示词：prompt_03.md（补完 §3 剩余行 / §4 环境变量 / §5 呈现边界 / §6 hwEvaluate+混合深度映射 / §7 对接点）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_8fcd1ffcb26b5506`
- responseId：`rc_c108fdec1e1e3862`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 2.8K tok · 总 49.0s`；正文在 §6.1 表格第 11 行拒绝码 `HW_R_` 处中断，§6.1 剩余 reason、§6.2 混合/深度映射表、§7 对接点未产出。
- 口径澄清（交办第 3 棒）：模型核对 `gs_backend.h` 后给出口径——**16 个纯虚方法 + 1 个虚析构 = 17 个虚函数**；任务书/纪要中「17 个纯虚方法」为宽松说法，落地以头文件 16 个纯虚签名为准。
- 已产出的设计要点：环境变量主开关定为 `PS2X_GS_BACKEND`（默认 `cpu`，未另设 `PS2X_GS_DX11`）；`PS2X_GS_COMPARE`/`FAIL_TEST`/HW_RT/BATCH/RING_REUSE/D1D2/GPU_TIMING 等未验路径默认 0；Present 一期交 `cpu_.Present` 产出 RGBA；准入漏斗 reason 顺序与字段映射见 reply_03.md §6.1。
- 续问拼接：见轮次 4（`-r c_3f8e1cee3bcf9228`）。
- 产物：prompt_03.md、reply_03.md（原始回执保留）。

### 轮次 4（设计收尾，未截断）
- 时间：2026-12-20 17:50 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_04.md > reply_04.md"`
- 提示词：prompt_04.md（§6.1 剩余 reason / §6.2 混合映射 / §6.3 深度映射 / §7 对接点 / §8 老电脑与适配清单）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_bd3674c7e5ec806d`
- responseId：`rc_878ceaa84de99781`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 2.8K tok · 总 51.6s`；正文结尾明确「第 1 轮架构与接口设计已全部完成」，§6.1–§8 齐全。
- 设计定稿要点（详见 reply_04.md）：
  - 准入 reason 24 项 + 批级 `HW_R_MIXED_STATE` / `HW_R_BBOX_OVERLAP`；字段映射用真实 `gs_types.h` 成员。
  - 混合：C==1(Ad) 或选择子==3 强制回退；`As>128`、`FIX>0x80` 回退；双源混合实测 `CreateBlendState` 探测；AFAIL 1/2/3 永久回退。
  - 深度：ZTST 映射强依赖反深度前提；M1 UAV 不走 DSV；六项待实测风险保持回退。
  - 前端接线：`GS::GS()`/`GS::init()` 走工厂 `CreateGSRasterBackendFromEnv`；`setRasterBackend()` 原逻辑零修改。
  - 一期不做：EE 调度/DMA/IOP/VU1/JIT/重编译器/音频 FMV。
- 产物：prompt_04.md、reply_04.md（原始回执保留）。

### 轮次 5（取码批次 1，部分截断）
- 时间：2026-12-20 17:53–17:57 (UTC+8)；前两次失败：① curl (28) Connection timed out 20s（会话解析阶段，reply 空）；② 「未捕获到事件载荷」（SID=MPcgRH...B_tg，reply 232B）；等待 15s/20s 后第三次成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_05.md > reply_05.md"`
- 提示词：prompt_05.md（config.h/.cpp + regs.h + pages.h + perf_ladder.h 完整源码）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_3feae65422dedc5e`
- responseId：`rc_c0616bb33dbe25d3`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 2.8K tok · 总 48.0s`。
  - 完整：`gs_dx11_config.h`、`gs_dx11_config.cpp`。
  - 片段：`gs_dx11_regs.h`（`GSDecodedTestReg/DecodeTestReg` 完整；`DecodeAlphaReg` 签名处中断；`GSDecodedClampReg/GSDecodedTex1Reg` 结构体在但解码函数缺失；DTHE/COLCLAMP/SCANMSK/FBA 解码器未产出）。
  - 未产出：`gs_dx11_pages.h`、`gs_dx11_perf_ladder.h`。
- 续问拼接：见轮次 6（`-r c_3f8e1cee3bcf9228`）。
- 产物：prompt_05.md、reply_05.md（原始回执保留）。

### 轮次 6（取码批次 1 续，完整未截断）
- 时间：2026-12-20 17:59 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_06.md > reply_06.md"`
- 提示词：prompt_06.md（补完 regs.h + pages.h + perf_ladder.h）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_063421df0364ed08`
- responseId：`rc_bfa01ccd048b2404`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；执行阶段 `COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 3.5K tok · 总 45.9s`。
- 完整文件：`gs_dx11_regs.h`（全部解码器）、`gs_dx11_pages.h`（`GSDx11PageSet` 512 页位图）、`gs_dx11_perf_ladder.h`（`GSDx11PerfLadder` 状态机）。
- 产物：prompt_06.md、reply_06.md（原始回执保留）。

### 轮次 7（取码批次 2，eval.cpp 截断）
- 时间：2026-12-20 18:02 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_07.md > reply_07.md"`
- 提示词：prompt_07.md（eval.h/.cpp：hwEvaluate 24 项 reason + 混合/深度映射）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_09ea1c3e25821a43`
- responseId：`rc_1f14e95f2852cde7`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 3.4K tok · 总 51.5s`。
  - 完整：`gs_dx11_eval.h`（拒绝码枚举、`GSDx11EvalContext/EvalResult/BlendMapping`、`hwEvaluate/sameTarget/computePrimBbox/bboxIntersects/mapBlend/mapDepthFunc` 声明；D3D11 枚举在公有头镜像为 `GSDx11BlendOp/BlendFactor/ComparisonFunc`，避免引入 d3d11.h）。
  - 片段：`gs_dx11_eval.cpp`（辅助 `IsSupportedFbPsm/ZPsm/TexPsm/EffectiveFbMask/EstimateTexPages`、`RejectReasonName`、`computePrimBbox`、`bboxIntersects`、`sameTarget`、`mapBlend` 前半；**`hwEvaluate` 函数体尚未产出，`mapDepthFunc` 未产出**）。
- 交办第 3 棒注意：eval 层用自枚举镜像 D3D11 值，Device 层需做枚举映射；`alphaMayExceed128` 由调用方判定；`computePrimBbox` 内标注【实现待定】核实 xyoffset 是否已在前端扣除。
- 续问拼接：见轮次 8。
- 产物：prompt_07.md、reply_07.md（原始回执保留）。

### 轮次 8（取码批次 2 续，eval.cpp 完整）
- 时间：2026-12-20 18:06–18:10 (UTC+8)；前两次失败：① curl (35) SSL/TLS 握手失败；② 「未捕获到事件载荷」（SID=4LcC8b...6-Tw）；等待 15s/20s 后第三次成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_08.md > reply_08.md"`
- 提示词：prompt_08.md（补完 mapBlend 剩余分支 + hwEvaluate 函数体 + mapDepthFunc）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_38d48eb1817d208b`
- responseId：`rc_75565f37b87333d6`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；执行阶段 `COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 3.5K tok · 总 47.3s`；`hwEvaluate`/`mapDepthFunc`/`mapBlend` 齐全。
- 交办第 3 棒的疑点（勿照单全收，需按真实源码核对）：
  1. `hwEvaluate` 中 `enableHwBlend==false` 时 ABE 一律拒（一期保守）；`alphaOver128` 初始被赋 `tme` 再被顶点 alpha 覆盖，初始化冗余。
  2. `needDualSource` 与 `bm.supported` 联合判定处（reply_08 226–228 行）逻辑偏绕，需复核「双源但设备不支持」是否真的被 `CapabilityMissing` 兜底。
  3. M1 UAV 路径 Z 检查：代码仅拒 `ztst>3` 或 `(!zmask && ztst==0)`，比纪要「M1 仅放 ZTST=ALWAYS(1)」更宽，需核对。
  4. `TexCfgBad` 保守拒 `tfx>=2`（HIGHLIGHT）与 `linearFilter && mmin>=2`。
- 产物：prompt_08.md、reply_08.md（原始回执保留）。

### 轮次 9（取码批次 3，Device 层完整）
- 时间：2026-12-20 18:13 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_09.md > reply_09.md"`
- 提示词：prompt_09.md（`GSDx11Device`：创建/探测/预算制设备丢失检查/Shutdown）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_b035b1a438e1be16`
- responseId：`rc_a92bac5374b65e20`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 2.3K tok · 总 38.4s`；`gs_dx11_device.h` + `.cpp` 齐全。
- 路径注意：模型把 `device.h` 放在 `src/lib/gs/dx11/`（非公网 include/），manifest 按模型实际落点记录，第 3 棒可按需挪到 `include/runtime/gs/dx11/`。
- 疑点（交办第 3 棒）：
  1. 双源混合探测未绑定 RT 格式，`CreateBlendState` 可能在目标格式上才失败；真机需按 RT PSM 复核。
  2. `Device()/Context()` 未就绪返回 nullptr，后端调用处必须空检查；`D3D11_CREATE_DEVICE_SINGLETHREADED` 与 GS 线程模型需对齐。
  3. 结构化动态缓冲探测 SRV 格式 `DXGI_FORMAT_UNKNOWN` + 16B stride 16 元素，未验证 NoOverwriteOnDynamicBufferSRV 实测 Map 路径。
- 产物：prompt_09.md、reply_09.md（原始回执保留）。

### 轮次 10（取码批次 4，动态缓冲环完整）
- 时间：2026-12-20 18:16 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_10.md > reply_10.md"`
- 提示词：prompt_10.md（`GSDx11RingBuffer`：DISCARD/NO_OVERWRITE 策略、16B/256B 对齐、诊断计数）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_5e5800b734a8246c`
- responseId：`rc_e951ee9bdeef0505`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 2.6K tok · 总 45.8s`；`gs_dx11_ring.h` + `.cpp` 齐全。
- 疑点（交办第 3 棒）：
  1. 非复用模式每次 `Alloc` 都 DISCARD 重置到偏移 0，且 `mapped_` 保证一次只映射一个切片；后端必须在发 Draw 后 `UnmapSlice` 再申请下一个切片，否则 `AlreadyMapped` 失败。
  2. SRV 仅在 `bind==D3D11_BIND_SHADER_RESOURCE` 且 caps 支持时创建；顶点/索引缓冲默认不带 SRV。
  3. 未实现 fence，跨帧复用路径默认关；`EndFrame` 不做 GPU 等待。
- 产物：prompt_10.md、reply_10.md（原始回执保留）。

### 轮次 11（取码批次 5，VRAM 层部分截断）
- 时间：2026-12-20 18:19–18:23 (UTC+8)；首次 curl (35) SSL/TLS 握手失败，等待 20s 后重试成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_11.md > reply_11.md"`
- 提示词：prompt_11.md（VRAM 双副本：PushGpu/PullGpu/ReadVram/WriteVram/SnapshotVram）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_b4f595dbb8de7f0e`
- responseId：`rc_8b3b44d29b7e8ff6`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 3.5K tok · 总 47.6s`。
  - 完整：`gs_dx11_vram.h`；`Initialize/Reset/Shutdown/UnbindUav/PushGpu/pullGpuInternal/ComputePixelOffset/ReadVram`。
  - 片段：`WriteVram`（16-bit 分支处中断）；`SnapshotVram` 未产出。
- 疑点（交办第 3 棒）：
  1. `ComputePixelOffset` 线性地址计算标注【实现待定】，必须与 `GSCpuBackend` 逐字对齐；T4/T8/T8H/T4HL/T4HH 纹理 PSM 解码未在本层。
  2. 16-bit 读写按小端 uint16 memcpy（MSVC x86 可接受，跨平台需复核）。
  3. `UnbindUav` 解绑后未在本层记录旧 RTV 列表，懒重绑由后端负责；`OMSetRenderTargetsAndUnorderedAccessViews` 传 0 RTV 可能把当前 RTV 丢掉，后端需重设。
  4. PushGpu 用 `UpdateSubresource` 按页 BOX；pullGpu 脏页过半走整缓冲 `CopyResource`。
- 续问拼接：见轮次 12。
- 产物：prompt_11.md、reply_11.md（原始回执保留）。

### 轮次 12（取码批次 5 续，VRAM 层完整）
- 时间：2026-12-20 18:25–18:28 (UTC+8)；首次 curl (35) SSL/TLS 握手失败，等待 25s 后重试成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_12.md > reply_12.md"`
- 提示词：prompt_12.md（补完 WriteVram + SnapshotVram）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_2c6c945f7d7b2349`
- responseId：`rc_09b9ba59a2af5f67`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 2.8K tok · 总 35.3s`；`gs_dx11_vram.cpp` 完整（reply_12 为整文件重发，可直接采用）。
- 备注：`WriteVram` 写 host 后清对应 GPU 脏页；24-bit 写保留现有 alpha 字节；`ComputePixelOffset` 仍为线性占位【实现待定】。
- 产物：prompt_12.md、reply_12.md（原始回执保留）。

### 轮次 13（取码批次 6，HLSL 严重截断）
- 时间：2026-12-20 18:30–18:34 (UTC+8)；首次 curl (35) SSL/TLS 握手失败，等待 25s 后重试成功；重试仍仅 254 token 即截断。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_13.md > reply_13.md"`
- 提示词：prompt_13.md（common/vs/ps 三个 HLSL + 绑定表 README）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_ec61fd0eef49aed9`
- responseId：`rc_8ecc6877c22a444a`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 254 tok · 总 64.3s`；仅产出 `gs_uav_common.hlsl` 开头（PSM 常量 + `GsDrawCB` cbuffer 前两行），VS/PS/README 全部未产出。
- 续问拼接：见轮次 14。
- 产物：prompt_13.md、reply_13.md（原始回执保留）。

### 轮次 14（取码批次 6 续 1，common.hlsl 完整）
- 时间：2026-12-20 18:36 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_14.md > reply_14.md"`
- 提示词：prompt_14.md（只补完 gs_uav_common.hlsl：cbuffer/GsvIn/ds 辅助/寻址/PSM 通道/16-bit 原子 RMW）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_5cb8f14a4dfdf1f6`
- responseId：`rc_20850cfdd5fa1644`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 2.5K tok · 总 40.0s`；`gs_uav_common.hlsl` 完整。
- 疑点（交办第 3 棒）：
  1. cbuffer 内放了 `g_vPos/g_vCol/g_vTex/g_vZBits[3]` 逐图元顶点数组，同时又声明了环缓冲输入结构 `VsInput`；两条顶点输入路径需二选一并对齐 C++ 输入布局。
  2. `VsInput.uv` 是 `uint2`，`GsvIn.uv` 是 `float2`，类型不一致需修正。
  3. `AddrLinearBytes` 为线性占位【实现待定】，PS2 页/块 swizzle 必须与 `GSCpuBackend` 对齐；16-bit 原子 RMW 在 32-bit word 内做半字移位。
  4. cbuffer 已含 `g_bbox` 与三顶点数据，VS 展开 bbox 四边形的具体实现留待 VS 文件。
- 产物：prompt_14.md、reply_14.md（原始回执保留）。

### 轮次 15（取码批次 6 续 2，VS/PS 着色器）
- 时间：2026-12-20 18:39 (UTC+8)；执行中途被主控消息打断，任务已完成后复查。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_15.md > reply_15.md"`
- 提示词：prompt_15.md（gs_uav_vs.hlsl + gs_uav_ps.hlsl）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_01345860203e581d`
- responseId：`rc_3b425eec3a8e4ac2`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**正文闭合完整**（PS 入口在 239 行正常收尾，含深度写回）；遥测 `出 3.1K tok · 总 47.8s`；执行阶段标签停在 STREAMING（未见 COMPLETED 标记）。
- 疑点（交办第 3 棒）：
  1. VS/PS 用 `#include "gs_uav_common.hlsl"`，`D3DCompile` 必须配 include handler 与 shader 源路径；cbuffer 顶点数组与环缓冲 `VsInput` 双路径仍待二选一。
  2. PS 重心插值用 cbuffer `g_vPos/g_vCol/g_vTex/g_vZBits[3]`；Z 测试 `ztst` 比较方向依赖反深度前提（待实测）；`zOld` 16-bit 半字移位读取。
  3. 混合公式 `(ca-cb)*cf/128+cd`；`cSel==0` 取源 alpha、`cSel==2` 取 FIX；`Ad`(cSel==1) 已在准入层回退。
  4. 纹理 FST 路径用 uv/16 归一；非 FST 用 st/q 乘纹理尺寸；线性过滤条件 `FLAG_LINEAR && mmin<2`。
- 产物：prompt_15.md、reply_15.md（原始回执保留）。

### 轮次 16（取码批次 7，着色器包装完整）
- 时间：2026-12-20 18:43 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_16.md > reply_16.md"`
- 提示词：prompt_16.md（`GSDx11Shaders`：D3DCompile 编译、输入布局、采样器、blend/depth 状态缓存）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_433d51c846193e42`
- responseId：`rc_17035554fbe9ddd6`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**正文闭合完整**（Shutdown 收尾）；遥测 `出 3.8K tok · 总 48.9s`；阶段标签停 STREAMING。
- 备注/疑点：
  1. 输入布局按 `VsInput` 7 语义、总步长 56B；`D3DCompileFromFile` + `D3D_COMPILE_STANDARD_FILE_INCLUDE` 解析 common 头；shader 目录取 `PS2X_GS_DX11_SHADER_DIR` / 可执行文件 `shaders/` / 相对 `shaders/`。
  2. blend key 含 op/src/dst/dualSource；depth key 含 func/zWrite；缓存命中计数已入 stats。
  3. `GetBlendState` 对 One/Zero 直通关混合；枚举映射表在 .cpp 内。
- 产物：prompt_16.md、reply_16.md（原始回执保留）。

### 轮次 17（取码批次 8，后端主体部分截断）
- 时间：2026-12-20 18:47–18:55 (UTC+8)；前两次 curl (35) SSL/TLS 握手失败/空回复，等待 25s/30s/30s 后第三次成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_17.md > reply_17.md"`
- 提示词：prompt_17.md（`GSDx11Backend`：编排 device/vram/shaders/ring/CLUT 槽环/待提交批，16 纯虚 + 工厂）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_faec27f7eac6785c`
- responseId：`rc_4938017e8c48cb9d`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 3.6K tok · 总 47.5s`。
  - 完整：`gs_dx11_backend.h`（含 `PendingBatch`、私有方法、工厂声明、统计计数）；`.cpp` 中 `TryInitializeDevice/Initialize/Reset/PrepareEvalContext/Submit/LoadClut/BeginTransfer`。
  - 片段/缺失：`UploadImage` 身体（`Flush` 处中断）；`Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram/GetTransferSnapshot/FlushPending/BindAndDrawBatch/OnDeviceLost/工厂实现` 未产出。
- 疑点（交办第 3 棒）：
  1. `ctx.hasZ = !gs.zbuf.zmask`，与纪要「ZMSK=0 拒绝」口径需复核；`enableHwBlend=false`（一期混合保守回退）。
  2. `mapBlend(..., alphaMayExceed128=false)`：后端未逐顶点判 `As>128`，eval 层的 alphaOver128 路径未贯通。
  3. Submit 回退后 `HostNewer().setAll()` 保守标脏；CLUT 备忘录未比较 tbp0/tbw/psm；CLUT GPU 槽上传标【实现待定】。
  4. C++ 侧 `VsInputCpu`(56B) / `GsDrawCbCpu` 布局须与 HLSL `VsInput`/`GsDrawCB` 逐字段对齐；`EstimateTargetPages` 按 bbox 行 stride 估算页集。
- 续问拼接：见轮次 18。
- 产物：prompt_17.md、reply_17.md（原始回执保留）。

### 轮次 18（取码批次 8 续，后端方法大部分补齐）
- 时间：2026-12-20 18:58–19:02 (UTC+8)；首次 curl (35) SSL/TLS 失败，等待 25s/30s 后重试成功。
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_18.md > reply_18.md"`
- 提示词：prompt_18.md（补完 UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/Consume/Read/Write/Snapshot/GetTransferSnapshot/BindAndDrawBatch/FlushPending/OnDeviceLost/工厂）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_2f12e359454646ea`
- responseId：`rc_d653f635c36a915f`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`。→ **4 Neon**。
- 是否截断：**是**。遥测 `出 1.7K tok · 总 54.2s`。
  - 完整：`UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram/GetTransferSnapshot`。
  - 片段：`BindAndDrawBatch`（cbuffer 填到 `alphaState[2]` 处中断；顶点环填充、管线绑定、Draw、Unmap、失败回退未完成）；`FlushPending/OnDeviceLost/工厂实现` 未产出。
- 备注：Present 一期 `PullGpu` 后交 CPU 帧；环缓冲 `EndFrame` 在 Present 收尾；`ClearFramebuffer` 成功后 HostNewer 标脏。
- 续问拼接：见轮次 19。
- 产物：prompt_18.md、reply_18.md（原始回执保留）。

### 轮次 19（取码批次 8 续 2，后端收尾完整）
- 时间：2026-12-20 19:05 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_19.md > reply_19.md"`
- 提示词：prompt_19.md（BindAndDrawBatch 尾部 + FlushPending + OnDeviceLost + 工厂）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_1f1c83d7da94c84a`
- responseId：`rc_daff58ffdc8463e0`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 1.9K tok · 总 29.7s`。后端跨 reply_17/18/19 三片段拼齐。
- 疑点（交办第 3 棒）：
  1. 顶点环 `zDs={float(v.z),0}` 为 double→float 截断；cbuffer `vZBits` 才是完整 double 位；HLSL VS 输入与 cbuffer 双路径需统一（双单精度 Z 口径待实测）。
  2. CLUT/纹理 SRV t0/t1 暂绑 null【实现待定】；UAV 阶段不同时绑 vramBuf SRV（D3D11 禁止同资源 SRV+UAV）。
  3. 视口固定 2048×2048；`OnDeviceLost` 仅 `MarkLost`，device_ 未 Shutdown；FlushPending 失败后按序回退剩余图元到 CPU。
- 产物：prompt_19.md、reply_19.md（原始回执保留）。

### 轮次 20（CMake + 前端接线补丁）
- 时间：2026-12-20 19:20 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_20.md > reply_20.md"`
- 提示词：prompt_20.md（CMake option/源组/链接/HLSL 拷贝；frontend 工厂接线；老电脑构建基线与默认值）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_ba67c62449fa518c`
- responseId：`rc_ceeefa869eb09c12`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；`COMPLETED`。→ **4 Neon**。
- 是否截断：**否**。遥测 `出 1.8K tok · 总 33.4s`。
- 疑点/复核（交办第 3 棒）：
  1. **CMake 目标名占位错误**：agx 写 `PS2X_RUNTIME_TARGET=ps2xRuntime`【实现待定】；真实静态库目标为 `ps2_runtime`（CMakeLists.txt:378 `add_library(ps2_runtime STATIC ...)`，GS 源显式列在 378–399）。DX11 源应 `target_sources(ps2_runtime PRIVATE ...)`、链接挂 `ps2_runtime`，不得挂不存在的 `ps2xRuntime`。
  2. 前端补丁用 `dynamic_cast` 区分 `GSCpuBackend*`/`GSDx11Backend*` 调 `SetDisplayRegisters`；需确认 `SetDisplayRegisters` 在具体类上签名一致（非虚）。
  3. `CreateDefaultRasterBackend`/`BindDisplayRegistersIfSupported` 为匿名命名空间辅助；`setRasterBackend` 原逻辑不改。
  4. 老电脑基线：x86-64-v2、禁 `/fp:fast`、AVX 走运行时 CPUID 探测回退；诊断/探针默认 OFF。
- 产物：prompt_20.md、reply_20.md（原始回执保留）。

### 轮次 21（补读同步 · 第 1 棒补篇回灌，A–F）
- 时间：2026-12-20 19:40 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_21.md > reply_21.md"`
- 提示词：prompt_21.md（补篇新结论 A 环境变量别名 / B 合批口径 / C 图元类型 / D 生命周期状态机 / E VRAM 口径 / F CLUT 自 RT / G 梯子冲突 / H 老电脑 / I CMake 目标名）。
- conversationId：`c_3f8e1cee3bcf9228`
- requestId：`r_fb9772423daa866e`
- responseId：`rc_7ad6b01671118d6a`
- 回执模型：生效配置 `模型=4 Neon (pro) [e6fa609c3fa255c0]`；正文 `实际响应模型: Neon`；**截断**（阶段 `STREAMING`，非 COMPLETED），G 节中断，H/I 未给。遥测 `出 2.1K tok · 总 47.8s`。
- 同步结论（已入 code/补丁）：
  - A：config 追加 `batchMaxPrims/skipEmptyMask/enableDynamicRing/perfProbeMode/enableFrameDiag/enablePrimDiag/enableCoveredPx/enableHwRtSurvey/surveyEvery/enableUpdDiag/updEvery`；config.cpp 补上游别名（`PS2X_GS_DX11`→Dx11；`PS2X_DX11_BATCH/BATCH_MAX/STAT_EVERY/SKIP_EMPTY/DYNAMIC_RING/PERF_PROBE/NULL_PS/FRAME_DIAG/PRIM_DIAG/COVERED_PX/HW_RT_SURVEY/SURVEY_EVERY/UPD_DIAG/UPD_EVERY`）。compare 模式第二 `refCpu_` 逐 present 对比 VRAM 接线点标【实现待定】。
  - B：合批一期 OFF（逐图元 Draw(4,1)）；instanced 槽位/冲刷触发条件入注释留档。
  - C：一期 sprite 回退 CPU；eval 拒绝注释补 sprite 理由。
  - D：`deviceLost_` 一次性锁存需改状态机；给 `GSDx11LifecycleState{Never,Ok,TransientFail,PermanentFail}` + 重试字段（补丁见轮次 22/23 未展开，仅枚举与字段）。
  - E：`ReadVram/WriteVram/SnapshotVram` 经 Vram 直达 host 4MiB store；`ConsumeLocalToHostBytes` 委派 `cpu_`（区别于上游硬返回 0，因本项目 GSCpuBackend 原生支持 Local→Host，保留行为不破坏 CPU 路径）。
  - F：CLUT 自 RT 取回退一期不做【实现待定】；LoadClut 前置 FlushPending+PullGpu 交 cpu_ 兜底。
- 产物：prompt_21.md、reply_21.md（截断回执原样保留）。

### 轮次 22（补读同步续 · G 头）
- 时间：2026-12-20 19:50 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_22.md > reply_22.md"`
- requestId：`r_058963b625fe5c5c`；responseId：`rc_cac18aea48df3dcf`；模型 **4 Neon**；**再次截断**（STREAMING，466 tok），`kProfileBScales` 数组中断，H/I 未给。
- 产物：prompt_22.md、reply_22.md（截断回执原样保留）。

### 轮次 23（补读同步续 2 · G 尾/H/I 补齐）
- 时间：2026-12-20 20:00 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_23.md > reply_23.md"`
- requestId：`r_36927193618e4233`；responseId：`rc_912e3ec2b93fca70`；模型 **4 Neon**；`COMPLETED`，未截断（1.1K tok · 总 22.7s）。
- 补齐结论：
  - G：perf_ladder.h 集中并列口径 A（本地 6 档 + 阈值/冷却/锁定常量）与口径 B（上游 13 档 + 0.92/0.97 占比 + 15s 锁定）；注释「两份口径并列，本机实测为准，PERF_LADDER=0 默认关」。
  - H：空/退化/bbox 零像素 CPU 侧判（透明零贡献只计数）；Present 削减点——仅 `!gpuColor_.isEmpty()` 时 PullGpu、只拷脏颜色页不拉 gpuZ；FINISH 单次往返；线程红线（atomic stop + CV + join；先封入口→stop→notify_all→join；禁 detach；一期 CPU_ASYNC=0 不新增线程）；编译基线 v2、禁 /fp:fast、AVX 运行时探测回退 SSE4.2。
  - I：CMake 更正片段挂真实目标 `ps2_runtime`（7 个 dx11 .cpp 进 target_sources；include/definitions/link d3d11/dxgi/d3dcompiler；HLSL 拷贝 custom target 被 ps2_runtime 依赖；else() 完全排除）。
- 产物：prompt_23.md、reply_23.md（原始回执保留）。

### 轮次 24（最终自审 · 台账，截断）
- 时间：2026-12-20 20:15 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_24.md > reply_24.md"`
- requestId：`r_ee6fd8984b85279a`；responseId：`rc_4d01ef47de5eec76`；模型 **4 Neon**；**截断**（STREAMING，1.7K tok），修复片段在 A1 处中断。
- 自审台账（A1–A10，分级 P0/P1/P2）：
  - A1 P0：`gpuBuf_` StructureByteStride=16u 与 HLSL `RWStructuredBuffer<uint>`(4B) 步长不匹配 → 改 4u、numElements=alignedSize/4u。
  - A2 P0：t0/t1 绑 null 但 eval 放行 `prim.tme`，纹理三角形全黑 → 纹理缓存落地前 eval 暂拒 tme 回退 CPU。
  - A3 P0：VRAM 读写参数个数需以真实 `gs_backend.h` 核对（**已由第 2 棒人工核实，见下**）。
  - A4 P1：Read/WriteVram 走 vram_ 线性占位而非 cpu_ swizzle → PullGpu 后统一转 cpu_ 并标 HostNewer。
  - A5 P1：`ctx.hasZ = !zmask` 漏只读 Z 测试（ztst!=1）→ 改 `(!zmask)||(ztst!=1)`。
  - A6 P1：AddrLinearBytes 线性占位 + M1 UAV 放行写 Z；swizzle 对齐前 M1 仅放行无写 Z。
  - A7 P1：CLUT 备忘录未比 tbp0/tbw/psm；compare 模式 refCpu_ 未接【实现待定】。
  - A8 P1：device 新增 lifecycle state_ 后 .cpp 未同步 Initialize/MarkLost 更新。
  - A9 P2：zDs/vZBits 双路径冗余；eval 自枚举靠 switch 映射 D3D11。
  - A10 P2：INV_SRC_ALPHA/反深度/TEX1.mmin/HIGHLIGHT/双源格式探测一期均由漏斗拦截回退，待实测放开。
- **人工核实真实基类签名（gs_backend.h:13–33，以此为准，纠正 agx 早期回执与任务书宽松口径）**：
  - `Present(const GSPresentationRequest&) -> PresentationFrame`（非 void）；
  - `ClearFramebuffer(const GSContext&, uint32_t rgba) -> bool`（非 void，掩码形参名 rgba）；
  - `ConsumeLocalToHostBytes(uint8_t* dst, uint32_t maxBytes) -> uint32_t`；
  - `ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const -> uint32_t`（5 参）；
  - `WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`（6 参）；
  - `PresentationFrame{vector<uint8_t> pixels; uint32_t width,height,displayFbp,sourceFbp; bool usedPreferred; operator bool()}`。
- 产物：prompt_24.md、reply_24.md（截断回执原样保留）。

### 轮次 25（签名校正 · 后端头前半，截断）
- 时间：2026-12-20 20:35 (UTC+8)
- 命令：`cmd /c "<agx> chat ... -r c_3f8e1cee3bcf9228 - < prompt_25.md > reply_25.md"`
- requestId：`r_e76b049dd4ce4367`；responseId：`rc_d7d934886f6c8691`；模型 **4 Neon**；**截断**（STREAMING，717 tok），在 `ConsumeLocalToHostBytes` 声明处中断。
- 结论：差异核对——`ClearFramebuffer` 返回 bool、形参 rgba；`WriteVram` 6 参；`LoadClut/BeginTransfer/UploadImage` 形参名对齐基类；后端构造签名 `GSDx11Backend(const GSDx11Config&, const GSRegisters* = nullptr)`；头不引 windows.h/d3d11.h。
- 产物：prompt_25.md、reply_25.md（截断回执原样保留）。

### 轮次 26（后端头剩余声明 + A1/A2 修复，完成）
- 时间：2026-12-20 20:50 (UTC+8)
- 命令：第 1 次空载荷（未捕获事件载荷），第 2 次 SSL(35)，等待后第 3 次成功；`cmd /c "... -r c_3f8e1cee3bcf9228 - < prompt_26.md > reply_26.md"`
- requestId：`r_30a72e870a7b4206`；responseId：`rc_f9db10f56011582b`；模型 **4 Neon**；`COMPLETED`，未截断（816 tok · 总 35.3s）。
- 补齐：
  - 后端头剩余声明：Consume/Read/Write/Snapshot/GetTransferSnapshot + 工厂 `CreateGSDx11Backend`/`CreateGSRasterBackendFromEnv`。
  - A1：vram.cpp `gpuBuf_` 结构化缓冲 `StructureByteStride=4u`、`numElements=alignedSize/4u`，UAV `Format=UNKNOWN`、NumElements=numElements。
  - A2：eval 拒绝原因枚举新增 `TextureEnabled`；`hwEvaluate` 靠前短路：`st.prim.tme` 即拒（纹理缓存未落地，t0/t1 SRV null，避免采样黑块）。
- 未出补丁的台账项（A4/A5/A6/A7/A8/A9/A10，方向见轮次 24 台账，留第 3 棒按真实源码修）。
- 产物：prompt_26.md、reply_26.md（原始回执保留）。

## 补读同步（第 1 棒补篇回灌 agx）

- 触发：主控纠偏——`C:\Users\nb\Desktop\新建文件夹 (2)` 共 665 个 md，初版 `experience_digest.md` 仅引用约 205 个；第 1 棒补读产出 `01_experience\experience_digest_supplement.md`（补篇：新发现 + 对主纪要修订）与 `coverage_665.md`（全量覆盖清单）。本棒只读 `01_experience`，未做任何修改。
- 同步时点：补篇结论经轮次 21（A–F，`r_fb9772423daa866e/rc_7ad6b01671118d6a`，截断）、22（G 头，`r_058963b625fe5c5c/rc_cac18aea48df3dcf`，截断）、23（G 尾/H/I，`r_36927193618e4233/rc_912e3ec2b93fca70`，COMPLETED）回灌同一 conversationId。
- 已并入 code\ 的补篇口径：
  - config.h/.cpp：上游环境变量全集与别名 `PS2X_GS_DX11=1`；`batchMaxPrims/skipEmptyMask/dynamicRing/perfProbeMode/frameDiag/primDiag/coveredPx/hwRtSurvey/surveyEvery/updDiag/updEvery`；一期默认 OFF。
  - eval.h/.cpp：图元类型（仅三角/条带/扇形）回退；补 `TextureEnabled` 拒绝理由（A2，tme 早拒回退 CPU）。
  - device.h：生命周期状态机 `Never/Ok/TransientFail/PermanentFail` 与重试字段（**A8：device.cpp 未同步**）。
  - vram.cpp：A1 步长 4u 更正；A4/A6 swizzle 占位标注。
  - perf_ladder.h：两份自适应分辨率口径并列，`PERF_LADDER=0` 默认关。
  - patches：CMake 目标名由占位 `ps2xRuntime` 更正为真实 `ps2_runtime`（r23 §I）。
- 未出代码的差异遗留：backend 未实现独立 DXGI 交换链/上游 SDL-Vulkan 保留路径（本项目无 Vulkan 设备可保留，失败回退 raylib/rlgl）；compare 模式 refCpu_ 未接（A7）；CLUT 自 RT 取回退一期不做；A4/A5/A6/A7/A8/A9/A10 方向见轮次 24 台账。
- 收尾核对：写 `02_agx_summary.md` 前已再次 Test-Path 补篇/清单并通读补篇；summary 第 7 节单列“补读同步的新结论及对代码的影响”。

## v2 第二轮补读同步（轮次 27–30，代码包 code_v2）

- 触发：第 1 棒 665/665 md 补读完成（20/20 extract、45/45 分片、未读 0、1782 条 FINDING），产出 `experience_digest_supplement.md`、`coverage_665.md`；上游真源码抽出至 `ref/zhz3_src/`（303 文件，含 `ps2_dx11_gs_backend.cpp` 8087 行、`ps2_dx11_present.cpp`、`gs_frontend.cpp`、`gs_cpu_backend.cpp`、`gs_backend.h`）。本棒只读 `01_experience`，未修改该目录。
- 边界：上游 ref 的 `gs_backend.h` 含 `SubmitRun/GSRunPrim`，属另一项目，本项目 16 纯虚基类无此二者，签名不照搬；借鉴状态机/环/混合/Z 口径。
- 轮次 27（决策表 + device.h）：requestId `r_039519957a854ba2`，responseId `rc_b5c441b1900dd82b`，模型 **4 Neon**，COMPLETED。10 条结论采纳/拒绝/实测决策；v2 `gs_dx11_device.h` 整文件（4 态状态机、重试常量、SM5/UAV 探测、IsDxReady 不读 env）。
- 轮次 28（device.cpp 上半）：requestId `r_4f776ab275cdcc75`，responseId `rc_413583af57dbb531`，模型 **4 Neon**，片段拼接。设备构造/状态机/Initialize/TryRecoverIfNeeded；FL<11_0 PermanentFail；首轮 SSL(35)，等待 20s 重试成功。
- 轮次 29（device.cpp 尾部 + eval 决策）：requestId `r_c5f0a34c1f2f41a6`，responseId `rc_a37b293a1fad4530`，模型 **4 Neon**，片段拼接。CheckDeviceRemoved/ProbeCaps/#endif；eval B1 深度门收窄、B2 M1 不写深度/SV_Depth 二期、B3 alphaOver128 初值、B4 保留项；eval.h 签名无改动。
- 轮次 30（CMake/接线/缓存设计）：requestId `r_8cef23fdbaf9eee3`，responseId `rc_c3ac688870acfa43`，模型 **4 Neon**，COMPLETED。ReleaseMode.cmake `PS2X_FAST_MATH`/`PS2X_AVX2` 选项补丁；DXBC 缓存 FNV-1a 路径与二期核对项；前端接线沿用 v1 核对，无新增 VK/SDL/SwapChain。
- 落盘：`code_v2/`（v1 基线复制后修订）；`code_v2/manifest.md`（文件→落点/完整度/A1–A10 新状态）；`02_agx_sync_v2.md`（轮次/模型回执/结论表/遗留）。
- v2 修订摘要：device 状态机与 FL 门槛落地；eval A5 深度门/A6 写 Z 收窄/B3 初值；backend A4 读写委托 cpu_、A7 CLUT 备忘录补比、hasZ 同步；config 四个新开关；shaders SM5/UAV 兜底；CMake 老电脑选项；swizzle 表/compare 接线/A9 双路径/A10 实测项留第 3 棒。
- 遗留详见 `02_agx_sync_v2.md` 第四节；编译/HLSL 实编验证未在本棒执行。

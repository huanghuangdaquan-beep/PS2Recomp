# 续问（同一会话，接续第 2 轮截断处）

上一轮回复在 §3「17 个虚方法逐个职责映射」表格第 15 行 `SnapshotVram`（写到 `转 cpu_.`）处截断。请从截断处继续补完，按小节顺序输出，便于拼接。

## 本轮需要补完的内容

1. **§3 表格剩余行**：`SnapshotVram`、`GetTransferSnapshot`（以及若 `Present` 行未写全则补齐）。每个方法：DX11 内部职责、调用顺序、先 `flushPending()`/`pullGpu()` 还是先判准入、回退条件（哪些直接转 `cpu_->...`）、顺序语义保证。注意真实接口共 **17** 个纯虚方法（`Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`），上一轮头文件注释误写「16 个」，请按 17 个对齐。
2. **§4 环境变量 / 配置开关完整清单**：表格列「变量名 / 默认值 / clamp 范围 / 解析时机 / 作用与诊断前缀」；必须覆盖：`PS2X_GS_BACKEND`（或 `PS2X_GS_DX11`，请明确最终采用哪个及默认值）、`PS2X_GS_COMPARE`、`PS2X_GS_FAIL_TEST=context|shaders`、批处理开关、CLUT 槽数、动态缓冲环 / 环复用开关、HW_RT 开关、PERF_PROBE 探针；明确哪些未验路径必须默认 OFF；`PS2X_GS_DX11_WARP`、`PS2X_GS_DX11_CPU_ASYNC` 等你引入的开关一并列出。
3. **§5 呈现边界取舍**：一期 DX11 只做 GS 光栅与 GPU VRAM 簿记，最终帧走现有 CPU Present 路径产出 `PresentationFrame` RGBA 交回 raylib 纹理；二期再议 D3D11 独立交换链。说明：一期/二期边界、为什么不能照搬上游 SDL/Vulkan 交换链接线、Present 前 `pullGpu()` 一致性保证、设备丢失时 Present 如何回退到 CPU 帧、`Present` 返回 `PresentationFrame` 的字段（pixels/width/height/displayFbp/sourceFbp/usedPreferred）如何由 CPU 路径产出。
4. **§6 准入谓词 `hwEvaluate`**：`HW_R_*` reason 完整清单、判定顺序、每条对应的寄存器/位域条件（用 `gs_types.h` 真实字段：`state.prim.abe/fge/tme/iip/aa1/fst/ctxt/fix`、`state.pabe`、`state.context.zbuf.zmask/psm`、`state.context.frame.psm/fbmsk`、`state.dthe`、`state.colclamp`、`state.tex0.*`、`state.context.test`、`state.context.alpha`、`state.context.fba` 等）、批级二次校验（FBP/FBW/PSM/scissor 一致性）；混合/深度状态映射表：PS2 ABE/ALPHA/AFAIL/AD/FBMSK/COLCLAMP/FBA/PABE/DTHE/FGE → D3D11 BlendOp/BlendFactor/ComparisonFunc 的可映射组合与回退条件；双源混合（`SRC1_ALPHA`）用法与设备能力探测口径。
5. **§7 对接点清单**：哪些方法直接实现 17 个纯虚；需要的接口扩展（优先非虚辅助/工厂返回值/能力探测，不动 17 个签名）；`GS` 前端（`GS::GS()`、`GS::init()`、`setRasterBackend()`）如何接线；真实接口与上游设计的差距清单。

## 硬性约束（继续遵守）

- 真实接口以 `GSRasterBackend` 17 个纯虚方法与 `gs_types.h` 字段为准；禁止臆造类型/字段/上游符号（`ps2_sdl_platform`、`ps2_dx11_*` 等不存在）。
- DX11 编译默认 OFF；未验路径默认 OFF；设备/shader 失败自动完整回退 `GSCpuBackend`；不按单游戏硬编码；不改 17 个签名；不破坏 CPU 路径。
- 不确定处标注【待后续轮次补全】；不要编造实测结果、FPS 或文件变更。
- 若本轮仍被截断，下一轮我继续 `-r` 续问；请按上面 1→5 顺序输出。

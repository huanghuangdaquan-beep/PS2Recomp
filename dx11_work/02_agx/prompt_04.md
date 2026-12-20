# 续问（同一会话，接续第 3 轮截断处）

上一轮回复在 §6.1 准入谓词表格第 11 行拒绝码 `HW_R_`（ATE 之后）处截断。请从截断处继续补完，按小节顺序输出，便于拼接。

## 本轮需要补完的内容

1. **§6.1 准入谓词 `hwEvaluate` 剩余 reason**：从 ATE 之后继续，按短路判定顺序列全（预期覆盖：ABE、PABE、FBA、FGE(FOG)、DTHE、COLCLAMP=MASK、FBMSK、纹理 PSM 非法、纹理页与已占用/批内 FB/Z 页相交、批级 `HW_R_MIXED_STATE` 等）。每条给出：拒绝码、用 `gs_types.h` 真实字段/位域表达的条件、M1 UAV 路径与 HW_RT 路径的口径差异。注意 `state.context.test` / `state.context.alpha` / `state.context.fba` / `state.context.zbuf` / `state.context.frame` / `state.tex0` / `state.pabe` / `state.dthe` / `state.colclamp` 等真实字段名。
2. **§6.2 混合状态映射表**：PS2 ABE / ALPHA（`alpha` 寄存器 6 位 + `Ad` DestAlpha）/ AFAIL / AD / FBMSK / COLCLAMP / FBA / PABE / DTHE / FGE → D3D11 `BlendOp` / `BlendFactor` / `ComparisonFunc` 的可精确映射组合；哪些组合必须回退（`As>128`、`FIX>0x80`、`Ad`、选择子 3、双源混合设备不支持等）；双源混合（`SRC1_ALPHA` / `SRC1_COLOR`）用法与设备能力探测口径；AFAIL 各取值（KEEP/FB/CLEAR/FB1）的 D3D11 等价处理。
3. **§6.3 深度状态映射**：ZTST → D3D11 比较函数方向（明确反深度前提，未做 0..1 归一化/反深度翻转前不得套用参考表）；ZMSK → `DepthWriteMask`；DepthEnable/DepthFunc；DSV 创建口径；Early-Z / `[earlydepthstencil]` / `SV_Depth` 现状与待实测风险（INV_SRC_ALPHA 偏差、VS 齐次除法、TEX1 mmin、HIGHLIGHT 归一化、深度管线缺口）。
4. **§7 对接点清单**：
   - 哪些方法直接实现 16 个纯虚（+ 虚析构）；需要的接口扩展（非虚辅助/工厂返回值/能力探测，不动纯虚签名）；
   - `GS::GS()`、`GS::init()`、`GS::setRasterBackend()` 三处如何接线（工厂 `CreateGSRasterBackendFromEnv`、环境变量选择、DX11 初始化失败回退 `GSCpuBackend`、`setRasterBackend` 原逻辑不变）；
   - 真实接口与上游设计的差距清单（本项目无 SDL/Vulkan/D3D 交换链、CPU 后端自带异步队列/行带/纹理页缓存/CLUT 代际等）。
5. **§8 老电脑优化与全游戏适配落地清单**：按 ROI 列出一期可落地项（Release 默认关日志/激进日志/函数追踪/调试 UI；错误检查预算制；CLUT 备忘录去重；透明零贡献批次只计数；Present 拷贝削减；`GS_REG_FINISH` 单次往返；工作点阶梯可选状态机）；哪些项一期不做（EE 调度/DMA/IOP/VU1/JIT/重编译器/音频 FMV 等不在 GS 后端范围）；通用回退规则与对比验证闸门口径。

## 硬性约束（继续遵守）

- 真实接口以 `gs_backend.h` / `gs_types.h` 为准；禁止臆造类型/字段/上游符号（`ps2_sdl_platform`、`ps2_dx11_*` 等不存在）。
- DX11 编译默认 OFF；未验路径默认 OFF；设备/shader 失败自动完整回退 `GSCpuBackend`；不按单游戏硬编码；不改纯虚签名；不破坏 CPU 路径。
- 不确定处标注【待后续轮次补全】；不要编造实测结果、FPS 或文件变更。
- 若本轮仍被截断，下一轮我继续 `-r` 续问；请按 1→5 顺序输出。

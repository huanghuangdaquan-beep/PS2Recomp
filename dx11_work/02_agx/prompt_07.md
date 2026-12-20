# 取码阶段 · 批次 2：准入谓词 `hwEvaluate` + 混合/深度状态映射（完整源码）

请产出 `gs_dx11_eval.h` 与 `gs_dx11_eval.cpp` 的**完整 C++20 / MSVC 源码**，代码块标注落点路径。前几轮设计已定稿：准入 reason 24 项 + 批级 `HW_R_MIXED_STATE` / `HW_R_BBOX_OVERLAP`；混合 C==1(Ad) 或选择子==3 强制回退；`As>128`、`FIX>0x80` 回退；双源混合按设备能力探测；AFAIL 1/2/3 永久回退；深度映射强依赖反深度前提。

## 真实接口（逐字，不得臆造）

- `GSPrimitiveBatch{ std::array<GSVertex,3> vertices; uint8_t vertexCount; GSDrawState state; }`
- `GSDrawState{ GSContext context; GSPrimReg prim; GSTexaReg texa; GSTexClutReg texclut; bool pabe; uint64_t scanmsk; uint64_t dimx; uint64_t dthe; uint64_t colclamp; uint8_t fogR,fogG,fogB; uint16_t textureWidth,textureHeight; bool linearFilter; }`
- `GSContext{ GSFrameReg frame; GSScissorReg scissor; GSTex0Reg tex0; GSXYOffsetReg xyoffset; GSZbufReg zbuf; uint64_t tex1,miptbp1,miptbp2,clamp,alpha,test,fba; }`
- `GSPrimReg{ GSPrimType type; bool iip,tme,fge,abe,aa1,fst,ctxt,fix; }`
- `GSFrameReg{ uint32_t fbp,fbw; uint8_t psm; uint32_t fbmsk; }`；`GSZbufReg{ uint32_t zbp; uint8_t psm; bool zmask; }`；`GSScissorReg{ uint16_t x0,x1,y0,y1; }`；`GSTex0Reg{ tbp0,tbw,psm,tw,th,tcc,tfx,cbp,cpsm,csm,csa,cld }`。
- 解码器已在 `gs_dx11_regs.h`：`DecodeTestReg/DecodeAlphaReg/DecodeClampReg/DecodeTex1Reg/DecodeFbaReg/DecodeDtheReg/DecodeColclampReg/DecodeScanmskReg`。
- 页集已在 `gs_dx11_pages.h`：`GSDx11PageSet`（`set/test/intersects/isEmpty/pagesForRect/...`）。

## `gs_dx11_eval.h` 要求

1. 拒绝码枚举 `enum class GSDx11RejectReason : uint8_t`，至少包含：
   `Ok, DeviceUnready, PrimType, ScissorInvalid, FbPsm, FbMskNonzero, ScanmskActive, ZPsm, ZWriteOrTest, Date, Ate, AfailNotKeep, Pabe, Fba, Fge, Dthe, ColclampMask, Aa1, AbeUnsupported, TexPsm, TexCfgBad, TexHwOwnedOverlap, TexBatchOverlap, DegenerateOrCulled, CapabilityMissing, MixedState, BboxOverlap`。
2. `struct GSDx11EvalContext`：能力标志 `bool supportsDualSourceBlend = false;`；当前批目标键 `uint32_t fbp=0, fbw=0; uint8_t psm=0; uint16_t scX0=0,scX1=0,scY0=0,scY1=0;`；批内页集 `GSDx11PageSet batchColorPages, batchZPages;`；GPU 占用页集 `GSDx11PageSet gpuColorPages, gpuZPages;`。
3. `struct GSDx11EvalResult{ bool accepted=false; GSDx11RejectReason reason=GSDx11RejectReason::Ok; const char* ReasonName() const; }`。
4. `GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept;`
5. 批级一致性：`bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept;`（FBP/FBW/PSM/scissor 全等；带 Z 时含 ZBP/ZPSM）；bbox 相交辅助 `bool bboxIntersects(...)`（用图元顶点 XY 与 scissor，退化/无交判定）。
6. 混合映射结果：`struct GSDx11BlendMapping{ bool supported=false; D3D11_BLEND_OP blendOp=D3D11_BLEND_OP_ADD; D3D11_BLEND srcBlend=D3D11_BLEND_SRC_ALPHA; D3D11_BLEND destBlend=D3D11_BLEND_INV_SRC_ALPHA; bool dualSource=false; }`；`GSDx11BlendMapping mapBlend(const GSPrimReg &prim, const GSDecodedAlphaReg &alpha, bool supportsDualSource) noexcept;`（头文件如需 D3D11 枚举，在 `.h` 前向包含 `<d3d11.h>` 仅取枚举，或在 `.cpp` 内做映射、`.h` 用 `uint32_t` 字段——请选一种并保持自洽）。
7. 深度映射：`D3D11_COMPARISON_FUNC mapDepthFunc(uint8_t ztst) noexcept;`（0 NEVER / 1 ALWAYS / 2 GEQUAL / 3 GREATER；注释强依赖反深度前提，未做 0..1 归一化前不得套用）。
8. 不引入本项目不存在的上游符号；不修改 `GSRasterBackend` 签名。

## `gs_dx11_eval.cpp` 要求

- `hwEvaluate` 按短路顺序实现前几轮定稿的判定（参考 reply_04.md §6.1 表格）：设备未就绪 → 图元族（仅 TRI/TRISTRIP/TRIFAN）→ scissor 合法 → 帧缓冲 PSM/FBMSK → SCANMSK → Z PSM → Z 写/测试 → DATE → ATE → AFAIL 非 KEEP → PABE → FBA → FGE → DTHE → COLCLAMP=MASK → AA1 → ABE 不满足混合映射 → 纹理 PSM → 纹理配置 → 纹理页与 GPU 占用相交 → 纹理页与批内相交 → 退化/剔除 → 能力缺失。
- 混合映射按 §6.2 表：`C==1(Ad)` 或任一选择子==3 → 不支持；`As>128`（A 选择 0 时源 alpha 超过 128）、`FIX>0x80` → 不支持；其余给 BlendOp/因子；双源仅在 `supportsDualSource` 且映射需要时置 `dualSource=true`。
- 注释标注待实测风险（INV_SRC_ALPHA 偏差、ZTST 反深度、VS 齐次除法、TEX1 mmin、HIGHLIGHT 归一化、深度管线缺口）。
- 错误检查不在此层做（设备丢失判定归 Device 层）；本层只做纯谓词。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需标准库与项目头。
- 命名与前几轮一致；设计缺口注释 `【实现待定】`，不臆造 API。
- 若本轮截断，结尾标注「未完成文件: <路径>」，下一轮 `-r` 续问补齐。

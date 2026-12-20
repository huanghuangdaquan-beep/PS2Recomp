# 取码阶段 · 批次 2 续：补完 `gs_dx11_eval.cpp`

上一轮 `gs_dx11_eval.h` 已完整；`gs_dx11_eval.cpp` 在 `mapBlend` 中途（`(0,2,0,1)` 分支后）截断，且 **`hwEvaluate` 函数体与 `mapDepthFunc` 尚未产出**。请从断点继续，只交付 `gs_dx11_eval.cpp` 补全后的完整内容（可重复已给出的辅助函数，保持单文件自洽）。

## 必须补完的部分

1. **`mapBlend` 剩余分支**：按前几轮 §6.2 混合表完成 `(0,2,2,1)`、`(0,1,2,1)`、`(2,0,0,1)`、`(2,0,2,1)` 等组合的 BlendOp/因子映射；`C==1(Ad)`、选择子==3、`FIX>0x80`、`As>128` 保持 `supported=false`；双源仅在 `supportsDualSource` 且映射需要时置 `dualSource=true`。保留待实测风险注释。
2. **`hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx)` 完整函数体**，按短路顺序：
   1. `!ctx.dxReady || ctx.deviceLost` → `DeviceUnready`；
   2. 图元族：`batch.vertexCount != 3` 或 `state.prim.type` 非 `GS_PRIM_TRIANGLE/GS_PRIM_TRISTRIP/GS_PRIM_TRIFAN` → `PrimType`；
   3. scissor 合法：`x0>x1 || y0>y1` 或越 2048 → `ScissorInvalid`；
   4. 帧缓冲：`frame.fbw==0` 或 `!IsSupportedFbPsm(frame.psm, ctx.mode)` → `FbPsm`；`EffectiveFbMask(psm,frame.fbmsk)!=0` → `FbMskNonzero`；
   5. SCANMSK：`DecodeScanmskReg(state.scanmsk)!=0` → `ScanmskActive`；
   6. Z PSM：`!IsSupportedZPsm(zbuf.psm)` → `ZPsm`；
   7. Z 写/测试：`!zbuf.zmask` 或 `ztst` 非常规（按 ctx.mode；M1 UAV 拒绝非常规 ZTST）→ `ZWriteOrTest`；
   8. DATE：`test.date` → `Date`；
   9. ATE：`test.ate` → `Ate`；
   10. AFAIL：`test.afail != 0`（非 KEEP）→ `AfailNotKeep`；
   11. PABE：`state.pabe` → `Pabe`；
   12. FBA：`DecodeFbaReg(ctx.fba)` → `Fba`；
   13. FGE：`state.prim.fge` → `Fge`；
   14. DTHE：`DecodeDtheReg(state.dthe)` → `Dthe`；
   15. COLCLAMP=MASK：`!DecodeColclampReg(state.colclamp)`（bit0==0 为 MASK）→ `ColclampMask`；
   16. AA1：`state.prim.aa1` → `Aa1`；
   17. ABE：`state.prim.abe` 时调 `mapBlend`，不支持 → `AbeUnsupported`；
   18. 纹理 PSM：`prim.tme && !IsSupportedTexPsm(tex0.psm)` → `TexPsm`；
   19. 纹理配置：`tme && (tex0.tbw==0 || textureWidth==0 || textureHeight==0)` → `TexCfgBad`；
   20. 纹理页与 GPU 占用相交：`EstimateTexPages(tex0, textureWidth, textureHeight).intersects(ctx.gpuColorPages ∪ ctx.gpuZPages)` → `TexHwOwnedOverlap`；
   21. 纹理页与批内相交：与 `ctx.batchColorPages ∪ ctx.batchZPages` 相交 → `TexBatchOverlap`；
   22. 退化/剔除：`computePrimBbox(batch).valid == false` → `DegenerateOrCulled`；
   23. 能力缺失：混合映射需要双源但 `!ctx.supportsDualSourceBlend` → `CapabilityMissing`。
   全部通过返回 `{true, Ok}`。
3. **`mapDepthFunc(uint8_t ztst)`**：0→Never、1→Always、2→GreaterEqual、3→Greater；注释强依赖反深度前提（PS2 Z 越大越近），未做 0..1 归一化与反深度翻转前 HW_RT 不得套用；非法值回落 `Always` 并注释。
4. 用到的 `GSDx11EvalContext` 字段以 `gs_dx11_eval.h` 为准（`mode/dxReady/deviceLost/supportsDualSourceBlend/hasZ/fbp/fbw/psm/zbp/zpsm/scissor/batchColorPages/batchZPages/gpuColorPages/gpuZPages`）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含 `<algorithm>/<cmath>` 与项目头；与 `gs_dx11_eval.h` 声明签名一致。
- 纯谓词层：不做设备丢失轮询、不发 Draw；命名与前几轮一致；缺口注释 `【实现待定】`。
- 若本轮截断，结尾标注「未完成: <符号>」，下一轮 `-r` 续问补齐。

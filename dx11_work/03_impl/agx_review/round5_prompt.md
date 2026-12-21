# round5 agx 审查请求（round2-fix 修复 + agx GL 包合入）

## 背景
- 仓库：PS2 重编译运行时，分支 `feat/dx11-gs-backend`，上一轮 commit `2b2814b`。
- 审查依据：`dx11_work/03_impl/agx_review/round4_independent_review.md`（P0×3、P1×8、P2×6）。
- 硬约束：不删除既有实现；新行为用 env/开关接入；后端与优化游戏无关通用，保留能力探测与 CPU 回退；未吸收任何游戏特化捷径。
- 目标硬件：Intel i3-4170（2C4T）+ HD4400（GL 4.3）+ 12GB DDR3-1333 UMA（带宽口径 20.8GB/s）。

## 本轮改动（自写修复，归属【我】）

### P0
- **P0-1 GL 闭环**：旧骨架 FBO 离屏 RGBA8 2048² → 脏区 `glReadPixels` → 按 CT32/CT24/CT16/CT16S 经 `GSMem::WriteCT32/...` 写回 host VRAM，fbmsk RMW 走 `Read*`；闭环未真机验证前默认双画 CPU（`PS2X_GL_DUAL_SUBMIT=1`），kill-switch `PS2X_GL_GPU_RASTER=0`。
- **P0-2 DX11 拓扑**：准入仅放行 `vertexCount==3 && TRIANGLE`；每图元 3 顶点；两条路径拓扑改 `TRIANGLELIST`；legacy `Draw(3)`、合批 `Draw(3*n)`。
- **P0-3 UAV 拆批**：同状态签名合批；仅 HW_RT 允许跨重叠合批；UAV 软路径相邻 bbox 相交即拆批。

### P1
- **P1-1 纹理镜像**：DX11 vram 新增只读 SRV 镜像 `texBuf_/texSrv_`，批边界 `CopyTextureMirror()`；t1 绑镜像 SRV；CLUT 索引采样 `enableClutSample` 默认 OFF。
- **P1-2 混合门**：`hwBlendOpen` 默认 ON，不支持组合仍回退 CPU。
- **P1-3 状态签名**：`DrawStateSig` 补齐 fbmsk/tfx/tcc/CLUT 族(cbp,cpsm,cou,cld,csm)/clamp 六字段/texa(ta0,ta1)/date/pabe/fba/dthe/fge/aa1/scanmsk；clamp 用 uint64 打包防移位溢出。
- **P1-4 合批接线**：早退冲刷改为两个合批开关都关才排空；累积由 `sameStateBatching` 独立控制（默认 true）。
- **P1-5 区域回拷**：Present 按显示矩形页集 ∩ 脏页集 `PullGpuMasked`；无 GPU 写入跳过；ReadVram/WriteVram/Snapshot 后清 `gpuWroteSinceSync_`。
- **P1-6 脏页 swizzle**：DX11 `EstimateTargetPagesPrecise` 改走 `GSMem::TargetPixelOffset(psm)` 逐像素求页交集。
- **P1-7 GL 线程安全**：骨架 `std::mutex glMutex_` 包住 MakeCurrent→GL 调用→ReleaseCurrent。
- **P1-8 GL 准入**：骨架仅放行 3 顶点 TRIANGLE，其余回退 CPU。

## agx GL 包合入（归属【agx reply_01–09】，落 `ps2xRuntime/include/runtime/gs/glhw/` 与 `src/lib/gs/glhw/`）

- 后端类 `GSGlHwBackend`、工厂 `CreateGSGlHwBackendFromEnv`；16 虚方法全覆盖；失败/设备丢失粘性委托 `GSCpuBackend`。
- 子系统：`GSGlDevice`(WGL/上下文/能力/入口)、`GSGlVram`(RT/纹理/CLUT/回写)、`GSGlRingBuffer`、`GSGlStateTracker`、`GSGlShaders`、`GSGlPages`、`GSGlConfig`、`GSGlBatchQueue`、`GSGlClutCache`。
- 前端 `gs_frontend.cpp`：env `PS2X_GS_BACKEND=gl` 选中新后端；`dynamic_cast<GSGlHwBackend*>` 绑 `SetDisplayRegisters`（无额外副作用）。
- 旧骨架 `include/runtime/gs/gl/` 与 `src/lib/gs/gl/` 全部保留可编译，未覆盖。

## 已知遗留（请重点复核）

1. **agx GL 回写 swizzle**：`gs_gl_vram.cpp` 用线性偏移 `LinearWordAddr32/16/LinearByteAddr8`，未走仓库 8×8 块 swizzle LUT；非线性布局纹理可能漏标脏页/错写。是否应改走 GSMem `TargetPixelOffset`？
2. **xyoffset**：agx 与骨架均未把 `context.xyoffset`(ofx/ofy) 叠加到顶点坐标；非零 xyoffset 图元应在准入回退 CPU 还是变换层叠加？
3. **strip/fan/sprite 展开**：agx `EvaluateGlBatch` 接受 TRIANGLE/TRISTRIP/TRIFAN/SPRITE；strip/fan 几何展开是否正确？是否应收窄到 TRIANGLE？
4. **CT16 alpha 阈值**：agx `a>=0x80`，骨架口径 `a≥0x40`；哪个与 PS2 一致？
5. **闭环验证**：骨架 GL 闭环出帧未真机逐像素对比；agx FBO/PBO resolve 回写 hostVram 的顺序与脏页口径是否保序？
6. **状态签名 / 合批**：DX11 补齐后的 `DrawStateSig` 是否仍漏字段（CLUT 失效序号、tex1、colclamp、abae 等）？
7. **保序**：UAV 软路径 bbox 相交拆批是否足以保证后提交图元覆盖前者？HW_RT 路径放开前还需哪些约束？

## 编译/自检口径
- 四配置：A DX11=ON/GL=OFF；B DX11=OFF/GL=ON；C ON/ON；D OFF/OFF。
- 独立 GL 环境自检：HD4400 GL 4.3.0 Build 20.19.15.4531，FBO COMPLETE，读回 (51,102,204,255) PASS。
- 未真机出帧；混合/双源/CLUT 采样/深度/异步收割均未逐像素验证。

## 请逐条给结论：通过 / 风险 / 必须改；指出具体文件:行与修复建议。

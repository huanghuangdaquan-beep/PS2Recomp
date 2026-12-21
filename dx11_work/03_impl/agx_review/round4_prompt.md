# round4 agx 审查请求（ps2recomp / GS 光栅后端增量）

## 背景
- 仓库：PS2 重编译运行时，分支 feat/dx11-gs-backend，基线 HEAD ad1f68c。
- GS 光栅接口：`ps2xRuntime/include/runtime/gs/gs_backend.h`（16 个纯虚）。
- 本轮目标：① 新增 OpenGL GS 后端（默认 OFF，失败回退 GSCpuBackend）；② 修 DX11 后端 6 项根因；③ 纯 CPU 上传减少拷贝；④ 修 VIF1 DMA 卡死根因。
- 硬约束：不得删除既有实现；新行为全部用 env/开关接入，默认值保守；旧代码原文保留在分支里。

## 变更文件（源码，相对仓库根）

### 新增 OpenGL 后端（PS2X_ENABLE_OPENGL，默认 OFF）
- `ps2xRuntime/include/runtime/gs/gl/gs_gl_functions.h` — GL3.3 最小函数指针表（不引第三方库）。
- `ps2xRuntime/include/runtime/gs/gl/gs_gl_context.h` / `ps2xRuntime/src/lib/gs/gl/gs_gl_context.cpp` — WGL 隐藏窗口 + 自有 HGLRC；legacy 上下文取 `wglCreateContextAttribsARB`，逐级 4.6→4.3→3.3 core；GDI Generic / <3.3 / 着色器失败 → ready_=false 粘性回退；MakeCurrent 保存/恢复先前 HDC/HGLRC。
- `ps2xRuntime/include/runtime/gs/gl/gs_gl_backend.h` / `ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp` — `GSGlBackend` 持有 `GSCpuBackend cpu_`，16 虚方法默认委托 CPU；GPU 光栅由 `PS2X_GL_GPU_RASTER=1` 解锁（默认关）；保守 `AcceptableForGl` 只收无纹理/无混合/无 FGE/无 AA1/CT32·24·16·16S/ZTST Always 的简单图元；VS/FS GLSL 330，VBO+VAO，pendingGlVerts_ 累积；Present 仍走 cpu_->Present。
- 工厂：`CreateGSGlBackend`、`IsGlBackendRequestedFromEnv`（env `PS2X_GS_BACKEND=gl` 或 `PS2X_GS_GL=1`）；`gs_frontend.cpp` 加 `#if PS2X_ENABLE_OPENGL` 分支 + dynamic_cast 绑显示寄存器。
- CMake：`option(PS2X_ENABLE_OPENGL ... OFF)`，WIN32 链 opengl32。

### 修改 DX11 后端（PS2X_GS_BACKEND=dx11 时生效；每项配 kill-switch）
- `gs_dx11_config.h/.cpp`：新增 `batchFlushDrain=true`、`preciseDirtyPages=true`、`sameStateBatching=true`、`enableTextureSampling=false`、`hwBlendOpen=false`、`regionPresentPull=true`、`statsLogging=false`；对应 env `PS2X_DX11_BATCH_DRAIN / PRECISE_PAGES / SAME_STATE_BATCH / TEXTURE_SAMPLE / HW_BLEND / REGION_PULL / STATS`。
- `gs_dx11_backend.cpp/.h`：
  1. 去每图元排空：`cpu_->Flush()/Sync(Finish)/PushGpu()` 从 `BindAndDrawBatch` 移出，仅在 `FlushPending` 进入绘制循环前做一次；旧逐图元排空由 `batchFlushDrain=false` 保留。
  2. 精确脏页：新增 `EstimateTargetPagesPrecise`（逐行按 [minX,maxX+1) 像素区间标 8K 页）；旧 `EstimateTargetPages` 保留。
  3. 合批 Draw：`DrawStateSig` 状态签名 + `MakeDrawStateSig` + `BindAndDrawGroup`（一次 `Draw(4*n)`，同签名连续图元合并）；失败回退逐图元 `BindAndDrawBatch`。
  4. 门控：`PrepareEvalContext` 设 `ctx.enableHwBlend=config_.hwBlendOpen`、`ctx.enableTextureSample=config_.enableTextureSampling`；eval.cpp tme 早拒改为 `tme && !ctx.enableTextureSample`；深度门保持保守（ZMSK=1 && ZTST=1 Always）。
  5. Present 少拷贝：新增 `gpuWroteSinceSync_`(mutable)；`regionPresentPull` 且无 GPU 写入时跳过 PullGpu；Sync 回拷后清标志。
  6. 可观测性：公开 `AcceptedCount()/FallbackCount()/ClutSkipCount()/RejectCount()`；`MaybeLogStats()` 按 `diagIntervalFrames` 周期 stderr 打印；legacy/group 路径解绑 t0..t3 SRV。
- `gs_dx11_eval.h/.cpp`：新增 `enableTextureSample` 字段；tme 早拒门控。

### VIF1（P0-C）
- `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp`：
  - 顶部 pending-image 吞指令流块包进 `if (LegacyPendingImageEnabled() && m_vif1PendingPath2ImageQwc != 0u)`；`LegacyPendingImageEnabled()` 读 env `PS2X_VIF1_LEGACY_PENDING_IMAGE=1`，默认 false。
  - DIRECT/DIRECTHL 分支改 R15 语义：先用 `settleQw=min(pending, qwCount)` 切出补包 IMAGE 提交，剩余 qw 才作 DIRECT 解析；pending 欠账只在 DIRECT 间兑现，不再吞 UNPACK/MSCAL/FLUSH/NOP。
  - FLUSHE/FLUSH/FLUSHA 保持 no-op（本仓库无异步 VIF1 worker；PS2X_VIF1_ASYNC/g_waitTicks 不存在），注释写明结论。

### P1 上传优化
- `ps2xRuntime/src/lib/ps2_runtime.cpp` `UploadFrame`：env `PS2X_UPLOAD_OPTIMIZE`（默认开，=0 回退旧行为；热路径静态一次性解析）；满宽高且行连续时 `UpdateTexture(tex, s_scratch.data())` 直传省一次全帧拷贝；否则只清尾部行/非满宽才整帧清零；`s_uploadBufferZeroed` 标志。

## 请重点审查（逐条给结论：通过 / 风险 / 必须改）
1. **保序与状态一致性**：合批 `DrawStateSig` 字段是否覆盖了所有影响 OM/纹理/混合/深度输出的状态？漏字段会把两套状态混进一次 Draw。签名是否需要纳入 CLUT slot/失效序号、tex1、colclamp、date、pabe、fba、dthe、abae、fbmsk 等？
2. **逐图元 vs 合批的正确性**：bbox 四边形 + PS 内像素范围剔除在合批路径是否仍成立？ring 溢出回退是否安全不越界？
3. **VIF1 R15 结算**：`settleQw` 从本包 DIRECT 载荷开头切走补包 IMAGE 的口径是否正确？截断（truncated）、多包欠账、pending=0 时是否有遗漏或重复提交？`pendingGifImageQwc` 对截断/多包解析是否稳健？
4. **线程安全/生命周期**：GL 上下文 MakeCurrent 保存恢复是否会破坏 raylib 上下文？`gpuWroteSinceSync_` mutable 在 recursive_mutex 下读写是否安全？设备丢失 sticky 语义是否保留？
5. **内存/UB**：新增路径有没有越界、未初始化读取、悬垂指针；env 热路径是否反复 getenv。
6. 任何与 PS2 硬件口径（Z 反深度、PSM/swizzle、深度测试语义）相矛盾的地方，指出但不必强改（默认回退 CPU）。

## 已完成的本地验证（如实记录，未做真机出帧）
- 四种 CMake 配置均增量编译通过、0 新增 C 编译警告：(DX11=ON,GL=OFF)、(DX11=OFF,GL=ON)、(DX11=ON,GL=ON)、(DX11=OFF,GL=OFF)。基线既有 LNK4006×2 / LNK4088 /FORCE 为历史产物，非本轮引入。
- `ps2EntryRunner.exe --help` 冒烟不崩；`dx11_selfcheck.exe`：HARDWARE feature level 0xb100，VS/PS COMPILED；`gl_selfcheck.exe`：Intel HD 4400，GL 4.3.0，VS/FS COMPILED，program LINKED，FBO COMPLETE，读回像素 RGBA=(51,102,204,255)，PASS。
- 未验证：GPU 光栅出帧正确性、纹理/CLUT/混合/深度路径、GL 独立上下文与 raylib 长期共存、真实游戏 VIF1/VU1 行为。

请按上述 6 点给出可执行的修改建议（文件:行 / 改动方向）；若某点通过，明确写“通过”。

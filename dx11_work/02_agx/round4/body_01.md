# Q1：GL 闭环读回失效定位（老骨架 gs_gl_backend.cpp + glhw GSGlHwBackend）

## 现象
独立自检 `gl_selfcheck2.cpp`（提交 1 个 tme=0 / abe=0 / fst=0、cmap/ctxt 默认、fbp=0 / fbw=1 / psm=CT32、scissor 0..255、ztst=Always、ofx=ofy=0 的纯色三角 (100,100)(140,100)(120,140)，rgba(255,60,60,255)）在 Intel HD4400 上只打印了 primitive 诊断行，随后无任何像素读回行、无 PASS/FAIL。运行记录原文如下：

<<<FILE:dx11_work/03_impl/smoke/gl_selfcheck2_run.txt>>>

## 待诊断源码（现状原文，逐字贴入）

### 1) 自检程序
<<<FILE:dx11_work/03_impl/smoke/gl_selfcheck2.cpp>>>

### 2) 老骨架后端 `gs/gl/gs_gl_backend.cpp`（当前自检 include 的就是它）
<<<FILE:ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp>>>

### 3) 真正被 `PS2X_GS_BACKEND=gl` 选中的 glhw 后端：头文件
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>

### 4) glhw 配置项
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>

### 5) glhw 状态解码与准入深度门（ztst/zmask/zte 位口径）
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>

### 6) glhw 后端实现（Submit / FlushPendingLocked / Present / ReadVram / Sync / SnapshotVram）
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>

## 请逐条定位并回答

1. **闭环失败点判定**：对照上面源码，指出自检为何只到 `[gs:prim]` 就没下文。候选清单逐项给结论（是/否/存疑），并引用代码行：
   - a) 准入拒绝（ztst 位提取位置、zmask/zte 极性、psm/scissor/图元类型门）；
   - b) FBO 未建 / 未绑 / 未 complete；
   - c) ReadPixels 到 PBO 后未 Map、未回收；
   - d) swizzle 写回地址错误（fbw 单位、行步长、y 翻转、CT16/CT24/CT32 编码）；
   - e) Present 取错源（直接退 CPU 路径、显示矩形未覆盖三角、GPU 脏页未拉回 host）；
   - f) ReadVram 委托 cpu_ 后，GPU 回写对 host VRAM 不可见（时序/epoch/脏页标记）；
   - g) 自检 include 的是老骨架 `GSGlBackend`，而非 glhw `GSGlHwBackend`：env 选择路径与工厂函数现状（`CreateGSGlHwBackendFromEnv` / `ShouldSelectGSGlHwBackendFromEnv`）实际指向谁？老骨架是否已不在选择链上？

2. **可直接测真后端的完整自检代码**：给出新的独立自检（不进运行时构建，风格同 `gl_selfcheck2.cpp`），直接实例化 `GSGlHwBackend`（必要时显式构造 `GSGlConfig` 打开诊断），流程必须是：
   - `Initialize(vram, size)`；未就绪/设备丢失时打印 FALLBACK 并以 0 退出；
   - 提交同一纯色三角（坐标、颜色、scissor、ztst=Always、fbw 口径写清楚；若 fbw=1 与三角坐标 100..140 不匹配，说明 PS2 fbw 单位与应取宽度，给出正确取值）；
   - `Flush()` → `Present(req)`；
   - 经 `ReadVram(CT32, fbp, fbw, x, y)` 反读 120,120 附近像素做颜色校验（容差口径写明），并在自检内直接用 GSMem `ReadCT32` 读同一 host VRAM 交叉核对；
   - 打印诊断快照（gpuAcceptedPrims / cpuFallbackPrims / batchesSubmitted / rejectCounts），输出 PASS/FAIL 与退出码；
   - 覆盖两种读回路径：显示区完全 GPU 持有（PBO 路径）与混合回退（PullGpuPagesToHost 路径）下的校验口径。
   给出完整 `.cpp` 文件（含 include、main、校验函数），不要省略。

3. **glhw 闭环回写最小修正**：基于源码审查，列出 glhw 在"GPU 渲染 → 回写 host VRAM → ReadVram/SnapshotVram 可读"链路上尚缺或口径错误的点（深度附件同步、脏页标记、PBO 收割时机、ReadVram 拉回、CT32/CT24/CT16 swizzle 写回）。每条给：问题定位、最小补丁（函数级完整片段，标明落点文件/函数）、默认开关/env 名；若某条链路现状已正确，明确写"现状正确，无需改"。

注意：老骨架 `gs/gl/` 的 ztst 提取 `(test >> 4) & 3` 与 glhw `(test >> 17) & 3` 不一致，需明确哪个是 PS2 硬件正确口径、骨架那处是否为 bug。

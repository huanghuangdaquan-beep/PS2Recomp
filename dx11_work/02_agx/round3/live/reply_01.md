生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 规划适配 GL 3.3 核心配置的硬件渲染后端架构
[Agent 状态] 规划 GL 后端文件结构与 CMake 编译逻辑
[Agent 状态] 建立 GSGlBackend 与 GSRasterBackend 接口映射
[Agent 状态] 设计异步 PBO 读取与状态合批逻辑
[Agent 状态] 定义环境变量与设备回退机制
[思考] 检索 DX11 后端结构
模型输出:
### 1. 完整文件清单、依赖关系与构建/工厂接线

#### 1.1 文件清单与职责（单文件控制在 ≤800 行，无 glad/GLEW 依赖）

**公有头文件**（`ps2xRuntime/include/runtime/gs/gl/`）：

| 相对路径（`ps2xRuntime/`） | 职责 | 主要依赖 |
| :--- | :--- | :--- |
| `include/runtime/gs/gl/gs_gl_config.h` | `GSGlConfig`、`GSGlPathMode`（`Auto`/`Fbo33`/`Image43`）、`GSGlFailTest`、`LoadGSGlConfigFromEnv()` 声明与常量边界 | `<cstdint>`, `<string>` |
| `include/runtime/gs/gl/gs_gl_backend.h` | `GSGlBackend final : public GSRasterBackend` 声明（16 个纯虚方法 + 非虚辅助方法如 `IsHardwareActive()`、`GetActiveGlVersion()`、`SetCpuRasterThreads()`） | `runtime/gs/gs_backend.h`, `gs_gl_config.h`, `<memory>`, `<mutex>` |

**内部实现文件**（`ps2xRuntime/src/lib/gs/gl/`）：

| 相对路径（`ps2xRuntime/`） | 职责 | 主要依赖 |
| :--- | :--- | :--- |
| `src/lib/gs/gl/gs_gl_loader.h/.cpp` | 手写 GL 1.1 + WGL + GL 3.3 Core + 可选 GL 4.2/4.3 扩展函数指针表（`GSGlProcs`），仅通过 `opengl32.lib` 与 `wglGetProcAddress` 加载，按版本分级标记能力位（`hasBufferStorage`、`hasImageLoadStore`、`hasTextureBarrier`、`hasSync`） | `<Windows.h>`, `<GL/gl.h>` |
| `src/lib/gs/gl/gs_gl_context.h/.cpp` | 隐藏 1×1 Win32 离屏窗口 + Dummy GL 1.1 上下文引导 + `wglCreateContextAttribsARB` 从 4.6→4.3→4.2→3.3 逐级探测；拒绝 Microsoft GDI Generic 1.1；管理 `ScopedMakeCurrent` 与粘性 `deviceLost_` 标记 | `gs_gl_loader.h`, `gs_gl_config.h` |
| `src/lib/gs/gl/gs_gl_regs.h` | 复用/对齐 `GSDrawState` 位域解码（`TEST`/`ALPHA`/`CLAMP`/`TEX1`/`FBA`/`SCANMSK`/`DISPFB`/`DISPLAY`）为无歧义结构 | `runtime/gs/gs_types.h` |
| `src/lib/gs/gl/gs_gl_pages.h` | 4 MiB VRAM 的 8KB 页位集（512 bit = `uint64_t[8]`），提供精确 bbox→页交集计算、host/gpu 脏页集合并/清除 | `<cstdint>`, `<array>` |
| `src/lib/gs/gl/gs_gl_eval.h/.cpp` | 硬件准入谓词 `EvaluateGlBatch()`、`GSGlRejectReason`、`GSGlBatchKey` 构造与全字段比较、屏幕空间 bbox 与 scissor 裁剪计算 | `gs_gl_regs.h`, `gs_gl_pages.h`, `gs_gl_config.h` |
| `src/lib/gs/gl/gs_gl_ring.h/.cpp` | 顶点流环形 VBO（默认 GL 3.3 `GL_MAP_WRITE_BIT \| GL_MAP_UNSYNCHRONIZED_BIT` 分段 + `GLsync` 围栏；`GL_ARB_buffer_storage` 持久一致映射仅在显式 opt-in 时启用），16B 对齐与回绕安全检查 | `gs_gl_loader.h`, `gs_gl_context.h` |
| `src/lib/gs/gl/gs_gl_vram.h/.cpp` | 4 MiB VRAM GL 侧存储：TBO（`GL_TEXTURE_BUFFER` + `GL_R32UI`）只读采样源、离屏 FBO 渲染目标池（按 `(fbp, fbw, psm)` 缓存的 `GL_RGBA8` + 可选深度附着）、可选 4.2+ `image2D`/SSBO、CLUT 256×1 纹理槽、双 PBO + `GLsync` 异步读回管线 | `gs_gl_loader.h`, `gs_gl_pages.h`, `gs_gl_regs.h` |
| `src/lib/gs/gl/gs_gl_shaders.h/.cpp` | GLSL 330 Core（必选）与 GLSL 430 Core（可选，仅 `Image43` 启用时编译）着色器源码（内嵌原始字符串常量，不依赖外部拷贝目录）、编译/链接错误捕获、参数级 uniform 去重缓存 | `gs_gl_loader.h`, `gs_gl_config.h` |
| `src/lib/gs/gl/gs_gl_config.cpp` | `PS2X_GL_*` 与 `PS2X_GS_BACKEND` 环境变量解析、clamp 与一次性初始化 | `gs_gl_config.h` |
| `src/lib/gs/gl/gs_gl_backend.cpp` | `GSGlBackend` 16 个纯虚方法完整实现、批队列累积与冲刷状态机、CPU 回退同步、工厂入口 `CreateGSGlBackend(...)` | 上述全部内部头 + `GSCpuBackend` |

> **着色器内嵌取舍**：相比 DX11 的 POST_BUILD 拷贝 `.hlsl`，GLSL 330/430 源码直接内嵌为 `gs_gl_shaders.cpp` 内的 `constexpr const char*` 字符串，消除运行期路径缺失与多可执行目标部署差异；若需外置覆盖调试，仅通过 `PS2X_GL_SHADER_DIR`（默认空）可选加载。

#### 1.2 CMake 补丁设计（`ps2xRuntime/CMakeLists.txt`）

遵循默认 OFF、仅 WIN32 编译 GL 源、不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建：

```cmake
option(PS2X_ENABLE_OPENGL "Enable experimental OpenGL 3.3+ GS raster backend (Windows WGL)" OFF)
if(NOT WIN32)
    set(PS2X_ENABLE_OPENGL OFF CACHE BOOL "OpenGL GS backend is Windows-only" FORCE)
endif()

if(PS2X_ENABLE_OPENGL)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/gl/gs_gl_config.cpp
        src/lib/gs/gl/gs_gl_loader.cpp
        src/lib/gs/gl/gs_gl_context.cpp
        src/lib/gs/gl/gs_gl_eval.cpp
        src/lib/gs/gl/gs_gl_ring.cpp
        src/lib/gs/gl/gs_gl_vram.cpp
        src/lib/gs/gl/gs_gl_shaders.cpp
        src/lib/gs/gl/gs_gl_backend.cpp
    )
    target_compile_definitions(ps2_runtime PUBLIC PS2X_ENABLE_OPENGL=1)
    target_link_libraries(ps2_runtime PUBLIC opengl32)
else()
    target_compile_definitions(ps2_runtime PUBLIC PS2X_ENABLE_OPENGL=0)
endif()
```

#### 1.3 工厂接线与环境变量优先级（`ps2xRuntime/src/lib/gs/gs_frontend.cpp`）

`PS2X_GS_BACKEND` 取值扩展为 `cpu|dx11|gl`（大小写不敏感），解析与回退顺序如下：

1. 读取 `PS2X_GS_BACKEND`：
   - 若为 `"gl"` 或 `"opengl"`：
     - `PS2X_ENABLE_OPENGL == 1` 时创建 `GSGlBackend`；若 `Initialize()` 阶段上下文/着色器失败，**不返回空指针**，而是由 `GSGlBackend` 内部粘性切回 `cpu_`（所有调用透传 `GSCpuBackend`），保证前端无需重挂后端。
     - `PS2X_ENABLE_OPENGL == 0` 时打印一次告警并回退 `GSCpuBackend`。
   - 若为 `"dx11"`：沿用现有 `CreateGSRasterBackendFromEnv(displayRegs)`（受 `PS2X_ENABLE_DX11` 控制）。
   - 若为 `"cpu"` 或未设置且无别名：返回 `GSCpuBackend`。
2. 兼容别名（仅在 `PS2X_GS_BACKEND` 未设置时生效）：
   - `PS2X_GS_GL=1` / `PS2X_GL=1` → 选择 GL 后端；
   - `PS2X_GS_DX11=1` / `PS2X_DX11=1` → 选择 DX11 后端；
   - 均未设置 → 默认 `GSCpuBackend`。
3. `BindDisplayRegistersIfSupported(...)` 对 `GSGlBackend` 与 `GSDx11Backend` 保持一致的可选绑定机制（若前端有该挂钩，仅在 `GSGlBackend` 上以非虚辅助方法承接，不改 `GSRasterBackend` 纯虚表）。

---

### 2. 总体架构与类关系

```
GS (gs_frontend)
  └── std::unique_ptr<GSRasterBackend>
        └── GSGlBackend final : public GSRasterBackend
              ├── mutable std::recursive_mutex mtx_          // 锁序: GS外部锁 → GSGlBackend::mtx_ → cpu_
              ├── std::unique_ptr<GSCpuBackend> cpu_         // 完整软件兜底，始终存在
              ├── GSGlConfig cfg_                            // 启动时解析一次，热路径只读 bool
              ├── std::unique_ptr<GSGlContext> ctx_          // WGL 隐藏窗口 + Core 上下文 + deviceLost_
              ├── std::unique_ptr<GSGlVram> vram_            // TBO + FBO 池 + CLUT 槽 + 双 PBO 读回 + 脏页集
              ├── std::unique_ptr<GSGlRingBuffer> ring_      // 顶点环形 VBO + 分段 GLsync
              ├── std::unique_ptr<GSGlShaders> shaders_      // GLSL 330/430 程序 + 参数级 uniform 去重
              ├── GSGlBatchQueue pending_                    // 当前累积的同态批次 (GSGlBatchKey + 顶点数组)
              └── uint8_t* hostVram_ / uint32_t vramSize_    // 指向外部 4 MiB GS VRAM
```

#### 与现有 DX11 后端的异同

| 维度 | 现有 DX11 后端 (`GSDx11Backend`) | 本设计 OpenGL 后端 (`GSGlBackend`) |
| :--- | :--- | :--- |
| 兜底机制 | 内部持有 `std::unique_ptr<GSCpuBackend> cpu_`，粘性 `deviceLost_` | 相同：内部持有 `cpu_`，任何初始化/运行期失败粘性回退 `cpu_` |
| 最低硬件基线 | D3D11 Feature Level 11.0+（Compute/UAV 可用） | **GL 3.3 Core**（适配参考机 HD4400 仅报 GL 3.3 的情况），4.2/4.3 为可选增强 |
| 默认渲染路径 | UAV 软光栅 / HW_RT 演进 | **默认 FBO 光栅化 (`Fbo33`)**：利用硬件 ROP/光栅器，不必因 bbox 重叠拆批 |
| 线程亲和性 | D3D11 ImmediateContext 仅需互斥锁保护 | WGL 上下文有严格线程亲和性，需在 `mtx_` 下通过 `ScopedMakeCurrent` 绑定/释放 |
| Present 回拷 | 依赖整块或脏页 Sync 到 CPU 后输出 | 优先按 `GSPresentationRequest` 算出的显示矩形做**双 PBO 异步读回**，避免每帧 4 MiB 回拷 |
| 着色器部署 | 外部 `.hlsl` + POST_BUILD 拷贝 + `d3dcompiler` | 内嵌 GLSL 330/430 源码，由驱动 `glCompileShader` 编译，零额外外部库 |

---

### 3. 16 个纯虚方法逐个职责映射

所有方法入口均加锁 `std::lock_guard<std::recursive_mutex> lock(mtx_)`。若 `IsFallbackOnly()`（未启用硬件、`deviceLost_`、或上下文未就绪）为真，**直接透传 `cpu_->Method(...)`**。

| # | 纯虚方法签名（逐字） | GL 后端职责与执行顺序 | 冲刷 / 回退 / 顺序语义 |
| :--- | :--- | :--- | :--- |
| 1 | `Initialize(uint8_t *vram, uint32_t vramSize)` | 保存 `hostVram_`/`vramSize_`；先调 `cpu_->Initialize(vram, vramSize)`；读取 `cfg_`；若命中 `PS2X_GL_FAIL_TEST=context` 或上下文/GL3.3/着色器初始化失败，记粘性 `deviceLost_=true` 并干净留在 CPU 兜底；成功则分配 TBO(4MiB)、FBO 池、Ring VBO、双 PBO，标 `hostNewer_.setAll()` | 绝不抛异常或崩溃；初始化失败后后续 15 个方法零 GL 调用 |
| 2 | `Reset()` | 先 `FlushPending()`（若未 lost）；销毁/清空 FBO 缓存与脏页状态、重置批队列与 PBO 围栏；调 `cpu_->Reset()`；标 `hostNewer_.setAll()`。**粘性 `deviceLost_` 不因 `Reset()` 复活** | 保持与 DX11 一致的粘性失败契约 |
| 3 | `Submit(const GSPrimitiveBatch &batch)` | 1) 检查 `batch.vertexCount`（支持 1/2/3；点/线/三角形/Sprite 展开为 2 三角形）；2) 调 `EvaluateGlBatch(batch)` 判准入并构造 `GSGlBatchKey` + 屏幕 bbox；3) 若拒绝：`FlushPending()` → 将受影响 RT 页从 GPU 拉回 `hostVram_` → `cpu_->Submit(batch)` → 仅按真实 bbox 交集标脏 `hostNewer_`；4) 若准入：若 `pending_` 非空且（`key != pending_.key` 或 顶点数超上限 或 Image43 模式下发生写后读页冲突），先 `FlushPending()`；再把展开后的顶点追加到 `pending_` | **先判准入，拒绝时先 flush 再回退**，严格保持图元提交顺序；`Fbo33` 路径**不因同 RT 内 bbox 重叠拆批**（遵守 E3） |
| 4 | `LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)` | 1) 若 `pending_` 非空且当前批开启纹理采样（`tme`）或 CLUT 源页在 `gpuNewer_` 中，先 `FlushPending()`；2) 若 CLUT 源页（由 `tex0.cbp/cpsm/csm/csa` 与 `texclut.cbw/cou/cov` 决定）在 `gpuNewer_` 中，仅拉回对应页到 `hostVram_`；3) 调 `cpu_->LoadClut(tex0, texclut)` 更新权威 CLUT；4) 标记 GL 侧 CLUT 纹理槽脏（下次有纹理批时上传 256×RGBA8） | 保证 CLUT 与 CPU 后端口径完全一致，不跨 CLUT 合批（遵守 E9） |
| 5 | `BeginTransfer(const GSTransferCommand &command)` | 1) `FlushPending()`；2) 若传输方向涉及读取 VRAM（Local→Host 或 Local→Local），按 `bitbltbuf(sbp,sbw,spsm)` + `trxpos(ssax,ssay)` + `trxreg(rrw,rrh)` 计算精确源页集，仅将与 `gpuNewer_` 相交的页从 GPU 拉回 `hostVram_`；3) 调 `cpu_->BeginTransfer(command)`；4) 记录当前传输目标页范围，若为 Local→Local 且已完成，标脏目标页 `hostNewer_` | 避免整块 4 MiB 同步；精确页集同步 |
| 6 | `UploadImage(const uint8_t *data, uint32_t sizeBytes)` | 1) 若 `pending_` 非空先 `FlushPending()`；2) 调 `cpu_->UploadImage(data, sizeBytes)`（由 CPU 精确执行 PS2 块/列/像素 swizzle 写入 `hostVram_`）；3) 按当前 `BeginTransfer` 目标矩形计算真实脏页集并置入 `hostNewer_`（而非整帧标脏） | 复用 `cpu_` 精确 swizzle 逻辑，消除 Host→Local 格式错位风险 |
| 7 | `Flush()` | 1) `FlushPending()`（提交所有已累积的 GL 批次，调用 `glFlush()` 但**不调 `glFinish()`**）；2) `cpu_->Flush()` | 热路径无 `glFinish` 同步停顿（遵守 E6） |
| 8 | `TextureFlush()` | 1) 若 `pending_` 非空先 `FlushPending()`；2) 递增 `texCacheEpoch_`，将当前 RT 已写入但尚未镜像回只读 TBO 的脏页标记为“采样前需同步”；3) 调 `cpu_->TextureFlush()` | **绝不当作 no-op**（遵守 E9）；处理 render-to-texture 写后读一致性 |
| 9 | `Sync(GSSyncReason reason)` | 1) `FlushPending()`；2) 根据 `reason` 分级同步：<br>- `Finish` / `Reset`：将 `gpuNewer_` 页拉回 `hostVram_` 并调 `cpu_->Sync(reason)`；<br>- `LocalToHost` / `DebugReadback`：强制完成当前 FBO→host 读回以保证立即可见；<br>- `Presentation`：仅推进/收割显示矩形 PBO 围栏，**不触发整块 4 MiB 读回** | 区分语义，把强同步限制在真正需要读回的 `reason` |
| 10 | `Present(const GSPresentationRequest &request)` | 1) `FlushPending()`；2) 从 `request` 解析显示源 `(fbp, fbw, psm, width, height)`；3) 若该显示矩形全部在 `hostNewer_` 且无 `gpuNewer_` 交集，直接 `cpu_->Present(request)`；4) 否则若启用 PBO 异步读回（见第 6 节）：向当前槽 PBO 发起仅覆盖显示矩形的 `glReadPixels` + `glFenceSync`，并尝试收割上一帧已完成 PBO 的 RGBA 像素直接拼装 `PresentationFrame`；若尚未就绪（首帧/模式切换），按配置选择回退上一帧缓存或同步等待该显示矩形 | 避免每帧 4 MiB 全量回拷；一期仍产出标准 RGBA `PresentationFrame` 交回 raylib |
| 11 | `ClearFramebuffer(const GSContext &context, uint32_t rgba)` | 1) `FlushPending()`；2) 若支持该 `context.frame.psm`（如 CT32/CT24）且 `fbmsk == 0`：直接在对应 FBO 上设 `glScissor` + `glClearColor` + `glClear(GL_COLOR_BUFFER_BIT)`，将该 scissor 对应页置 `gpuNewer_` 并清 `hostNewer_`；3) 否则（带部分 `fbmsk` 或不支持格式）：拉回交集页 → `cpu_->ClearFramebuffer(context, rgba)` → 仅按 scissor 页交集置 `hostNewer_` | 严格遵循 `FlushPending` 先行，保证与后续/前置图元顺序一致 |
| 12 | `ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)` | `BeginTransfer` 已将源页拉回 `hostVram_`；此处若仍有未拉回的传输源页先 `FlushPending()` + 拉回，再直接委托 `cpu_->ConsumeLocalToHostBytes(dst, maxBytes)` | 复用 `cpu_` 的 Local→Host 字节流打包与队列状态 |
| 13 | `ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const` | 若目标像素所在单页在 `gpuNewer_`（需内部状态加 `mutable` 锁检查），记录诊断计数；由于签名是 `const`，规范路径依赖前端先调 `Sync(DebugReadback)`/`Flush()`，随后委托 `cpu_->ReadVram(...)`；若 `gpuNewer_` 命中该页且允许同步，可在 `mutable` 成员下仅回读该页对应 FBO 区域 | 不改 `const` 纯虚签名；与 DX11 保持一致的读回边界 |
| 14 | `WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)` | 1) 若 `pending_` 引用该页先 `FlushPending()`；2) 若该页在 `gpuNewer_` 先拉回该单页；3) 调 `cpu_->WriteVram(...)`；4) 仅标记该单页为 `hostNewer_` | 精确单页标脏，零全帧污染 |
| 15 | `SnapshotVram(std::vector<uint8_t> &out) const` | 1) 加 `mtx_`；2) 若有 `gpuNewer_` 页（且前端未先调用 `Sync`），通过 `mutable` 状态先 `FlushPending()` 并拉回 `gpuNewer_` 到 `hostVram_`；3) 调 `cpu_->SnapshotVram(out)` | 保证快照反映最新 GPU 渲染结果，同时不改变 `const` 签名 |
| 16 | `GetTransferSnapshot() const` | 加 `mtx_`，直接委托 `cpu_->GetTransferSnapshot()` | 传输进度权威状态始终在 `cpu_` |

---

### 4. 合批与提交设计

#### 4.1 完整同态键 `GSGlBatchKey`（遵守 E2，杜绝同 Draw 混入两套 OM 状态）

任一字段变化即触发 `FlushPending()` 后开新批：

- **帧缓冲与裁剪**：`fbp`, `fbw`, `fpsm`, `fbmsk`, `scissor(x0, y0, x1, y1)`, `fba`, `scanmsk`
- **深度缓冲与测试**：`zbp`, `zpsm`, `zte`, `ztst`, `zmask`
- **Alpha 测试与目的 Alpha 测试**：`ate`, `atst`, `aref`, `afail`, `date`, `datm`, `pabe`
- **混合与颜色处理**：`abe`, `alphaA`, `alphaB`, `alphaC`, `alphaD`, `fix`, `fge`, `fogRGB`, `colclamp`, `dthe`, `dimx`
- **图元与采样模式**：`iip`（Gouraud/Flat）, `tme`, `fst`（UV/STQ）, `linearFilter`, `aa1`
- **纹理与 CLUT 配置**（仅当 `tme == true` 参与比较，关闭纹理时归零）：`tbp0`, `tbw`, `tpsm`, `tw`, `th`, `tcc`, `tfx`, `cbp`, `cpsm`, `csm`, `csa`, `clamp`, `texa(ta0, aem, ta1)`, `texCacheEpoch`

> **准入边界（遵守 E13 / E14）**：一期 `Fbo33` 默认只准入**已证明与 GL 硬件 OM/混合精确等价**的组合（例如 `CT32`/`CT24`、`fbmsk == 0` 或通道掩码可精确映射 `glColorMask`、`date == 0`、`pabe == 0`、`scanmsk == 0`、可映射到 `glBlendFuncSeparate`/`glBlendEquationSeparate` 的 `ALPHA` 组合）。对于 `GSZbufReg::zmask` 位极性（E14），在对照 `GSCpuBackend` 实测确认前，**所有开启深度写入或非 `ALWAYS` 深度测试的图元均默认保序回退 `cpu_`**，绝不用常数 `z=0` 冒充深度测试。

#### 4.2 顶点与常量累积（面向 UMA / HD4400 核显）

- **顶点结构 `GSGlVertex`（48 字节，16B 对齐）**：
  - `float pos[4]`：`x, y`（已减去 `xyoffset.ofx/ofy` 的像素坐标）、`z`（从 `double z` 规范化）、`q`
  - `float tex[2]`：`s, t`（若 `fst=true` 则填入 `u/16.0f, v/16.0f`）
  - `uint32_t rgba`（打包 `r,g,b,a`）
  - `uint32_t fogAndFlags`（`fog` 与图元辅助位）
  - `float pad[2]`（填充至 48B，确保 16B 对齐）
- **环形 VBO 安全论证（遵守 E7）**：
  - **容量与对齐**：默认 4 MiB（2 的幂，可配置 2–16 MiB），切分为 4 个 1 MiB 逻辑段（Segment 0..3）；每次写偏移向上对齐至 64B（≥ 16B 顶点对齐）。
  - **GL 3.3 Core 默认写入路径**：每个段绑定一个 `GLsync` 围栏；写入前若游标跨入新段且该段围栏未完成，调用 `glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, timeout)` 等待该段 GPU 读取结束，再用 `glMapBufferRange(GL_ARRAY_BUFFER, offset, bytes, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT)` 写入并 `glUnmapBuffer`。**绝不在每个 Draw 调用 `glBufferData(..., NULL)`（隐式 orphan）或每图元 `glBufferSubData`**。
  - **持久映射路径（可选，默认 OFF）**：仅当检测到 `GL_ARB_buffer_storage`（GL 4.4+ 或扩展）且 `PS2X_GL_PERSISTENT_RING=1` 时启用 `glBufferStorage(..., GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT)`，同样受 4 段 `GLsync` 保护，防止覆盖 GPU 尚未读取的顶点。
  - **上下文丢失处理**：`glMapBufferRange` 返回 `nullptr` 或 `glGetError()` 返回 `GL_OUT_OF_MEMORY` / `GL_CONTEXT_LOST` 时，立即触发 `OnContextLost()`，置粘性 `deviceLost_=true`，回退 `cpu_`。
- **常量传递（遵守 E8 / E9）**：
  - 批内所有顶点共享同一套 `GSGlBatchKey`，因此**每批仅提交一次 draw call（`glDrawArrays(GL_TRIANGLES, baseVertex, count)`）**，将 `GS_PRIM_SPRITE` 在 CPU 侧直接展开为 2 个三角形（6 顶点），合并进入同一批。
  - 批级状态通过**参数级去重后的 `glUniform*`** 设置（仅在相对上一批发生变化时调用对应的 `glUniform*`、`glViewport`、`glScissor`、`glBlendFuncSeparate`、`glColorMask`），**不**用巨型 std140 UBO 替代 uniform，也**不**做整条管线跳过 setter 的缓存（遵守 E8/E9）。

#### 4.3 冲刷边界与剔除

- **Scissor 剔除**：入批前计算图元 2D bbox 与 `GSScissorReg` 的交集；完全落在 scissor 之外的退化/不可见图元直接丢弃，不占顶点、不标脏页。
- **冲刷触发点**：
  1. `GSGlBatchKey` 任一字段变化；
  2. 当前批顶点数达到 `PS2X_GL_MAX_BATCH_VERTS`（默认 12,288 顶点 = 4,096 三角形）；
  3. 遇到必须回退 `cpu_` 的图元；
  4. 遇到影响 VRAM/同步的调用（`Flush`、`TextureFlush`、`LoadClut`、`BeginTransfer`、`UploadImage`、`ClearFramebuffer`、`Present`、`Sync`、`WriteVram`、`Reset`）；
  5. 仅在 `Image43`（UAV 式）路径下发生同批内写后读页冲突时拆批；**`Fbo33` 路径不因同 RT 内 bbox 重叠拆批**（遵守 E3，目标 avgBatch 15–50+）。

---

### 5. VRAM 承载与纹理读写设计

#### 5.1 双轨承载模型（规避读写冲突，遵守 E4）

PS2 VRAM 固定为 4 MiB（`4 * 1024 * 1024` 字节 = 512 个 8KB 页）。在 OpenGL 下严禁将同一资源同时作为写目标与只读采样源：

1. **只读 VRAM 纹理源（`vramTbo_` + `vramBuf_`）**：
   - 一个 4 MiB 的 `GL_TEXTURE_BUFFER`（格式 `GL_R32UI`，1M 个 `uint32_t`），用于片段着色器通过 `texelFetch(u_vramBuf, wordIndex).r` 按 PS2 地址 swizzle 精确采样。
   - **增量上传**：仅当新批 `tme == true` 且纹理采样页集（由 `tbp0, tbw, psm, tw, th` 算出的真实页集）与 `hostNewer_` 有交集时，按**连续脏页区间**调用 `glBufferSubData(GL_TEXTURE_BUFFER, pageStart * 8192, pageCount * 8192, hostVram_ + pageStart * 8192)`，绝不每次上传整块 4 MiB。
2. **渲染目标写路径（默认 `Fbo33` vs 可选 `Image43`）**：
   - **`Fbo33`（GL 3.3 Core 默认基线，适配 HD4400）**：
     - 维护按 `(fbp, fbw, fpsm)` 索引的离屏 FBO 缓存（LRU 上限默认 8 个，每个附着一张 `GL_RGBA8` 纹理，尺寸 `fbw * 64` × 实际需要高度）。
     - 绘制前：若目标 RT 页集存在 `hostNewer_` 脏页，将这部分页从 `hostVram_` 解码为 RGBA8 上传至 FBO 纹理对应区域，清 `hostNewer_`。
     - 绘制后：将当前批真实 bbox 覆盖的页置入 `gpuNewer_`。
     - **Render-to-Texture 写后读规避**：若后续纹理批的采样页集与某个 FBO 的 `gpuNewer_` 相交（或此前发生过 `TextureFlush()`），先将该 FBO 脏页区域编码/回拷至 `vramBuf_`（或经 `hostVram_` 同步），再绑定 `vramTbo_` 采样，彻底隔离读写资源。
   - **`Image43`（GL 4.2+ / `GL_ARB_shader_image_load_store`，默认 OFF）**：
     - 仅当驱动支持 GL 4.3+ 且用户显式开启 `PS2X_GL_PATH=image43` 时启用；使用 `layout(r32ui) uniform uimageBuffer u_vramImg` 直接读写 VRAM 页，并在批间依赖处插入 `glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT)`；此路径保留 bbox/页冲突拆批。
     - 若检测到 `GL_NV_texture_barrier` / `GL_ARB_texture_barrier`，仅作可选标记记录，一期不依赖其实现无拆分自采样。

#### 5.2 像素格式与 CLUT 采样口径

- **CLUT 槽**：维护一张 `256 × 1` 的 `GL_RGBA8` 纹理 `clutTex_`，在 `LoadClut()` 更新 CPU 权威 CLUT 后置脏，下一次 `tme == true` 且 `psm` 为索引格式（`T8`/`T4`/`T8H`/`T4HL`/`T4HH`）时上传 1 KiB。
- **采样支持矩阵**：
  - `GS_PSM_CT32` (0)、`GS_PSM_CT24` (1)：从 `vramTbo_` 按 CT32 块/列/像素寻址读取 32-bit texel（CT24 依据 `GSTexaReg` 的 `ta0`/`aem` 补 Alpha）。
  - `GS_PSM_CT16` (2)、`GS_PSM_CT16S` (10)：读取 16-bit texel 扩展至 RGBA8，依据 `ta0`/`ta1`/`aem` 计算 Alpha。
  - `GS_PSM_T8` (19)、`GS_PSM_T4` (20)、`GS_PSM_T8H` (27)、`GS_PSM_T4HL` (36)、`GS_PSM_T4HH` (44)：从 `vramTbo_` 按对应 PSM 寻址取 8-bit/4-bit 索引，再查 `clutTex_`。
  - 任何未实现/未验证的 PSM 组合在 `EvaluateGlBatch()` 中直接拒绝并保序回退 `cpu_`。

---

### 6. Present 与异步 Readback 设计

#### 6.1 显示矩形计算（严格基于 `GSPresentationRequest`）

按与现有前端一致的优先级解析待显示源：
1. 若 `request.hasPreferredSource` 为真：使用 `request.preferredSource`（`fbp`, `fbw`, `psm`），尺寸由 `display1`/`display2` 有效矩形（`DW`/`DH` + `MAGH`/`MAGV`）与 `fbw * 64` 推导。
2. 否则解析 `pmode` 的 `EN1`/`EN2` 位，取启用的 `dispfb1`/`display1`（或 `dispfb2`/`display2`）中的 `FBP`/`FBW`/`PSM` 与显示宽高；若未启用则回退 `request.contextFrames[0]`。
3. 最终得到精确显示矩形 `(x=0, y=0, w=displayW, h=displayH)`（典型 512×448 / 640×448，约 0.9–1.1 MiB RGBA，而非整块 4 MiB VRAM）。

#### 6.2 双 PBO 轮换 + `GL_SYNC_FENCE` 异步读回模型

```
Frame N:
  1. 绑定显示 FBO 为 GL_READ_FRAMEBUFFER
  2. 绑定 PBO[cur] (GL_PIXEL_PACK_BUFFER)，发起 glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, 0)
     （非阻塞 DMA 排入驱动队列）
  3. 写入 fence[cur] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); glFlush();
  4. 检查上一槽 PBO[prev] 的 fence[prev]：
     - 若 glClientWaitSync(..., 0) == GL_ALREADY_SIGNALED / GL_CONDITION_SATISFIED：
       glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, w*h*4, GL_MAP_READ_BIT) 拷出至 PresentationFrame::pixels，
       释放 fence[prev]，更新 lastPresentedFrame_
     - 若尚未就绪且允许非阻塞复用（PS2X_GL_PBO_NONBLOCK=1）：返回 lastPresentedFrame_（零停顿）
     - 若为首帧 / 分辨率变化 / PS2X_GL_PBO_NONBLOCK=0：短暂等待 fence[cur] 完成并返回当帧
  5. cur ^= 1
```

#### 6.3 何时回拷 VRAM 与一期输出归属

- **一期 `PresentationFrame` 输出**：
  - 当显示源 FBO 覆盖了整个显示区且无 CPU 未同步的 `hostNewer_` 交集时，直接由 GL 双 PBO 产出 RGBA `PresentationFrame` 交回 raylib（**零 CPU swizzle 解码、零 4 MiB 回拷**）。
  - 若当帧存在大量 CPU 回退图元（`hostNewer_` 与显示区相交，或本帧完全走 `cpu_`），则将 `gpuNewer_` 与显示区的交集页拉回 `hostVram_` 后，仍由 `cpu_->Present(request)` 产出 `PresentationFrame` 交回 raylib，保证混合渲染帧画面严格正确。
- **整块或大范围 VRAM 回拷仅发生在**：`Sync(GSSyncReason::Finish / LocalToHost / DebugReadback)`、`SnapshotVram()`、以及跨区域 CPU 回退时（且仅拉回 `gpuNewer_` 与目标页集的交集，不无脑拉 4 MiB）。

---

### 7. 环境变量与诊断开关完整清单

所有环境变量在 `LoadGSGlConfigFromEnv()`（`Initialize` 时）一次性解析，**热路径只读 `bool` / 整型字段，禁止字符串扫描**（遵守 E10）。所有诊断输出统一前缀 `[GS-GL] `。

| 环境变量名 | 取值 / 类型 | 默认值 | Clamp / 合法范围 | 解析时机与行为说明 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_GS_BACKEND` | `cpu` \| `dx11` \| `gl` | `cpu` | 未知值回退 `cpu` | 工厂创建时；默认 OFF |
| `PS2X_GS_GL` / `PS2X_GL` | `0` \| `1` | `0` | 仅 `PS2X_GS_BACKEND` 未设时生效 | 工厂创建时；兼容别名 |
| `PS2X_GL_PATH` | `auto` \| `fbo33` \| `image43` | `fbo33` | 未知值回退 `fbo33` | `Initialize`；`image43` 未验默认 OFF，硬件不支持 4.2+ 时自动降级 `fbo33` |
| `PS2X_GL_PBO_READBACK` | `0` \| `1` | `1` | 布尔 | `Initialize`；`1` 启用双 PBO 异步显示矩形读回，`0` 退回同步读回用于对比排障 |
| `PS2X_GL_PBO_NONBLOCK` | `0` \| `1` | `0` | 布尔 | `Initialize`；**未验默认 OFF**；`1` 允许上一帧 PBO 未就绪时复用旧帧避免等待 |
| `PS2X_GL_PERSISTENT_RING` | `0` \| `1` | `0` | 布尔 | `Initialize`；**未验默认 OFF**；仅支持 `GL_ARB_buffer_storage` 时生效 |
| `PS2X_GL_RING_MB` | 整数 (MiB) | `4` | `[2, 16]`，向上取 2 的幂 | `Initialize`；环形 VBO 总容量 |
| `PS2X_GL_MAX_BATCH_VERTS` | 整数 | `12288` | `[300, 65532]`（向下取 3 的倍数） | `Initialize`；单批最大顶点数 |
| `PS2X_GL_ENABLE_DEPTH` | `0` \| `1` | `0` | 布尔 | `Initialize`；**未验默认 OFF**（等待核实 E14 `zmask` 极性后方允许开启） |
| `PS2X_GL_SHADER_DIR` | 目录路径 | 空（内嵌） | 空则使用内嵌 GLSL | `Initialize`；调试外置覆盖 GLSL 用 |
| `PS2X_GL_DIAG` | `0` \| `1` | `0` | 布尔 | `Initialize`；**默认 OFF**；开启后每 N 帧打印一次 `avgBatch`、准入率、拒绝理由直方图、PBO 等待次数 |
| `PS2X_GL_DIAG_INTERVAL` | 整数（帧） | `120` | `[10, 3600]` | `Initialize`；仅 `PS2X_GL_DIAG=1` 时有效 |
| `PS2X_GL_FAIL_TEST` | `none` \| `context` \| `shaders` \| `runtime_loss` | `none` | 精确匹配 | 探测钩子：`context` 在 WGL 创建前强制失败；`shaders` 在着色器编译阶段强制失败；`runtime_loss` 在首次 `FlushPending` 时模拟 `GL_CONTEXT_LOST`，验证粘性回退 `cpu_` 不崩 |

---

### 8. 对接点与真实接口差距清单

#### 8.1 直接实现与非虚辅助方法

- **16 个纯虚方法**：`GSGlBackend` 100% 原样实现 `gs_backend.h` 的 16 个纯虚方法与虚析构函数，**不修改、不新增任何纯虚方法**。
- **非虚辅助方法**（仅 `GSGlBackend` 自身公有）：
  - `bool IsHardwareActive() const noexcept;`
  - `uint32_t GetActiveGlVersionPacked() const noexcept;`（如 `330` / `430`）
  - `void SetCpuRasterThreads(uint32_t threads);`（透传给内部 `cpu_`，与 DX11 侧习惯对齐）
  - `void SetDisplayRegisters(const GSDisplayRegisters *regs);`（若 `gs_frontend.cpp` 的 `BindDisplayRegistersIfSupported` 需要绑定显示寄存器指针；具体 `GSDisplayRegisters` 类型名以仓库实际声明为准）

#### 8.2 真实接口与本设计的差距

1. **缺少批量图元提交接口**：当前 `gs_backend.h` 只有单图元 `Submit(const GSPrimitiveBatch &batch)`（`vertices[3]`），没有批量 `SubmitRun`；因此合批必须在 `GSGlBackend::Submit()` 内部按状态键实时累积，每次 `Submit()` 会有一层锁与键比较开销（通过单线程快路径或紧凑 `GSGlBatchKey` 控制开销）。
2. **`ReadVram` 与 `SnapshotVram` 的 `const` 限定**：这两个纯虚方法是 `const`，而从 GPU 拉回脏页需要执行 GL 命令并更新 `gpuNewer_`；实现上需将 `mtx_` 与 `vram_` 同步状态声明为 `mutable`，同时依赖前端在快照/读回前调用 `Sync()`。
3. **`Present` 仍经由 CPU 内存 `PresentationFrame::pixels` 交回 raylib**：当前 `PresentationFrame` 只承载 `std::vector<uint8_t> pixels`，尚无零拷贝纹理句柄（如 GL texture ID / DXGI shared handle）传递路径；因此一期即使采用双 PBO 异步读回，仍存在一次 PBO→`pixels`→raylib 纹理上传的拷贝。
4. **前端异步 GS 线程覆盖点**：资料中未见 `ps2_runtime.cpp` 完整源码，若仓库内存在异步 GS 覆盖逻辑直接构造 `GSCpuBackend`（而非走 `CreateDefaultRasterBackend`），则需在后续轮次核实是否需要一并走工厂（否则异步模式下 `PS2X_GS_BACKEND=gl` 不会生效）。

---

### 9. 未验证 / 风险（需实测项）

1. **离屏隐藏窗口 WGL 上下文与 raylib 5.5（GLFW/WGL）共存及跨线程 `wglMakeCurrent`**：
   - *风险*：若 `GS` 的 `Submit`/`Flush` 运行在异步 GS 线程，而 `Present` 运行在主渲染线程，跨线程频繁 `wglMakeCurrent(hdc, hglrc)` / `wglMakeCurrent(nullptr, nullptr)` 在 Intel HD4400 驱动上可能引发显著开销或隐式管线冲刷。
   - *实测条件*：在 Windows + HD4400 真机下实测同线程 vs 跨线程 `wglMakeCurrent` 耗时，确认是否需要把 GL 命令收敛到单一专属 GL 线程（与 `GSCpuBackend` 异步线程解耦）。
2. **Intel HD4400（Gen7.5）驱动的 GL 版本与双 PBO 异步行为**：
   - *风险*：参考机 HD4400 实际可能仅报 GL 3.3 Core（无 `ARB_buffer_storage` 与 `ARB_shader_image_load_store`），且老旧核显驱动上 `glReadPixels` 到 PBO 在某些格式（如 `GL_RGBA` vs `GL_BGRA`）下可能触发 CPU 侧格式转换或隐式同步。
   - *实测条件*：在 HD4400 真机对比 `GL_RGBA` 与 `GL_BGRA` 的 PBO 读回延迟，并以 `guest_flip_hz` 的 p95/p99 与最长慢帧（而非平均 FPS）验收（遵守 E16）。
3. **`GSZbufReg::zmask` 位极性（遵守 E14）**：
   - *风险*：`gs_dx11_eval.cpp` 当前判据与上游证据文件位约定相反，资料中未见 `GSCpuBackend` 对 `zmask` 的逐字实现。
   - *实测条件*：在下一轮落地 `gs_gl_eval.cpp` 前，必须对照仓库内 `GSCpuBackend` 源码核实 `zmask == true` 究竟代表“禁止写入深度”还是“允许写入深度”；核实前 `PS2X_GL_ENABLE_DEPTH` 保持默认 `0`。
4. **PS2 纹理 Swizzle 与 Render-to-Texture 写后读开销**：
   - *风险*：`Fbo33` 路径中 FBO 纹理采用线性布局，而 `vramTbo_` 承载 PS2 块/列/像素 swizzle 布局；频繁发生 FBO 写入后又被当作纹理采样（如后处理、阴影/反射贴图）时，FBO→swizzle→`vramTbo_` 的回写路径可能成为瓶颈。
   - *实测条件*：在真实重编译游戏场景下统计 `TextureFlush` 后的回写次数与耗时，决定二期是否增加线性 FBO 纹理直接采样快路径（绕过 swizzle 往返）。
5. **raylib 5.5 窗口/上下文创建顺序与工厂参数类型**：
   - *风险*：资料中未见 `gs_frontend.cpp` 与 `ps2_runtime.cpp` 全文，`CreateDefaultRasterBackend(regs)` 中 `regs` 的精确类型名与 `BindDisplayRegistersIfSupported` 签名需自行验证。
   - *实测条件*：落盘补丁前核对 `ps2xRuntime/src/lib/gs/gs_frontend.cpp` 实际声明，确保编译期零类型不匹配。

下一步如需进入源码落盘阶段，建议按依赖顺序分批生成：① `gs_gl_config` + `gs_gl_loader` + `gs_gl_context`；② `gs_gl_regs` + `gs_gl_pages` + `gs_gl_eval`；③ `gs_gl_ring` + `gs_gl_vram` + `gs_gl_shaders`；④ `gs_gl_backend` + CMake/工厂接线。需要我先从哪一批开始出完整文件？
WebChannel 会话已建立并关闭 (SID=S-gqrI...-gaw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_57cd2fe990a92850 responseId=rc_a7a2bea3cbea0188
生成遥测: 出 9.4K tok · 解码 16.3 t/s (峰值 482) · 端到端 14.3 t/s · 首字 45.0s · 总 649.5s

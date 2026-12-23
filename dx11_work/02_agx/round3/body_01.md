# 本轮交付：OpenGL 3.3 Core GS 光栅后端 —— 总体架构 / 文件清单 / 接口映射 / 环境变量 / 设计取舍

后续轮次我会按文件追要完整源码；本轮先把架构、类关系、16 个纯虚方法职责映射、环境变量与边界取舍定下来。设计中涉及的类名、方法签名、成员变量、常量、环境变量名必须与第 A/B 节真实接口一致，不得臆造。

## 1. 目标与硬约束（用户原话落点，请逐条落实）

面向**统一内存架构（核显 / 无独显）**：尽量共享系统内存带宽，不要每图元上传/回拷；顶点与常量累积进一块可增长的 VBO / 持久映射缓冲（`glBufferData` 一次，或 persistent coherent mapping），按状态（fbp/fbw/psm/scissor/zbuf/blend/tex）分组，一帧内把大量图元合并成极少 draw call（合批，尽量减少驱动提交次数）；避免 `glFinish` / `glReadPixels` 同步点。

- Present 只读回被显示的矩形（由 fbp/fbw/psm/display 尺寸算出的显示区），用 **PBO 异步 readback**（双 PBO 轮换 + fence sync，延迟取上一帧），不要每帧整块 4 MiB 回拷。
- VRAM 用一份 GL buffer/texture（或 `GL_TEXTURE_BUFFER` + `texelFetch`）承载；纹理采样与写入（FBO / image load-store 或 shader 内写）不要冲突。`ARB_shader_image_load_store`（GL 4.2+ 核心等价物）可用则用 `imageStore`，否则用离屏 FBO 光栅化 + blit 回纹理；3.3 Core 基线要给出可行降级路径。
- 必须严格适配真实 `gs_backend.h` 的 16 个纯虚方法；可加实现类自己的公有方法，但接口由 `GSRasterBackend` 派生。
- 初始化失败（无 GL3.3 上下文 / 只有 Microsoft GDI Generic OpenGL 1.1 / 无 WGL 扩展）必须干净回退 `GSCpuBackend`：全部委托 `cpu_`，不得崩。
- 与 DX11 一样默认 OFF：env `PS2X_GS_BACKEND=gl` 才启用；支持 `PS2X_GL_*` 诊断 env。
- C++20，Windows 下 WGL 上下文（若不能直接复用 raylib 已创建的 GL 上下文，给出离屏隐藏窗口 + `wglCreateContextAttribsARB` 的可行方案并标注未验证）；单文件 ≤ 约 800 行，可拆多文件；不依赖外部库（GL 1.1 经 `wglGetProcAddress` 手写必要函数指针）。

## 2. 请给出的设计内容

1. **完整文件清单**：建议路径 `ps2xRuntime/include/runtime/gs/gl/...` 与 `ps2xRuntime/src/lib/gs/gl/...`，每个文件职责、相互依赖；列出 CMake 补丁（`PS2X_ENABLE_OPENGL` 选项、WIN32 链接 `opengl32`、GLSL 拷贝或内嵌字符串）与 `gs_frontend.cpp` 工厂接线补丁，env 取值 `PS2X_GS_BACKEND=cpu|dx11|gl` 的解析与回退顺序。
2. **总体架构**：类关系（`GSGlBackend final : public GSRasterBackend`，包装一个 `GSCpuBackend` 做回退；GL 设备/上下文、VRAM 簿记、合批缓冲环、着色器/状态缓存、CLUT 槽组织）；与 DX11 后端的异同；与 `GS` 前端接线方式（`setRasterBackend` 分支、环境变量选择、失败回退）。
3. **16 个纯虚方法逐个职责映射**：每个方法在 GL 后端内的职责、调用顺序、先 flush 待批还是先判准入、回退条件（哪些直接转 `cpu_->...`）、与 CPU 路径的顺序语义保证。
4. **合批与提交设计**：状态分组键（哪些寄存器位域进入同态键）、顶点/常量缓冲累积方式（持久映射 vs DISCARD 重传）、批满/状态切换/VRAM 影响调用时的冲刷边界、bbox 相交与 scissor 掩码剔除、draw call 合并粒度（批量顶点 / instanced），以及在 HD4400 这类 Gen7.5 核显上的可行性与降级。
5. **VRAM 承载与纹理读写设计**：一份 buffer/texture 如何同时供光栅写入与纹理采样；imageStore 路径与 FBO+blit 路径各自的适用条件；CLUT 与 CT32/CT24/CT16/CT16S/T8/T4 的采样口径；写入与采样冲突的规避（读上一帧 / 分离副本 / 屏障）。
6. **Present 与异步 readback 设计**：双 PBO 轮换 + `GL_SYNC_FENCE` 的帧延迟模型；显示矩形如何从 `GSPresentationRequest`（dispfb1/display1、preferredSource、contextFrames）算出；何时才需要整块 VRAM 回拷（CPU 回退图元 / ReadVram / Snapshot 时）；一期是否仍由被包裹 CPU 后端产出 `PresentationFrame` RGBA 交回 raylib。
7. **环境变量 / 诊断开关完整清单**：名称、默认值、clamp 范围、解析时机、诊断输出前缀；明确哪些未验路径默认 OFF；`PS2X_GL_FAIL_TEST=context|shaders` 一类探测钩子的行为。
8. **对接点与差距清单**：哪些方法直接实现 16 个纯虚；任何需要的接口扩展（优先非虚辅助方法 / 工厂返回值 / 后端能力探测，不动纯虚签名）；列出真实接口与本设计之间的差距。

## 3. 硬性约束（复述确认）

- 完整可编译落地；本轮设计中的签名/常量/环境变量必须能落到第 A/B 节真实接口。
- GL 编译默认 OFF（CMake option `PS2X_ENABLE_OPENGL` 默认 OFF，仅 WIN32 编 GL 源）；未验证路径默认 OFF。
- 上下文/扩展/着色器编译失败 → 自动完整回退 `GSCpuBackend`，不静默错渲染；设备丢失粘性标记并回退 CPU。
- 禁止按单个游戏硬编码 hack；不改纯虚方法签名；不破坏现有 CPU 路径；存档/输入/渲染/ABI 不变。
- 不确定的实现细节单列「未验证 / 风险」小节，标注需要实测的条件；不要编造实测结果、FPS 或文件变更。

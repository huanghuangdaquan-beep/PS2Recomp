# 本轮交付：GL 设备 / 上下文创建与能力分级（文件级完整代码）

承接 `gs_gl_backend.h`。本轮产出 GL 设备与上下文子系统的完整源码（建议 `ps2xRuntime/src/lib/gs/gl/gs_gl_device.cpp/.h`），其余后端文件留后续轮次。

## 必须覆盖

1. **WGL 上下文创建（Windows）**：
   - 优先复用 raylib 已创建的 GL 上下文；若不能确定复用安全（跨线程/句柄所有权），给出离屏隐藏窗口 + `wglCreateContextAttribsARB` 的可行方案，并在注释与「未验证 / 风险」里标注"未实测"。
   - 上下文属性逐级尝试：GL 4.6 core → 4.5 → 4.3 core；拿不到硬件渲染器（Microsoft GDI Generic OpenGL 1.1 之类）立即判失败，回退 `GSCpuBackend`。
   - 检查扩展：`WGL_ARB_create_context`、`WGL_EXT_framebuffer_sRGB`（可选）；`ARB_shader_image_load_store`/`GL 4.2` imageStore 可用性探测；`glBufferStorage`/persistent coherent map（GL 4.4）探测，不可用退回 `BufferSubData`。
2. **不依赖外部 GL 库**：只链接 `opengl32`；GL 1.1 入口直接用，其余入口用 `wglGetProcAddress` 手写函数指针（给出必要指针表与 `glPointer` 解析函数）。不要引入 glad/GLEW。
3. **能力分级结构**：返回一个能力位/版本结构（context major/minor、是否支持 imageStore、是否支持 persistent coherent map、是否 sRGB、是否硬件渲染器），供后端着色器路径与缓冲路径选择；能力探测失败必须保守降级。
4. **线程与生命周期**：上下文归属线程；初始化失败/设备丢失时的清理顺序；销毁前先切 CPU 后端并排空队列（对照第 E.11/E.12 纪律）；不得在持锁时 join。
5. **回退边界**：上下文创建、扩展加载、首版着色器编译任一失败 → 置粘性 `glReady_=false`，后续所有方法委托 `cpu_`；不得崩、不得留半初始化 GL 对象泄漏。
6. 诊断 env（默认关，热路径只读 bool）：上下文/扩展探测结果、能力位输出；开关名建议 `PS2X_GL_DEBUG`、`PS2X_GL_FAIL_TEST=context|shaders`（行为要写清）。

## 约束复述

- C++20 / MSVC；单文件 ≤ 约 800 行，超出可拆多文件；不发明纯虚接口；不破坏 CPU 路径；新后端默认 OFF。
- 不确定的 Windows 上下文细节、未实测的复用路径，单列「未验证 / 风险」；不要编造编译/运行结果或 FPS。
- 每个文件以 `=== FILE: <相对路径> ===` 开头；代码块内不要省略，不要写 `...`/`TODO` 占位。

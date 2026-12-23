# 本轮交付：OpenGL 后端构建接线补丁（CMakeLists.txt + gs_frontend.cpp 工厂接线 + env 解析）

前面轮次已给 GL 后端各文件。本轮只给**可落地的构建与前端接线补丁**：完整替换文件或逐文件 diff 均可，路径对照现有仓库。

## 必须覆盖

1. **CMake 选项**：`option(PS2X_ENABLE_OPENGL "Build experimental OpenGL GS raster backend" OFF)`；仅 WIN32 编译 GL 源；链接 `opengl32`；与现有 `PS2X_ENABLE_DX11` 并列，不破坏 DX11 ON/OFF 双配置构建；发布编译基线 `x86-64-v2`，AVX2 显式 opt-in（第 E.15），禁止 `-march=native`。
2. **GLSL 处理**：要么内嵌为字符串（推荐，避免运行时找文件），要么 POST_BUILD 拷贝 GLSL 到 exe 旁 `shaders/`；两种方案的取舍写清；资源路径口径与 DX11 HLSL 现有安排对齐。
3. **前端工厂接线**：`ps2xRuntime/src/lib/gs/gs_frontend.cpp` 内匿名命名空间 `CreateDefaultRasterBackend(regs)` / `BindDisplayRegistersIfSupported(...)` 分支；`CreateGSRasterBackendFromEnv(displayRegs)`（现位于 `gs_dx11_backend.cpp` 末尾）增加 `gl` 取值解析；env 优先级与回退顺序写清：
   - `PS2X_GS_BACKEND=cpu|dx11|gl`；别名兼容现有 `PS2X_GS_DX11=1` / `PS2X_DX11=1`；
   - env 未设 → `GSCpuBackend`；GL 初始化失败（无 GL3.3 上下文 / GDI Generic 1.1 / 无 WGL 扩展）→ 干净回退 `GSCpuBackend`，不崩。
4. **诊断 env 清单**：`PS2X_GL_DEBUG`、`PS2X_GL_FAIL_TEST=context|shaders` 等；名称、默认值、解析时机、诊断前缀；默认关，热路径只读 bool（第 E.10）。
5. **接线边界**：不改动纯虚接口；不改存档/输入/渲染 ABI；不删除已有功能；新路径默认 OFF，回滚方式为不设环境变量。
6. 给出补丁涉及的文件清单与每个文件是"完整替换"还是"局部 diff"；未编译/未运行验证的点标「待实测」。

## 约束复述

- C++20 / MSVC；代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不确定项单列「未验证 / 风险」，不编造实测结果或 FPS。

# 本轮交付：OpenGL 后端公有头文件 `ps2xRuntime/include/runtime/gs/gl/gs_gl_backend.h`

沿用上一轮设计结论。本轮只产出这个头文件（完整可落盘），不要给 .cpp 实现。

## 要求

1. 命名空间/类：`class GSGlBackend final : public GSRasterBackend`（与 DX11 后端同名风格，放在 `ps2xRuntime/include/runtime/gs/gl/`）。`#include` 只引 `runtime/gs/gs_types.h` 与必要的 GL 头（若不引 GL 头，用前向声明/句柄类型）。
2. **完整复现 16 个纯虚方法签名**（与第 A 节逐字一致）：`Initialize / Reset / Submit / LoadClut / BeginTransfer / UploadImage / Flush / TextureFlush / Sync / Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot`；方法体在头文件里只写 `= 0` 或声明（派生类覆盖）。
3. 实现类自己的公有辅助方法可以加（如状态查询、诊断计数、设备就绪探测），但**不得新增纯虚接口**。
4. 私有成员按职责分组并给注释：
   - 被包裹的 CPU 回退后端：`std::unique_ptr<GSCpuBackend> cpu_`（初始化失败/设备丢失时全部委托它）；
   - GL 设备/上下文、VRAM 簿记、合批缓冲环、着色器/状态缓存、CLUT 槽（命名与第 C 节 DX11 结构对应即可）；
   - 粘性状态：`bool glReady_`、设备丢失标记、诊断 env 解析结果；
   - 诊断计数：GPU 接收图元数、回退图元数、按拒绝理由的计数容器（具体类型在下一轮确定，头文件先给声明）。
5. 头文件内加 `// 能力分级：GL 4.6→4.3 逐级尝试；GLSL 430；无硬件渲染器回退 CPU` 等注释；标注哪些成员对应"未验证路径"。
6. 防护宏：`#pragma once`；Windows 下不暴露 `wglCreateContextAttribsARB` 等外部符号到头文件；不依赖 glad/GLEW。
7. 同目录可附一个极简 `gs_gl_config.h`（env 解析结果结构 + 诊断开关默认关），若给出则一并按 `=== FILE:` 分块。

## 约束复述

- 不发明新的纯虚方法；不修改既有接口签名；C++20；新后端默认 OFF（env `PS2X_GS_BACKEND=gl` 才启用）；诊断开关默认关；未编译/未运行验证的点在头文件注释或文件外说明里标"待实测"，不要编造实测结果。
- 不要写 `...`/`TODO`/占位实现；本轮只交付头文件，.cpp 留给后续轮次。

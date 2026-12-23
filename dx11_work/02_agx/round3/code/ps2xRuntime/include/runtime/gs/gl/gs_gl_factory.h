#pragma once

#include "runtime/gs/gs_backend.h"

#include <memory>

// 解析环境变量（PS2X_GS_BACKEND=gl|opengl，或在 PS2X_GS_BACKEND 未设时兼容 PS2X_GS_GL=1 / PS2X_GL=1）。
// 默认 OFF：未设置环境变量时返回 false。
bool ShouldSelectGSGlBackendFromEnv();

// 创建 GL 后端（或未启用时返回 GSCpuBackend）。
// 若运行期无可用 GL 3.3+ 硬件上下文、仅存在 Microsoft GDI Generic 1.1、无 WGL 扩展或着色器编译失败，
// GSGlBackend::Initialize() 内部会粘性切回被包裹的 GSCpuBackend，不返回空指针且不崩溃。
std::unique_ptr<GSRasterBackend> CreateGSGlBackendFromEnv();
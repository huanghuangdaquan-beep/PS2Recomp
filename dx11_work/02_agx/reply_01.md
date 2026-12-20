生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Designing a D3D11 graphics backend for PS2 emulation
[Agent 状态] 规划 DX11 GS 光栅后端架构与接口设计
[思考] 规划您系统的架构与接口设计
WebChannel 会话已建立并关闭 (SID=Wwbum3...IdnA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_a40acf4807941879 responseId=rc_3b645c3266d87afc
模型输出:
以下为基于上游 PS2Recomp（`HEAD a25c97a`）真实代码接口设计的 **Windows DX11 GS 光栅后端**一期架构与接口规范。所有新增类型、文件与辅助函数均标注 **【新增】**，不修改 `GSRasterBackend` 既有 17 个虚函数签名，不引入上游不存在的 SDL/Vulkan 符号。

---

## 1. 完整文件清单与依赖关系

所有新增文件位于 `ps2xRuntime/include/runtime/gs/dx11/`（头文件）与 `ps2xRuntime/src/lib/gs/dx11/`（实现文件）；公有入口头文件 `gs_dx11_backend.h` 采用 PImpl 隔离 `<d3d11.h>` / `<dxgi.h>` / `<windows.h>`，防止再次与 raylib 5.5 产生 Win32 符号冲突。

### 1.1 新增文件清单

| 路径（相对 `ps2xRuntime/`） | 职责 | 主要依赖 |
|---|---|---|
| `include/runtime/gs/dx11/gs_dx11_config.h` **【新增】** | 环境变量配置结构 `GSDx11Config`、clamp 解析、诊断前缀与编译期开关 | `<cstdint>`, `<string>` |
| `include/runtime/gs/dx11/gs_dx11_regs.h` **【新增】** | PS2 GS 打包 `uint64_t` 寄存器（`TEST`/`ALPHA`/`FBA`/`CLAMP`/`TEX1`/`DTHE`/`COLCLAMP`/`SCANMSK`）位域解码器 | `runtime/gs/gs_types.h` |
| `include/runtime/gs/dx11/gs_dx11_pages.h` **【新增】** | 4 MiB VRAM 的 8 KB 页粒度位图 `GSDx11PageSet`（512 页 = `uint64_t[8]`）与地址/页区间映射 | `runtime/gs/gs_types.h` |
| `include/runtime/gs/dx11/gs_dx11_eval.h` **【新增】** | 准入谓词 `hwEvaluate`、`GSDx11RejectReason`（`HW_R_*`）、批级一致性校验、混合/深度映射表 | `gs_types.h`, `gs_dx11_regs.h`, `gs_dx11_pages.h`, `gs_dx11_config.h` |
| `include/runtime/gs/dx11/gs_dx11_perf_ladder.h` **【新增】** | 可选 Header-only 工作点阶梯状态机（6 档缩放、死区/冷却/锁定、NaN 防护） | `<cstdint>`, `<cmath>` |
| `include/runtime/gs/dx11/gs_dx11_backend.h` **【新增】** | 公有后端声明 `GSDx11Backend final : public GSRasterBackend`（PImpl，无 Win32 头污染）及工厂函数 | `runtime/gs/gs_backend.h`, `gs_dx11_config.h` |
| `src/lib/gs/dx11/gs_dx11_device.h` **【新增】** | 内部私有头：D3D11 设备/上下文封装、特性探测（FL11.0/11.1、NO_OVERWRITE、DualSource）、粘性 `deviceLost_` | `<d3d11_1.h>`, `<dxgi1_2.h>`, `<wrl/client.h>` |
| `src/lib/gs/dx11/gs_dx11_device.cpp` **【新增】** | 设备创建、能力探测、错误检查预算制、`PS2X_GS_FAIL_TEST=context` 注入、设备丢失标记 | `gs_dx11_device.h`, `gs_dx11_config.h` |
| `src/lib/gs/dx11/gs_dx11_ring.h` **【新增】** | 内部私有头：动态缓冲环 `GSDx11DynamicRing`（16B 对齐、一期保守每帧 `DISCARD`）与 CLUT 槽环 `GSDx11ClutRing` | `gs_dx11_device.h`, `gs_types.h` |
| `src/lib/gs/dx11/gs_dx11_ring.cpp` **【新增】** | 动态缓冲分配/映射、CLUT 256 项槽位管理、TEX0/TEXCLUT 重载备忘录 | `gs_dx11_ring.h` |
| `src/lib/gs/dx11/gs_dx11_shaders.h` **【新增】** | 内部私有头：SM5.0 HLSL 着色器缓存与 cbuffer 结构体（16B 对齐，`uint4[4]` 布局） | `gs_dx11_device.h` |
| `src/lib/gs/dx11/gs_dx11_shaders.cpp` **【新增】** | 分段 HLSL 源码（单段 <24 KB）、D3DCompile、双单精度 Z（`ds`）、16-bit 原子 RMW、`PS2X_GS_FAIL_TEST=shaders` 注入 | `gs_dx11_shaders.h` |
| `src/lib/gs/dx11/gs_dx11_vram.h` **【新增】** | 内部私有头：GPU `vramBuf`（`RWStructuredBuffer<uint>`）+ Staging 缓冲、`pushGpu()`/`pullGpu()`、UAV 解绑与懒重绑 | `gs_dx11_device.h`, `gs_dx11_pages.h` |
| `src/lib/gs/dx11/gs_dx11_vram.cpp` **【新增】** | 按 8 KB 脏页区间 `UpdateSubresource` / `CopySubresourceRegion` 同步实现 | `gs_dx11_vram.h` |
| `src/lib/gs/dx11/gs_dx11_config.cpp` **【新增】** | 环境变量读取、clamp、诊断日志聚合输出（`[gsq2]`/`[wait]`/`[dx11cmp]`/`[prof]`） | `gs_dx11_config.h` |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` **【新增】** | `hwEvaluate`、批级二次校验、PS2 混合/深度状态到 D3D11 枚举映射 | `gs_dx11_eval.h` |
| `src/lib/gs/dx11/gs_dx11_backend.cpp` **【新增】** | `GSDx11Backend` 完整实现（17 虚函数、包装 `GSCpuBackend`、可选 `refCpu_` 逐帧比对、回退保序） | 上述所有内部头、`runtime/gs/gs_cpu_backend.h` |

### 1.2 现有文件改动点（最小侵入）

| 现有文件 | 改动内容 |
|---|---|
| `ps2xRuntime/CMakeLists.txt` | 新增 `option(PS2X_ENABLE_DX11 "Enable Windows Direct3D 11 GS raster backend" OFF)`；仅在 `WIN32 AND PS2X_ENABLE_DX11` 时加入 `src/lib/gs/dx11/*.cpp`、定义 `PS2X_ENABLE_DX11=1` 并链接 `d3d11 dxgi d3dcompiler`；不改 `ps2_host_backend` 的 raylib 链接与 x86-64-v2 基线。 |
| `ps2xRuntime/src/lib/gs/gs_frontend.cpp` | `GS::GS()` / `GS::init()` 通过工厂 `CreateGSRasterBackendFromEnv()` 选择后端；若 DX11 初始化失败自动回退 `GSCpuBackend`；`setRasterBackend()` 保持原逻辑不变。 |

### 1.3 模块依赖拓扑（无环）

```text
gs_types.h ──► gs_dx11_regs.h ──┐
           ──► gs_dx11_pages.h ─┼──► gs_dx11_eval.h ──┐
gs_dx11_config.h ───────────────┘                     │
gs_dx11_perf_ladder.h ────────────────────────────────┼──► gs_dx11_backend.cpp ──► gs_dx11_backend.h
gs_dx11_device.h ──┬──► gs_dx11_vram.h ───────────────┤                              ▲
                   ├──► gs_dx11_ring.h ───────────────┤                              │
                   └──► gs_dx11_shaders.h ────────────┘                     gs_frontend.cpp
```

---

## 2. DX11 GS 光栅后端总体架构

### 2.1 类关系与 PImpl 边界

`GSDx11Backend` 继承 `GSRasterBackend` 并标记 `final`，内部持有：
1. **`GSCpuBackend cpu_`**（必选）：承担所有回退路径（传输、CLUT 解码、点/线/精灵、不支持格式/状态、一期 `Present`）以及设备丢失后的全接管。
2. **`std::unique_ptr<GSCpuBackend> refCpu_`**（仅当 `PS2X_GS_COMPARE=1` 时创建）：与主路径接收完全一致的 17 个虚函数调用，在 `Present` 边界逐像素比对输出帧。
3. **`std::unique_ptr<Impl> impl_`**（PImpl）：封装全部 D3D11 COM 对象、VRAM 双副本同步器、CLUT 槽环、动态缓冲环、着色器与待提交图元队列，保证 `gs_dx11_backend.h` 零 Win32 头文件暴露。

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include
生成遥测: 出 2.0K tok · 端到端 26.1 t/s · 首字 77.1s · 总 52.3s

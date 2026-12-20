# 续问（同一会话，接续上一轮被截断处）

上一轮你的回复在 `include/runtime/gs/dx11/gs_dx11_backend.h` 头文件 `#include` 处被截断（只到 `#include "runtime/gs/dx11/gs_dx11_config.h"` 下一行）。请从截断处**继续并补完**上一轮要求的全部架构设计，不要省略、不要伪代码、不要省略号。

## 需要补完的内容（对应上一轮 §2–§7）

1. **§2.1 完整公有头文件**：`gs_dx11_backend.h` 完整内容——PImpl 声明、`GSDx11Backend final : public GSRasterBackend` 的 17 个 override 方法声明、工厂函数（如 `std::unique_ptr<GSRasterBackend> CreateGSDx11Backend()` 或 `CreateGSRasterBackendFromEnv()`）、持有 `GSCpuBackend cpu_` / `std::unique_ptr<GSCpuBackend> refCpu_` / PImpl 的方式；头文件不暴露 `<d3d11.h>`/`<dxgi.h>`/`<windows.h>`。
2. **§2 总体架构剩余部分**：设备/上下文单例、VRAM 双副本页集、CLUT 槽环、批聚合、动态缓冲环、HLSL 着色器组织；与 `GS` 前端的接线方式（`setRasterBackend` 分支、环境变量选择、失败回退）。
3. **§3 17 个虚方法逐个职责映射**：每个方法在 DX11 后端内的职责、调用顺序、先 `flushPending()` 还是先判准入、回退条件（哪些直接转 `cpu_->...`）、与 CPU 路径的顺序语义保证。
4. **§4 环境变量 / 配置开关完整清单**：名称、默认值、clamp 范围、解析时机、诊断输出前缀；哪些未验路径必须默认 OFF；`PS2X_GS_FAIL_TEST=context|shaders`、`PS2X_GS_COMPARE` 的行为。
5. **§5 呈现边界取舍**：一期只做 GS 光栅与 GPU VRAM 簿记，最终帧走现有 CPU Present 路径产出 `PresentationFrame` RGBA 交回 raylib；二期再议 D3D11 独立交换链。说明一期/二期边界、为什么不照搬上游 SDL/Vulkan 交换链、Present 前 `pullGpu()` 一致性保证、设备丢失时 Present 如何回退 CPU 帧。
6. **§6 准入谓词 `hwEvaluate`**：`HW_R_*` reason 清单、判定顺序、每条对应的寄存器/位域条件、批级二次校验；混合/深度状态映射表（可映射到 D3D11 BlendOp/BlendFactor/比较函数的组合与回退条件；双源混合用法与设备能力探测）。
7. **§7 对接点清单**：哪些方法直接实现 17 个纯虚；需要的接口扩展（优先非虚辅助/工厂返回值/能力探测，不动 17 个签名）；真实接口与上游设计的差距。

## 硬性约束（同上一轮，继续遵守）

- 真实接口以 `GSRasterBackend` 17 个纯虚方法与 `gs_types.h` 字段为准；禁止臆造类型/字段/上游符号（`ps2_sdl_platform`、`ps2_dx11_*` 等不存在）。
- DX11 编译默认 OFF；未验路径默认 OFF；设备/shader 失败自动完整回退 `GSCpuBackend`；不按单游戏硬编码；不改 17 个签名；不破坏 CPU 路径。
- 不确定处如实标注【待后续轮次补全】，不要编造实测结果、FPS 或文件变更。
- 若本轮输出仍被截断，下一轮我会继续 `-r` 续问；请按上面小节顺序输出，便于拼接。

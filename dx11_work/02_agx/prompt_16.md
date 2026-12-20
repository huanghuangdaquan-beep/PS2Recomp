# 取码阶段 · 批次 7：着色器编译/管线包装（完整 C++20 / MSVC 源码）

请产出 `gs_dx11_shaders.h` 与 `gs_dx11_shaders.cpp` 的**完整源码**，代码块标注落点路径。HLSL 已在前面轮次给出（`gs_uav_common.hlsl / gs_uav_vs.hlsl / gs_uav_ps.hlsl`，入口 `vsMain` / `psMain`，绑定 u0/t0/t1/s0/s1/b0）；本层负责 `D3DCompile` 编译、输入布局、采样器、混合/深度状态缓存，供后端提交图元时绑定。

## 已有类型（直接 include）

- `gs_dx11_device.h`：`GSDx11Device`（`Device()/Context()/Caps()/Ready()`）。
- `gs_dx11_eval.h`：`GSDx11BlendMapping{ supported, blendOp, srcBlend, destBlend, blendFactor, dualSource }`、`GSDx11ComparisonFunc`（自枚举，值与 D3D11 对齐：Never=1/Greater=5/GreaterEqual=7/Always=8）、`GSDx11BlendOp`、`GSDx11BlendFactor`。
- `gs_dx11_config.h`：`GSDx11Config`（`failTest`、`enableHwRt` 等）。
- HLSL `VsInput` 语义：`POSITION float2`、`COLOR float4`、`TEXCOORD0 float2 tex`、`TEXCOORD1 float q`、`TEXCOORD2 uint2 uv`、`TEXCOORD3 float fog`、`TEXCOORD4 float2 zDs`。

## `gs_dx11_shaders.h` 要求

1. `class GSDx11Shaders`：
   - 构造 `GSDx11Shaders(GSDx11Device &device, const GSDx11Config &config) noexcept`；禁拷贝/移动。
   - `bool Initialize() noexcept`：`failTest==Shaders` 强制失败；定位 shader 源目录（环境变量 `PS2X_GS_DX11_SHADER_DIR` 或相对可执行文件 `shaders/`；找不到则失败回退 CPU）；`D3DCompile` 编译 VS/PS（profile `vs_5_0`/`ps_5_0`），`#include` 解析 common 头；编译失败记录 HRESULT/错误消息到 `LastError`。
   - 访问器：`ID3D11VertexShader *Vs() const`、`ID3D11PixelShader *Ps() const`、`ID3D11InputLayout *Layout() const`、`ID3D11SamplerState *PointSampler() const`、`LinearSampler() const`；`bool Ready() const`、`bool Failed() const`、`const char *LastError() const`。
   - 混合状态：`ID3D11BlendState *GetBlendState(const GSDx11BlendMapping &map) noexcept`（按映射缓存；`dualSource` 对应 `D3D11_BLEND_SRC1_ALPHA/INV_SRC1_ALPHA`；枚举映射表在 .cpp 内完成）。
   - 深度状态：`ID3D11DepthStencilState *GetDepthState(GSDx11ComparisonFunc func) noexcept`（缓存；`DepthWriteMask` 按 zmask，RTV 路径不绑 DSV；UAV 路径注释深度由 PS 直写 VRAM）。
   - `void Shutdown() noexcept`。
2. 头文件含 `<d3d11_1.h>`/`<wrl/client.h>`（设备层私有）；不引用上游符号。

## `gs_dx11_shaders.cpp` 要求

- `D3DCompile` 参数：`D3DCOMPILE_PACK_MATRIX_ROW_MAJOR`；错误 blob 取回写入 `LastError`；bytecode 保留建 shader。
- 输入布局：按上面 `VsInput` 语义与格式声明（`DXGI_FORMAT_R32G32_FLOAT`、`R32G32B32A32_FLOAT`、`R32G32_FLOAT`、`R32_FLOAT`、`R32_UINT` 等）；语义名与 HLSL 对齐。
- 采样器：point（`FILTER_MIN_MAG_MIP_POINT`）与 linear（`MIN_MAG_LINEAR_MIP_POINT`），寻址 CLAMP，LOD 0..0；按 `g_texClamp` 寻址由 HLSL 处理。
- 枚举映射：`GSDx11BlendOp→D3D11_BLEND_OP_*`、`GSDx11BlendFactor→D3D11_BLEND_*`、`GSDx11ComparisonFunc→D3D11_COMPARISON_*`；未支持值保守回退。
- 所有 HRESULT 显式检查；设备未就绪时访问器返回 nullptr；不发 Draw、不做光栅。
- 诊断计数：编译次数、blend/depth 缓存命中数（供探针）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；命名与前几轮一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；CPU 路径不引用 DX11 类型。
- 若本轮截断，结尾标注「未完成: <文件/符号>」，下一轮 `-r` 续问补齐。

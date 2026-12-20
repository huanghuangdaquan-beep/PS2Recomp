# 取码阶段 · 批次 3：D3D11 设备/上下文封装（完整源码）

请产出 `gs_dx11_device.h` 与 `gs_dx11_device.cpp` 的**完整 C++20 / MSVC 源码**，代码块标注落点路径。前几轮设计已定稿：设备由后端独占持有（不做进程级全局 COM 单例）；Feature Level 11.1/11.0 依次创建；能力一次性探测；错误检查预算制；设备丢失粘性标记并回退 CPU。

## 已有类型（不要重复定义，直接 include）

- `gs_dx11_config.h`：`GSDx11Config` 字段（`backend / enableCompare / compareTolerance / failTest / enableHwRt / enableBatching / enableRingReuse / enableD1D2 / enableGpuTiming / clutSlots / enablePerfProbe / diagIntervalFrames / errCheckBudget / enablePerfLadder / targetFps / enableCpuAsync / useWarpAdapter`）；`GSDx11FailTestMode{None,Context,Shaders}`。
- `gs_dx11_eval.h`：能力标志 `supportsDualSourceBlend` 等由设备层探测后填入 eval 上下文。
- 项目真实接口在 `runtime/gs/gs_types.h`；本项目无 SDL/Vulkan/D3D 交换链代码。

## `gs_dx11_device.h` 要求

1. `struct GSDx11DeviceCaps`：`uint32_t featureLevel = 0; bool supportsNoOverwriteStructuredSrv=false; bool supportsDualSourceBlend=false; bool supportsStructuredDynamicBuffer=false; bool isWarp=false; bool ready=false; bool deviceLost=false;`。
2. `class GSDx11Device`：
   - 构造接收 `const GSDx11Config &config`；禁止拷贝/移动；
   - `bool Initialize() noexcept`：按 `config.useWarpAdapter` 选 `D3D_DRIVER_TYPE_WARP`/`D3D_DRIVER_TYPE_HARDWARE`；`D3D_FEATURE_LEVEL` 列表 `{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0}`；`failTest==Context` 时强制失败；COM 智能指针（`Microsoft::WRL::ComPtr`）持有 `ID3D11Device` 与 `ID3D11DeviceContext`（immediate context）；失败不抛未捕获异常。
   - 访问器：`ID3D11Device &Device() const`（未就绪返回 nullptr 防护）、`ID3D11DeviceContext &Context() const`、`const GSDx11DeviceCaps &Caps() const`、`bool Ready() const`、`bool Lost() const`。
   - 探测：`bool ProbeCapabilities() noexcept`（内部由 `Initialize` 调用）：`D3D11_FEATURE_D3D11_OPTIONS::MapNoOverwriteOnDynamicBufferSRV`；实测创建 `MISC_BUFFER_STRUCTURED | D3D11_USAGE_DYNAMIC` 小缓冲验证；双源混合用 `D3D11_BLEND_SRC1_ALPHA`+`D3D11_BLEND_INV_SRC1_ALPHA` 实测 `CreateBlendState` 再释放。
   - 错误检查预算：`void NoteFlush() noexcept`（递增 flush 计数）；`bool CheckDeviceRemoved() noexcept`（仅在计数达到 `config.errCheckBudget` 时调 `GetDeviceRemovedReason()`；识别 `DXGI_ERROR_DEVICE_REMOVED/DEVICE_HUNG/DRIVER_INTERNAL_ERROR`；失败置粘性 `deviceLost=true, ready=false` 并清 COM；返回是否丢失）。
   - `void MarkLost() noexcept`；`void Shutdown() noexcept`（清 COM、清 caps）；`const char *LastError() const noexcept`（最近 HRESULT 十六进制/名称，供诊断）。
3. 头文件可包含 `<d3d11_1.h>`/`<dxgi1_2.h>`/`<wrl/client.h>`（设备层私有头，不污染公有 GS 头）；不引用本项目不存在的上游符号。

## `gs_dx11_device.cpp` 要求

- `Initialize()` 流程：`failTest==Context` → 直接失败；`D3D11CreateDevice` 取返回 HRESULT 与实际 FeatureLevel；建 immediate context；`ProbeCapabilities()`；任一步失败记录 `LastError` 并 `Shutdown()`。
- `ProbeCapabilities()`：`CheckFeatureSupport` 取 `D3D11_FEATURE_D3D11_OPTIONS`；结构化动态缓冲实测（创建 256B `StructuredBuffer`，desc 含 `D3D11_BUFFER_DESC::MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, Usage=D3D11_USAGE_DYNAMIC, BindFlags=D3D11_BIND_SHADER_RESOURCE`）；双源混合 `CreateBlendState` 实测；失败项对应 bool 置 false，不崩溃。
- `CheckDeviceRemoved()`：预算内不查；超预算才调 `GetDeviceRemovedReason()`；`S_OK` 复位预算计数；非 `S_OK` 置粘性丢失。注释：禁止每批轮询设备状态（老 ICD 上下文锁开销）。
- HRESULT 全部显式检查；失败路径不绑空指针到 OM。
- 不发 Draw、不做光栅（归后端/着色器层）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；命名与前几轮一致；缺口注释 `【实现待定】`。
- 不修改 `GSRasterBackend` 签名；DX11 类型不被现有 CPU 路径引用。
- 若本轮截断，结尾标注「未完成: <文件/符号>」，下一轮 `-r` 续问补齐。

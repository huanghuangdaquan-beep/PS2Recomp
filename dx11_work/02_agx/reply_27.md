生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 整理决策表并修订 DX11 设备初始化文件
[Agent 状态] 编制 GS 后端 v2 结论决策表
[思考] 梳理你的日程记录
模型输出:
## 1. 第二轮补读结论决策表（10 条）

| # | 结论 | 决策 | 一句话理由 |
|---|---|---|---|
| 1 | HD4400 实测性能墙 | **采纳** | 一期锁定 M1 UAV 基线，`HW_RT`/合批/双通道/D1D2 默认全 OFF，注释如实标明实测墙。 |
| 2 | 设备能力门槛 | **采纳** | 硬性要求 `FL 11_1/11_0`（SM5/UAV），低于 `11_0` 判 `PermanentFail` 回退 CPU，并探测扩展能力。 |
| 3 | COMPARE 路径 | **采纳** | `COMPARE=1` 绕开快路径并向 `ref_` 转发 CLUT/传输/Flush，按实际宽（640）比对；`refCpu_` 接线一期【实现待定】。 |
| 4 | M2/HW_RT Z 正确性 | **采纳** | M1 仅放行 `ZMSK=1 && ZTST==1(Always)`；二期 HW_RT 由 PS 写 `SV_Depth=float(zv)/16777216.0` 修复。 |
| 5 | 环形/槽位 | **采纳** | `256/512` 批限、320B 槽、默认 32MiB（16–64MiB 夹紧对齐），跨帧/溢出 `DISCARD`，禁 `UpdateSubresource`。 |
| 6 | DXBC 磁盘缓存 | **采纳（设计）** | 默认 OFF（`PS2X_DX11_SHADER_CACHE=0`），一期只留开关与 FNV-1a 64 位键路径规范，读写落二期。 |
| 7 | Present/设备丢失 | **部分采纳 / 拒绝 VK** | 采纳 `IsDxReady()` 仅看真实设备态、DX11 有界重试与回退开关；拒绝 `SKIP_VK`/VK 锁存（本项目无 VK）。 |
| 8 | 构建/老电脑 | **采纳** | 新增 `PS2X_FAST_MATH=OFF`（`/fp:precise`）与 `PS2X_AVX2=OFF`（SSE4.2+POPCNT 基线，AVX 运行时 CPUID 探测）。 |
| 9 | VRAM swizzle(A4/A6) | **采纳** | `Read/WriteVram` 在 `PullGpu()` 后委托 `cpu_` swizzle 并标 `HostNewer`；UAV 侧 swizzle 表移植【实现待定】。 |
| 10 | 其余已知坑 | **采纳** | cbuffer 16B 对齐 `static_assert`、16-bit 原子半字移位、dual-source 单 RTV、ATST 整数比较；RT-CLUT/LOCAL→HOST 一期不做。 |

## 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h`（v2 完整文件）

```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h
// 版本：v2（来源：第 27 轮 / 第二轮补读同步 v2）
// 相对 v1 变更：
//   1. FL 门槛收紧为仅 11_1 / 11_0（移除 FL10.x，低于 11_0 判 PermanentFail 回退 CPU）；
//   2. 落地 4 态生命周期状态机 GSDx11LifecycleState（Never/Ok/TransientFail/PermanentFail）
//      与有界重试常量（kMaxInitRetries=10、kRetryBackoffCalls=120）；
//   3. IsDxReady() 仅反映真实设备与状态机，不读 env；
//   4. 补全 SM5/UAV、dual-source、NoOverwrite structured SRV、structured dynamic buffer 探测；
//   5. 保留预算制设备移除检查（errCheckBudget_）。
// 实测性能墙口径：HD4400 UAV 软光栅 ~1fps、uber-PS ~670ms/帧；一期 M1 基线默认关闭所有实验路径。
// 回执坐标：【待填】
#pragma once

#include <cstdint>

#include "runtime/gs/dx11/gs_dx11_config.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

enum class GSDx11LifecycleState : uint8_t {
    Never = 0,
    Ok,
    TransientFail,
    PermanentFail
};

struct GSDx11DeviceCaps {
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    bool supportsSm5Uav = false;
    bool supportsDualSourceBlend = false;
    bool supportsNoOverwriteStructuredSrv = false;
    bool supportsStructuredDynamicBuffer = false;
    bool isWarp = false;
    uint32_t vendorId = 0u;
    uint32_t deviceId = 0u;
    char adapterName[128]{};
};

class GSDx11Device {
public:
    static constexpr uint32_t kMaxInitRetries = 10u;
    static constexpr uint32_t kRetryBackoffCalls = 120u; // ~2s @ 60Hz

    GSDx11Device() = default;
    ~GSDx11Device();

    GSDx11Device(const GSDx11Device &) = delete;
    GSDx11Device &operator=(const GSDx11Device &) = delete;

    bool Initialize(const GSDx11Config &cfg);
    bool TryRecoverIfNeeded(const GSDx11Config &cfg);
    void Shutdown() noexcept;

    void MarkLost(bool permanent, const char *reason, long hr = 0) noexcept;
    void NoteFlush() noexcept;
    bool CheckDeviceRemoved() noexcept;

    bool IsDxReady() const noexcept;
    bool Ready() const noexcept { return IsDxReady(); }

    GSDx11LifecycleState State() const noexcept { return state_; }
    uint32_t RetryCount() const noexcept { return retryCount_; }
    long LastErrorHr() const noexcept { return lastErrorHr_; }

    ID3D11Device *Device() const noexcept { return device_.Get(); }
    ID3D11Device1 *Device1() const noexcept { return device1_.Get(); }
    ID3D11DeviceContext *Context() const noexcept { return context_.Get(); }
    ID3D11DeviceContext1 *Context1() const noexcept { return context1_.Get(); }
    const GSDx11DeviceCaps &Caps() const noexcept { return caps_; }

private:
    void ProbeCaps(const GSDx11Config &cfg) noexcept;
    void ReleaseComObjects() noexcept;
    static bool IsTransientHr(HRESULT hr) noexcept;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Device1> device1_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context1_;

    GSDx11DeviceCaps caps_{};
    GSDx11LifecycleState state_ = GSDx11LifecycleState::Never;
    uint32_t retryCount_ = 0u;
    uint32_t callsSinceFail_ = 0u;
    uint32_t errCheckBudget_ = 64u;
    uint32_t flushesSinceCheck_ = 0u;
    long lastErrorHr_ = 0;
};
#endif // _WIN32
```

未完成: `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp`（因单轮字数上限控制，下一批续问直接交付完整 `.cpp` 源码）。
WebChannel 会话已建立并关闭 (SID=5U0fVT...1FJA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_039519957a854ba2 responseId=rc_b5c441b1900dd82b
生成遥测: 出 1.6K tok · 解码 143.1 t/s (峰值 194) · 端到端 33.1 t/s · 首字 30.4s · 总 48.1s

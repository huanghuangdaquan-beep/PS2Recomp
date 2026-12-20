# 补丁：gs_frontend.cpp 最小接线（工厂回退，不改动 setRasterBackend 原逻辑）

## 来源
reply_20 §2（r_ba67c62449fa518c / rc_ceeefa869eb09c12，4 Neon，COMPLETED）。
真实接线点已人工核实：`ps2xRuntime/src/lib/gs/gs_frontend.cpp` 构造 `make_unique<GSCpuBackend>()`（108–112）、init（114–123）、`setRasterBackend`（1636–1663）。

## (1) 顶部 include 区新增（仅 PS2X_ENABLE_DX11=1 引入；该后端公有头不污染 d3d11.h/windows.h）

```cpp
#if defined(PS2X_ENABLE_DX11)
#include "runtime/gs/dx11/gs_dx11_backend.h"
#endif
```

## (2) 匿名命名空间工厂（新增）

```cpp
namespace
{
std::unique_ptr<GSRasterBackend> CreateDefaultRasterBackend(const GSRegisters *regs)
{
#if defined(PS2X_ENABLE_DX11)
    return CreateGSRasterBackendFromEnv(regs);
#else
    auto cpu = std::make_unique<GSCpuBackend>();
    if (regs != nullptr) cpu->SetDisplayRegisters(regs);
    return cpu;
#endif
}

void BindDisplayRegistersIfSupported(GSRasterBackend *backend, const GSRegisters *regs) noexcept
{
    if (backend == nullptr || regs == nullptr) return;
    if (auto *cpu = dynamic_cast<GSCpuBackend *>(backend); cpu != nullptr)
    {
        cpu->SetDisplayRegisters(regs);
    }
#if defined(PS2X_ENABLE_DX11)
    else if (auto *dx = dynamic_cast<GSDx11Backend *>(backend); dx != nullptr)
    {
        dx->SetDisplayRegisters(regs);
    }
#endif
}
} // namespace
```

## (3) GS::GS()（约 108–112）

原 `m_backend(std::make_unique<GSCpuBackend>())` 替换为；构造期尚无有效 `GSRegisters*`，传 nullptr，待 init() 绑定：

```cpp
GS::GS()
    : m_backend(CreateDefaultRasterBackend(nullptr))
{
    // 【实现待定】保留原有 GS::GS() 其余成员初始化语句不变
}
```

## (4) GS::init(...)（约 114–123）

空指针回退走同一工厂，再注入显示寄存器并 Initialize：

```cpp
void GS::init(uint8_t *vram, uint32_t vramSize, GSRegisters *regs)
{
    if (!m_backend)
    {
        m_backend = CreateDefaultRasterBackend(regs);
    }
    BindDisplayRegistersIfSupported(m_backend.get(), regs);
    m_backend->Initialize(vram, vramSize);
    // 【实现待定】保留原有 GS::init() 其余状态保存与锁保护逻辑不变
}
```

## (5) GS::setRasterBackend（约 1636–1663）

**原逻辑完全不修改**：空参回退 CPU；切换前 Flush + Sync(Reset) + SnapshotVram；新后端 Initialize。

## 接入复核点（第 3 棒）
- `CreateGSRasterBackendFromEnv()` 返回 `GSDx11Backend` 后，其内部在 `Initialize()` 失败时自动回退自身持有的 `cpu_`，对外无需重换 `m_backend` 指针。
- `m_backendLifetimeMutex` 与 `m_stateMutex`（recursive_mutex）加锁范围与顺序完全不变。
- `PS2X_ENABLE_DX11=OFF` 或 `PS2X_GS_BACKEND=cpu` 时行为与原版 `GSCpuBackend` 100% 等价。
- 呈现链 `latchHostPresentationFrame`（527–576：Flush→Sync(Presentation)→Present）与 `ps2_runtime.cpp` 的 copyLatchedHostPresentationFrame→memcpy→UpdateTexture（462–553）不动；一期 DX11 后端 Present 直接交回 CPU 产出的 `PresentationFrame`。
- 现存 `ps2_runtime.cpp:2481` 已有一处 `backend->SetDisplayRegisters(...)` 调用，落地后核对该路径与新工厂/绑定辅助是否重复或冲突。

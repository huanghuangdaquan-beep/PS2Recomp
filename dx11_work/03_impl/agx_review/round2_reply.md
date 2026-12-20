生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 复核 AGX DX11 后端第二轮处置及后续建议
[Agent 状态] 核对 AGX DX11 后端修改方案
[思考] 审阅你对着陆页审查提出的反馈意见
模型输出:
上一轮 4 项【必须修复】中，**第 1、2、4 项已完全消除**；但复核处置细节时发现 **2 处新/残留 P0 问题**（`ClearFramebuffer` 时序反了、`m_async=true` 下 `Flush()` 不排干异步线程），修复后即可封板一期。

## 【必须修复】

### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`：`ClearFramebuffer()` 中 `PullGpu()` 时序颠倒会覆盖清屏结果
- **问题**：当前逻辑为「先 `cpu_->ClearFramebuffer()`，成功后再 `PullGpu()`」。若 `vram_` 此时存在 `GpuNewer` 脏页，后置 `PullGpu()` 会把旧 GPU VRAM 拷回 4MiB 宿主内存，直接覆盖掉刚刚清屏的像素。
- **改法**：必须在 `cpu_->ClearFramebuffer()` **之前**排空挂起批并 `PullGpu()`，清屏后再标 `HostNewer().setAll()` 与递增 epoch：
```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -> GSDx11Backend::ClearFramebuffer
bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba) {
    if (dxReady_ && vram_) {
        FlushPending();
        vram_->PullGpu();
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_) {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
    return ok;
}
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`：`m_async=true` 时 `cpu_->Flush()` 未真正排干异步 GS 线程
- **问题**：你已核实 `GSCpuBackend::Flush()` 在 `m_async=true` 下仅入队不 join，完整排干依赖 `Sync()`。若开启 DX11 后一帧内混走 CPU/GPU，仅在 `PushGpu()` 前调 `cpu_->Flush()` 仍会与异步 GS 线程并发读写 4MiB VRAM（**需运行时验证** `GSCpuBackend::Sync(GSSyncReason::Finish)` 是否阻塞等待异步队列排空）。
- **改法**：在 `BindAndDrawBatch()` 调 `vram_->PushGpu()` 之前，改为调用能真正等待异步线程落盘的同步接口（请核对 `gs_cpu_backend.cpp` 中 `Sync(Finish)` 的实现）：
```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -> BindAndDrawBatch()（PushGpu 前）
if (cpu_) {
    cpu_->Flush();
    cpu_->Sync(GSSyncReason::Finish); // 确保 m_async=true 时异步 GS 线程已写完 4MiB VRAM
}
```

## 【建议改进】（建议本轮顺手补齐，不必留二期）

### 1. `gs_dx11_backend.h` / `.cpp`：明确建议**现在就加** `mutable std::recursive_mutex mtx_;`
- **结论**：不必等运行时撞出偶发竞态再补。`GSDx11Backend` 是外层包装，`cpu_` 为私有叶节点，锁序严格单向（`GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend` 内部锁），无死锁风险；Windows 无竞争加锁开销 ~10–15ns，相对 10.8µs draw 可忽略，可一次性保护 `pending_`、页掩码、`vramWriteEpoch_` 与 CLUT 备忘录。
- **改法**：在 `gs_dx11_backend.h` 私有区加 `mutable std::recursive_mutex mtx_;`，在 16 个虚方法与 `SetDisplayRegisters()` 入口首行加 `std::lock_guard[https://www.google.com/search?q=std::recursive_mutex](https://www.google.com/search?q=std::recursive_mutex)
WebChannel 会话已建立并关闭 (SID=XHseyK...-w7w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_8e61e618d86a7944 responseId=rc_a5cc48cab71a17b8
模型输出 (最终修订):
上一轮 4 项【必须修复】中，**第 1、2、4 项已完全消除**；但复核处置细节时发现 **2 处新/残留 P0 问题**（`ClearFramebuffer` 时序反了、`m_async=true` 下 `Flush()` 不排干异步线程），修复后即可封板一期。

## 【必须修复】

### 1. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`：`ClearFramebuffer()` 中 `PullGpu()` 时序颠倒会覆盖清屏结果
- **问题**：当前逻辑为「先 `cpu_->ClearFramebuffer()`，成功后再 `PullGpu()`」。若 `vram_` 此时存在 `GpuNewer` 脏页，后置 `PullGpu()` 会把旧 GPU VRAM 拷回 4MiB 宿主内存，直接覆盖掉刚刚清屏的像素。
- **改法**：必须在 `cpu_->ClearFramebuffer()` **之前**排空挂起批并 `PullGpu()`，清屏后再标 `HostNewer().setAll()` 与递增 epoch：
```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -> GSDx11Backend::ClearFramebuffer
bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba) {
    if (dxReady_ && vram_) {
        FlushPending();
        vram_->PullGpu();
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_) {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
    }
    return ok;
}
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`：`m_async=true` 时 `cpu_->Flush()` 未真正排干异步 GS 线程
- **问题**：你已核实 `GSCpuBackend::Flush()` 在 `m_async=true` 下仅入队不 join，完整排干依赖 `Sync()`。若开启 DX11 后一帧内混走 CPU/GPU，仅在 `PushGpu()` 前调 `cpu_->Flush()` 仍会与异步 GS 线程并发读写 4MiB VRAM（**需运行时验证** `GSCpuBackend::Sync(GSSyncReason::Finish)` 是否阻塞等待异步队列排空）。
- **改法**：在 `BindAndDrawBatch()` 调 `vram_->PushGpu()` 之前，改为调用能真正等待异步线程落盘的同步接口（请核对 `gs_cpu_backend.cpp` 中 `Sync(Finish)` 的实现）：
```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -> BindAndDrawBatch()（PushGpu 前）
if (cpu_) {
    cpu_->Flush();
    cpu_->Sync(GSSyncReason::Finish); // 确保 m_async=true 时异步 GS 线程已写完 4MiB VRAM
}
```

## 【建议改进】（建议本轮顺手补齐，不必留二期）

### 1. `gs_dx11_backend.h` / `.cpp`：明确建议**现在就加** `mutable std::recursive_mutex mtx_;`
- **结论**：不必等运行时撞出偶发竞态再补。`GSDx11Backend` 是外层包装，`cpu_` 为私有叶节点，锁序严格单向（`GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend` 内部锁），无死锁风险；Windows 无竞争加锁开销 ~10–15ns，相对 10.8µs draw 可忽略，可一次性保护 `pending_`、页掩码、`vramWriteEpoch_` 与 CLUT 备忘录。
- **改法**：在 `gs_dx11_backend.h` 私有区加 `mutable std::recursive_mutex mtx_;`，在 16 个虚方法与 `SetDisplayRegisters()` 入口首行加 `std::lock_guard<std::recursive_mutex> lock(mtx_);`。

### 2. `gs_dx11_shaders.cpp`：`LocateShaderDir()` 应让 env 覆盖优先于 exe 同级 `shaders/`
- **问题**：POST_BUILD 每次都会把 HLSL 拷到 exe 旁 `shaders/`；若 exe 目录优先级高于 `PS2X_GS_DX11_SHADER_DIR`，开发者设环境变量临时覆盖着色器将永远不生效。
- **改法**：查找顺序调整为：`1. PS2X_GS_DX11_SHADER_DIR`（显式覆盖）→ `2. GetModuleFileNameW` exe 同级 `shaders/` → `3. CWD shaders/`。

### 3. `gs_dx11_backend.cpp`：`SnapshotVram()` 在 `PullGpu()` 前补 `FlushPending()`
- **问题**：若外部未先调 `Flush()` 而直调 `SnapshotVram()`，`pending_` 中未提交批次不会反映在 `PullGpu()` 里（`GS::setRasterBackend` 已先调 `Flush()`，但直调仍有盲区）。加 `mtx_` 后可顺手确认 `pending_` 已排空（或置 `pending_` 路径可由 `const` 侧通过内部非 `const` 辅助排空）。

### 4. `ReleaseMode.cmake`：后续若切 clang-cl，补 `-ffp-contract=off`
- MSVC `/fp:precise` 已禁跨表达式 FMA 收缩；若后期用 clang-cl 编 Release，加 `if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")` 追加 `-ffp-contract=off` 即可，一期不阻断。

## 【确认无问题】

- **上轮必须修复 1（`GsDrawCbCpu` 布局）**：`uint4 g_vZBits[3]` 与 `uint32_t vZBits[3][4]`（48B）对齐，且已加 `sizeof == 416u` 与 `% 16u == 0u` 静态断言，已消除。
- **上轮必须修复 2（设备丢失）**：`OnDeviceLost` 直接 `MarkLost(true)`、按序 Shutdown、置 `deviceLost_` 粘性位且 `Reset()` 不复活，无悬空设备风险，已消除。
- **上轮必须修复 4（老机指令集）**：`PS2X_CPU_BASELINE=sse2|avx|avx2`（兼容 `PS2X_AVX2`）与 `PS2X_FAST_MATH=OFF→/fp:precise` 设计清晰，已消除。
- **资源解绑与默认门控**：`BindAndDrawBatch` 末尾已 `UnbindUav()` 并清 `t0/t1`；未设 env 默认 `Cpu` 路径；ON/OFF 均 0 编译警告通过，FL 11.1 与 HLSL 自检、runner 冒烟全部正常。
生成遥测: 出 1.4K tok · 解码 130.4 t/s (峰值 193) · 端到端 33.3 t/s · 首字 26.0s · 总 42.6s

生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 审查 DX11 后端集成落地代码及配置
[Agent 状态] 核查 DX11 后端线程安全与回退逻辑
[思考] 梳理 DX11 后端代码以适配本地本地 recomp 仓库
模型输出:
按严重度分三档列出审查结论（注：本地仓库行号以本会话交付稿与你提供信息为准，无法静态证实的运行态均标「需运行时验证」）。

---

## 【必须修复】

### 1. `gs_dx11_backend.cpp` + `gs_uav_common.hlsl`：HLSL cbuffer 数组 `vZBits[3]` 16 字节对齐错位风险
- **问题**：HLSL `cbuffer` 中任何数组元素均按 16B（`float4`）步长对齐。若 HLSL 写 `uint2 g_vZBits[3]` 而 C++ 侧写 `uint32_t vZBits[3][2]`（24B），`vZBits[1]`/`[2]` 偏移将错位 8B/16B 且总大小不匹配。
- **改法**：两侧统一改为 `uint4[3]`（48B），并在 C++ 侧加 `static_assert`：
```cpp
// gs_dx11_backend.cpp（GsDrawCbCpu 结构体）
uint32_t vZBits[3][4]; // [i][0]=lo32, [i][1]=hi32, [i][2..3]=pad，匹配 HLSL uint4 g_vZBits[3]
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "CB size must be 16B aligned");
```

### 2. `gs_dx11_backend.cpp`：设备丢失恢复未重建下游资源导致悬空 `ID3D11Device`
- **问题**：`device_->TryRecoverIfNeeded()` 在 `TransientFail` 恢复后会创建新 `ID3D11Device`，但一期未联动重建 `vram_`/`shaders_`/`constRing_`/`vtxRing_`，继续绑定旧设备资源会直接触发 D3D11 崩溃或黑屏。
- **改法**：一期在 `OnDeviceLost` 中直接锁死 `PermanentFail`（永久回退 CPU），二期再补全量资源重建：
```cpp
// gs_dx11_backend.cpp -> GSDx11Backend::OnDeviceLost
void GSDx11Backend::OnDeviceLost(const char *reason, long hr) {
    dxReady_ = false;
    pending_.clear();
    if (device_) {
        device_->MarkLost(true, reason, hr); // 一期不重建下游资源，直接永久回退 CPU
    }
}
```

### 3. `gs_dx11_backend.cpp`：GPU 路径与 `GSCpuBackend` 异步线程并发写 4MiB VRAM 数据竞争
- **问题**：`GSCpuBackend` 自带异步 GS 线程与行带多线程。当同一帧内部分批次走 `cpu_->Submit()`（异步入队）、下一批次走 GPU `vram_->PushGpu()` 时，GPU 上传可能读到半写入的 4MiB VRAM（**需运行时验证**）。
- **改法**：GPU 路径 `PushGpu()` 前必须先调 `cpu_->Flush()` 排空 CPU 异步线程；切回 `cpu_->Submit()` / `ClearFramebuffer()` / `ConsumeLocalToHostBytes()` / `ReadVram()` / `WriteVram()` 前必须先 `FlushPending()` + `vram_->PullGpu()`。

### 4. `ps2xRuntime/cmake/ReleaseMode.cmake`：`/arch:AVX` 在无 AVX1 老机上仍有 SIGILL 风险
- **问题**：Haswell（HD4400）支持 AVX1/AVX2 不会崩，但预 Sandy Bridge / 部分无 AVX 老 Celeron/Pentium（仅 SSE2/SSE4.2）执行 `/arch:AVX` 仍会 SIGILL；且若后续用 clang-cl 构建，需显式禁 FMA 收缩。
- **改法**：基线（`PS2X_AVX2=OFF`）不传 `/arch:AVX`（保持 x64 默认 SSE2 基线），如需 AVX1 另设 `PS2X_AVX` 选项；clang-cl 补 `-ffp-contract=off`：
```cmake
# ps2xRuntime/cmake/ReleaseMode.cmake
option(PS2X_AVX "Enable /arch:AVX in Release builds" OFF)
if(PS2X_AVX2)
    set(_ps2x_arch_flag "/arch:AVX2")
elseif(PS2X_AVX)
    set(_ps2x_arch_flag "/arch:AVX")
else()
    set(_ps2x_arch_flag "") # 纯 SSE2/x86-64 基线，避免预 AVX 老 CPU SIGILL
endif()
```

---

## 【建议改进】

1. **回退与默认激活门控（`gs_dx11_config.cpp` / `CMakeLists.txt`）**：WIN32 已将 `PS2X_ENABLE_DX11` 默认改为 ON，务必确认 `LoadGSDx11ConfigFromEnv()` 未设 env 时默认仍返回 `Cpu`（不激活尚为线性占位的 UAV 路径，避免默认启动花屏）。
2. **`gs_dx11_shaders.cpp` 相对路径**：`CMakeLists.txt` 把 HLSL 拷到 exe 旁 `shaders/`，加载时应基于 `GetModuleFileNameW` 取 exe 目录拼接，不要依赖当前工作目录（CWD）。
3. **`gs_dx11_backend.cpp` 线程安全与 `ClearFramebuffer` / `SnapshotVram`**：
   - `ClearFramebuffer` 需透传 `cpu_->ClearFramebuffer(context, rgba)` 返回值，并在 `dxReady_` 时补 `FlushPending()` + `PullGpu()` + `HostNewer().setAll()`；
   - `ps2_runtime.cpp:2479` 异步覆盖路径走 `new GSCpuBackend()` 一期可接受，但**需运行时验证**其通过 `GS::setRasterBackend()` 替换旧后端而非并行持有双实例；同时**需运行时验证** `Present`/`SnapshotVram` 与 `Submit` 是否全程受 `GS::m_stateMutex` 保护，否则应在 `GSDx11Backend` 内部加 `mutable std::recursive_mutex`。
4. **`BindAndDrawBatch` 结尾解绑 UAV**：`FlushPending` 末尾将 `u0`（UAV）与 `t0/t1` 显式置空，防止驱动状态粘连。

---

## 【确认无问题】

- **16 个纯虚接口与返回语义**：签名经 `override` 与真实 `gs_backend.h` 逐字对齐；`Present` 按值返回 `PresentationFrame`（`std::vector<uint8_t>` RVO/move）无生命周期悬空；`ReadVram`/`WriteVram`/`ConsumeLocalToHostBytes` 委托 `cpu_` 语义一致（真实游戏调用链**需运行时验证**）。
- **回退链（`dxReady_ == false`）**：11 个转发方法在 `dxReady_ == false` 时不触碰 D3D11/VRAM 对象，直接委托 `cpu_`，无空指针崩溃路径。
- **`VsInputCpu`（56B）布局**：IA 顶点流按字节偏移解包，与 HLSL `VsInput` 及 `D3D11_INPUT_ELEMENT_DESC` 严格一致。
- **CMake `/utf-8`、`dxguid` 与 OFF 构建**：Release ON/OFF 均 0 编译警告通过，表明基线源码无非 UTF-8 编码冲突；`dxguid` 解决 `WKPDID_D3DDebugObjectName` 正确；OFF 路径已证明 CPU-only 完整（非 WIN32 平台**需跨平台编译验证**）。
WebChannel 会话已建立并关闭 (SID=Z5vqPV...zErw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_8d22a9b904cc02fc responseId=rc_7fd3ef94a9da2243
生成遥测: 出 1.6K tok · 解码 68.4 t/s (峰值 126) · 端到端 26.0 t/s · 首字 36.5s · 总 60.7s

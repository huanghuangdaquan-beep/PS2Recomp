# agx 第 3 棒落地审查（第 2 轮）：上轮意见处置确认

承接上一轮（r_8d22a9b904cc02fc / rc_7fd3ef94a9da2243）。以下是我对你【必须修复】【建议改进】意见的逐条处置，请复核是否到位、是否还有必须修复项。

## 已处置项

### 对应必须修复 1（cbuffer vZBits 16B 对齐）
- 核查结果：HLSL `gs_uav_common.hlsl` 本来就是 `uint4 g_vZBits[3]`；C++ `GsDrawCbCpu` 本来就是 `uint32_t vZBits[3][4]`（48B，16B 步长），两侧已一致。
- 补加固：`backend.cpp` 新增 `static_assert(sizeof(GsDrawCbCpu) == 416u, ...)` 与 `static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, ...)`。其余字段（fbInfo/zInfo/scissor/texInfo/texSize/texClut/texClamp/alphaState/flags/bbox 各 uint4，mask[4][4]，vPos/vCol/vTex 各 float4[3]）两侧顺序一致。

### 对应必须修复 2（设备丢失恢复悬空下游资源）
- 核查结果：`GSDx11Backend` 全程**没有**调用 `GSDx11Device::TryRecoverIfNeeded()`；`OnDeviceLost()` 已 `MarkLost(true, ...)` 走永久失败，并按序 Shutdown constRing/vertexRing/shaders/vram/device。
- 处置：保持一期口径——设备丢失后永久回退 CPU，不重建下游资源；`deviceLost_` 粘性置位，`Reset()` 不复活。未做 TransientFail 资源重建（二期再议）。

### 对应必须修复 3（CPU 异步线程并发写 VRAM 竞争）
- `BindAndDrawBatch()` 在 `vram_->PushGpu()` 前增加 `if (cpu_) cpu_->Flush();`。
- `ReadVram()`、`ConsumeLocalToHostBytes()` 在回读前增加 `cpu_->Flush();`。
- `SnapshotVram()` 改为：先 `PullGpu()` 回拷 GPU 脏页，再走 `cpu_->SnapshotVram(out)`（不再直接取 GPU 副本）。
- 已知限制（标注需运行时验证）：`GSCpuBackend::Flush()` 在 `m_async=true` 时只入队不 join，异步 GS 线程的完整排干依赖帧边界 `Sync()`；后端内部目前未加互斥锁。

### 对应必须修复 4（/arch:AVX 老机 SIGILL）
- `ReleaseMode.cmake` 新增 `PS2X_CPU_BASELINE` 选项（`sse2|avx|avx2`，默认 `avx`）：
  - `sse2` → 不传 `/arch`（x64 默认 SSE2 基线，最老机器可跑）；
  - `avx` → `/arch:AVX`；
  - `avx2`（或旧开关 `PS2X_AVX2=ON`）→ `/arch:AVX2`。
- 保留 `PS2X_FAST_MATH`（OFF→/fp:precise，ON→/fp:fast）；Debug 未动。

### 对应建议改进
- 着色器路径：`LocateShaderDir()` 已优先 `GetModuleFileNameW` 取 exe 目录 `shaders/`，env `PS2X_GS_DX11_SHADER_DIR` 次之，CWD `shaders/` 仅最后兜底。
- `ClearFramebuffer()`：已透传 `cpu_->ClearFramebuffer()` 返回值；成功后 `PullGpu()` + `HostNewer().setAll()` + 写 epoch。
- `BindAndDrawBatch()` 末尾：`vram_->UnbindUav()` 解绑 u0，并把 t0/t1 SRV 置空，防状态粘连。
- 默认门控：env 未设时 `LoadGSDx11ConfigFromEnv().backend == Cpu`，不激活 UAV 路径。

## 复编结果（如实）
- `PS2X_ENABLE_DX11=ON` Release：成功，0 编译警告，0 错误；3 个链接警告为基线既有（LNK4006×2 raylib/USER32，LNK4088 /FORCE:MULTIPLE）。
- `PS2X_ENABLE_DX11=OFF` Release：成功，0 编译警告，0 错误，同样 3 个基线链接警告。
- 独立自检：`D3D11CreateDevice` 硬件 FL 11.1（0xb100）；VS/PS HLSL `D3DCompileFromFile` 均 COMPILED。
- 冒烟：runner 无参 / `--help` 均正常退出（退出码 1，main 捕获 ELF 缺失异常，无崩溃）。

## 请复核
1. 上述处置是否消除了你上一轮的【必须修复】项？还有无必须修复（P0）问题？
2. 后端内部是否需要现在就加 `mutable std::recursive_mutex` 保护 `pending_`/页掩码/CLUT 备忘录？还是可以等运行时验证 GS 线程调用序列后再加？请给出明确建议。
3. 还有哪些【建议改进】是本轮应该顺手补上、而不是留到二期的？
输出按【必须修复】【建议改进】【确认无问题】三档，给文件:行号与具体改法。

# 取码阶段 · 批次 4：动态缓冲环（完整源码）

请产出 `gs_dx11_ring.h` 与 `gs_dx11_ring.cpp` 的**完整 C++20 / MSVC 源码**，代码块标注落点路径。前几轮设计定稿：上游未建 `ID3D11Fence`；未实现 fence 前保守做法——每帧 `D3D11_MAP_WRITE_DISCARD` 重置，不跨帧复用；`MapNoOverwriteOnDynamicBufferSRV` 能力与结构化动态缓冲兼容性必须设备实测，不支持则干净回退 DISCARD；缓冲对齐 16B，非 2 的幂对齐回退 16B。

## 已有类型（直接 include，不要重复定义）

- `gs_dx11_config.h`：`GSDx11Config`（`enableRingReuse`、`errCheckBudget` 等）。
- `gs_dx11_device.h`：`GSDx11Device`（`Device()/Context()/Caps()`，`GSDx11DeviceCaps{ supportsNoOverwriteStructuredSrv, supportsStructuredDynamicBuffer, ready, deviceLost }`）。
- 本项目无 SDL/Vulkan；不引用上游符号。

## `gs_dx11_ring.h` 要求

1. `struct GSDx11RingSlice{ ID3D11Buffer *buffer=nullptr; uint32_t offset=0; uint32_t size=0; void *mapped=nullptr; }`；切片生命周期到 `EndFrame()`/下一次 `Alloc()` 前有效。
2. `class GSDx11RingBuffer`：
   - 构造：`GSDx11RingBuffer(GSDx11Device &device, const GSDx11Config &config, D3D11_BIND_FLAG bind, uint32_t elementStride, uint32_t capacityElements, const char *debugName)`；
   - `bool EnsureCreated() noexcept`；`void EndFrame() noexcept`；`void Shutdown() noexcept`；
   - `bool Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept`：按 16B 对齐偏移；容量不足时：若 DISCARD 模式则回卷到缓冲头并 `DISCARD` 重 map；若环复用模式则记录一次回退并回卷；返回是否成功（失败不抛异常）；
   - `void UnmapSlice(const GSDx11RingSlice &slice) noexcept`；
   - `uint32_t UsedBytes() const`；`bool RingReuseEnabled() const`；`const char *LastError() const`。
3. 缓冲类型由 `bind` 决定（`D3D11_BIND_VERTEX_BUFFER` / `D3D11_BIND_INDEX_BUFFER` / `D3D11_BIND_CONSTANT_BUFFER`）；constant buffer 256B 对齐；vertex/index 16B 对齐。
4. 头文件可含 `<d3d11_1.h>`/`<wrl/client.h>`（设备层私有）。

## `gs_dx11_ring.cpp` 要求

- `EnsureCreated()`：按 capacity 与 stride 算 `ByteWidth`（16B 对齐）；`D3D11_USAGE_DYNAMIC`、`D3D11_CPU_ACCESS_WRITE`；structured 标记仅当 caps 支持；失败记录 `LastError` 并返回 false。
- `Alloc()` 映射策略：
  - 环复用开启条件：`config.enableRingReuse && device.Caps().supportsNoOverwriteStructuredSrv && device.Caps().supportsStructuredDynamicBuffer`；
  - 复用模式：`D3D11_MAP_WRITE_NO_OVERWRITE` 顺序分配；回卷时改 `D3D11_MAP_WRITE_DISCARD`；
  - 否则（默认）：每帧/每次回卷 `D3D11_MAP_WRITE_DISCARD`，不跨帧复用；
  - `Map` 失败 → 记录 HRESULT，返回 false（不绑空缓冲）。
- `EndFrame()`：复位当前偏移；注释：未实现 fence 前不跨帧持有切片；诊断计数（回卷次数、DISCARD 次数、Map 失败次数）供探针输出。
- 所有 HRESULT 显式检查；不假设设备 ready（`device.Ready()==false` 时 `Alloc` 返回 false）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；命名与前几轮一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；CPU 路径不引用 DX11 类型。
- 若本轮截断，结尾标注「未完成: <文件/符号>」，下一轮 `-r` 续问补齐。

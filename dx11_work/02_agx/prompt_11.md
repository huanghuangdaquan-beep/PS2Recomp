# 取码阶段 · 批次 5：VRAM 双副本页同步层（完整源码）

请产出 `gs_dx11_vram.h` 与 `gs_dx11_vram.cpp` 的**完整 C++20 / MSVC 源码**，代码块标注落点路径。前几轮设计定稿：GPU↔host 双副本，8KB 页粒度 PageSet；`pushGpu()` 光栅前上传 hostNewer 页；`pullGpu()` CPU 访问前脏页回拷；`vramBuf` 被 UAV 绑定时先解绑 GPU 状态再做 `UpdateSubresource/CopyResource`，之后懒重绑；纹理反馈页/一致性由 eval 层拦截。

## 已有类型（直接 include，不要重复定义）

- `gs_dx11_pages.h`：`GSDx11PageSet`（512 页 / 8KB；`set/test/intersects/unionWith/isEmpty/pagesForRect/clearBits`）；常量 `kGSDx11VramBytes=4MiB`、`kGSDx11PageBytes=8192`。
- `gs_dx11_device.h`：`GSDx11Device`（`Device()/Context()/Caps()/Ready()/Lost()`）。
- 真实接口：`GSRasterBackend` 的 `ReadVram/WriteVram/SnapshotVram` 由后端调用本层；host 指针来自 `Initialize(vram, vramSize)`。

## `gs_dx11_vram.h` 要求

1. `class GSDx11Vram`：
   - `bool Initialize(uint8_t *hostVram, uint32_t vramSize, GSDx11Device &device) noexcept`：保存 host 指针/大小；创建 GPU VRAM 结构化缓冲（UAV + SRV，4MiB，16B 结构）；失败返回 false。
   - `void Reset() noexcept`：清空页集、按 host 副本重传 GPU。
   - 页集访问器：`GSDx11PageSet &HostNewer() noexcept`；`const GSDx11PageSet &GpuColorPages() const`；`GSDx11PageSet &GpuColorPages() noexcept`；`GpuZPages()` 同理。
   - `void PushGpu() noexcept`：把 hostNewer 页上传到 GPU（`UpdateSubresource` 整缓冲或按页 `CopyResource`；先解绑 UAV 状态），完成后清 `hostNewer_`；无 hostNewer 页则空操作。
   - `void PullGpu() noexcept`：把 `gpuColor_ ∪ gpuZ_` 脏页回拷 host 副本（staging 缓冲 `CopyResource`→Map 拷回），完成后清两个脏页集；无脏页空操作。
   - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`：先 `PullGpu()`（const 内对 mutable 脏集操作），再从 host 副本按 PSM 解码（CT32/CT24/CT16/CT16S/Z32/Z24/Z16/Z16S；未支持 PSM 回退 0 并注释）。
   - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`：写 host 副本，标记对应页 `hostNewer_.set()`。
   - `void SnapshotVram(std::vector<uint8_t> &out) const`：`PullGpu()` 后按 host 副本 `out.assign(hostVram, hostVram+vramSize)`。
   - `ID3D11Buffer *GpuBuffer() const`；`ID3D11ShaderResourceView *Srv() const`；`ID3D11UnorderedAccessView *Uav() const`；`void UnbindUav() noexcept`；`bool Ready() const`。
   - 头文件含 `<d3d11_1.h>`/`<wrl/client.h>`/`<vector>`（设备层私有）。

## `gs_dx11_vram.cpp` 要求

- 缓冲创建：4MiB 结构化；`BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS`；`Usage=D3D11_USAGE_DEFAULT`；staging 缓冲 `D3D11_USAGE_STAGING|D3D11_CPU_ACCESS_READ`（PullGpu 用）；另建一个写 staging 仅在 PushGpu 按页需要时使用。
- `UnbindUav()`：记录当前 OM 绑的 UAV 槽位并解绑（`OMGetRenderTargets`/`OMSetRenderTargets`），避免在 UAV 绑定时更新缓冲；注释「懒重绑由后端在下次 Draw 前做」。
- 页集运算：上传/回拷前合并页集；`hostNewer_` 与 GPU 脏集不交叠（上传后清 hostNewer，回拷后清脏集）；边界越界钳制。
- 所有 HRESULT 显式检查；设备未就绪/丢失时方法安全空操作或回退 host 副本；不发 Draw、不做光栅。
- 诊断计数：Push/Pull 次数、上传页次数、回拷页次数（供探针）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；命名与前几轮一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；CPU 路径不引用 DX11 类型。
- 若本轮截断，结尾标注「未完成: <文件/符号>」，下一轮 `-r` 续问补齐。

# 取码阶段 · 批次 8：DX11 后端主类 `GSDx11Backend`（完整源码）

请产出 `gs_dx11_backend.h` 与 `gs_dx11_backend.cpp` 的**完整 C++20 / MSVC 源码**，代码块标注落点路径。设计定稿：`GSDx11Backend final : public GSRasterBackend`，包装一个 `GSCpuBackend cpu_` 做完整回退；设备/着色器/VRAM/环缓冲/CLUT 槽环/待提交批由本类编排；一期最终帧仍走 CPU `Present` 产出 `PresentationFrame` RGBA 交回 raylib。

## 真实纯虚接口（逐字，签名不得改）

```cpp
virtual void Initialize(uint8_t *vram, uint32_t vramSize) = 0;
virtual void Reset() = 0;
virtual void Submit(const GSPrimitiveBatch &batch) = 0;
virtual void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) = 0;
virtual void BeginTransfer(const GSTransferCommand &command) = 0;
virtual void UploadImage(const uint8_t *data, uint32_t sizeBytes) = 0;
virtual void Flush() = 0;
virtual void TextureFlush() = 0;
virtual void Sync(GSSyncReason reason) = 0;
virtual PresentationFrame Present(const GSPresentationRequest &request) = 0;
virtual bool ClearFramebuffer(const GSContext &context, uint32_t rgba) = 0;
virtual uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) = 0;
virtual uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const = 0;
virtual void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) = 0;
virtual void SnapshotVram(std::vector<uint8_t> &out) const = 0;
virtual GSTransferSnapshot GetTransferSnapshot() const = 0;
```

## 已有协作类型（直接 include，不要重复定义）

- `gs_dx11_device.h`：`GSDx11Device`（`Initialize/Ready/Lost/CheckDeviceRemoved/MarkLost/Shutdown/Device/Context/Caps/LastError`）。
- `gs_dx11_vram.h`：`GSDx11Vram`（`Initialize/Reset/PushGpu/PullGpu/ReadVram/WriteVram/SnapshotVram/HostNewer/GpuColorPages/GpuZPages/UnbindUav/Ready`）。
- `gs_dx11_shaders.h`：`GSDx11Shaders`（`Initialize/Ready/Failed/Vs/Ps/Layout/PointSampler/LinearSampler/GetBlendState/GetDepthState/Stats`）。
- `gs_dx11_ring.h`：`GSDx11RingBuffer`（`Alloc/UnmapSlice/EndFrame/EnsureCreated/Buffer/Srv`）。
- `gs_dx11_eval.h`：`hwEvaluate/GSDx11EvalContext/GSDx11EvalResult/GSDx11RejectReason/GSDx11BlendMapping/mapBlend/sameTarget`。
- `gs_dx11_config.h`：`GSDx11Config`；工厂 `CreateGSRasterBackendFromEnv()`（按 `PS2X_GS_BACKEND` 选择；返回 `std::unique_ptr<GSRasterBackend>`）。
- 真实 `GSCpuBackend`：`Initialize(vram,size)/Reset/Submit/LoadClut/BeginTransfer/UploadImage/Flush/TextureFlush/Sync/Present/ClearFramebuffer/ConsumeLocalToHostBytes/ReadVram/WriteVram/SnapshotVram/GetTransferSnapshot/SetRasterThreads/SetAsync/SetDisplayRegisters`。

## `gs_dx11_backend.h` 要求

1. `class GSDx11Backend final : public GSRasterBackend`：
   - 构造 `explicit GSDx11Backend(const GSDx11Config &config) noexcept`；禁拷贝/移动。
   - 16 个 override 声明（与上面签名逐字一致）。
   - 私有成员：`GSDx11Config config_`；`std::unique_ptr<GSCpuBackend> cpu_`；`std::unique_ptr<GSDx11Device> device_`；`std::unique_ptr<GSDx11Vram> vram_`；`std::unique_ptr<GSDx11Shaders> shaders_`；`std::unique_ptr<GSDx11RingBuffer> vertexRing_, constRing_`；待提交批队列（`std::vector<GSPrimitiveBatch>` 或内部 `PendingBatch`，含 eval 上下文/混合映射/bbox）；`bool dxReady_=false, deviceLost_=false`；统计计数（接受/回退/回退原因计数）；诊断缓冲。
   - 私有方法：`bool TryInitializeDevice() noexcept`、`void FlushPending() noexcept`、`void PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept`、`void BindBatch(const GSPrimitiveBatch &batch, const GSDx11BlendMapping &map) noexcept`、`void OnDeviceLost() noexcept`。
2. 工厂声明：`std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)`；`std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv()`。
3. 头文件可含设备/VRAM/着色器/环/eval/config 头；不污染公有 GS 抽象头。

## `gs_dx11_backend.cpp` 要求

- `Initialize`：`cpu_ = make_unique<GSCpuBackend>(); cpu_->Initialize(vram,vramSize)`；`vram_->Initialize(vram,vramSize,*device_)`；尝试 `device_->Initialize()` + `shaders_->Initialize()` + 环缓冲 `EnsureCreated()`；任一步失败 → `dxReady_=false`、设备/着色器 Shutdown、`cpu_` 保留为唯一路径；记录 `LastError`。`SetAsync(config_.enableCpuAsync)` 传给 CPU 后端。
- `Reset`：`cpu_->Reset()`；`vram_->Reset()`；清空待提交队列；清 `deviceLost_`；`device_->MarkLost()` 状态复位口径注明。
- `Submit`：先 `FlushPending()`（保证回退顺序语义）；构造 `GSDx11EvalContext`（`dxReady/deviceLost/supportsDualSourceBlend= Caps().supportsDualSourceBlend/hasZ/目标键/批页集/GPU 页集`）；`hwEvaluate`；接受则入队（记录混合映射），否则 `cpu_->Submit(batch)` 并计回退原因。
- `LoadClut`：`FlushPending()`；CPU CLUT 备忘录（TEX0/TEX2 相同且无传输跳过 flush 与 256 项重读）；`cpu_->LoadClut(tex0,texclut)`；CLUT 槽环登记（槽数 `config_.clutSlots`，未验路径默认 OFF 的注释）。
- `BeginTransfer`/`UploadImage`：直接转 `cpu_->`（M1 传输走 CPU）；`UploadImage` 数据由 CPU 队列保管。
- `Flush`：`FlushPending()`（GPU 批落盘）后 `cpu_->Flush()`；`device_->NoteFlush()`；预算制 `CheckDeviceRemoved()`，丢失则 `OnDeviceLost()`。
- `TextureFlush`：`cpu_->TextureFlush()`；`vram_->PushGpu()` 口径注明。
- `Sync(reason)`：`Finish`/`Presentation`/`DebugReadback` 前 `vram_->PullGpu()`；`Reset` 走 `Reset()`；然后 `cpu_->Sync(reason)`。
- `Present(request)`：一期 `return cpu_->Present(request)`（GPU 路径仍由 CPU 帧回拷 raylib）；`vram_->PullGpu()` 保证帧一致；注释二期独立交换链边界。
- `ClearFramebuffer`：直接转 `cpu_->ClearFramebuffer(context,rgba)`（未验 GPU 清屏路径默认关）。
- `ConsumeLocalToHostBytes`：转 `cpu_->ConsumeLocalToHostBytes(dst,maxBytes)`。
- `ReadVram`：`vram_->ReadVram(...)`（内部先 PullGpu）；未就绪回退 `cpu_->ReadVram`。
- `WriteVram`：`vram_->WriteVram(...)` 标记 hostNewer；未就绪转 `cpu_->WriteVram`。
- `SnapshotVram`：`vram_->SnapshotVram(out)`；未就绪转 `cpu_->SnapshotVram`。
- `GetTransferSnapshot`：转 `cpu_->GetTransferSnapshot()`。
- `FlushPending`：遍历待提交批 → `PrepareEvalContext`/`BindBatch`（VS/PS/输入布局/环缓冲/采样器/blend/depth/UAV 绑定，cbuffer 上传）→ `Draw(4,1)`（单图元）→ `UnmapSlice`；批级 `sameTarget` 合批口径注明（未验默认 OFF）；失败 `OnDeviceLost()`。
- `OnDeviceLost`：粘性 `deviceLost_=true, dxReady_=false`；设备 Shutdown；后续提交全部转 CPU；诊断日志。
- 所有 HRESULT/空指针显式检查；不发未绑定的 Draw；不按单游戏硬编码。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；命名与前几轮一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；不破坏现有 CPU 路径；DX11 类型不被 CPU 路径引用。
- 若本轮截断，结尾标注「未完成: <文件/符号>」，下一轮 `-r` 续问补齐。

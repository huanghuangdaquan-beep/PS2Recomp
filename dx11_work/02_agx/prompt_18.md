# 取码阶段 · 批次 8 续：补完 `gs_dx11_backend.cpp` 剩余方法

上一轮 `gs_dx11_backend.h` 完整；`.cpp` 在 `UploadImage` 身体（`Flush` 处）中断。请从断点继续，交付 `gs_dx11_backend.cpp` 补全后的完整内容（可重复已给出的辅助结构体/函数，保持单文件自洽）。

## 必须补完的方法（签名以 backend.h 为准）

1. **`UploadImage(const uint8_t *data, uint32_t sizeBytes)`**：`FlushPending()` 后转 `cpu_->UploadImage(data,sizeBytes)`；传输完成标 `HostNewer` 与 `vramWriteEpoch_` 口径与 `BeginTransfer` 一致。
2. **`Flush()`**：`FlushPending()`（GPU 批落盘）→ `cpu_->Flush()`；`device_->NoteFlush()`；预算制 `CheckDeviceRemoved()`，丢失则 `OnDeviceLost(...)`。
3. **`TextureFlush()`**：`cpu_->TextureFlush()`；`vram_->PushGpu()` 口径注明。
4. **`Sync(GSSyncReason reason)`**：`Finish/LocalToHost/Presentation/DebugReadback` 前 `vram_->PullGpu()`；`Reset` 走 `Reset()`；随后 `cpu_->Sync(reason)`。
5. **`Present(const GSPresentationRequest &request)`**：一期 `vram_->PullGpu()` 后 `return cpu_->Present(request)`；注释二期独立交换链边界；设备丢失时仍返回 CPU 帧。
6. **`ClearFramebuffer(const GSContext &context, uint32_t rgba)`**：转 `cpu_->ClearFramebuffer(context,rgba)`；GPU 清屏路径未验默认关。
7. **`ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`**：转 `cpu_->ConsumeLocalToHostBytes(dst,maxBytes)`。
8. **`ReadVram/WriteVram/SnapshotVram`**：优先 `vram_->` 层（Read 内部先 PullGpu；Write 标 hostNewer）；设备未就绪/丢失时回退 `cpu_->`。
9. **`GetTransferSnapshot()`**：转 `cpu_->GetTransferSnapshot()`。
10. **`FlushPending()`**：遍历 `pending_` → `BindAndDrawBatch`；结束后清空队列与 `batchColorPages_/batchZPages_`；批级合批未验默认 OFF。
11. **`BindAndDrawBatch(const PendingBatch &item)`**：
    - 空指针/未就绪防护；`vram_->PushGpu()` 上传 hostNewer；解绑旧 UAV 后绑 `vram_->Uav()` 到 PS 槽 0、`Srv()` 到槽 1、CLUT SRV 槽 0（CLUT 纹理未建时注释【实现待定】）；
    - 填 `GsDrawCbCpu`（fbInfo/zInfo/scissor/texInfo/texSize/texClut/texClamp/alphaState/flags/bbox/mask + 三顶点 vPos/vCol/vTex/vZBits），`constRing_->Alloc` 上传；顶点按 `VsInputCpu` 布局填 `vertexRing_->Alloc`；
    - 绑 VS/PS/Layout/采样器/`GetBlendMapping` 对应 blend 状态/`GetDepthState`；`Draw(4,1)` 单图元；`UnmapSlice`；
    - 失败 `OnDeviceLost` 并回退该批到 `cpu_->Submit(item.batch)`（保序）。
12. **`OnDeviceLost(const char *reason)`**：粘性 `deviceLost_=true, dxReady_=false`；设备/着色器/环 Shutdown；写 `lastError_`；后续提交全部 CPU。
13. **工厂**：`CreateGSDx11Backend(const GSDx11Config &config)` 返回 `make_unique<GSDx11Backend>(config)`；`CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)`：按 `LoadGSDx11ConfigFromEnv().backend` 选 CPU 或 DX11，DX11 构造后 `SetDisplayRegisters`；DX11 初始化失败由其 `Initialize` 内部回退（工厂返回的后端内部保 CPU 兜底）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；与 backend.h 声明一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；不破坏现有 CPU 路径；DX11 类型不被 CPU 路径引用。
- 若本轮截断，结尾标注「未完成: <符号>」，下一轮 `-r` 续问补齐。

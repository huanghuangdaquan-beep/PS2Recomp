# Q1【DX11 staging + QUERY_EVENT 异步回读】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

- `GSDx11Vram::pullGpuInternal(const GSDx11PageSet *mask)`（`gs_dx11_vram.cpp:180-244`）：脏页 = gpuColor ∪ gpuZ（再 ∩ mask）；整块脏时 `CopyResource(readStaging_, gpuBuf_)`，否则按连续页段 `CopySubresourceRegion`；随后**单 staging** `Map(D3D11_MAP_READ, 0)` 阻塞等待，memcpy 回 hostVram，`Unmap`；Map 失败走 `device_->MarkLost`。
- `GSDx11Backend::Present`（`gs_dx11_backend.cpp:556-583`）：`regionPresentPull=true` 时 `PullGpuMasked(ComputeDisplayPages(displayRegs_))`，否则 `PullGpu()`；回拷后交 `cpu_->Present` 产出帧。
- 同步收割调用点：`Sync`（:536-554）、`ReadVram`（:608-615）、`WriteVram`（:617-629）、`SnapshotVram`（:631-637）、`ConsumeLocalToHostBytes`（:600-606）、`BeginTransfer`（:489-503）、`ClearFramebuffer`（:585-598）、`Submit` 拒绝回退（:415-425）、`LoadClut`（:477-479）。
- 既有脏页集：`hostNewer_/gpuColor_/gpuZ_`（`gs_dx11_vram.h:85-87`）；`PushGpu` 按 hostNewer 分段 `UpdateSubresource`；`CopyTextureMirror` 整块 `CopyResource` 到 texBuf。
- 前一版提议（round4 抽取，未合入）：`r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h`、`gs_dx11_vram.cpp`、`gs_dx11_backend.cpp`（Q6 reply），可对照其中双 staging/双 EVENT 思路，不要照抄已知问题。

## 请给的补丁（落到当前 `gs_dx11_vram.{h,cpp}` / `gs_dx11_backend.cpp`）

1. **双 staging + 双 `ID3D11Query`（`D3D11_QUERY_EVENT`）槽轮换**：提交回拷后在当前槽打 EVENT，翻转；非阻塞收割时 `GetData(DONOTWAIT)` 探测，只把已 signaled 槽的 staging 回拷 host；未就绪槽保留，下一帧再探。
2. **显示路径非阻塞**：`Present` 走非阻塞收割（不阻塞等待 GPU）；上一帧已完成的回拷结果可用于本帧，首帧/无就绪槽时允许回退 CPU（旧行为）。
3. **强制同步路径**：`Sync(Finish/LocalToHost/Presentation/DebugReadback)`、`ReadVram`、`WriteVram`、`SnapshotVram`、回放比对（`enableCompare`）必须**同步收割**（`GetData` 不带 DONOTWAIT，必要时 `Flush` 后等待），保证读到的是 GPU 最新写入。
4. **设备丢失 / Map 失败粘性**：任何 staging Map/Query 失败、device removed 判定，走既有 `OnDeviceLost`/`MarkLost` 粘性失活路径，禁止继续在损坏设备上排队；失败槽的资源清理（Release/Reset）不留泄漏。
5. **只回拷显示区 ∩ 脏页**：沿用现有 mask 页集口径；非阻塞槽未就绪时不要把整帧 4MiB 回拷；页集来源（gpuColor/gpuZ/hostNewer）与清位规则保持现状语义。
6. 线程安全：后端 `mtx_` 递归锁口径不变；staging/query 槽状态都在锁内更新。

## 交付格式

- 先给裁决要点（哪些路径必须同步、哪些可非阻塞，为什么）。
- 给**完整文件或函数级 diff**：`gs_dx11_vram.h`（成员/方法声明）、`gs_dx11_vram.cpp`（Initialize/Reset/Shutdown/收割/回拷/同步收割）、`gs_dx11_backend.cpp`（Present/Sync/Read/Write/Snapshot 调用点调整）；不省略 include、常量、注释。
- 若需要新配置项/env（如 `PS2X_DX11_ASYNC_PULL`），给出字段定义、默认值与回退口径；新行为默认不得改变现有保守路径。
- 给验证方式（可在 `smoke/` 独立自检的口径：双 Case 阻塞一致、非阻塞不黑帧、未就绪槽不回拷整帧）与未验证风险。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>

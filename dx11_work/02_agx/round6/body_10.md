# Q10（R6-D13 环形上传安全论证 + R6-D14 HW_RT 读回 fence/resolve 纪律）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

### R6-D13 环形上传安全
- RING 默认 32MiB（clamp 16–64MiB，`kPrimBytes=320B=80×uint32`）；安全论证必须覆盖：buffer 范围、对齐（2 的幂；`sizeof(GsHwVertex)=40` 不能直接作 alignment，改 16B）、回绕、GPU 未完成读取覆盖、`WRITE_NO_OVERWRITE` 语义、设备丢失/失败路径。
- 现状：`gs_dx11_ring.h/.cpp`（`GSDx11RingBuffer`：`EnsureCreated/Alloc/UnmapSlice/EndFrame/Shutdown`，`alignment_=16`，`UsedBytes/CapacityBytes`，stats `wrapCount/discardCount/mapFailCount`）；`ring.cpp:158` 保守默认未实现 ID3D11Fence 前每次 DISCARD 重置、不跨帧复用；`:206` 未实现 fence 前绝不跨帧持有切片。
- DYNAMIC_RING 实测更差（upd 773ms/s，上传耗时放大约七倍），**不要**开环形动态上传做常规测试；RING 须先独立 A/B 再组合。
- 目标硬件：HD4400/FL11_1，UMA；环形/持久缓冲类开关默认 0。

### R6-D14 HW_RT 读回 fence/resolve
- 纪律：HW_RT 后 RTV/DSV 输出不经过 vramBuf UAV，必须在每个需要主机读回的点（ReadVram/SnapshotVram/Present 前 pullGpu/`latchHostPresentationFrame`）插 GPU fence/事件做 RTV→staging→host resolve/copy；**禁止只靠 `hostNewer_` 页集推断 RTV 脏页**。
- 六处 resolve 触发点（R2-77）：BeginTransfer / UploadImage / pushGpu / pullGpu / Present / FBP 切换；UAV 回退分支 resolve 后显式 `pushGpu()` 再 `bindGpuState()`；FBP 切换 resolve 后建议显式 pushGpu（现靠 texOverlap 兜底，脆弱）。
- 现状调用点：`gs_dx11_backend.cpp` 多处 `PullGpu()`（453/480/505/514/579/611/621/640/693/720-726/750/770/785/799/822）、`PushGpu()`（670/849/1158）；`gs_dx11_vram.cpp` 双 staging + 双 `D3D11_QUERY_EVENT`（Q1），`submitCopyToSlot/harvestSlot/harvestInOrder`，`pullGpuInternal/pullGpuAsyncInternal`。
- 诊断开关 `PS2X_DX11_RESOLVE_TRACE=1`；同步本身不设关。

## 要回答的问题（先结论；D13 以论证清单为主，D14 给落点补丁）

### ① D13 环形安全论证清单
- 逐项核对现状代码：环形 buffer 范围/容量/clamp、对齐（elementStride/alignment_ 与 16B 口径）、Alloc 回绕判定、UnmapSlice/EndFrame 生命周期、MAP/DISCARD 用法、`WRITE_NO_OVERWRITE`（D3D11_MAP_WRITE_NO_OVERWRITE）语义是否正确使用；指出现状哪些保证已有、哪些缺失。
- GPU 未完成读取时回绕如何检测并拒绝覆盖：需要的 fence/查询机制（FL11_1 可用的 `ID3D11Query` EVENT / 帧序号），切片租约到何时为止；给出最小安全实现补丁或明确"维持 DISCARD 不跨帧复用"的保守裁决。
- 设备丢失/Map 失败路径：环形下能否安全降级到 staging（临时上传缓冲 + `UpdateSubresource`）；失败计数/粘性 `MarkLost` 口径；`mapFailCount/discardCount/wrapCount` 诊断字段落点。
- 与 R6-D6 batcher V2 顶点布局对齐配套的边界；DYNAMIC_RING 保持默认关的依据复述。

### ② D14 六触发点 fence/resolve 核对
- 逐点列出六处（BeginTransfer/UploadImage/pushGpu/pullGpu/Present/FBP 切换）：现状是否已插 fence/同步收割，哪些仍靠页集推断 RTV 脏页；给每处的补丁落点（文件、函数、行号区间）与应有动作。
- RTV→staging→host 的 resolve 在 DX11 用 `CopyResource`+`Map` 还是更轻 staging 路径；与 Q1 双 staging 槽轮换/异步收割的顺序关系；UAV 回退分支 resolve 后显式 `pushGpu()` + `bindGpuState()` 的落点。
- FBP 切换：显式 `pushGpu` 应放在 `activateHwTarget` 哪一步，避免重复 resolve；替换 texOverlap 兜底的判据；诊断 `PS2X_DX11_RESOLVE_TRACE=1` 的探针埋点（触发点、页集、收割结果、耗时）。
- 必须同步点与可异步点的区分；fence 过多拖慢提交的取舍。

## 交付格式

- 先结论（安全裁决：现状环形是否可跨帧复用；六触发点哪些闭环哪些缺失）。
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；诊断开关默认 0；同步纪律不设关。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留失败回退与旧路径。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>

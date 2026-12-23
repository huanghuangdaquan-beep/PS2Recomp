# Q6：DX11 异步读回——阻塞 Map(READ,0) 改 staging + EVENT 查询双槽轮换

## 现状
`GSDx11Vram::pullGpuInternal` 每次 `CopySubresourceRegion` 到 `readStaging_` 后立即 `Map(readStaging_, 0, D3D11_MAP_READ, 0, ...)` 阻塞等待 GPU；`ReadVram` / `SnapshotVram` / `PullGpu` 路径同步调用。显示路径是 GPU 写回的唯一消费者，但 `Sync / ReadVram / SnapshotVram` 这些 host 读回点必须看到完整结果。

### 待贴源码
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>

## 请给裁决与完整补丁

1. **异步双槽结构**：
   - 两个 staging 缓冲 + 两个 `ID3D11Query(D3D11_QUERY_EVENT)` 槽轮换；每批 GPU 渲染结束后 `CopySubresourceRegion` 到当前槽并 `End(query)`；
   - 收割时机：下次进入显示 Present 路径时，先查旧槽 query 状态（`GetData(S_OK)` 非阻塞），就绪才 Map 拷贝到 host；未就绪则跳过本槽（保留旧 host 数据，标记该槽未收割），不阻塞；
   - 双槽满、两槽都未就绪时的保守策略（阻塞等哪一个 / 回退同步 / 设备丢失标记）。
2. **必须同步收割的路径**：明确列出 `Sync(Finish/Presentation/DebugReadback)`、`ReadVram`、`WriteVram`、`SnapshotVram`、回放比对模式下，如何强制等待并收割全部在途槽，保证 host 可见；给出函数落点与调用顺序。
3. **精确化回拷范围**：只回拷 显示区 ∩ 脏页（gpuColor_ ∪ gpuZ_ ∩ request 矩形 / mask）；槽内只拷贝对应 `CopySubresourceRegion` 区间，避免整 staging Map 后全量 memcpy；脏页标记清除口径与 P1-5 现状一致（未回拷页保留标记）。
4. **资源生命周期**：设备丢失/Reset/Shutdown 时 query/staging 的释放与重建；UAV 解绑顺序；线程安全（后端 `mtx_` 口径）。
5. **开关与回退**：异步路径 config/env 字段（默认值，HD4400 若驱动 EVENT 查询不稳则回退现状同步 Map）；保留旧同步路径可一键回退。

输出 `=== FILE:` 围栏；完整函数体；不引入游戏特化。

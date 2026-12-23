# 本轮交付：GL 后端实现（下半）：Present / ClearFramebuffer / ConsumeLocalToHostBytes / ReadVram / WriteVram / SnapshotVram / GetTransferSnapshot + 工厂入口

承接上半。本轮补齐 `gs_gl_backend.cpp` 剩余方法与工厂入口完整源码。

## 必须覆盖（对照真实 16 纯虚签名，逐字一致）

1. **Present(request)**：
   - 显示矩形由 `GSPresentationRequest`（dispfb1/display1、preferredSource、contextFrames[2]）的 fbp/fbw/psm/display 尺寸算出；**只读回被显示矩形**，不要每帧整块 4MB 回拷。
   - 异步 readback：双 PBO 轮换 + `GL_SYNC_FENCE`，延迟取上一帧（入口收割已完成 fence，GL3.0+）；避免 `glReadPixels` 同步阻塞；frameWall 时间戳打在 pull/收割之后（对照 R2-27 / 第 E.6）。
   - 一期可仍由被包裹 CPU 后端产出 `PresentationFrame` RGBA 交回 raylib：给出何时需要 GPU 侧 staging 显示缓冲再一次 map 读回的口径；避免每帧 4MB×2 双向拷贝。
   - 明确何时才需要完整 VRAM Pull：CPU 回退图元 / ReadVram / Snapshot 时；其余只回拷显示区。
2. **ClearFramebuffer(context, rgba)**：按 frame/scissor/psm 清色；深度清理由 ZBP 拥有；失败或不支持委托 CPU。
3. **ConsumeLocalToHostBytes(dst, maxBytes)**：消费本地→主机待传字节（与 BeginTransfer/UploadImage 链路对应）；返回实际字节数；队列/缓冲口径写清。
4. **ReadVram(psm, base, bw, x, y) const**：读回前必要时插 fence/resolve；按 PSM 解码；读 host 镜像还是 GPU 缓冲的选择；不可读路径委托 CPU（const 口径保持）。
5. **WriteVram(psm, base, bw, x, y, value)**：写 host 镜像 + 标脏对应页/行；GPU 侧同步口径；脏页按真实 bbox/页交集（第 E.5）。
6. **SnapshotVram(out) const**：完整 VRAM 快照；需要 GPU→host 整块回拷的明确条件；与 Present 局部回拷的区分。
7. **GetTransferSnapshot() const**：返回 `GSTransferSnapshot`（x/y/totalPixels/copiedPixels/direction/localToHostPendingBytes）；与传输链路簿记一致。
8. **工厂入口**：`CreateGSRasterBackendFromEnv(displayRegs)` 风格函数（env `PS2X_GS_BACKEND=cpu|dx11|gl`；别名兼容）；GL 初始化失败自动回退 `GSCpuBackend`；返回接口指针；诊断 env 默认关。
9. 线程/生命周期：Present/排空在 GS 线程语义；销毁前先切 CPU 并排空；不持锁 join；设备丢失粘性标记后不再用 GL 资源。

## 约束复述

- C++20；不发明纯虚接口；不改既有签名；新后端默认 OFF；不破坏 CPU 路径；诊断开关默认关。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；未验证项单列「未验证 / 风险」，不编造实测结果或 FPS。

# 本轮交付：DX11 修复 #6 —— 同步与线程安全：保留异步 GS 线程排空语义，不卡死 EE、不乱 VU1 状态

对照当前 `gs_dx11_backend.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_device.cpp`，结合第 E.11/E.12 纪律，给出可落地补丁与结论。

## 现状（逐字引用，作为修改基线）

- `BindAndDrawBatch` 每个图元 `cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish);`（backend.cpp 422）；`GSSyncReason::Finish` 在 CPU 异步线程 `m_async=true` 时会 `WaitForQueue()` 等异步 GS 线程落盘。
- `Sync(reason)`（backend.cpp 319-336）按 Finish/LocalToHost/Presentation/DebugReadback 调 `PullGpu`；`Flush` 末尾 `CheckDeviceRemoved()` 置设备丢失。
- 设备丢失：`OnDeviceLost` 置 `deviceLost_=true`、`dxReady_=false` 并 shutdown 各子系统；`isDeviceRemovedHr` 需覆盖 `DXGI_ERROR_DEVICE_HUNG` / `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（R2-76）。

## 修复要求

1. **异步 GS 线程排空语义保留**：异步 worker 模型、kick 拷贝 GIF/VIF1 bytes、VU1→GS frontend 重叠、DMA 完成留在 kick 的 EE 线程——这些归属与等待口径不得被本轮改动破坏；排空/等待走既有 worker 队列与 `g_waitTicks` 口径。
2. **不引入 EE 线程在 VIF1 DMA 等待处卡死**：禁止在 VIF 解释循环内自旋忙等；fence 守卫在 `t_onVif1Worker` 时 early-return，票据归属 EE 线程；新 GL/DX11 路径的同步点不得反压到 EE 线程忙等（第 E.11）。
3. **VU1 状态不乱**：硬件光栅/回退路径不得改写 VU1 寄存器/微码状态；VU1 结构不支持的 block 留在精确引擎；UndoLog 回滚纪律保持（第 E.12）。
4. **跨线程锁序不变**：`mtx_`（recursive_mutex）加锁顺序、持锁/释放边界、回调重获锁的路径维持现状；禁止持锁 join；停机顺序：封提交入口 → 排空 vif1/copier/arbiter GS/vpExec → 探针 → 日志 daemon；全部 join 后才释放资源（R2-45/46）。
5. **设备丢失粘性**：Map/设备失败后 `dxReady_=false`，后续不再使用 RTV/UAV；错误码覆盖 `DEVICE_HUNG`/`DRIVER_INTERNAL_ERROR`；失败路径不继续排队 GPU 命令。
6. 明确哪些本轮改动是"线程安全关键"、哪些只是性能优化；不能在本仓库验证的并发路径标「待实测 / 未验证」，并给出最小验证步骤（异步开关、VIF1 DMA 等待点、VU1 回退计数）。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

# agx 第 3 棒落地审查（第 3 轮）：二轮 P0 处置复核 + 封板确认

承接 r_8e61e618d86a7944 / rc_a5cc48cab71a17b8。第二轮你提的 2 处 P0 与 4 项建议，处置如下，请复核是否可封板一期。

## P0-1 `ClearFramebuffer()` 时序
复核当前代码（未按你假设的“先清屏后 PullGpu”实现，现状顺序已是先回拷再清屏）：

```cpp
bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_) vram_->PullGpu();   // 先 PullGpu 回拷 GPU 脏页
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_) { vram_->HostNewer().setAll(); ++vramWriteEpoch_; }
    return ok;
}
```
即 PullGpu 在 `cpu_->ClearFramebuffer()` 之前，清屏后只标 HostNewer 标脏，不会再把旧 GPU 像素拷回覆盖清屏结果。该问题现状已满足你的改法，未做额外改动。

## P0-2 异步 GS 线程排干
- 已核对 `GSCpuBackend::Sync(GSSyncReason::Finish)`：非 Presentation 分支会 `WaitForQueue()` 阻塞等待异步队列排空再 `SyncNow`。
- `BindAndDrawBatch()` 在 `vram_->PushGpu()` 前改为：
```cpp
if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
```
确保 m_async=true 时异步 GS 线程已写完 4MiB VRAM，GPU 不读到半写入数据。（异步排干时序仍标注需运行时验证。）

## 建议项处置
1. **互斥锁（已落地）**：backend.h 增加 `mutable std::recursive_mutex mtx_;`；16 个虚方法 + `SetDisplayRegisters()`/`SetCpuRasterThreads()` 入口首行 `std::lock_guard<std::recursive_mutex> lock(mtx_)`。锁序单向：`GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend` 内部锁，未跨层反向加锁。
2. **着色器目录 env 优先（现状已满足）**：`LocateShaderDir()` 顺序为 `PS2X_GS_DX11_SHADER_DIR` env → exe 同级 `shaders/`（GetModuleFileNameW）→ CWD `shaders/` 兜底。
3. **SnapshotVram 排空 pending_（已知缺口，留二期）**：`SnapshotVram` 为 const 方法，无法在其内调非 const `FlushPending()`；`pending_` 在 Flush/Submit/帧边界排空，外部未先 Flush 直调快照存在盲区。已记入已知缺口，二期再处理。
4. **clang-cl 精度（注释记录）**：`ReleaseMode.cmake` 已注明：MSVC `/fp:precise` 已禁 FMA 收缩；若切 clang-cl 需补 `-ffp-contract=off`。

## 复编与验证（如实）
- `PS2X_ENABLE_DX11=ON` Release：成功，0 编译警告，0 错误；3 个链接警告为基线既有（LNK4006×2、LNK4088 /FORCE:MULTIPLE）。
- `PS2X_ENABLE_DX11=OFF` Release：成功，0 编译警告，0 错误，同样 3 个基线链接警告。
- 自检：硬件 D3D11 设备 FL 11.1；VS/PS HLSL D3DCompileFromFile 均 COMPILED。
- 冒烟：runner 无参/`--help` 正常退出（退出码 1，ELF 缺失异常被 main 捕获，无 0xC0000005 崩溃/挂起）。

## 请确认
1. 第二轮两处 P0 是否已闭环？当前是否还有【必须修复】P0？
2. 这版是否可以封板一期（GPU 绘制路径默认 OFF、env 显式开启、失败回退 CPU、present 仍走 raylib CPU 帧）？
3. 剩余建议项里还有没有本轮必须顺手补的？
按【必须修复】【建议改进】【确认无问题】输出，给文件:行号。

# 本轮交付：DX11 修复 #4 —— Present 只读回显示矩形，去掉每帧整块 4MiB 双向拷贝

对照当前 `gs_dx11_backend.cpp` 与 `gs_dx11_vram.cpp`，给出可落地补丁。

## 现状（逐字引用，作为修改基线）

`Present`（backend.cpp 338-351）：先 `FlushPending()` 再 `vram_->PullGpu()`（CopyResource + 阻塞 Map 读回），然后 `cpu_->Present(request)` 生成 `pixels` 交 raylib：

```cpp
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}
```

`PullGpu`（vram.cpp `pullGpuInternal`）先按 `gpuColor_|gpuZ_` 脏页 CopyResource 到 staging，再 `Map(READ,0)` 阻塞同步映射，按脏页 `memcpy` 回 host。

## 修复要求

1. **只回拷显示区域**：显示矩形由 `GSPresentationRequest`（dispfb1/display1、preferredSource、contextFrames[2]）的 fbp/fbw/psm/display 尺寸算出；Present 只读回该矩形，不要每帧整块 4MiB 回拷。
2. **GPU 侧 staging 显示缓冲**：给出 GPU 侧先拷到一张 staging 显示缓冲、再一次 map 读回的路径；避免每帧 4MiB×2 双向拷贝；异步收割优先（对照 R2-15 / 第 E.6）。
3. **完整 PullGpu 的明确条件**：只有 CPU 回退图元需要主机可见像素、`ReadVram`、`SnapshotVram`（或调试读回）时才整块回拷；其余 Present 路径只回显示区。逐条列清触发点。
4. **frameWall 口径**：帧墙时间戳打在 pull/收割之后，避免 GPU 背压/读回阻塞被计入下一帧 Present 间隔（R2-27）；guest 帧与 host 呈现次数分开统计（第 E.16）。
5. 一期仍由被包裹 CPU 后端产出 `PresentationFrame` RGBA 的部分要写清；不能落地的优化标「待实测 / 未验证」。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

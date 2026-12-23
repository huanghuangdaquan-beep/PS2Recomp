# 本轮交付：CPU 后端优化 #1 —— 脏矩形 / 局部 scanline Present（函数级 diff）

对照 `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`，给低风险优化补丁；不要泛泛而谈，要落到具体函数签名与改动行。

## 现状（逐字引用，作为修改基线）

`CopyFrameToHostRgba`（4123-4199）每次 `outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u)`，双层循环逐像素解码整张显示帧：

```cpp
outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
...
for (uint32_t y = 0; y < height; ++y)
{
    uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
    for (uint32_t x = 0; x < width; ++x)
    {
        ... // CT32/CT24/CT16 解码
    }
}
```

`PresentFromLocalMemory`（4247-4365）经 `copySource` 调 `CopyFrameToHostRgba` 得到 `pixels`，双 CRT 分支还要把整张 `result.pixels` 先填背景色再逐通道混合；`PresentationFrame` 携带 `std::vector<uint8_t> pixels` 交上游 raylib 上传。

## 优化要求（低风险，可回滚）

1. **局部 scanline 转换**：跟踪本帧相对上一帧变动的 scanline/矩形（光栅写入页/行簿记可复用现有 PageSpan/脏页口径）；只解码/转换变动行，未变动行沿用上帧像素；给出脏矩形判定在哪个函数登记、Present 时如何合并。
2. **避免全帧 pixels 分配/全量上传**：减少 `std::vector<uint8_t> pixels` 全帧重建；若上游 raylib `UpdateTexture` 只吃整纹理，说明局部上传在当前呈现层的可行边界（哪些能改、哪些受接口限制），不要假设上游已有局部 API。
3. **函数级 diff**：对 `CopyFrameToHostRgba` / `PresentFromLocalMemory` / `copySource` 给出改动后的完整函数或逐段 diff；保持现有帧一致性语义（capture 快照、behind 队列、preferredSource、双 CRT 合成、alpha 归一化）不被破坏。
4. **风险标注**：脏矩形与隔行场模式（INT/FFMD）、双缓冲清屏竞态的交互要写清；无法在本仓库验证的标「待实测 / 未验证」。

## 约束复述

- 不破坏 CPU 路径既有正确性；新行为默认可经 env 关回旧路径；诊断开关默认关；不改纯虚接口/ABI。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

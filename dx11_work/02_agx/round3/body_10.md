# 本轮交付：DX11 修复 #1 —— 去掉每图元 Flush/Sync/PushGpu 往返；脏页按真实 bbox 精确求交

对照当前源码 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` 与 `gs_dx11_vram.cpp`，给出可落地补丁（完整替换文件或逐文件 diff）。

## 现状（逐字引用，作为修改基线）

`gs_dx11_backend.cpp` 匿名命名空间内的整行估页：

```cpp
GSDx11PageSet EstimateTargetPages(uint32_t baseBlocks, uint32_t fbw, uint8_t psm, const GSDx11Bbox &box) noexcept
{
    if (!box.valid || fbw == 0u) return {};
    const uint32_t bpp = (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S || psm == GS_PSM_Z16 || psm == GS_PSM_Z16S) ? 2u : 4u;
    const uint32_t strideBytes = fbw * 64u * bpp;
    const uint32_t startByte = baseBlocks * 256u + static_cast<uint32_t>(box.minY) * strideBytes;
    const uint32_t rows = static_cast<uint32_t>(box.maxY - box.minY + 1);
    return GSDx11PageSet::pagesForRect(startByte, rows * strideBytes);
}
```

`BindAndDrawBatch` 当前每个图元先排空 CPU 再推 GPU（backend.cpp 422-423）：

```cpp
if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
vram_->PushGpu();
vram_->UnbindUav();
```

`Submit` 把整行估算的页集并入批脏页（backend.cpp 234/238）。

## 修复要求

1. **排空/上传只在批次边界或 flush 时做一次**：不得每个图元都 `cpu_->Flush()` + `Sync(Finish)` + `PushGpu()`；异步 GS 线程排空语义保留（见第 16 轮纪律），同步点选择不得引入 `glFinish`/阻塞映射式等待。
2. **脏页按图元 bbox 精确到扫描行/页**：替换 `EstimateTargetPages` 的整行 `fbw*64*bpp` 估法——按 bbox `minX..maxX` 落在每行对应的页集合求交（颜色页 / 深度页分开），小三角形不得标脏大片页；页集与 `gpuColor_/gpuZ_`、`batchColor_/batchZ_` 求交口径对齐第 E.5。
3. **只上传真正脏的页**：`PushGpu` 仍按页集上传；派发只覆盖 activePages（对照 R2-72），不要空转退化实例/线程；初始化/回写同理。
4. **回退图元的脏页口径**：CPU 回退图元（`cpu_->Submit`）仍需保守标脏，但要说明哪些页必须标、能否按 bbox 收窄；不得漏传 CPU 回退像素。
5. 给出改动涉及的文件与函数；若某项只能给设计建议不能给代码，明确标注「待实测 / 未验证」。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

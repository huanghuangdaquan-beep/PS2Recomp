# Q3【DX11 纹理镜像增量拷贝】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

- `GSDx11Vram::CopyTextureMirror()`（`gs_dx11_vram.cpp:137-150`）：每次 flush 都 `CopyResource(texBuf_, gpuBuf_)`，整块 4MiB（1024×512×4B）；`texBuf_/texSrv_` 为 t1 只读镜像。
- 脏页集：`hostNewer_/gpuColor_/gpuZ_`（`GSDx11PageSet` 位图）；`PushGpu` 已按 hostNewer 分段 `UpdateSubresource`；`PullGpuInternal` 按 gpuColor∪gpuZ（∩mask）分段 `CopySubresourceRegion`。
- 镜像采样绑定：`gs_dx11_backend.cpp:741-742`（t1 绑 texBuf_/texSrv_；CLUT t0 空，enableClutSample 默认关）、`:823`（BindAndDrawGroup 同口径）。
- 纹理源：GPU 写（Submit 放行图元）进 gpuBuf_；Host→Local（UploadImage/BeginTransfer 方向 0/2）改 hostNewer_ 后由 PushGpu 上行；Local→Local 拷贝走 CPU。

## 请给的补丁（落到当前 `gs_dx11_vram.{h,cpp}` / `gs_dx11_backend.cpp`）

1. **增量方案**：按脏页集（gpuColor_/gpuZ_/hostNewer_ 中需要镜像的源）用 `CopySubresourceRegion` 逐页/逐段拷到 texBuf_，srcBox/dstBox 按页偏移换算（256B 页、fbw 行宽、PSM 几何口径与 `gs_dx11_pages_estimate.h` 一致）；或维护一张 buffer 脏页表驱动上传。给出页→矩形的换算函数，覆盖 CT32/CT16/Z32/Z24/T8/T4 的页宽/行高差异。
2. **首次全量**：镜像资源创建/Reset 后首帧必须全量 `CopyResource`（或等价分段铺满），之后才允许增量；镜像失效（Reset/设备丢失恢复/纹理 PSM 切换）时重置全量标记。
3. **页集来源与清位**：哪些脏页触发镜像更新（GPU 写回读方向不需要镜像；纹理采样只看 t1）；增量拷贝后清位口径与 PushGpu/PullGpu 不冲突；Host→Local 上传后镜像何时刷新。
4. **采样一致性/屏障**：D3D11 无需 GL 式 R2T 屏障，但需说明资源状态/绑定顺序（CopySubresourceRegion 在 PS 采样前完成）、并发锁（mtx_ 口径）、与非阻塞回读（Q1 异步槽）的顺序关系；不得出现采样到半更新镜像。
5. **带宽收益估算**：i3-4170 + HD4400、DDR3-1333 UMA ≈20.8GB/s 口径下，整块 4MiB/帧 vs 典型脏页增量（给每帧脏页占比假设与带宽/帧耗时账），说明增量方案的预期收益与残余风险；不要脱离该硬件给结论。
6. 开关/回退：新增 env（如 `PS2X_DX11_INCREMENTAL_MIRROR`）默认值口径；增量失败回退整块 CopyResource，不产生撕裂黑块。

## 交付格式

- 裁决要点（增量 vs 全量的判定、页集取舍、屏障口径）。
- 完整文件或函数级补丁：vram.h（成员/方法）、vram.cpp（镜像增量/全量/失效重置）、backend.cpp 调用点；不省略 include/常量/注释。
- 验证方式（smoke 自检：首帧全量、增量后 t1 采样与 CPU 逐像素一致、脏页集变化时不漏拷）与未验证风险（页几何边界、PSM 切换、跨帧脏页叠加）。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h>>>

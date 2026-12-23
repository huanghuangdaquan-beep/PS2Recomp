# Q4（R6-D5）DX11 纹理镜像增量同步（按 round5 Q3 方案落地可直接编译补丁）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- `GSDx11Vram::CopyTextureMirror()`（`gs_dx11_vram.cpp`）：每次 flush 都 `CopyResource(texBuf_, gpuBuf_)`，整块 4MiB（1024×512×4B 口径）；`texBuf_/texSrv_` 为 t1 只读镜像，PS 采样绑定在 `gs_dx11_backend.cpp`（t1 绑 texBuf_/texSrv_；CLUT t0 空，enableClutSample 默认关）。
- 脏页集：`hostNewer_` / `gpuColor_` / `gpuZ_`（`GSDx11PageSet` 位图，见 `gs_dx11_vram.h`）；`PushGpu` 已按 hostNewer 分段 `UpdateSubresource`；`pullGpuInternal` 按 gpuColor∪gpuZ（∩mask）分段 `CopySubresourceRegion`。
- 纹理源：GPU 写（Submit 放行图元）进 gpuBuf_；Host→Local（UploadImage/BeginTransfer 方向 0/2）改 hostNewer_ 后由 PushGpu 上行；Local→Local 拷贝走 CPU。
- round5 Q3 已裁决方案（参考回执，含页集口径与回退判据）：
  - gpuBuf/texBuf 均为 4MiB 1D StructuredBuffer；增量走连续脏页合并 `CopySubresourceRegion`（BOX 按字节，`DstX=startByte`），与 PushGpu/pullGpuInternal 口径一致、拷贝期 PSM 无关；另补 PSM 页↔像素几何换算函数。
  - **独立 `mirrorDirty_` + `mirrorNeedsFullSync_`**：不复用 hostNewer/gpuColor（前者上传后即清、后者回拷后即清，会漏拷/误清）；首帧/Reset/设备恢复强制全量；GPU Draw、PushGpu 分别 OR 并入。
  - 回退全量条件：开关关、需全量标记、脏页占比 ≥75%、连续段 >32、区间越界/未按 4B 对齐；PSM 切换不强制全量（字节等价）；无纹理图元时保留脏页给下一次。
  - 开关 `PS2X_DX11_INCREMENTAL_MIRROR` 默认 0；带宽账按 HD4400/UMA 口径（见回执）。
- 目标硬件：i3-4170（2C4T）+ HD4400，12GB DDR3-1333 UMA ≈20.8GB/s；收益估算必须落在该口径，不得脱离硬件给数字。

## 要回答的问题（逐条先结论后代码，补丁可直接对照现有签名落地）

### ① 页→矩形换算与增量拷贝
- 给出脏页集（需要镜像的源页集）经 `CopySubresourceRegion` 逐段拷到 texBuf_ 的完整实现：srcBox/dstBox 按页偏移换算（256B 页、fbw 行宽、PSM 几何口径与 `gs_dx11_pages.h` 现有页集一致）；覆盖 CT32/CT16/CT16S/Z32/Z24/T8/T4 的页宽/行高差异；连续脏页合并成段的判定（相邻页字节连续才合并）。
- 完整函数：`UpdateMirrorIncremental()`（或沿用 `CopyTextureMirror()` 改名/分派，标明落点）、页→字节段换算 helper、全量 `CopyResource` 路径。

### ② 首次全量与失效重置
- 镜像资源创建/Reset 后首帧必须全量 `CopyResource`（或等价分段铺满），之后才允许增量；镜像失效（Reset/设备丢失恢复/纹理 PSM 切换/设备 lost 粘性恢复）时重置全量标记；说明各失效点的插入位置（`Reset()`、`handleDeviceLost`、Initialize、backend OnDeviceLost 回调链）。

### ③ 页集来源、清位口径与并发
- 哪些脏页触发镜像更新（GPU 写回读方向不需要镜像；纹理采样只看 t1）；增量拷贝后清位口径与 PushGpu/PullGpu 不冲突；Host→Local 上传后镜像何时刷新；GPU Draw 与 PushGpu 分别如何 OR 并入 `mirrorDirty_`。
- 资源状态/绑定顺序：`CopySubresourceRegion` 必须在 PS 采样前完成；并发锁（`mtx_`/现有锁口径）；与异步回读（Q1 双 staging 槽）的顺序关系；不得采样到半更新镜像。

### ④ 边界页与跨路径交接
- 边界页（页内部分行脏）如何求交不漏不重；UAV 软路径与 HW_RT 路径切换时，增量页集需要在哪几个 resolve 点强制交接（与 R6-D14 fence/resolve 纪律配套，只列落点，不展开 R6-D14 补丁）。
- 增量上传/下载脏页判定能否复用 CPU 侧脏行缓存（R6-D7）的页/行口径，给结论与边界。

### ⑤ 带宽收益估算与验收
- i3-4170 + HD4400、DDR3-1333 UMA ≈20.8GB/s 口径下：整块 4MiB/帧 vs 典型脏页增量（给每帧脏页占比假设区间与带宽/帧耗时账），预期收益与残余风险；不预设提速数字。
- 验收口径：smoke 自检首帧全量、增量后 t1 采样与 CPU 逐像素一致、脏页集变化时不漏拷；开关 0/1 两次运行旧路径零改动。

## 交付格式

- 裁决要点（增量 vs 全量判定、页集取舍、屏障口径）。
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新 config 字段定义、env 名 `PS2X_DX11_INCREMENTAL_MIRROR`、默认 0、读取落点（`gs_dx11_config.cpp`/`gs_dx11_config.h` 对应位置）；关时沿用现状整块 CopyResource，旧行为零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；新路径保留能力探测与 CPU/旧路径回退。

## 现状源码与参考回执 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h>>>
<<<FILE:dx11_work/02_agx/round5/live/reply_03_03r.md>>>

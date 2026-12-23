# Q7【DX11 渲染级逐像素自检 / 回放 harness 设计】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

- 既有对比自检：`smoke/gs_compare_selfcheck.cpp`（CPU↔glhw，同 4MiB vram、同组 batch，Present 后逐像素 `GSMem::ReadCT32` 比较，输出 diff/总数/首差异坐标；Case：纯色三角、CT32 纹理、ABE、xyoffset）。
- DX11 后端：`GSDx11Backend(config)`（`gs_dx11_backend.h:29`），`Initialize(vram,size)` → `Submit/LoadClut/BeginTransfer/Flush/TextureFlush/Sync/Present/ReadVram...`；内部持 `cpu_` 回退；准入拒绝时整图元回退 CPU；可观测计数 `AcceptedCount/FallbackCount/ClutSkipCount/RejectCount(reason)`。
- DX11 配置：`GSDx11Config`（`PS2X_DX11_SAME_STATE_BATCH`、`PS2X_DX11_HW_BLEND`、`enableTextureSampling`、`enableClutSample`、`preciseDirtyPages` 等，默认口径见 config.h）。
- 限制：当前准入仅放 3 顶点三角族；索引纹理/CSM2/深度测试/xyoffset 等未解锁项回退 CPU；自检必须如实记录 accepted/fallback 计数，不伪造通过。

## 请给 `smoke/dx11_compare_selfcheck.cpp` 完整设计

1. **同构双后端流程**：两份独立 4MiB vram（CPU 参考 / DX11），同一组 `GSPrimitiveBatch` 与 `GSPresentationRequest`，分别 `Initialize → Submit(序列) → LoadClut(需要时) → Flush → Sync(Finish) → Present`；DX11 侧记录 `AcceptedCount/FallbackCount/RejectCount`。
2. **逐像素比较**：帧矩形内按 PSM 经 GSMem 读回（CT32/CT16 口径），CPU vram 与 DX11 `ReadVram`/快照逐像素比对，输出 diff 像素数/总数、首差异坐标、每 Case 的 accepted/fallback 计数；拒绝回退的用例单独标注 `FALLBACK`，不计入 GPU 像素一致率。
3. **用例矩阵**（每个给 batch 构造要点，对照 gs_compare_selfcheck.cpp 风格）：
   - A 纯色三角（CT32，zmask=1/ztst=Always）；
   - B CT32 纹理（tme=1，tcc=0，简单 UV，REPEAT）；
   - C T8 + CLUT（索引纹理，CLUT 256 色；前置 Q2 开关）；
   - D ABE 混合（alpha 组合固定 src/dst，顶点 alpha 与纹理 alpha 分别覆盖）；
   - E xyoffset 非零（12.4 定点；当前准入回退 CPU，标注 FALLBACK 行为）；
   - F Z 写/测（Z32，zmask=1，ztst=Always；对比深度写入后的颜色帧；未解锁项如实标注）。
4. **默认开关改 1 的判定门槛**：给出 `PS2X_DX11_SAME_STATE_BATCH`（同态合批）与 `PS2X_DX11_HW_BLEND`（GPU 混合）从默认 0 翻 1 的量化门槛——如哪些 Case GPU accepted 率、像素一致率（diff 像素占比阈值）、连续帧/多 bbox 用例无回退、HD4400 真机通过；分开关给门槛，不捆绑。
5. **构建与运行口径**：独立于 runtime 构建的 smoke 程序；`PS2X_ENABLE_DX11=ON` 编译依赖；WARP/硬件设备失败的退出码口径；env 开关清单（与 config.h 一致）。
6. **未验证风险**：回退 CPU 用例的一致性不算 GPU 验收；CLUT/纹理未解锁用例只能记 FALLBACK；逐像素比较受反深度/未归一化口径限制的部分如何标注。

## 交付格式

- 先给裁决要点（harness 边界、双后端隔离、计数口径、门槛分级）。
- 给**完整可编译的 harness 源码**（`=== FILE: smoke/dx11_compare_selfcheck.cpp ===` 块），含 batch 构造、双后端驱动、比较与统计输出、main 退出码；需要的辅助结构/常量一并给出，不省略 include。
- 给构建脚本口径（可对照 `compile_dx11.bat`）与未验证风险。

## 现状源码 FILE 块

<<<FILE:dx11_work/03_impl/smoke/gs_compare_selfcheck.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/gs_types.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/gs_backend.h>>>

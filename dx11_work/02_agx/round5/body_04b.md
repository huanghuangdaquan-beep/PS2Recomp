# Q4【DX11 batcher V2 合入对照清单】

## 背景

- 现状 HEAD=dd71039：`GSDx11Backend` 自写 `FlushPending` / `DrawStateSig` / `BindAndDrawGroup`（TRIANGLELIST、全对 bbox 拆批、签名已补 `dimx` uint64、xyoffset/aref/datm/aem/colclamp/fogPack/ctxt 等）。准入仅放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU。
- round4 抽取的 V2 提议（未合入，见文末 FILE 块）：`gs_dx11_batcher.{h,cpp}`（含 continuation_from_Upload）、`gs_dx11_tex_state.{h,cpp}`、`shaders/gs_dx11_tex_sample.hlsl`；另有 blend_depth/present/stats/sync_safety 等模块在 round4 回复正文描述过、未单独抽文件，以仓库现状为准。
- 仓库 GSMem 寻址口径：`ps2xRuntime/include/runtime/gs/ps2_gs_psm*.h` 的 `TargetPixelOffset/BlockOffset`、`PixelStorageTraits::Read`；`tbp0/cbp` 为 256B 块号，`tbw/cbw` 为 64px 宽单位。

## 请给一份"合入对照清单"（不是直接重写整个后端）

1. **文件清单与 CMake 接入**：哪些 round4 文件可直接新增进 `PS2X_ENABLE_DX11` 构建；哪些函数与现状 `FlushPending/BindAndDrawGroup/BindAndDrawBatch` 替换、哪些共存；重复/冲突的类名、CB 布局、签名字段以哪边为准；新增文件的 include 路径与编译单元。
2. **共存开关**：`PS2X_DX11_BATCHER_V2` 默认 **0** 时如何保证旧路径逐字不变（旧 `FlushPending` 不被 V2 路径旁路、签名/合批判定仍走现状）；开关=1 时 V2 路径的准入回退链。
3. **UAV 软路径拓扑改法**：V2 的 TRIPLESTRIP/TRIANGLEFAN/SPRITE → TRIANGLELIST 展开；独立三角 VB 直 `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`；与现状全对 bbox 拆批的取舍；展开顶点的 winding/重复顶点口径。
4. **tex_state / HLSL 闭式 swizzle 与仓库 GSMem 逐 bit 对齐**：列出 `TargetPixelOffset/BlockOffset/PixelStorageTraits` 与 HLSL 采样索引/CLUT 寻址的对应点；哪些不一致必须改 HLSL、哪些改 C++；T8/T4/T8H/T4HL/T4HH 高位通道、镜像/repeat/clamp、线性过滤口径。
5. **UAV 冲突拆批**：tile 位图方案 vs 现状全对 bbox；状态变化（纹理/CLUT/混合/深度/签名）触发拆批的条件；跨批资源生命周期。
6. **风险与回退**：V2 路径已知未验项（HLSL 风险见 `gs_uav_ps.hlsl` 头注释）；开关关闭时的行为保证；不要引入游戏特化。

## 交付格式

- 先给对照表（文件/模块 | 现状 | V2 提议 | 处置：直接新增 / 替换 / 共存 / 弃用 | 前置条件）。
- 对必须改的接口/签名/CB 布局给函数级补丁；纯清单条目说明理由即可，不要省略已引用文件的 include/常量。
- 给验证方式（旧路径开关 0 自检不变；V2 开关 1 用例覆盖）与未验证风险。

## 现状与参考 FILE 块

### 现状仓库
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>

### round4 V2 抽取（未合入）
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.continuation_from_Upload.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.h>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl>>>

### 补充现状文件
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h>>>
<<<FILE:ps2xRuntime/CMakeLists.txt>>>

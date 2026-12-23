# Q4 续问（上轮只给了公式/架构裁决，未交付代码补丁；且自检用例清单在第 2 条截断）

请基于上轮已确认的裁决，补齐可落地代码，全部用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏：

1. **HLSL 补丁**（`src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`）：按上轮位分解表实现各 PSM 的闭式 swizzle 寻址函数（CT32/CT24/Z32/Z24、CT16/CT16S、T8、T4），替换 `FetchTexelRaw` 现有线性 pitch 寻址；word 索引/字内移位/半字节移位换算与上轮口径一致；保留 `UnpackRgba8/UnpackRgba16`；CLUT 查找走 512 项 R32_UINT 纹理。
2. **C++ 状态补丁**：
   - `gs_dx11_tex_state.h/.cpp`：`BuildDx11TexSampleConstants` 的 tbw 口径（去掉 `max(1,...)` 与仓库 `PageId` 对齐）；CLUT 缓存改走 `GSMem::PixelStorageTraits::Read` 解码（CSM1 块交换 / CSM2 线性），TEXA ta0/ta1/aem 不硬编码；`ComputeDx11ClutPages` 按实际访问页求掩码；新增 `GSDx11TexConfig` 字段（索引纹理 / CSM2 CLUT / 深度图采样默认 OFF，env kill-switch）。
   - 只读镜像 `GSDx11TexReadMirror::SyncPagesFromWritableVram`：脏页∩neededPages 合并连续区间、`CopySubresourceRegion` 增量、只清已拷页；失效口径（Host 写/UploadImage/WriteVram、RT 复用为纹理、TextureFlush、CLUT 变更）。
3. **自检用例**补完第 2 条边界坐标清单（跨块/跨页/非对齐进位）。
4. 注意：CSM 极性请以仓库 `ps2xRuntime` 现有 tex0 解码口径为准复核并在补丁注释标明；若上轮裁决与仓库源码冲突，以源码为准并说明。

所有围栏闭合，函数体完整不省略；保留 CPU 回退。

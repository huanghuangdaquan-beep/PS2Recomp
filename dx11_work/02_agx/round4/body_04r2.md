# Q4 续问 2（HLSL 块在 `SampleGsTexture` 中段截断，围栏未闭合）

从截断处继续：
1. 补完 `gs_dx11_tex_sample.hlsl` 剩余函数体并闭合围栏；
2. 继续交付 C++ 补丁：`gs_dx11_tex_state.h` / `.cpp`（tbw 口径、CLUT 走 GSMem Read 解码、TEXA 不硬编码、ClutPages 精确掩码、新 `GSDx11TexConfig` 开关字段与 env）；`GSDx11TexReadMirror::SyncPagesFromWritableVram` 增量脏页同步与失效口径；
3. 补完逐像素自检用例边界清单。
围栏必须闭合，函数体完整。

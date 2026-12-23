# Q6 续问（承接 c_de24473e32f11f94）：补全自检文件 + ②③④

上一轮在 `dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp` 的 Case 8（顶点溢出 spillUploads）处截断，围栏未闭合；② UploadFrame/present helper 抽取、③ 冷构建+sccache T0–T3 采样、④ `PS2X_FAST_ITER` 关 LTO 口径尚未交付。请按下面补齐，不要重写已交付的 Case 1–7 逻辑。

1. **先完整重发自检源文件**（`=== FILE: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp ===` 围栏成对），含 Case 8 顶点溢出/spillUploads 校验、main/自检入口、断言判据（颜色 diff=0/65536 口径、合批计数、split/溢出回退计数）、最小设备/后端桩接口与数据构造；不省略 include/常量/注释。
2. **② D9 UploadFrame / present helper 补充抽取**：定位 DX11 帧上传与 present helper（UploadFrame/回拷/呈现缓冲路径）；给完整函数体补丁或抽取清单（函数签名、落点、被谁调用、回退边界）；说明哪些路径走 staging/回拷、哪些直接呈现，避免重复拷贝。
3. **③ 独立目录冷构建 + sccache T0–T3 采样脚本与验收口径**：基于现有 `dev_build_ninja.ps1`，给补全/核对：冷 configure（无缓存）→ T0 全量编译 → T1 改单 cpp → T2 改 runner 头 → T3 再改单 cpp 的 sccache 命中率/重编译耗时采样口径（`--show-stats` 读回、命中/未命中/重编译目标数、Stopwatch 秒数）；给可落盘 pwsh 7 脚本片段（含 `-ZeroStats`/`-DisableSccache` kill-switch、Jobs 建议 4/内存紧 3）与通过/失败判据（命中率、相对基线迭代编译耗时）；不删已有缓存。
4. **④ ReleaseMode.cmake /GL+/LTCG 迭代口径（`PS2X_FAST_ITER`）**：ON 时关 LTO/IPO（去掉 `/GL`/`/LTCG`/INTERPROCEDURAL_OPTIMIZATION），保留 `/O2`/`/Ob2` 等非 LTO 优化；默认 OFF，发布基线不受影响；`/fp:precise` 位精确保留、不改 CPU 基线；给 CMake 完整段补丁与 env/option 读取落点。

约束：新路径默认关；保留手写/CPU 回退；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化；不预设加速比；收益/风险分别标注。

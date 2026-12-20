# 续问 2：上一轮又截断，请只补 G 尾 + H + I

上一轮在 `kProfileBScales` 数组处截断。请续完，不重复 A–F，尽量精简片段。

## G 尾（perf_ladder.h 常量）

补完口径 B 13 档数组：`{0.35,0.40,0.50,0.60,0.70,0.80,0.90,1.00,1.15,1.30,1.50,1.75,2.00}`；`kProfileBDownRatio=0.92f`、`kProfileBUpRatio=0.97f`、`kProfileBLockSec=15u`；注释保留「两份口径并列，本机实测为准，PERF_LADDER=0 默认关」。

## H. 老电脑优化补充项（逐条给结论 + 标注，不必长代码）

1. 空图元/退化三角形/bbox 零像素 CPU 侧剔除（SKIP_EMPTY 位掩码）；透明零贡献批次一期只计数。
2. Present 拷贝削减：LOCAL→HOST 不建模；现有 latch→memcpy→UpdateTexture 链不动；列出可削减点（若无则说明）。
3. FINISH 一期单次往返；不做重叠历史/GPU 时间戳（GPU_TIMING=0）。
4. 线程红线：stop 原子标志 + CV + join；先封提交入口再 notify 再 join；禁 detach；探针线程随退出序列结束；一期 CPU_ASYNC=0 不新增后台线程。在后端注释写清。
5. 编译基线：x86-64-v2；禁 /fp:fast；AVX 运行时 CPUID 探测失败回退 SSE4.2。

## I. CMake 更正后的完整片段

真实目标 `ps2_runtime`（CMakeLists.txt:378）。给出完整 CMake 片段：option(PS2X_ENABLE_DX11 OFF)；if(WIN32 AND PS2X_ENABLE_DX11)：target_sources(ps2_runtime PRIVATE 7 个 dx11 .cpp)、target_include_directories、target_compile_definitions(PS2X_ENABLE_DX11=1)、target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler)、HLSL 拷贝 custom target 被 ps2_runtime 依赖；else() 完全排除。

## 约束

完整片段不省略号；命名一致；不改纯虚签名；不破坏 CPU 路径。若截断标注「未完成: <节>」。

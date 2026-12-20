# 续问：补读同步轮被截断，请从 G 节中断处续完

上一轮回执在 G 节（自适应分辨率梯子口径）处截断，H（老电脑优化补充项）与 I（CMake 目标名更正）尚未给出。请按原要求续完，不要重复 A–F。

## G. 自适应分辨率梯子（续完）

- 口径 A（你现有 perf_ladder）：6 档 `{0.35,0.45,0.55,0.70,0.85,1.00}`，降 `<target-2` / 升 `>target+1`，2s/6s 冷却，稳 3s 锁 10s。
- 口径 B（上游补篇）：13 档 `{0.35,0.4,0.5,0.6,0.7,0.8,0.9,1.0,1.15,1.3,1.5,1.75,2.0}`；占比 <92% 降档、>97% 升档，15s 锁定期。
- 要求：在 `gs_dx11_perf_ladder.h` 顶部注释集中并列两份口径，标注「两份口径并列，落地前以本机实测为准，不预设 auto 可用」；`PERF_LADDER=0` 默认关。给出需要集中存放的常量字段定义片段（档位数组、降/升阈值、锁定期秒数），不要求实现自适应调度。

## H. 老电脑优化补充项（逐条核对 + 必要标注）

1. 空图元/退化三角形/包围盒零像素先在 CPU 侧剔除（对应 `SKIP_EMPTY` 位掩码）；透明零贡献批次一期只计数、不剔除。
2. Present 拷贝削减：`ConsumeLocalToHostBytes` 不建模 LOCAL→HOST；现有 `latchHostPresentationFrame→memcpy→UpdateTexture` 链不动，列出可削减点（若有）。
3. FINISH 同步：一期单次往返；不做重叠历史/GPU 时间戳（`GPU_TIMING=0`）。
4. 线程生命周期红线：任何新增 GS/提交/探针线程必须有 stop 原子标志 + 条件变量 + join；停机顺序先封提交入口再 notify 全部 CV 再 join；禁止 detach；探针守护线程随运行时退出序列结束。一期 `CPU_ASYNC=0` 不新增后台线程；在后端注释写清这条红线。
5. 编译基线：x86-64-v2（SSE4.2/POPCNT）；禁 `/fp:fast`；AVX/AVX2 走运行时 CPUID 探测、失败回退 SSE4.2。

## I. CMake 目标名更正（事实）

- 真实静态库目标：`ps2_runtime`（`ps2xRuntime/CMakeLists.txt:378 add_library(ps2_runtime STATIC ...)`，GS 源显式列在 378–399）。
- 上一轮 CMake 片段里 `PS2X_RUNTIME_TARGET=ps2xRuntime` 是占位错误。请给出更正后的完整 CMake 片段：`target_sources(ps2_runtime PRIVATE ...)`、`target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler)`、include 目录挂 `ps2_runtime`；HLSL 拷贝 custom target 被 `ps2_runtime` 依赖；`else()` 分支完全排除 DX11 源与系统库。

## 约束

- 补丁给完整片段，不省略号；与既有命名/类型一致；不改纯虚签名；不破坏 CPU 路径。
- 若再次截断，结尾标注「未完成: <节/片段>」。

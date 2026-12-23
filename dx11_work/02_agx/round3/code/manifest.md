# round3 代码清单（manifest）

## 阻断状态（2026-12-21）

本轮 P0-1（OpenGL 后端）、P0-2（DX11 六项修复）、P1（CPU 优化）、P2（VIF1/VU1 排查）**均未从 4 Neon 取到代码**：上游 `generate` mutation 持续返回 `code=1060 Precondition check failed.`（详见上级目录 `conversation.md` 轮 01 记录与排除清单）。

因此本目录当前**没有任何已落盘的后端源码文件**；下表用于上游恢复后逐文件标注【完整】/【截断/仅片段】。

## 目标文件规划（待取码后回填；相对仓库根 `ps2xRuntime/`）

### P0-1 OpenGL 3.3 Core GS 后端
| 相对路径 | 计划内容 | 状态 | 来源 reply |
|---|---|---|---|
| `include/runtime/gs/gl/gs_gl_backend.h` | 后端类声明、16 纯虚覆盖、私有成员、计数容器 | 待取码 | reply_02 |
| `src/lib/gs/gl/gs_gl_device.cpp/.h` | WGL 上下文、能力分级 4.6→4.3、扩展/持久映射探测、生命周期 | 待取码 | reply_03 |
| `src/lib/gs/gl/gs_gl_vram.cpp/.h` | VRAM 承载、纹理四路径、CLUT/PSM、写回屏障、深度按 ZBP | 待取码 | reply_04 |
| `src/lib/gs/gl/gs_gl_ring.cpp/.h` | 顶点/常量环、状态键、溢出 spill、合批发射 | 待取码 | reply_05 |
| `src/lib/gs/gl/gs_gl_state.cpp/.h` | 状态分组/参数级去重 | 待取码 | reply_05 |
| `src/lib/gs/gl/gs_gl_shaders.cpp/.h` | GLSL 430 VS/PS、采样/混合/深度/日期路径、编译缓存 | 待取码 | reply_06 |
| `src/lib/gs/gl/gs_gl_backend.cpp` | 16 虚方法实现上半 + 下半（Present PBO/fence、VRAM 读写、Snapshot、工厂） | 待取码 | reply_07 / reply_08 |
| `CMakeLists.txt`（补丁） | `PS2X_ENABLE_OPENGL`、WIN32 链接 opengl32、GLSL 内嵌/拷贝 | 待取码 | reply_09 |
| `src/lib/gs/gs_frontend.cpp`（补丁） | env `PS2X_GS_BACKEND=cpu|dx11|gl` 解析与失败回退 | 待取码 | reply_09 |

### P0-2 DX11 六项根因修复（对照 `src/lib/gs/dx11/`）
| 补丁编号 | 涉及文件 | 状态 | 来源 reply |
|---|---|---|---|
| #1 去掉每图元 Flush/Sync/PushGpu；脏页按 bbox 精确求交 | `gs_dx11_backend.cpp`、`gs_dx11_vram.cpp` | 待取码 | reply_10 |
| #2 同状态合批，去掉单三角 `Draw(4,1)` | `gs_dx11_backend.cpp`、`gs_dx11_ring.*` | 待取码 | reply_11 |
| #3 UAV 与只读 SRV 分离，打开 tme 纹理采样；跨路径解绑全清 | `gs_dx11_vram.cpp`、`gs_dx11_eval.cpp`、`gs_dx11_backend.cpp` | 待取码 | reply_12 |
| #3b 混合放开 + 深度门合理放宽（未证明安全仍回退） | `gs_dx11_eval.cpp`、`gs_dx11_shaders.*`、`gs_dx11_backend.cpp` | 待取码 | reply_13 |
| #4 Present 只读显示矩形，去整块 4MiB 双向拷贝 | `gs_dx11_backend.cpp`、`gs_dx11_vram.cpp` | 待取码 | reply_14 |
| #5 命中率放行策略 + accepted/fallback/reject 计数暴露 | `gs_dx11_backend.h/.cpp`、`gs_dx11_eval.cpp` | 待取码 | reply_15 |
| #6 同步与线程安全：保留异步排空语义、不卡死 EE、不乱 VU1 | `gs_dx11_backend.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_device.cpp` | 待取码 | reply_16 |

### P1 CPU 后端低风险优化（对照 `src/lib/gs/gs_cpu_backend.cpp`）
| 补丁编号 | 涉及函数 | 状态 | 来源 reply |
|---|---|---|---|
| #1 脏矩形/局部 scanline Present | `CopyFrameToHostRgba`、`PresentFromLocalMemory`、`copySource` | 待取码 | reply_17 |
| #2 光栅线程粒度、热点循环、AVX2 探针 | `SetRasterThreads`、`QueuePrimitive`、`FlushPendingUnlocked`、光栅主循环；`ReleaseMode.cmake` | 待取码 | reply_18 |

### P2 VIF1 DMA / VU1 排查结论
| 主题 | 对照源码 | 状态 | 来源 reply |
|---|---|---|---|
| VIF1 DMA 卡死根因假设与补丁 | `ps2_vif1_interpreter.cpp`、`vu/ps2_vu1_*`、`Kernel/Stubs/DMA.cpp`、`EeScheduler.cpp`、`ps2_runtime.cpp` | 待取码 | reply_19 |
| VU1 微码/上下通路 bug 结论与补丁 | `vu/ps2_vu1_core/upper/lower/detail`、`ps2_vif1_interpreter.cpp` | 待取码 | reply_20 |

## 标注规则（恢复取码后执行）

- 每个落盘文件在本表标注【完整】或【截断/仅片段】；截断段用 `-r <conversationId>` 续问并另存 `reply_NN_part2.md`。
- 代码块未闭合、缺生成遥测、正文无"实际响应模型: Neon"任一情形，判【截断/不可用】，不得计入 4 Neon 验收。
- 被证伪实验不重做（见上级 `_common.md` §E.9）；未编译/未运行验证的条目标「待实测」。

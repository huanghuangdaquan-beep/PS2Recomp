# Round11b Q7 · MPEG 零拷贝：针对当前 HEAD 的最小函数级补丁 + 独立 A/B 自检

## 背景与收敛范围

首轮已确认：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`（约 102KB）仍在解码时 `av_frame_alloc()`（约 **257 行**），`SwsContext* m_swsCtx` 已缓存（约 **439 行**）；`ps2_mpeg_frame_pool.{h,cpp}` 与开关 `PS2X_MPEG_ZERO_COPY` 已存在，但主线 `MPEG.cpp` 没有调用点。round11 回执 q01–q04 的行号/整段 sink 重构已漂移，**不要直接复制整段替换**。

本轮只做最小可落子集：

1. **池化 `AVFrame` 槽**：解码输出帧从池获取/复用，释放/回收到池；`av_frame_alloc` 仅在池初始化或扩容时发生。
2. **消费点转换**：在真正需要 RGBA/输出帧的位置使用缓存的 `m_swsCtx` 做 `sws_scale`；RGBA 目标缓冲可随槽复用或保留现有 scratch，但不得改变像素格式、stride、pts/dts、帧序和输出尺寸。
3. **异常/边界回退**：池满、槽初始化失败、`sws_scale` 失败、`av_frame_get_buffer`/拷贝失败、seek/flush/reset/close/异常退出时，释放临时帧与槽、清理帧序状态并回退当前旧路径（每帧分配/转换）。
4. **默认等价**：`PS2X_MPEG_ZERO_COPY=0` 时不创建/不使用新池、不改变现有调用序列；env 读取、配置字段、默认值和日志/计数沿用 HEAD 现有实现，若缺少字段只做最小新增并写明。
5. **RAW8 不声称支持**：`sceMpegGetPictureRAW8` 仍是 TODO；保留原未实现/拒绝行为与测试标记。
6. 不做音频、recorder、FFmpeg DLL 探针或大范围 decoder 重构；不按游戏/地址/纹理尺寸特化。

## 补丁格式（硬性）

- 对每个修改点给**精确锚点**：插入或替换位置上方、下方各至少 3 行原文（从嵌入的当前 HEAD 复制，保留缩进），并给完整新代码块；锚点必须唯一，若同名代码多处出现，补充函数签名/局部变量/后续调用以区分。
- 若必须新增成员/辅助函数：给头文件成员插入锚点（上下各 3 行）、构造/重置/析构、`PS2X_MPEG_ZERO_COPY` 读取点。
- 优先函数级完整替换；无法安全给完整函数时，给统一 diff 或“删除旧行 + 新增行”的最小补丁。
- 所有 `=== FILE: <相对仓库路径> ===` 围栏成对闭合；完整文件只在确有必要时使用，否则用代码块和锚点说明。

## 独立自检 `test_mpeg_zero_copy_ab.cpp`

要求可像现有 `dx11_work/03_impl/smoke/compile_ffmpeg_degrade.bat` 一样，用本机 MSVC/CMake 或 cl 命令编译（若依赖 FFmpeg 头/库，沿用现有 include/lib 路径与 DLL 隔离方式）。覆盖：

- 固定 YUV420P 帧的 RGBA 转换：零拷贝/池化路径与旧 `sws_scale` 参考逐字节或在既定转换量化容差内一致；报告最大差、差像素数、首差坐标。
- 多帧循环、不同尺寸/stride/格式变化、pts/dts 与显示顺序；池槽复用后无串帧、无越界、无未初始化字节。
- 池满与转换失败注入（若无法注入 FFmpeg 失败，至少用可注入分配器/失败开关或静态可测的纯缓冲函数覆盖），验证回退旧路径、帧不丢、计数和清理。
- `PS2X_MPEG_ZERO_COPY=0` 与 `=1` 的 A/B 对照；`=0` 必须是现有行为。
- 不依赖真实视频文件、游戏名或特定资源；可用内存生成 YUV 图案。若本机无法链接真实 FFmpeg，明确提供“离线纯函数测试 + 真机 FFmpeg 集成测试”两层方案，不把未运行的测试标成 PASS。

## 前情参考（行号可能漂移，仅用于理解 API/测试设计）

round11 `code_q3` 已抽过 `ps2_mpeg_frame_pool.{h,cpp}`、`test_mpeg_zero_copy_ab.cpp` 与若干 MPEG 函数补丁；请先核对当前 HEAD 和池 API，能复用的复用，不能应用的明确废弃，不覆盖本轮要求的最小锚点格式。

## 嵌入源码

<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_ffmpeg_config.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp>>>
<<<FILE:dx11_work/03_impl/smoke/compile_ffmpeg_degrade.bat>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/ps2xRuntime/tests/test_mpeg_zero_copy_ab.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/patches/q_01_MPEG_cpp_函数级完整替换片段_对照_HEAD_精准落点.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/patches/q_02_MPEG_cpp_函数级完整替换片段_对照_HEAD_精准落点.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/patches/q_03_MPEG_cpp_函数级完整替换片段_对照_HEAD_精准落点.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/patches/q_04_MPEG_cpp_函数级完整替换片段_对照_HEAD_精准落点.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q3/patches/q_05_编译与离线自检_Windows_PowerShell.txt>>>

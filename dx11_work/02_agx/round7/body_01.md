# Q1 · FFmpeg 深化接入（IPU 软解 / MPEG 深优化 / 音频 / 录像导出 / DLL 部署与 LGPL）

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准；行号以贴入文件为准）

- 构建接入：`ps2xRuntime/CMakeLists.txt` 已有 `PS2X_ENABLE_FFMPEG`（默认 OFF/ON 按平台口径）；FetchContent `System233/ffmpeg-msvc-prebuilt` tag `n7.1-241205`，`lgpl-amd64-shared`；链接 `avcodec-61/avformat-61/avutil-59/swresample/swscale`（IMPORTED STATIC 导入库 + 动态 DLL）；`ps2x_stage_ffmpeg_runtime_dlls(ps2EntryRunner)` 经 `cmake/CopyFfmpegDlls.cmake` 拷 DLL；非 Win 走 pkg-config。`PS2X_HAS_FFMPEG` 编译期宏。
- 视频现状：
  - `Kernel/Stubs/MPEG.cpp`（102KB）+ `MPEG.h`：libavcodec + swscale 解 PS2 MPEG 流（PSS demux、AddBs、GetPicture/RAW8/RAW8xy、ref buffer、PTS gap 等桩）。
  - `ps2_ipu.cpp`（41KB）+ `include/runtime/ps2_ipu.h`：手写 IPU 解码 IDEC/BDEC/VDEC/FDEC/Setiq/Setvq/Setth/Csc，IDCT、非内/内块解码、宏块输出；FIFO/异步回退语义（命令缺输入回滚重试，调用方不见半执行命令）。
  - `Kernel/Stubs/IPU.*`：`sceIpuInit/RestartDMA/StopDMA/Sync` 桩。
- 音频现状：`Kernel/Stubs/Audio.cpp`（SPU2 桩）、`ps2_audio.cpp`、`ps2_audio_stream.{h,cpp}`、`ps2_audio_vag.cpp`、`include/runtime/ps2_audio.h`：手写 SPU2/VAG/ADPCM 解码与混音。
- 目标硬件：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA ≈20.8GB/s；所有 FFmpeg 快路径默认关，保留手写软解/CPU 回退；禁止游戏名/特定地址/特定图元/纹理尺寸特化。

## 要回答的问题（逐条先结论后完整可编译补丁）

### ① IPU 软解：哪些步骤可改走 FFmpeg 快路径，与手写 A/B、统一接口、回退开关
- 对照 `ps2_ipu.h` 的命令集（IDEC/BDEC/VDEC/FDEC/Setiq/Setvq/Setth/Csc）与解码段（内/非内块、IDCT、去块/颜色转换、宏块输出），判断哪些可由 libavcodec `mpeg2video`（或独立 MPEG 解码）快路径承接，哪些必须保留手写（IPU 特殊命令/VQ/阈值/PS2 颜色空间与 FIFO 回滚语义 FFmpeg 不覆盖）。
- 统一解码接口设计：手写 IPU 与 FFmpeg 快路径同一输入/输出契约（bitstream 输入 FIFO、输出宏块/RGBA 缓冲、busy/异步语义、命令缺输入回滚重试）；FFmpeg 路径如何对接 IPU 的 FIFO 与 DMA 拉取模型。
- A/B 口径：同一片码流手写 vs FFmpeg 输出逐像素/误差对照；失败/不支持/解码错误自动回退手写；开关 `PS2X_IPU_FFMPEG_DECODE`（或等价名）默认 0。
- 补丁落点：`ps2_ipu.{h,cpp}` 或新 `ps2_ipu_ffmpeg.{h,cpp}`；完整函数体/完整替换片段；不破坏现有 `busy()/takeOutput/advance/inputAvailable` 时序口径。

### ② MPEG.cpp 深优化：零拷贝 / 像素格式转换 / 帧队列 / 环形缓冲
- 现状每帧分配与 YUV→RGBA 多余转换的定位（MPEG.cpp 内 sws 上下文、帧缓冲、GetPicture 输出路径）；给出优化：`sws_getContext` 复用（按宽高/格式缓存，不每帧重建）、`av_image_copy`/帧缓冲复用、帧队列/环形缓冲避免每帧 `av_frame_alloc/free`、避免不必要 YUV→RGBA（尽量在 YUV 域或按下游需要格式一次性转换）、PTS/ref buffer 口径不回退。
- 开关 `PS2X_MPEG_ZERO_COPY`（默认 0）；失败/格式不支持回退现有分配路径。
- 2C4T 上解码/转换耗时与内存占用口径（采样，不预设加速比）。

### ③ 音频：SPU2/VAG/ADPCM 是否可走 FFmpeg，重采样/混音
- 判断 PS2 SPU2 ADPCM/VAG 是否适合复用 FFmpeg ADPCM 解码器（格式匹配度、声道/循环/插值/变调/混响等 PS2 特有能力 FFmpeg 是否覆盖）；给出可行边界：哪些可复用、哪些必须手写；重采样可否走 swresample（采样率转换/格式/声道布局），混音是否留在手写。
- 风险：循环采样点、ADPCM 系数表、声道交织、延迟/节拍；A/B 对照口径；开关默认 0，回退手写解码。

### ④ 录像/回放/导出 mp4 与截图：libavformat/libavcodec 编码与抓屏点
- 编码路径：编码器选择（H.264 `libx264`/`avcodec` 内置或硬件不可用回退）、像素格式（NV12/YUV420P/RGBA 适配）、码率/帧率/线程数（2C4T 取值，HD4400 不做硬编）、音频轨（可选）。
- 抓屏点：DX11 / GL / CPU 三条 present 帧路径各自的取帧钩子（避免拷贝整帧、优先读已有 staging/呈现缓冲）；截图（单帧 PNG/BMP 或原始缓冲导出）与录像（容器 mkv/mp4）两条路径；编码失败/无 FFmpeg 回退到现状（不录像）。
- 开关 `PS2X_RECORD_MP4`/`PS2X_RECORD_BITRATE`/`PS2X_RECORD_THREADS`（默认 0/未设）；文件落盘路径与命名口径；编码在后台线程不阻塞 present 的边界与背压。

### ⑤ DLL 部署、LGPL 合规、CMake 默认选项与 env 开关
- `CopyFfmpegDlls.cmake` 完整性核对：是否覆盖全部运行时 DLL（avcodec/avformat/avutil/swscale/swresample 及其依赖）、缺失降级（找不到 DLL 时编译/运行如何报清晰错误，不链接崩溃）；DLL 拷贝到 exe 同目录/安装目录口径。
- LGPL 合规：动态链接（shared）口径、许可声明/版权 NOTICE 放置、禁止静态链接 GPL 组件、FFmpeg 配置开关范围（不开 GPL 专有编码器）；给 README/NOTICE 片段建议。
- CMake 默认选项与 env 开关全集：`PS2X_ENABLE_FFMPEG`、各子路径开关（IPU/MPEG/音频/录像）的字段定义、默认值、读取落点（编译期宏 vs 运行期 env）；运行期开关在无 FFmpeg 编译时安全降级。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧手写路径零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留手写/CPU 回退与能力探测。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/CMakeLists.txt>>>
<<<FILE:ps2xRuntime/cmake/CopyFfmpegDlls.cmake>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/MPEG.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_ipu.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_ipu.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_audio.h>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/IPU.h>>>

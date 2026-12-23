# Q4 · Q1 FFmpeg 主线挂接（函数级精确补丁 + 降级验证）

## 背景与约束

目标机 i3-4170（2C4T）+ HD4400 + 12GB UMA；所有挂接开箱默认关；失败回退手写/CPU 路径；保留 VAG/ADPCM 解码、多路混音、4 点高斯插值、实时变调、ADSR/混响的手写实现；禁止游戏名/特定地址/图元/纹理尺寸特化。

参考件（可读，不要修改）：round8 `dx11_work/02_agx/round8/code_q5/`（运行期 DLL 探针、config、`GsCaptureHook`、MPEG/Audio/三后端 Present 接点、CopyFfmpegDlls.cmake）；round7 已落地的 `ps2_mpeg_frame_pool` / `ps2_audio_resampler` / `ps2_recorder` / `ps2_ipu_ffmpeg` 头与 cpp。本轮要求按 HEAD 当前主线函数精确落位，标注实际函数名/行号。

## 要交付的内容

### ① MPEG 零拷贝帧池挂接（`PS2X_MPEG_ZERO_COPY` 默认 0）

- 定位 `Kernel/Stubs/MPEG.cpp` 取画/帧上传点；给完整函数级补丁：帧输出进 4 槽 AVFrame 环形池 + SwsContext 缓存 + RAW8 直通；队满维持背压不覆盖；格式不支持回退旧 RGBA 分配队列。
- 失败/缺 FFmpeg 时的回退动作；`PS2X_MPEG_PERF_LOG` 诊断计数（队列/回拷/上传）落点。

### ② Audio swresample 挂接（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）

- 定位 `Kernel/Stubs/Audio.cpp`（及 `ps2_audio*.cpp`）已解码/已混音 S16 PCM 输出重映射点；给完整补丁接 swresample；只做采样率/声道重映射，不替代手写解码与混音。
- `PS2X_AUDIO_SWR_AB_VERIFY`：超差/静音/交织异常即采用手写参考输出；无 FFmpeg 强制 false。

### ③ recorder / 截图挂接（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）

- 三后端（DX11 / GLHW / CPU）Present 或帧完成点接 recorder submit 与截图；后台编码线程 2C4T 钳制 [1,2]；满 3 槽队列丢帧不阻塞 Present。
- 无 FFmpeg 时截图仍走无依赖 24-bit BMP 落盘；生命周期/线程安全/摘除口径。

### ④ DLL 缺失降级验证 + 运行期探针补齐

- `CopyFfmpegDlls.cmake` 改动后：核心 5 库强校验、附属 LGPL/MIT 依赖 GLOB 拷贝、manifest（文件名/版本/许可）、缺失 WARNING 降级不崩；GPL 污染库（x264/x265/fdk-aac/postproc）打包阶段硬阻断。
- 给不改真实 DLL 的离线降级验证方法（探针返回缺库→各挂接点走回退路径→断言无崩溃/输出一致）；核对 `ps2_ffmpeg_config` 运行期探针补齐项。

### ⑤ 开关全集表

逐项给 env 名 / 配置字段 / 默认值 / 读取落点 / 关闭或无 FFmpeg 时回退动作（IPU/AB/MPEG/AUDIO/RECORD/BITRATE/THREADS/SCREENSHOT_DIR/STRICT_DLL_COPY）。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_audio_resampler.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_recorder.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_ffmpeg_config.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp>>>

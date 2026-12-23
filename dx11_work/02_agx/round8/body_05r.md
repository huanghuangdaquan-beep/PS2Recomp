# Q5 续问（承接 c_34f95a23804f3194）：补全 CopyFfmpegDlls.cmake 与 LGPL/CMake/env 清单

上一轮已交付：运行期 DLL 探针（`ps2_ffmpeg_runtime_probe.{h,cpp}`）、`ps2_ffmpeg_config.cpp`、`GsCaptureHook.{h,cpp}`、MPEG.cpp 零拷贝接点、Audio.cpp SWR 接点、DX11/GLHW/CPU 三后端 Present 挂接；仅 `cmake/CopyFfmpegDlls.cmake` FILE 围栏在清单生成处被截断，LGPL 口径与完整 env 表未收尾。请补全，不要重写已给补丁；新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁，给完整片段，不省略注释。

1. **补全 `cmake/CopyFfmpegDlls.cmake`**：核心 5 库（avcodec/avformat/avutil/swscale/swresample）强校验、附属 LGPL/MIT 依赖 DLL（zlib/openh264 等）GLOB 拷贝、生成 DLL 清单（文件名/版本/许可来源）、缺失时 WARNING + 运行期探针安全降级；不触发链接崩溃。
2. **LGPL 合规口径**：动态链接、不得静态链 GPL 组件、许可声明/NOTICE 放置位置；给出 README/NOTICE 片段建议与 CMake 选项默认值。
3. **CMake 默认选项与 env 开关全集表**：`PS2X_ENABLE_FFMPEG`、`PS2X_IPU_FFMPEG_DECODE/AB_VERIFY`、`PS2X_MPEG_ZERO_COPY`、`PS2X_AUDIO_SWR_RESAMPLE/AB_VERIFY`、`PS2X_RECORD_MP4/RECORD_BITRATE/RECORD_THREADS/SCREENSHOT_DIR` 等，逐项给字段定义、env 名、默认值、读取落点、关/无 FFmpeg 时回退动作。
4. 已实现部分标注「已实现，无需改动」避免重复。

约束：默认关；无 FFmpeg/缺 DLL 安全降级；保留手写/CPU 回退；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定地址/图元/纹理尺寸特化。

# Q5 · Q1（FFmpeg）留档主线挂接补丁

## 背景与现状（HEAD 工作树；round7 留档代码贴入作参考，不照抄）

round7 code_q1 已给出 FFmpeg 加速后端的独立类与配置，但尚未挂进主线。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。所有新路径默认关，无 FFmpeg/失败回退现状；禁止游戏名/特定地址/图元/纹理尺寸特化。

留档接口（见参考件头文件）：
- `ps2_ffmpeg_config.{h,cpp}`：`FfmpegRuntimeConfig`（ipuFfmpegDecode/ipuFfmpegAbVerify/mpegZeroCopy/audioSwrResample/audioSwrAbVerify/recordEnabled/recordPath/recordBitrate/recordThreads/screenshotDir）；`getFfmpegRuntimeConfig()`/`reloadFfmpegRuntimeConfig()`，无 FFmpeg 编译时依赖开关降级 false。
- `ps2_mpeg_frame_pool.{h,cpp}`：`MpegZeroCopyPipeline`（4 槽 AVFrame 环形池 + SwsContext 缓存 + RAW8 直通/RGBA 一次性转换；`pushDecodedFrame/peekFront/extractFrontRaw8/convertFrontToRgba32/popFront/resetQueue/perfSample`）。
- `ps2_audio_resampler.{h,cpp}`：`Ps2AudioResampler.resampleS16/resampleS16LinearReference/verifyAb`；VAG 解码与 SPU2 混音保留手写。
- `ps2_recorder.{h,cpp}`：`Ps2Recorder`（startFromEnvIfEnabled/start/stop/submitVideoFrameRgba/submitAudioPcmS16/saveScreenshotRgba/makeTimestampedPath/stats）；后台线程、3 槽队列、满队列丢帧。
- `ps2_ipu_ffmpeg.{h,cpp}`：`Ps2IpuFfmpegAccel.convertMacroblockRgba32/verifyMacroblockAb/resetStats/stats`。
- `cmake/CopyFfmpegDlls.cmake`、`THIRD_PARTY_NOTICES_FFMPEG.txt`。

## 要回答的问题（先结论后完整可编译补丁）

### ① MPEG.cpp 帧输出/上传点接零拷贝帧池（`PS2X_MPEG_ZERO_COPY` 默认 0）
- 定位 `Kernel/Stubs/MPEG.cpp` 解码后帧分配/上传/`GetPicture/RAW8/RAW8xy`/ref buffer 路径；给出接线：解码出的 AVFrame 经 `pushDecodedFrame` 入池，`extractFrontRaw8` 直通 RAW8，需要 RGBA 才 `convertFrontToRgba32`；队列满/格式不支持/异常回退旧分配路径；`sceMpegFlush/ClearRefBuff` 调 `resetQueue`；PTS/ref 语义不回退。
- 给完整函数体补丁（标明落点文件/函数/插入位置），复用 scratch 缓冲避免热路径分配；诊断计数接 `MpegPerfSample`。

### ② Audio.cpp / spu2 混音输出点接 swresample（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）
- 定位 SPU2/VAG/ADPCM 解码与混音输出点；接线仅在已解码 S16 PCM 的采样率/声道重映射环节调用 `resampleS16`；开关关/失败回退手写线性重采样；`audioSwrAbVerify` 开启时 `verifyAb` 对照，超差回退手写结果。
- 说明哪些必须保留手写（循环采样点、ADPCM 系数、声道交织、插值、变调、混响）；给完整函数体补丁。

### ③ 后端 Present / 帧完成点接 recorder submit 与截图（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）
- 定位 DX11/GL/CPU 三条 present 帧路径的取帧点；接线 `submitVideoFrameRgba`（复用已有 staging/呈现缓冲，避免整帧额外拷贝），可选 `submitAudioPcmS16`；截图钩子 `saveScreenshotRgba` 落 `screenshotDir` 时间戳文件名。
- 录像在后台线程、满队列丢帧不阻塞 present；启动/停止生命周期与后端 Initialize/Shutdown/Reset/设备丢失衔接；无 FFmpeg 时不启动、不报错；给完整函数体补丁与成员声明。

### ④ CopyFfmpegDlls 改动后 DLL 缺失降级路径核对补丁
- 核对 `CopyFfmpegDlls.cmake` 是否覆盖全部运行时 DLL（avcodec/avformat/avutil/swscale/swresample 及依赖）；运行期探测缺 DLL 时清晰报错并安全降级（不链接崩溃、不启动录像/解码快路径）；给 CMake/运行期核对补丁与 NOTICES 清单口径。
- LGPL 口径：动态链接、不静态链 GPL 组件、许可声明放置；CMake 默认选项与 env 开关全集（名称/默认值/读取落点/回退动作）。

### ⑤ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点，给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新路径默认关，旧手写/CPU 路径零改动；保留能力探测与回退。

## 现状源码与参考件 FILE 块

<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_ffmpeg_config.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_audio_resampler.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_recorder.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/include/runtime/ps2_ipu_ffmpeg.h>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/cmake/CopyFfmpegDlls.cmake>>>
<<<FILE:dx11_work/02_agx/round7/code_q1/ps2xRuntime/THIRD_PARTY_NOTICES_FFMPEG.txt>>>

# Q2 · FFmpeg 剩余：MPEG 零拷贝池最小子集 + 音频 resample 混音点 + 缺 DLL 实机降级验证

## 现状（round9 落地报告 §14）

权威版 `ps2_ffmpeg_config.h/.cpp` 已覆盖 HEAD（分库探针 avcodec/avformat/avutil/swscale/swresample + `PS2X_FFMPEG_FORCE_MISSING_DLL` 注入 + `setFfmpegRuntimeProbeOverrideForTesting`）；capture hook 三后端已接（CPU/DX11/GLHW `GsCaptureHookScope` 外层作用域）；音频轨挂钩 `ps2_audio_stream.cpp` Spu2AudioOutput::submit 喂 `onAudioPcmS16`；离线降级自检 `test_ffmpeg_degrade_offline.cpp` 在树。

**未落地**：
- MPEG 零拷贝池未接线：`ps2_mpeg_frame_pool.{h,cpp}` 脚手架在树但 `MPEG.cpp` 未引用，`convertFrame` 每帧 rgba vector resize。
- 音频 swresample 混音点声道布局/帧计数待真机对照。
- 缺 DLL 真机降级对照未做（`CopyFfmpegDlls.cmake` 保留 HEAD 版，权威版变量名不兼容 POST_BUILD 拷贝）。

参考：round9 `code_q4`（MPEG/audio hook/config/降级测试）、round8 `code_q5`、round7 `code_q1`（pool/resampler/config 初版）。

## 交付要求（先结论后完整代码；新路径默认 0；保留旧路径/手写混音回退）

### ① MPEG.cpp 取画/写回点零拷贝帧池最小可编译/可回退子集

- 精确定位 HEAD `MPEG.cpp` 取画/写回点（函数名+行号）；给完整函数体替换片段。
- 接入 `ps2_mpeg_frame_pool`：帧获取/回收/帧序（按解码顺序与显示顺序口径）/清池/异常路径；申请失败或帧池不可用时**回退旧路径**（每帧 rgba vector 现有逻辑），不丢帧不越界。
- 默认 0 开关 `PS2X_MPEG_ZERO_COPY`（env 名+配置字段+默认值+读取落点齐全）；说明帧池容量、复用口径与内存上限（12GB UMA 口径）。

### ② 音频混音/输出点挂 swresample 完整补丁

- 挂接点：`ps2_audio_stream.cpp` Spu2AudioOutput::submit / `onAudioPcmS16` 现有混音与输出点；给完整函数体。
- 参数：源/目标采样率、声道布局、样本格式（S16/FLT 口径）、frame 计数与缓冲；重采样前/后混音顺序；手写混音回退路径。
- AB 对照开关 `PS2X_AUDIO_SWR_AB_VERIFY`（默认 0）：开启时对 swresample 路径与手写路径输出做样本级/容差对照并记录偏差；偏差超阈值回退手写。
- 默认 0 开关 `PS2X_AUDIO_SWR_RESAMPLE`；不改变默认音频输出口径。

### ③ 缺 DLL 实机降级验证方案（不改/不删真实 DLL）

- 用 env 隔离指向空目录：`PS2X_FFMPEG_DIR`、`PS2X_FFMPEG_DISABLE`、PATH 隔离；给 `ps2_ffmpeg_config` 改造补丁（探针路径解析、强制缺失判定、开关自动关闭与日志口径）。
- 预期：任一库缺失时对应功能开关自动关闭、日志标明缺失库名、不弹加载失败、回退 CPU/无 FFmpeg 路径；离线自检如何在空目录隔离下复现；真机验证步骤与断言。
- 说明 `CopyFfmpegDlls.cmake` 与权威版变量名不兼容问题的最小处置（不破坏 HEAD POST_BUILD 拷贝）。

### ④ capture/recorder 现状复核

- 现有三后端 capture hook 与 recorder submit 时机、截图参数是否需要补：给出结论（需要/不需要）；如需要，给最小补丁（submit 帧边界、pts/帧序、截图尺寸/格式）；不需要则说明现有口径为何足够。

## 嵌入源码（核对用，禁止照抄旧 ABI）

<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp>>>
<<<FILE:ps2xRuntime/src/lib/ps2_audio_stream.cpp>>>
<<<FILE:ps2xRuntime/src/lib/ps2_audio_stream.h>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_ffmpeg_config.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_audio_resampler.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_audio_resampler.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_recorder.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_recorder.cpp>>>
<<<FILE:dx11_work/02_agx/round9/code_q4/ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp>>>
<<<FILE:dx11_work/02_agx/round9/code_q4/ps2xRuntime/src/lib/ps2_audio_output_hook.snippet.cpp>>>
<<<FILE:dx11_work/02_agx/round9/code_q4/ps2xRuntime/tests/test_ffmpeg_degrade_offline.cpp>>>

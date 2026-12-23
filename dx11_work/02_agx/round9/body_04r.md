# Q4 续跑（截断续写，STREAMING 未 COMPLETED）

上一条回复在「MpegFfmpegDecoder 零拷贝接收与回退」补丁中段截断（围栏 3 奇数、正文停在 `// 在 Mpeg`）。请从断点继续，**不要重发已给的总体裁决、MPEG 落点清单表与第 1 段顶部头文件/帧序/性能计数定义**。

## 续写顺序（按 body_04 原要求，完整函数体，围栏闭合）

1. **补完 MPEG 零拷贝帧池补丁**：`MpegFfmpegDecoder::feed/flush/sendPacket/receiveFrames/convertFrame` 完整实现；`MpegPlaybackState` 新增 `zeroCopyPool/frameOrder/rgbaScratch/perf` 成员；`mpegDemuxBackpressured` 4 槽背压判定；`writeRgbaBufferToGuest`/`sceMpegGetPicture`；`sceMpegGetPictureRAW8(xy)` 替换 TODO_NAMED；`Flush/Reset/Delete/IsEnd/IsRefBuffEmpty` 清池与帧序口径。
2. **Audio swresample 挂接**：严格按 HEAD 口径——`Audio.cpp` 仅 libsd RPC/DMA 簿记，**严禁**侵入 sceSdRemote/手写 DSP；重采样封装在已解码/已混音 S16 PCM 输出到宿主设备的重映射边界（`Ps2AudioOutputRemapper::remapMixedPcmS16` 供 `ps2_audio*.cpp` 宿主输出回调调用）；给完整函数级补丁与声道布局/帧计数口径。
3. **三后端 Present 录像/截图挂接**：`GsCaptureHookScope` thread_local 深度守卫，仅最外层 `Present()` 出口提交一次，且在释放后端 `mtx_` 之后调用；步长判别（CPU 后端 640 固定步长 vs GLHW PBO 紧密步长）；DX11/GLHW/CPU 三后端落点。
4. **运行期探针与离线降级**：分库探针（avcodec/avformat/avutil/swscale/swresample）；测试注入钩子（`PS2X_FFMPEG_FORCE_MISSING_DLL` / `setFfmpegRuntimeProbeOverrideForTesting`）；`CopyFfmpegDlls.cmake` GPL 污染库（x264/x265/fdk-aac/postproc）FATAL_ERROR 阻断；缺 DLL 时四挂接点完整降级链路。
5. **开关全集表**：env 名 / 字段 / 默认值 / 作用域（MPEG 零拷贝、Audio 重采样、recorder、截图、探针、perf log 等），默认 0；保留无 FFmpeg 回退。

## 约束

- 目标机 i3-4170（2C4T）+ HD4400；不预设加速比；禁止游戏名/特定地址/图元/纹理尺寸特化；不改 libsd 返回值语义。
- 给代码时用 `=== FILE: <相对仓库路径> ===` 头围栏（如 `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`），便于抽取；文件不完整的补丁给完整函数体。

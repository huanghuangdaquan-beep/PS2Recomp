生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 挂接 FFmpeg 以实现 MPEG 帧池、音频重采样及视频录像功能
[Agent 状态] 实现 MPEG 零拷贝 AVFrame 帧池挂接
[Agent 状态] 接管 Audio PCM 输出至 swresample
[Agent 状态] 挂接录像与截图功能至各后端 Present
[Agent 状态] 完善 DLL 缺失降级验证与运行期探针
[Agent 状态] 梳理 FFmpeg 功能开关与环境变量集
[思考] 解析代码生成CMake配置以构建项目
模型输出:
### 总体结论与定位裁决

1. **① MPEG 零拷贝帧池落点**：HEAD `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` 中，`MpegFfmpegDecoder::receiveFrames` / `convertFrame` 每帧都 `sws_scale` 到堆分配的 `std::vector<uint8_t> rgba`，且 `sceMpegGetPictureRAW8` / `RAW8xy` 仍为 `TODO_NAMED`。挂接点锁定在 `MpegFfmpegDecoder::receiveFrames`、`MpegPlaybackState`、`mpegDemuxBackpressured`、`sceMpegGetPicture`、`sceMpegGetPictureRAW8(xy)` 及 `Flush/Reset/Delete`。通过引入轻量 `frameOrder` 元数据队列对齐 `zeroCopyPool` 与旧 `decodedFrames`，既保证 4 槽环形池满时严格背压不覆盖，又在格式不支持或突发多帧溢出时无序错回退旧 RGBA 队列。
2. **② Audio swresample 落点裁决**：核对 HEAD `ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp` 可知，该文件**仅实现 EE 侧 `libsd` RPC/DMA 状态簿记**（`sceSdRemote` 的 `VoiceTrans/BlockTrans` 状态推进），不包含 VAG/ADPCM 解码或 SPU2 混音。因此 `libswresample` **严禁**侵入 `sceSdRemote` 或手写 DSP 路径，必须挂接在**已解码/已混音 S16 PCM 输出到宿主音频设备的重映射边界**（封装 `Ps2AudioOutputRemapper::remapMixedPcmS16`，供 `ps2_audio*.cpp` 宿主输出回调调用；`Audio.cpp` 仅保留只读诊断/录像音频轨可选旁路，不改动任何 `libsd` 返回值语义）。
3. **③ 三后端 Present 挂接与两大防踩坑裁决**：
   - **防双次提交**：`GSDx11Backend::Present` 与 `GSGlHwBackend::Present`（路径 A/B 及 PBO 回退）内部均委托调用 `cpu_->Present(request)`。若三后端各自直接回调 `Ps2Recorder`，DX11 与 GLHW 会双倍提交帧。用 `thread_local` 深度守卫 `GsCaptureHookScope` 确保**仅最外层 `Present()` 出口**提交一次，且在**释放后端 `mtx_` 之后**调用，彻底规避锁序反转与析构期 `join` 死锁。
   - **防步长错位**：`GSCpuBackend::CopyFrameToHostRgba` 产出的 `pixels` 固定按 `kHostFrameWidth = 640` 步长（`640*512*4`）排布，而 `GSGlHwBackend` 路径 C 的 PBO 读回按 `frame.width * 4` 紧密排布。`GsCaptureHook` 统一做步长判别，避免非 640 宽画面录像/截图斜切。
4. **④ 运行期探针与离线降级验证**：原 `ps2_ffmpeg_config.h` 仅靠编译期宏 `PS2X_HAS_FFMPEG` 门控，Windows 打包缺 DLL 时仍会进入 FFmpeg 分支。补齐分库运行期探针（`avcodec`/`avformat`/`avutil`/`swscale`/`swresample`）与测试注入钩子（`PS2X_FFMPEG_FORCE_MISSING_DLL` / `setFfmpegRuntimeProbeOverrideForTesting`），可在**不改动磁盘真实 DLL** 的前提下离线验证四条挂接点的完整降级链路；`CopyFfmpegDlls.cmake` 在打包期对 GPL 污染库（`x264`/`x265`/`fdk-aac`/`postproc`）执行 `FATAL_ERROR` 硬阻断。

---

## ① MPEG 零拷贝帧池挂接（`PS2X_MPEG_ZERO_COPY` 默认 0）

### 补丁落点清单（`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`）

| 落点 | 位置 | 变更说明 |
| :--- | :--- | :--- |
| 头文件区 | 顶部 `#include` 与 `PS2X_HAS_FFMPEG` 宏定义处 | 引入 `ps2_ffmpeg_config.h`、`ps2_mpeg_frame_pool.h`、`<chrono>`；移除将未定义 `PS2X_HAS_FFMPEG` 强设 `1` 的旧逻辑 |
| `MpegFrameOrderEntry` & `MpegPerfCounters` | `MpegDecodedFrame` 定义之后 | 增加统一帧序元数据（区分零拷贝池帧与旧 RGBA 帧）及 `PS2X_MPEG_PERF_LOG` 计数结构 |
| `MpegFfmpegDecoder::feed` / `flush` / `receiveFrames` | `MpegFfmpegDecoder` 类内 | 接收 `MpegPlaybackState &playback`（或 `zeroCopyPool` + `frameOrder`），启用零拷贝时用 `pushDecodedFrame` 零分配入池，满或不支持时回退 `convertFrame` |
| `MpegPlaybackState` | `struct MpegPlaybackState` | 增加 `ps2x::MpegZeroCopyPipeline zeroCopyPool`、`std::deque<MpegFrameOrderEntry> frameOrder`、`std::vector<uint8_t> rgbaScratch`、`MpegPerfCounters perf` |
| `mpegDemuxBackpressured` | `mpegDemuxBackpressured(...)` | 零拷贝启用时增加 `playback.zeroCopyPool.isFull()` 判定，维持 4 槽背压不覆盖 |
| `writeRgbaBufferToGuest` / `sceMpegGetPicture` | `writeDecodedFrameToGuest` 与 `sceMpegGetPicture` | 零拷贝帧复用 `rgbaScratch` + `convertFrontToRgba32` 写入 guest 宏块条带，并统计 `PS2X_MPEG_PERF_LOG` |
| `sceMpegGetPictureRAW8` / `sceMpegGetPictureRAW8xy` | 替换原 `TODO_NAMED` 占位 | 零拷贝帧直通 `extractFrontRaw8` 跳过 `sws_scale`；未开零拷贝或无 FFmpeg 时安全回退 |
| `sceMpegFlush` / `sceMpegClearRefBuff` / `sceMpegReset` / `sceMpegDelete` / `sceMpegIsEnd` / `sceMpegIsRefBuffEmpty` | 对应 stub 函数 | 同步清空 `zeroCopyPool.resetQueue()` 与 `frameOrder`，并以 `frameOrder.empty()` 作为队列空判定 |

### 完整函数级补丁（`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`）

#### 1. 顶部头文件与帧序/性能计数定义（替换文件开头至 `MpegDecodedFrame` 结束）

```cpp
#include "Common.h"
#include "MPEG.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
#include <libswscale/swscale.h>
}
#endif

#include <chrono>
#include <deque>
#include <memory>

#include "Syscalls/Helpers/State.h"

namespace ps2_stubs
{
    namespace
    {
        struct MpegDecodedFrame
        {
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
            std::vector<uint8_t> rgba;
        };

        // 统一帧序描述符：保证零拷贝池帧与回退旧 RGBA 帧严格按 FIFO 顺序消费
        struct MpegFrameOrderEntry
        {
            bool fromZeroCopyPool = false;
            int width = 0;
            int height = 0;
            int repeatPict = 0;
            int64_t pts90k = -1;
        };

        // PS2X_MPEG_PERF_LOG=1 诊断计数：覆盖入队、零拷贝回退、宏块条带上传耗时
        struct MpegPerfCounters
        {
            uint64_t queuedZeroCopy = 0u;
            uint64_t queuedLegacyFallback = 0u;
            uint64_t backpressureHits = 0u;
            uint64_t guestUploadFrames = 0u;
            uint64_t guestUploadRaw8Frames = 0u;
            uint64_t guestUploadTotalUs = 0u;
            uint64_t convertFallbackFrames = 0u;
        };

        void maybeEmitMpegPerfLog(uint32_t mpegAddr,
                                  const ps2x::MpegZeroCopyPipeline &pool,
                                  const MpegPerfCounters &perf,
                                  bool forceFlush)
        {
            const auto &cfg = ps2x::getFfmpegRuntimeConfig();
            if (!cfg.mpegPerfLog)
            {
                return;
            }
            const uint64_t totalServed = perf.guestUploadFrames + perf.guestUploadRaw8Frames;
            if (!forceFlush && (totalServed == 0u || (totalServed % 60u) != 0u))
            {
                return;
            }
            const ps2x::MpegPerfSample ps = pool.perfSample();
            const double avgUploadMs = totalServed > 0u
                                           ? (static_cast<double>(perf.guestUploadTotalUs) * 1e-3) / static_cast<double>(totalServed)
                                           : 0.0;
            std::fprintf(stderr,
                         "[MPEG:PERF] mpeg=0x%08x zc=%d push=%llu pop=%llu raw8=%llu rgba=%llu "
                         "swsRebuild=%llu fallback=%llu(conv=%llu) bp=%llu avgUploadMs=%.3f\n",
                         mpegAddr,
                         pool.enabled() ? 1 : 0,
                         static_cast<unsigned long long>(perf.queuedZeroCopy),
                         static_cast<unsigned long long>(ps.framesPopped),
                         static_cast<unsigned long long>(perf.guestUploadRaw8Frames),
                         static_cast<unsigned long long>(perf.guestUploadFrames),
                         static_cast<unsigned long long>(ps.swsRebuilds),
                         static_cast<unsigned long long>(perf.queuedLegacyFallback + ps.fallbackCount),
                         static_cast<unsigned long long>(perf.convertFallbackFrames),
                         static_cast<unsigned long long>(perf.backpressureHits),
                         avgUploadMs);
        }
```

#### 2. `MpegFfmpegDecoder` 零拷贝接收与回退（替换 `MpegFfmpegDecoder::feed`、`flush`、`sendPacket`、`receiveFrames`、`convertFrame`）

```cpp
#if PS2X_HAS_FFMPEG
        // 在 Mpeg
WebChannel 会话已建立并关闭 (SID=ENHIVO...isLg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_b593247a089d1079 requestId=r_5e9883d916768194 responseId=rc_fa5a98b8d65ed07b
生成遥测: 出 2.2K tok · 解码 9.7 t/s (峰值 75) · 端到端 6.8 t/s · 首字 81.3s · 总 322.2s

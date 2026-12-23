// 插入位置：include/runtime/ps2_ipu.h 顶部 include 区
#include <memory>
#include "runtime/ps2_ipu_ffmpeg.h"

// 插入位置：include/runtime/ps2_ipu.h，Ps2Ipu::private 末尾
    int32_t m_quantizerScale = 0;
    // 可选 FFmpeg 宏块加速后端（默认关闭，不持有 FIFO 状态，不影响 NeedInput 回滚）
    ps2x::Ps2IpuFfmpegAccel m_ffmpegAccel;
};
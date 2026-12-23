#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;
    uint32_t ringBufferMiB = 4u;
    uint32_t maxBatchVertices = 12288u;

    // 既有开关：双 PBO 显示矩形读回（默认 ON；PS2X_GL_PBO_READBACK=0 退回同步读回）
    bool enablePboReadback = true;
    // 段 c：非阻塞 PBO 双槽流水（默认 OFF；PS2X_GL_PBO_NONBLOCKING=1 开启）
    bool pboNonBlocking = false;
    // 段 c：回放比对模式（默认 OFF；PS2X_GL_REPLAY_COMPARE=1 强制所有 Present 同步收割）
    bool replayCompareMode = false;

    // 既有开关：持久化环形缓冲（默认 OFF；PS2X_GL_PERSISTENT_RING=1 开启）
    bool enablePersistentRing = false;

    // 段 a：FBO 深度附件与 host Z 同步总开关（默认 OFF；PS2X_GL_FBO_DEPTH=1 开启）
    bool enableDepthTest = false;

    // 段 b：纹理脏行带 / TBO 脏块增量上传开关（默认 OFF；PS2X_GL_TEX_INCREMENTAL=1 开启）
    bool enableIncrementalTexUpload = false;

    // 段 d：隐藏窗口 HGLRC 复用与互斥防抖开关（默认 OFF；PS2X_GL_HIDDEN_RC=1 开启）
    bool enableHiddenRcReuse = false;
    // 段 d：严格单线程归属检测（默认 OFF；PS2X_GL_STRICT_OWNER_THREAD=1 跨线程即粘性降级）
    bool strictOwnerThread = false;
    // 段 d：强制上下文上限为 GL 3.3 Core（默认 OFF；PS2X_GL_FORCE_GL33=1 跳过 4.6..4.2）
    bool forceGl33Context = false;

    // 段 e：扩展 GPU ABE 混合（13 组映射 + fix>0x80 严格回退，默认 OFF；PS2X_GL_GPU_ABE=1 开启）
    bool enableGpuAbe = false;
    // 段 e：双源混合保留未放大 FBO Alpha（默认 OFF；PS2X_GL_DUAL_SRC_BLEND=1 开启）
    bool enableDualSourceBlend = false;
    // 段 e：A/B 排障 kill-switch，强制全部 abe=1 回退 CPU（默认 OFF；PS2X_GL_ABE_FORCE_CPU=1 开启）
    bool forceCpuAbe = false;

    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;
    GSGlFailTest failTest = GSGlFailTest::None;
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
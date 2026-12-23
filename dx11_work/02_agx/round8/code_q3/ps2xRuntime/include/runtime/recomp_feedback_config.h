// File: ps2xRuntime/include/runtime/recomp_feedback_config.h
// 说明：运行期反馈学习闭环（纯 CPU 确定性统计/滞回状态机，非 LLM/非神经网络）配置定义。
// 硬约束：所有新路径默认关闭（0/false），关闭时不分配热点表、不启后台线程、零 QPC 开销。
#pragma once

#include <cstdint>
#include <string>

struct RecompFeedbackConfig
{
    // 总开关：默认 0（关闭）；关闭时热路径仅做单次 relaxed bool 读
    bool enable = false;                          // PS2X_FEEDBACK_ENABLE: 0..1
    // 热点后台提升线程开关：默认 0；仅在 enable=1 时生效
    bool enableHotPromotion = false;              // PS2X_FEEDBACK_PROMOTION: 0..1
    // 自适应白名单热切开关：默认 0；仅在 enable=1 时生效
    bool enableAdaptiveSwitches = false;          // PS2X_FEEDBACK_ADAPTIVE: 0..1
    // L3 按需特化构建器开关：默认 0；仅在 enable=1 && enableHotPromotion=1 时生效
    bool enableL3Specializer = false;             // PS2X_FEEDBACK_L3_ENABLE: 0..1
    // 是否允许非像素不变开关（如分辨率梯子）：默认 0，严守像素不变安全边界
    bool allowVisualScaling = false;              // PS2X_FEEDBACK_ALLOW_VISUAL_SCALE: 0..1
    // 是否输出周期诊断日志：默认 0
    bool diagLogging = false;                     // PS2X_FEEDBACK_DIAG: 0..1

    // 采集与聚合窗口参数
    uint32_t windowFrames = 60u;                  // PS2X_FEEDBACK_WINDOW_FRAMES: [15, 3600]
    uint32_t decayWindowFrames = 300u;            // PS2X_FEEDBACK_DECAY_FRAMES: [60, 18000]
    uint32_t maxOverheadUs = 200u;                // PS2X_FEEDBACK_MAX_OVERHEAD_US: [50, 2000]
    uint32_t profilingLogIntervalFrames = 0u;     // PS2X_FEEDBACK_PROF_INTERVAL: [0, 36000] (0=关)

    // 热点判定与滞回阈值
    uint32_t hotMinHits = 256u;                   // PS2X_FEEDBACK_HOT_MIN_HITS: [16, 1000000]
    uint64_t hotMinCycles = 500000ull;            // PS2X_FEEDBACK_HOT_MIN_CYCLES: [1000, 1e12]
    uint32_t hotCycleSharePermille = 15u;         // PS2X_FEEDBACK_HOT_SHARE_PM: [1, 500] (15 = 1.5%)
    uint32_t maxFallbackPermille = 50u;           // PS2X_FEEDBACK_MAX_FB_PM: [1, 500] (50 = 5.0%)
    uint32_t maxPromotedFallbacks = 2u;           // PS2X_FEEDBACK_MAX_PROMOTED_FB: [1, 64]
    uint32_t demoteCooldownFrames = 600u;         // PS2X_FEEDBACK_DEMOTE_COOLDOWN: [60, 36000]
    uint32_t maxDemotionsBeforeBlacklist = 3u;    // PS2X_FEEDBACK_MAX_DEMOTIONS: [1, 16]

    // 缓存容量与字节预算上限（面向 i3-4170 3 MiB L3 / 12 GiB UMA，总占用 <= 2 MiB）
    uint32_t maxPromotedCacheEntries = 512u;      // PS2X_FEEDBACK_CACHE_MAX: [32, 4096]
    uint32_t maxArtifactMemoryBytes = 1048576u;   // PS2X_FEEDBACK_ARTIFACT_MEM_BYTES: [65536, 1572864]
    uint32_t maxWorkerBatchPerTick = 4u;          // PS2X_FEEDBACK_WORKER_BATCH: [1, 16]

    // 自适应热切与退化回退参数
    uint32_t switchCooldownFrames = 180u;         // PS2X_FEEDBACK_SWITCH_COOLDOWN: [60, 3600]
    uint32_t verifyWindowFrames = 120u;           // PS2X_FEEDBACK_VERIFY_FRAMES: [30, 1800]
    uint32_t maxSwitchesPer3600Frames = 6u;       // PS2X_FEEDBACK_MAX_SWITCHES_MIN: [1, 30]
    uint32_t maxRollbacksBeforeFreeze = 3u;       // PS2X_FEEDBACK_MAX_ROLLBACKS: [1, 16]
    float p95DegradeRatio = 1.08f;                // PS2X_FEEDBACK_P95_DEGRADE: [1.02, 2.0]
    float maxFrameDegradeRatio = 1.25f;           // PS2X_FEEDBACK_MAX_DEGRADE: [1.05, 3.0]

    // EE 调度切片预算初始值与合法区间（像素不变）
    uint32_t eeSliceBudgetDefault = 1024u;        // PS2X_FEEDBACK_EE_SLICE: [256, 4096]

    // PGO 落盘与导出路径：默认空（不读不写）
    std::string pgoProfilePath;                   // PS2X_FEEDBACK_PGO_PATH
    std::string pgoOrderOutputPath;               // PS2X_FEEDBACK_PGO_ORDER_OUT
    std::string pgoBranchBiasOutputPath;          // PS2X_FEEDBACK_PGO_BRANCH_OUT
    bool pgoLoadOnStart = false;                  // PS2X_FEEDBACK_PGO_LOAD: 0..1
    bool pgoSaveOnShutdown = false;               // PS2X_FEEDBACK_PGO_SAVE: 0..1
};

// 从环境变量加载配置（进程内缓存一次，线程安全）
const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv();
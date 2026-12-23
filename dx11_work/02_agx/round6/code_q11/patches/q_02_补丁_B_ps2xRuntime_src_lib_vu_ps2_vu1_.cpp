// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [插入 2] 匿名命名空间内，紧接 GetVu1SafetyDebugConfigOnce() 之后

    // VU1 解释器优化开关（默认全 OFF，进程内只解析一次，禁止热路径 getenv）
    struct Vu1OptConfig
    {
        bool optSched = false; // PS2X_VU1_OPT_SCHED=1：启用 O1 懒解码引用缓存 + O2 活跃位掩码 + O3 位扫描调度
        bool fastFmac = false; // PS2X_VU1_FAST_FMAC=1：启用 O4 SSE2 128-bit 快速 FMAC 规范化（Inf/NaN 回退精确路径）
    };

    const Vu1OptConfig &GetVu1OptConfigOnce() noexcept
    {
        static const Vu1OptConfig cfg = []() noexcept -> Vu1OptConfig
        {
            auto parseBool = [](const char *name) noexcept -> bool
            {
                const char *raw = std::getenv(name);
                return raw != nullptr &&
                       (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                        std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
            };
            Vu1OptConfig c{};
            c.optSched = parseBool("PS2X_VU1_OPT_SCHED");
            // 若开启强制回退重放校验，压制近似 Fast FMAC 以确保精确基线对照无污染
            const auto &safetyCfg = GetVu1SafetyDebugConfigOnce();
            c.fastFmac = !safetyCfg.forceFallbackReplay && parseBool("PS2X_VU1_FAST_FMAC");
            return c;
        }();
        return cfg;
    }
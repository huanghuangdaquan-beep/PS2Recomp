// 读取当前线程真实执行的 CPU 周期数（OS 抢占/休眠期间不递增，用于与墙钟 QPC 交叉证伪）
uint64_t ReadCurrentThreadCycles() noexcept
{
#ifdef _WIN32
    ULONG64 cycles = 0ull;
    if (::QueryThreadCycleTime(::GetCurrentThread(), &cycles))
    {
        return static_cast<uint64_t>(cycles);
    }
#endif
    return 0ull;
}

inline double ElapsedUs(std::chrono::steady_clock::time_point a,
                        std::chrono::steady_clock::time_point b) noexcept
{
    return std::chrono::duration<double, std::micro>(b - a).count();
}
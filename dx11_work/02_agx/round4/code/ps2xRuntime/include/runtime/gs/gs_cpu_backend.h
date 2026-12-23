// === 补丁落点 1：第 20 行前向声明替换（修复 MSVC struct/class 不一致） ===
namespace ps2x { namespace gs { namespace cpu { class GSCpuDirtyPresentCache; } } }

// === 补丁落点 2：类尾部成员变量（替换原第 344-348 行） ===
    // round3 C1：脏行簿记缓存（PS2X_CPU_DIRTY_PRESENT=1 开启，默认 OFF，仅同步路径复用）。
    std::unique_ptr<ps2x::gs::cpu::GSCpuDirtyPresentCache> m_dirtyPresent;
    // round3 C2：运行期 CPUID.7(0).EBX.bit5 + OSXSAVE/AVX/XCR0 探针结果（PS2X_CPU_AVX2=1 且探针通过才为 true，默认 OFF）。
    bool m_cpuAvx2 = false;
    // round3 C2：快速 512-page bitset 队列开关（PS2X_CPU_FAST_QUEUE=1，默认 OFF）。
    bool m_cpuFastQueue = false;
    // round3 C2：可选光栅线程覆盖值（PS2X_GS_RASTER_THREADS=<N>，0 表示未覆盖，默认 0）。
    uint32_t m_cpuOptRasterParticipants = 0u;
    // round3 C2：UMA 2C4T 线程上限策略开关（PS2X_CPU_UMA_THREAD_CAP=1 开启 ResolveRasterParticipantsCount，默认 OFF）。
    bool m_cpuUmaThreadCap = false;
```

### 2.3 实现文件最小接线补丁（`gs_cpu_backend.cpp`）
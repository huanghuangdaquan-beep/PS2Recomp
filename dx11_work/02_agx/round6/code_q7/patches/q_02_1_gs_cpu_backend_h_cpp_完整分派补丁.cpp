// 一次性解析 env 并绑定函数指针分派表：PS2X_CPU_AVX2=0 强制关；PS2X_CPU_AVX2_KERNEL 默认 0；
    // 仅硬件探针（OSXSAVE+AVX+XCR0 0x6+CPUID.7 EBX bit5）与两道开关全通过才挂 AVX2。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    const ps2x::gs::cpu::GSCpuAvx2KernelTable kernels =
        ps2x::gs::cpu::ResolveCpuAvx2KernelTable(optCfg.enableAvx2SpanFill);
    m_cpuAvx2 = kernels.usingAvx2;
    m_fillCt32Span32 = kernels.fillCt32Span32;
    m_blendLinearRgba8Span32 = kernels.blendLinearRgba8Span32;
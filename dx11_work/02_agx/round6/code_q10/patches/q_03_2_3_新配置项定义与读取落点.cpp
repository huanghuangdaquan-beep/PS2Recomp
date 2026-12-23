// === 落点：include/runtime/gs/dx11/gs_dx11_config.h（GSDx11Config 成员追加） ===
    // R6-D13：实验大环形缓冲字节数（默认 32MiB，运行时 clamp 16–64MiB；enableRingReuse 默认仍为 false）
    uint32_t ringBufferBytes = 32u * 1024u * 1024u;
    // R6-D14：HW_RT resolve 诊断跟踪开关（默认 false；同步 resolve 纪律本身不设关）
    bool resolveTrace = false;

// === 落点：src/lib/gs/dx11/gs_dx11_config.cpp（LoadGSDx11ConfigFromEnv 追加读取） ===
    // env: PS2X_DX11_RING_BYTES（单位字节，默认 33554432 = 32MiB，clamp 16–64MiB）
    if (const char *v = std::getenv("PS2X_DX11_RING_BYTES"); v != nullptr && v[0] != '\0')
    {
        const unsigned long parsed = std::strtoul(v, nullptr, 10);
        if (parsed > 0ul)
        {
            cfg.ringBufferBytes = static_cast<uint32_t>(
                std::clamp<unsigned long>(parsed, 16ul * 1024ul * 1024ul, 64ul * 1024ul * 1024ul));
        }
    }
    // env: PS2X_DX11_RESOLVE_TRACE（0/1，默认 0）
    if (const char *v = std::getenv("PS2X_DX11_RESOLVE_TRACE"); v != nullptr && v[0] != '\0')
    {
        cfg.resolveTrace = (std::atoi(v) != 0);
    }
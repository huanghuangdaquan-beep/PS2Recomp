// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 GSGlClutCache::DecodeFromHostVram) ===
    // 直接从 hostVram_ 按 GSMem swizzle 解码 256 项 RGBA8 CLUT（与 GSCpuBackend::LoadClut 同口径）
    void DecodeFromHostVram(const uint8_t *hostVram,
                            uint32_t vramSize,
                            const GSTex0Reg &tex0,
                            const GSTexClutReg &texclut) noexcept
    {
        if (hostVram == nullptr || vramSize < kGsVramSizeBytes)
        {
            return;
        }
        using namespace GSMem;

        const bool isT4 = (tex0.psm == GS_PSM_T4 || tex0.psm == GS_PSM_T4HL || tex0.psm == GS_PSM_T4HH);
        const uint32_t entryCount = isT4 ? 16u : 256u;
        const uint32_t csaOffset = static_cast<uint32_t>(tex0.csa) * 16u;
        // CSM1 固定 1 块宽（64px 步长）；CSM2 使用 TEXCLUT.CBW
        const uint32_t bw = (tex0.csm == 0u) ? 1u : std::max<uint32_t>(1u, texclut.cbw);

        for (uint32_t i = 0u; i < entryCount; ++i)
        {
            const uint32_t dstIdx = (csaOffset + i) & 0xFFu;
            uint32_t x = 0u;
            uint32_t y = 0u;
            if (tex0.csm == 0u)
            {
                if (isT4)
                {
                    // CSM1 T4: 8x2 像素布局
                    x = i & 7u;
                    y = i >> 3u;
                }
                else
                {
                    // CSM1 T8: 16x16 布局，PS2 硬件每 32 项中段 bit3/bit4 互换
                    const uint32_t swz = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u);
                    x = swz & 15u;
                    y = swz >> 4u;
                }
            }
            else
            {
                // CSM2: 线性偏移 (cou*16 + i, cov)
                x = static_cast<uint32_t>(texclut.cou) * 16u + i;
                y = static_cast<uint32_t>(texclut.cov);
            }

            if (tex0.cpsm == GS_PSM_CT32)
            {
                // 走 GSMem 块内 swizzle 读取，修复 i=2..15 线性偏移错位
                rgba256[dstIdx] = ReadCT32(hostVram, tex0.cbp, bw, x, y);
            }
            else
            {
                const uint16_t raw = (tex0.cpsm == GS_PSM_CT16S)
                                         ? static_cast<uint16_t>(ReadCT16S(hostVram, tex0.cbp, bw, x, y))
                                         : static_cast<uint16_t>(ReadCT16(hostVram, tex0.cbp, bw, x, y));
                const uint32_t r = (raw & 0x1Fu) << 3u;
                const uint32_t g = ((raw >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw >> 10u) & 0x1Fu) << 3u;
                const uint32_t a = ((raw >> 15u) & 0x1u) ? 0x80u : 0x00u;
                rgba256[dstIdx] = r | (g << 8u) | (b << 16u) | (a << 24u);
            }
        }
    }
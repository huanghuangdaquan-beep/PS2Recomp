// 非索引纹理对照：PS2X_DX11_TEX_MIRROR_LAYOUT=1 验收 CT32/CT24/CT16/CT16S 均 colorDiff=0/65536；
// =0 时与基线 diff 口径一致（槽位不创建/不上传/不绑定）。
static bool RunNonIndexedTexCompareCases(const GSDx11Config &baseCfg)
{
    struct TexCase { const char *name; uint8_t psm; uint8_t ta0; uint8_t ta1; bool aem; };
    const TexCase cases[] = {
        {"B_Textured_CT32",   GS_PSM_CT32,  0x80u, 0x80u, false},
        {"B2_Textured_CT24",  GS_PSM_CT24,  0x64u, 0x80u, true},
        {"B3_Textured_CT16",  GS_PSM_CT16,  0x20u, 0x7Fu, true},
        {"B4_Textured_CT16S", GS_PSM_CT16S, 0x30u, 0x80u, false},
    };
    bool allPass = true;
    for (const auto &tc : cases)
    {
        std::vector<uint8_t> vramCpu(4u * 1024u * 1024u, 0u), vramDx(4u * 1024u * 1024u, 0u);
        constexpr uint32_t kTbp0 = 256u, kTbw = 1u;
        for (uint32_t y = 0u; y < 16u; ++y)
        {
            for (uint32_t x = 0u; x < 16u; ++x)
            {
                const uint32_t r = (x * 16u) & 0xF8u, g = (y * 16u) & 0xF8u;
                const uint32_t b = ((x ^ y) * 16u) & 0xF8u, a = ((x + y) & 1u) ? 0x80u : 0x00u;
                const uint32_t rgba32 = r | (g << 8u) | (b << 16u) | (a << 24u);
                const uint16_t rgba16 = static_cast<uint16_t>(
                    ((r >> 3u) & 0x1Fu) | (((g >> 3u) & 0x1Fu) << 5u) |
                    (((b >> 3u) & 0x1Fu) << 10u) | ((a >= 0x80u ? 1u : 0u) << 15u));
                if (tc.psm == GS_PSM_CT32)
                { GSMem::WriteCT32(vramCpu.data(), kTbp0, kTbw, x, y, rgba32); GSMem::WriteCT32(vramDx.data(), kTbp0, kTbw, x, y, rgba32); }
                else if (tc.psm == GS_PSM_CT24)
                { GSMem::WriteCT24(vramCpu.data(), kTbp0, kTbw, x, y, rgba32 & 0x00FFFFFFu); GSMem::WriteCT24(vramDx.data(), kTbp0, kTbw, x, y, rgba32 & 0x00FFFFFFu); }
                else if (tc.psm == GS_PSM_CT16)
                { GSMem::WriteCT16(vramCpu.data(), kTbp0, kTbw, x, y, rgba16); GSMem::WriteCT16(vramDx.data(), kTbp0, kTbw, x, y, rgba16); }
                else
                { GSMem::WriteCT16S(vramCpu.data(), kTbp0, kTbw, x, y, rgba16); GSMem::WriteCT16S(vramDx.data(), kTbp0, kTbw, x, y, rgba16); }
            }
        }

        GSCpuBackend cpu; GSDx11Backend dx(baseCfg);
        cpu.Initialize(vramCpu.data(), static_cast<uint32_t>(vramCpu.size()));
        dx.Initialize(vramDx.data(), static_cast<uint32_t>(vramDx.size()));

        GSPrimitiveBatch batch{};
        batch.state.prim.type = 3u; batch.state.prim.tme = true; batch.state.prim.fst = true;
        batch.state.textureWidth = 16u; batch.state.textureHeight = 16u;
        batch.state.texa = {tc.ta0, tc.ta1, tc.aem};
        batch.state.context.frame = {0u, 4u, GS_PSM_CT32, 0u};
        batch.state.context.zbuf = {128u, GS_PSM_Z32, true};
        batch.state.context.scissor = {0u, 255u, 0u, 255u};
        batch.state.context.test = (1ull << 16u) | (1ull << 17u); // ZTE=1, ZTST=ALWAYS(1)
        batch.state.context.tex0.tbp0 = kTbp0; batch.state.context.tex0.tbw = kTbw;
        batch.state.context.tex0.psm = tc.psm; batch.state.context.tex0.tw = 4u; batch.state.context.tex0.th = 4u;
        batch.state.context.tex0.tcc = 1u; batch.state.context.tex0.tfx = 1u; // DECAL
        batch.vertices[0] = {40.0f,  40.0f,  1.0, 255, 255, 255, 128, 0.0f, 0.0f, 1.0f,   0u,   0u, 0};
        batch.vertices[1] = {120.0f, 40.0f,  1.0, 255, 255, 255, 128, 1.0f, 0.0f, 1.0f, 240u,   0u, 0};
        batch.vertices[2] = {80.0f,  120.0f, 1.0, 255, 255, 255, 128, 0.5f, 1.0f, 1.0f, 120u, 240u, 0};

        cpu.Submit(batch); cpu.Sync(GSSyncReason::Finish);
        dx.Submit(batch);  dx.Sync(GSSyncReason::Finish);

        uint32_t colorDiff = 0u;
        for (uint32_t y = 0u; y < 256u; ++y)
            for (uint32_t x = 0u; x < 256u; ++x)
                if (cpu.ReadVram(GS_PSM_CT32, 0u, 4u, x, y) != dx.ReadVram(GS_PSM_CT32, 0u, 4u, x, y))
                    ++colorDiff;

        const bool pass = (colorDiff == 0u);
        std::fprintf(stderr, "[compare] %s: texMirror=%d colorDiff=%u/65536 -> %s\n",
                     tc.name, baseCfg.enableTexMirrorLayout ? 1 : 0, colorDiff, pass ? "PASS" : "FAIL");
        if (!pass) allPass = false;
    }
    return allPass;
}

// I_Z32 / Z24 深度对照：覆盖 Z 写、Z 测通过、Z 测拒绝、zmask 关写、Z24 回拷一致性
static bool RunZ32DepthCompareCases(const GSDx11Config &baseCfg)
{
    struct ZCase { const char *name; uint8_t zpsm; uint32_t zInit; uint32_t zDraw; uint8_t ztst; bool zmask; };
    const ZCase cases[] = {
        {"I_Z32_WriteAlways",  GS_PSM_Z32, 0x00001000u, 0x12345678u, 1u, false},
        {"I_Z32_TestPassGE",   GS_PSM_Z32, 0x00100000u, 0x00200000u, 2u, false},
        {"I_Z32_TestRejectGT", GS_PSM_Z32, 0x00300000u, 0x00200000u, 3u, false},
        {"I_Z32_ZmaskNoWrite", GS_PSM_Z32, 0x00050000u, 0x00990000u, 2u, true},
        {"I_Z24_WriteAndPass", GS_PSM_Z24, 0x00010000u, 0x00ABCDEFu, 2u, false},
    };
    bool allPass = true;
    for (const auto &zc : cases)
    {
        std::vector<uint8_t> vramCpu(4u * 1024u * 1024u, 0u), vramDx(4u * 1024u * 1024u, 0u);
        constexpr uint32_t kZbpPage = 64u, kZbpBlock = kZbpPage << 5u;
        for (uint32_t y = 0u; y < 256u; ++y)
        {
            for (uint32_t x = 0u; x < 256u; ++x)
            {
                if (zc.zpsm == GS_PSM_Z32)
                { GSMem::WriteZ32(vramCpu.data(), kZbpBlock, 4u, x, y, zc.zInit); GSMem::WriteZ32(vramDx.data(), kZbpBlock, 4u, x, y, zc.zInit); }
                else
                { GSMem::WriteZ24(vramCpu.data(), kZbpBlock, 4u, x, y, zc.zInit); GSMem::WriteZ24(vramDx.data(), kZbpBlock, 4u, x, y, zc.zInit); }
            }
        }

        GSCpuBackend cpu; GSDx11Backend dx(baseCfg);
        cpu.Initialize(vramCpu.data(), static_cast<uint32_t>(vramCpu.size()));
        dx.Initialize(vramDx.data(), static_cast<uint32_t>(vramDx.size()));

        GSPrimitiveBatch batch{};
        batch.state.prim.type = 3u;
        batch.state.context.frame = {0u, 4u, GS_PSM_CT32, 0u};
        batch.state.context.zbuf = {kZbpPage, zc.zpsm, zc.zmask};
        batch.state.context.scissor = {0u, 255u, 0u, 255u};
        batch.state.context.test = (1ull << 16u) | (static_cast<uint64_t>(zc.ztst) << 17u);
        batch.vertices[0] = {60.0f,  60.0f,  static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};
        batch.vertices[1] = {140.0f, 60.0f,  static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};
        batch.vertices[2] = {100.0f, 140.0f, static_cast<double>(zc.zDraw), 200, 80, 40, 255, 0, 0, 1, 0, 0, 0};

        cpu.Submit(batch); cpu.Sync(GSSyncReason::Finish);
        dx.Submit(batch);  dx.Sync(GSSyncReason::Finish);

        uint32_t colorDiff = 0u, zDiff = 0u;
        for (uint32_t y = 0u; y < 256u; ++y)
        {
            for (uint32_t x = 0u; x < 256u; ++x)
            {
                if (cpu.ReadVram(GS_PSM_CT32, 0u, 4u, x, y) != dx.ReadVram(GS_PSM_CT32, 0u, 4u, x, y)) ++colorDiff;
                if (cpu.ReadVram(zc.zpsm, kZbpBlock, 4u, x, y) != dx.ReadVram(zc.zpsm, kZbpBlock, 4u, x, y)) ++zDiff;
            }
        }
        // 同步校验 SnapshotVram 整盘深度回拷一致性
        std::vector<uint8_t> snapCpu, snapDx;
        cpu.SnapshotVram(snapCpu); dx.SnapshotVram(snapDx);
        const bool snapMatch = (snapCpu.size() == snapDx.size() && std::memcmp(snapCpu.data(), snapDx.data(), snapCpu.size()) == 0);

        const bool pass = (colorDiff == 0u && zDiff == 0u && snapMatch);
        std::fprintf(stderr, "[compare] %s: z32Depth=%d colorDiff=%u/65536 zDiff=%u/65536 snap=%d -> %s\n",
                     zc.name, baseCfg.enableZ32Depth ? 1 : 0, colorDiff, zDiff, snapMatch ? 1 : 0, pass ? "PASS" : "FAIL");
        if (!pass) allPass = false;
    }
    return allPass;
}
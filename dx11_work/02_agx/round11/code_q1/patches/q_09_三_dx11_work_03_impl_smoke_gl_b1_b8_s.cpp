// === PATCH: dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp (替换 Test_B5_B8_BlendColorAndAlphaPreservation) ===
bool Test_B5_B8_BlendColorAndAlphaPreservation()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv(); // 尊重环境变量（默认 enableDualSourceBlend=false）
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B5_B8_BlendAlpha: SKIP (GL HW inactive)\n");
        return true;
    }

    // 批 1：ABE=0 实心灰底（触发 StateTracker 首次 wantEnable=false）
    GSPrimitiveBatch bg{};
    bg.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    bg.state.prim.type = GS_PRIM_SPRITE;
    bg.state.prim.abe = false;
    bg.vertexCount = 2u;
    bg.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, 80u, 80u, 80u, 0x80u);
    bg.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, 80u, 80u, 80u, 0x80u);

    // 批 2：FixAlphaBlend FIX=0x80 (constAlpha=1.0f)，验证 glBlendColor 未被跳过
    GSPrimitiveBatch fixBlend = bg;
    fixBlend.state.prim.abe = true;
    fixBlend.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0x80ull << 32u);
    fixBlend.vertices[0] = MakeVertex(10.0f, 10.0f, 0.0, 200u, 40u, 40u, 0x40u);
    fixBlend.vertices[1] = MakeVertex(60.0f, 60.0f, 0.0, 200u, 40u, 40u, 0x40u);

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40
    GSPrimitiveBatch srcAlpha = bg;
    srcAlpha.state.prim.abe = true;
    srcAlpha.state.context.alpha = (0ull) | (1ull << 2u) | (0ull << 4u) | (1ull << 6u);
    srcAlpha.vertices[0] = MakeVertex(70.0f, 10.0f, 0.0, 40u, 200u, 40u, 0x40u);
    srcAlpha.vertices[1] = MakeVertex(120.0f, 60.0f, 0.0, 40u, 200u, 40u, 0x40u);

    // 批 4：FIX=0xC0 (>128) 必须走 CPU 回退
    GSPrimitiveBatch fixOver = fixBlend;
    fixOver.state.context.alpha = (0ull) | (1ull << 2u) | (2ull << 4u) | (1ull << 6u) | (0xC0ull << 32u);
    fixOver.vertices[0].y = 70.0f;
    fixOver.vertices[1].y = 120.0f;

    cpu.Submit(bg);       gl.Submit(bg);
    cpu.Submit(fixBlend); gl.Submit(fixBlend);
    cpu.Submit(srcAlpha); gl.Submit(srcAlpha);
    cpu.Submit(fixOver);  gl.Submit(fixOver);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames(fCpu, fGl);
    gl.Sync(GSSyncReason::DebugReadback);
    const auto diag = gl.GetDiagnosticsSnapshot();
    const uint32_t alphaCheck = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 90u, 30u) >> 24u;
    const uint32_t fixPx = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 30u, 30u);
    const uint64_t minFallback = cfg.enableDualSourceBlend ? 1u : 2u;
    const bool ok = (diff == 0u) && (alphaCheck == 0x40u) && ((fixPx & 0xFFu) == 200u) &&
                    (diag.cpuFallbackPrims >= minFallback);
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B5_B8_BlendAlpha: diff=%u dstAlpha=0x%02X fixR=%u fallback=%llu (min=%llu dualSrc=%d) -> %s\n",
                 diff, alphaCheck, fixPx & 0xFFu,
                 static_cast<unsigned long long>(diag.cpuFallbackPrims),
                 static_cast<unsigned long long>(minFallback),
                 cfg.enableDualSourceBlend ? 1 : 0,
                 ok ? "PASS" : "FAIL");
    return ok;
}
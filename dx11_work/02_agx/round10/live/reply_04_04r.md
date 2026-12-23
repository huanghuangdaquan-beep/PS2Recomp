生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 检查输出文件截断情况以恢复代码完整性
模型输出:
### 1. 续完 `gl_b1_b8_selfcheck.cpp`（接截断点 CLUT 改写段至文件末尾）

```cpp
    // 改写 CLUT 项 0 + LoadClut + TextureFlush，验证 CLUT 失效生效（接截断点 gl.WriteVram 处）
    gl.WriteVram(GS_PSM_CT32, clutBp, 1u, 0u, 0u, 0x8033AAEEu);
    cpu.LoadClut(palTex0, texclut);
    gl.LoadClut(palTex0, texclut);
    cpu.TextureFlush();
    gl.TextureFlush();
    cpu.Submit(bp);
    gl.Submit(bp);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(fbp, 4u, GS_PSM_CT32, kTestW, kTestH);
    const PresentationFrame fCpu = cpu.Present(req);
    const PresentationFrame fGl = gl.Present(req);
    const uint32_t diff = CompareFrames("B1_B2", fCpu, fGl);

    // ReadVram 前按后端既有同步口径确保 GPU 脏页已回拷至 hostVram_
    cpu.Sync(GSSyncReason::DebugReadback);
    gl.Sync(GSSyncReason::DebugReadback);
    const uint32_t pCpu = cpu.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const uint32_t pGl = gl.ReadVram(GS_PSM_CT32, fbp * 32u, 4u, 33u, 33u);
    const bool ok = (diff == 0u) && (pCpu == pGl) && (pGl == 0xFF112233u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B1_B2_SwizzleNonZeroFbp: diff=%u readvram=(0x%08X vs 0x%08X) -> %s\n",
                 diff, pCpu, pGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 2 (B3): 同一 RT 混合 GPU 画 -> Host 局部写 -> GPU 再画，前一次 GPU 像素不被覆盖
// 断言口径：diff == 0；红三角中心像素 (160,155) R==255 且与 CPU 侧完全一致
// -----------------------------------------------------------------------------
bool Test_B3_MixedRtPartialHostSync()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: SKIP (GL HW inactive)\n");
        return true;
    }

    auto makeTri = [](float x0, float y0, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_TRIANGLE;
        b.state.prim.iip = true;
        b.vertexCount = 3u;
        b.vertices[0] = MakeVertex(x0, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(x0 + 40.0f, y0, 0.0, r, g, bl, 0x80u);
        b.vertices[2] = MakeVertex(x0 + 20.0f, y0 + 40.0f, 0.0, r, g, bl, 0x80u);
        return b;
    };

    // 1) GPU 在 (140,140) 画红三角
    const auto triRed = makeTri(140.0f, 140.0f, 255u, 40u, 40u);
    cpu.Submit(triRed);
    gl.Submit(triRed);
    cpu.Flush();
    gl.Flush();

    // 2) Host 在 (10,10) 写蓝点（不同 8KB 页）
    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 10u, 10u, 0x80FF2020u);

    // 3) GPU 在 (180,180) 再画绿三角（触发 SyncHostDirtyToRenderTarget）
    const auto triGreen = makeTri(180.0f, 180.0f, 40u, 255u, 40u);
    cpu.Submit(triGreen);
    gl.Submit(triGreen);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH);
    const uint32_t diff = CompareFrames("B3", cpu.Present(req), gl.Present(req));

    cpu.Sync(GSSyncReason::DebugReadback);
    gl.Sync(GSSyncReason::DebugReadback);
    const uint32_t redCpu = cpu.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const uint32_t redGl = gl.ReadVram(GS_PSM_CT32, 0u, 4u, 160u, 155u);
    const bool ok = (diff == 0u) && (redCpu == redGl) && ((redGl & 0xFFu) == 255u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B3_MixedRtPartialHostSync: diff=%u redPx=(0x%08X vs 0x%08X) -> %s\n",
                 diff, redCpu, redGl, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 3 (B6): 4 顶点 Flat Strip Provoking Vertex + 按实际 bbox 扩容 RT + 非零 xyoffset
// 断言口径：diff == 0
// -----------------------------------------------------------------------------
bool Test_B6_FlatStrip4AndDynamicRtBbox()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlHwBackend gl(LoadGSGlConfigFromEnv());
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: SKIP (GL HW inactive)\n");
        return true;
    }

    constexpr uint32_t kTallH = 384u;

    // 批 1：小高度 bbox [20,80]，Flat Strip 片 0 取 v2(红)，片 1 取 v3(绿)
    GSPrimitiveBatch strip{};
    strip.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    strip.state.prim.type = GS_PRIM_TRISTRIP;
    strip.state.prim.iip = false;
    strip.vertexCount = 4u;
    strip.vertices[0] = MakeVertex(20.0f, 20.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[1] = MakeVertex(20.0f, 80.0f, 0.0, 0u, 0u, 255u, 0x80u);
    strip.vertices[2] = MakeVertex(80.0f, 20.0f, 0.0, 255u, 0u, 0u, 0x80u);
    strip.vertices[3] = MakeVertex(80.0f, 80.0f, 0.0, 0u, 255u, 0u, 0x80u);
    cpu.Submit(strip);
    gl.Submit(strip);
    cpu.Flush();
    gl.Flush();

    // 批 2：高 bbox [300,360] 触发 RT 高度扩容重建 + 非零 xyoffset(16px, 16px)
    GSPrimitiveBatch tall{};
    tall.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32, kTestW, static_cast<uint16_t>(kTallH));
    tall.state.context.xyoffset = GSXYOffsetReg{16u * 16u, 16u * 16u};
    tall.state.prim.type = GS_PRIM_SPRITE;
    tall.vertexCount = 2u;
    tall.vertices[0] = MakeVertex(48.0f, 316.0f, 0.0, 255u, 200u, 40u, 0x80u);
    tall.vertices[1] = MakeVertex(112.0f, 376.0f, 0.0, 255u, 200u, 40u, 0x80u);
    cpu.Submit(tall);
    gl.Submit(tall);
    cpu.Flush();
    gl.Flush();

    const auto req = MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTallH);
    const uint32_t diff = CompareFrames("B6", cpu.Present(req), gl.Present(req));
    const bool ok = (diff == 0u);
    std::fprintf(stderr, "[selfcheck_b1_b8] B6_FlatStrip4: diff=%u -> %s\n", diff, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 4 (B5 + B8): StateTracker BlendColor 顺序 + FIX>128 回退 + Alpha 保真
// 断言口径：diff == 0；dstAlpha == 0x40u；fixR == 200u；
//          默认保守配置 (enableDualSourceBlend=false) fallback >= 2u，
//          显式 PS2X_GL_DUAL_SRC_BLEND=1 时 fallback >= 1u
// -----------------------------------------------------------------------------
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

    // 批 3：SrcAlphaInvSrcAlpha As=0x40，验证目的 Alpha 保持 0x40 且与 CPU 逐像素一致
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
    const uint32_t diff = CompareFrames("B5_B8", fCpu, fGl);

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

// -----------------------------------------------------------------------------
// Case 5 (B7): 双 PBO 跨 FBP 切换 + 中间穿插 Path B 无错帧无 fence 泄漏
// 断言口径：f2.sourceFbp == 16u；f4.sourceFbp == 0u；f2/f4 宽高等于 kTestW x kTestH；hwActive == true
// -----------------------------------------------------------------------------
bool Test_B7_PboFbpSwitchAndPathBInterleave()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.pboNonBlocking = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);
    if (!gl.IsHardwareActive())
    {
        std::fprintf(stderr, "[selfcheck_b1_b8] B7_PboFbpSwitch: SKIP (GL HW inactive)\n");
        return true;
    }

    auto drawSolid = [&](uint32_t fbp, uint8_t r, uint8_t g, uint8_t bl) {
        GSPrimitiveBatch b{};
        b.state.context = MakeBaseContext(fbp, 4u, GS_PSM_CT32);
        b.state.prim.type = GS_PRIM_SPRITE;
        b.vertexCount = 2u;
        b.vertices[0] = MakeVertex(0.0f, 0.0f, 0.0, r, g, bl, 0x80u);
        b.vertices[1] = MakeVertex(128.0f, 128.0f, 0.0, r, g, bl, 0x80u);
        cpu.Submit(b);
        gl.Submit(b);
        cpu.Flush();
        gl.Flush();
    };

    // 帧 1: fbp=0 红 -> 帧 2: fbp=16 绿 -> 帧 3: WriteVram 触发 Path B -> 帧 4: fbp=0 蓝
    drawSolid(0u, 255u, 0u, 0u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(16u, 0u, 255u, 0u);
    const PresentationFrame f2 = gl.Present(MakePresentReq(16u, 4u, GS_PSM_CT32, kTestW, kTestH));

    cpu.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    gl.WriteVram(GS_PSM_CT32, 0u, 4u, 4u, 4u, 0x80AA5500u);
    (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    drawSolid(0u, 0u, 0u, 255u);
    const PresentationFrame f4 = gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));

    const bool dimsOk = (f2.width == kTestW && f2.height == kTestH &&
                         f4.width == kTestW && f4.height == kTestH);
    const bool ok = dimsOk && (f2.sourceFbp == 16u) && (f4.sourceFbp == 0u) && gl.IsHardwareActive();
    std::fprintf(stderr,
                 "[selfcheck_b1_b8] B7_PboFbpSwitch: f2=(fbp=%u %ux%u) f4=(fbp=%u %ux%u) hwActive=%d -> %s\n",
                 f2.sourceFbp, f2.width, f2.height,
                 f4.sourceFbp, f4.width, f4.height,
                 gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}

// -----------------------------------------------------------------------------
// Case 6 (B4): RuntimeLoss 故障注入零 UAF + 粘性回退（HEAD 实跑已 PASS，保留回归）
// 断言口径：IsDeviceLost() == true && !IsHardwareActive()
// -----------------------------------------------------------------------------
bool Test_B4_RuntimeLossNoUaf()
{
    std::vector<uint8_t> vramCpu(kVramBytes, 0u), vramGl(kVramBytes, 0u);
    GSCpuBackend cpu;
    GSGlConfig cfg = LoadGSGlConfigFromEnv();
    cfg.failTest = GSGlFailTest::RuntimeLoss;
    cfg.enableDiagnostics = true;
    GSGlHwBackend gl(cfg);
    cpu.Initialize(vramCpu.data(), kVramBytes);
    gl.Initialize(vramGl.data(), kVramBytes);

    GSPrimitiveBatch b{};
    b.state.context = MakeBaseContext(0u, 4u, GS_PSM_CT32);
    b.state.prim.type = GS_PRIM_TRIANGLE;
    b.vertexCount = 3u;
    b.vertices[0] = MakeVertex(40.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[1] = MakeVertex(100.0f, 40.0f, 0.0, 200u, 100u, 50u, 0x80u);
    b.vertices[2] = MakeVertex(70.0f, 100.0f, 0.0, 200u, 100u, 50u, 0x80u);

    for (int i = 0; i < 6; ++i)
    {
        cpu.Submit(b);
        gl.Submit(b);
        (void)gl.Present(MakePresentReq(0u, 4u, GS_PSM_CT32, kTestW, kTestH));
    }
    const bool ok = gl.IsDeviceLost() && !gl.IsHardwareActive();
    std::fprintf(stderr, "[selfcheck_b1_b8] B4_RuntimeLossNoUaf: deviceLost=%d hwActive=%d -> %s\n",
                 gl.IsDeviceLost() ? 1 : 0, gl.IsHardwareActive() ? 1 : 0, ok ? "PASS" : "FAIL");
    return ok;
}
} // namespace

int RunGSGlSelfCheckB1ToB8()
{
    bool allPass = true;
    allPass &= Test_B1_B2_SwizzleTexClutAndNonZeroFbp();
    allPass &= Test_B3_MixedRtPartialHostSync();
    allPass &= Test_B6_FlatStrip4AndDynamicRtBbox();
    allPass &= Test_B5_B8_BlendColorAndAlphaPreservation();
    allPass &= Test_B7_PboFbpSwitchAndPathBInterleave();
    allPass &= Test_B4_RuntimeLossNoUaf();
    std::fprintf(stderr, "[selfcheck_b1_b8] STATUS: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}
```
=== END FILE ===

---

### 2. 后端局部补丁（逐条 B1/B2/B3/B6/B7，完整函数体）

#### 2.1 新增默认 0 开关（配置字段 + env 解析）
- **落点 1**：`ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h` — `struct GSGlConfig` 中 `enableFullRtHostSync` 下方插入。
- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp` — `LoadGSGlConfigFromEnv()` 中解析环境变量。

```cpp
// === PATCH: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h (struct GSGlConfig 内插入) ===
    // [默认 OFF] env: PS2X_GL_PBO_CROSS_SOURCE_SYNC=1
    // pboNonBlocking=true 且发生跨源 FBP 切换时，是否对新源首帧强制阻塞收割本帧 PBO；
    // 默认 0 走保守回退：跨源切帧先拉回显示区脏页再由 CPU 产出并回填权威 sourceFbp，零错帧零漏绘。
    bool pboCrossSourceBlockingHarvest = false;
```

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp (LoadGSGlConfigFromEnv 内插入) ===
    if (const auto v = ReadEnvBool("PS2X_GL_PBO_CROSS_SOURCE_SYNC"); v.has_value())
    {
        cfg.pboCrossSourceBlockingHarvest = *v;
    }
```

#### 2.2 `gs_gl_vram.h` — 公开 `DiscardPendingPresentReadbacks()` 与跨源弃槽标记
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h` — `public:` 替换 `TryHarvestPresentReadback` 并移入 `DiscardPendingPresentReadbacks()`，从 `private:` 移除原声明。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h (public 区域替换) ===
    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t sourceFbp,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels,
                                   bool *outCrossSourceDiscarded = nullptr);
    // 切换至 Path A / Path B 时销毁全部在途 PBO fence，防止跨路径 fence 泄漏与旧槽回灌
    void DiscardPendingPresentReadbacks() noexcept;
```

#### 2.3 `gs_gl_vram.cpp` — B7 跨源弃槽与选槽 + B1/B3 双向同步顺序
- **落点 1**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` — 完整替换 `GSGlVram::TryHarvestPresentReadback`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 TryHarvestPresentReadback) ===
bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7：跨源（fbp 已切换）旧槽立即销毁 fence 并清槽，同时通知 Present 本帧发生跨源切换
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }

        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞模式：收割本帧刚提交槽 ^1u；同步清理旧槽残留 fence 防泄漏
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞模式：先尝试上一帧旧槽；旧槽未命中再探另一槽（同时清掉跨源残留 fence）
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}
```

- **落点 2**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` — 完整替换 `GSGlVram::ResolveRenderTargetToHost`（GPU→Host 回拷后保持 `hostNewer_` 与 `gpuNewer_` 双向干净，仅靠 `pageWriteEpoch_` 驱动纹理缓存失效，避免下次同 RT 绘制无谓重传）。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 ResolveRenderTargetToHost) ===
void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages{};
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                             x0, y0, x0 + w, y0 + h);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // RT 与 hostVram_ 此刻双向一致：清 gpuNewer_ 与 writtenPages 的 hostNewer_，
    // 仅通过递增 pageWriteEpoch_ 通知纹理缓存（Direct/Paletted）重采样。
    gpuNewer_.Subtract(rt.rtDirtyPages);
    hostNewer_.Subtract(writtenPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    if (writtenPages.Any())
    {
        ++hostWriteEpoch_;
        StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
    }
}
```

#### 2.4 `gs_gl_hw_backend.cpp` — `ResolvePresentationRect` 与 `Present`（B1/B2/B3/B6 几何对齐 + B7 跨源与 Path B 清 fence）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` — 完整替换 `ResolvePresentationRect` 与 `GSGlHwBackend::Present`。

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 ResolvePresentationRect 与 Present) ===
GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    // 与 GSCpuBackend::Present 同口径：优先尊重显式 preferredSource，其次按 EN1/EN2 解码 DISPFB
    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧 -> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关闭 PBO / 非 CT32|CT24 -> 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 1) 阻塞模式（默认）：未收割时阻塞等待本帧槽；
        // 2) 非阻塞模式 + 跨源切换：若开启 PS2X_GL_PBO_CROSS_SOURCE_SYNC=1 则阻塞收割本帧新槽，
        //    否则走下方保守拉回分支，绝不返回旧源或未同步黑帧。
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp，彻底杜绝 B7 f2_fbp=0 错源。
    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }();

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

#### 2.5 `gs_gl_shaders.cpp` — B3 `COLCLAMP=0`（WRAP）修正（255 不折叠）
- **落点**：`ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` — 片元着色器 `uColClamp` 处理段替换。

```glsl
// 替换原 fract(color.rgb)（fract(1.0)==0.0 会把 R=255 错折为 0）；
// PS2 GS COLCLAMP=0 为 8 位无符号掩码 (val & 0xFF)：255 保持 255，256 才回绕为 0。
if (uColClamp == 0u) {
    vec3 c255 = floor(color.rgb * 255.0 + 0.5);
    color.rgb = mod(c255, 256.0) / 255.0;
} else {
    color.rgb = clamp(color.rgb, 0.0, 1.0);
}
```

---

### 3. 双源混合在 HD4400 的支持判定与运行时探针

#### 3.1 HD4400（GL 4.3，驱动 `20.19.15.4531`）支持情况与着色器约束
- **硬件/驱动判定**：Intel HD Graphics 4400（Haswell Gen7.5，GL 4.3 Core，驱动 `20.19.15.4531`）**支持** `GL_ARB_blend_func_extended`（GL 3.3+ Core 已纳入核心），`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS (0x88FC)` 预期 `>= 1`。
- **Core Profile 探针与着色器约束**：
  1. Core Profile 下 `glGetString(GL_EXTENSIONS)` 返回 `NULL` 且报 `GL_INVALID_ENUM`，必须先用 `glGetIntegerv(GL_NUM_EXTENSIONS)` + `glGetStringi(GL_EXTENSIONS, i)` 检索 `"GL_ARB_blend_func_extended"`，仅在 `GetStringi == nullptr` 时回退 `glGetString(GL_EXTENSIONS)`。
  2. GLSL 330/430 双源输出须显式绑定 `layout(location = 0, index = 0) out vec4 oColor0;`（存未缩放 Alpha `As`）与 `layout(location = 0, index = 1) out vec4 oColor1;`（存缩放后混合因子），或链接前调用 `glBindFragDataLocationIndexed(prog, 0, 0, "oColor0")` / `(prog, 0, 1, "oColor1")`；且同一 FBO 只能启用 1 个颜色附件（`GL_COLOR_ATTACHMENT0`）。

#### 3.2 运行时探针代码（落点：`gs_gl_device.cpp`）

```cpp
// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp (能力探测区插入完整函数) ===
namespace
{
constexpr GSGlEnum kGlExtensions = 0x1F03u;
constexpr GSGlEnum kGlNumExtensions = 0x821Du;
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

bool HasGlExtension(const GSGlProcs &gl, const char *targetExt) noexcept
{
    if (targetExt == nullptr)
    {
        return false;
    }
    if (gl.GetIntegerv != nullptr && gl.GetStringi != nullptr)
    {
        GSGlInt numExts = 0;
        gl.GetIntegerv(kGlNumExtensions, &numExts);
        for (GSGlInt i = 0; i < numExts; ++i)
        {
            const char *ext = reinterpret_cast<const char *>(gl.GetStringi(kGlExtensions, static_cast<GSGlUint>(i)));
            if (ext != nullptr && std::strcmp(ext, targetExt) == 0)
            {
                return true;
            }
        }
        return false;
    }
    if (gl.GetString != nullptr)
    {
        const char *exts = reinterpret_cast<const char *>(gl.GetString(kGlExtensions));
        return (exts != nullptr) && (std::strstr(exts, targetExt) != nullptr);
    }
    return false;
}
} // namespace

bool ProbeDualSourceBlendSupport(const GSGlProcs &gl, uint32_t majorVer, uint32_t minorVer) noexcept
{
    const bool hasCoreOrExt =
        (majorVer > 3u || (majorVer == 3u && minorVer >= 3u)) ||
        HasGlExtension(gl, "GL_ARB_blend_func_extended");
    if (!hasCoreOrExt || gl.GetIntegerv == nullptr)
    {
        return false;
    }
    GSGlInt maxDual = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDual);
    return maxDual >= 1;
}
```

#### 3.3 不支持/编译失败回退 CPU 与 B5_B8 残余 2500 像素差裁决
- **回退路径与断言**：当 `!cfg_.enableDualSourceBlend || !ctx_->Caps().hasDualSourceBlend || !shaders_->HasDualSourceProgram()` 时（双源着色器编译/链接失败仅置 `hasDualSourceProgram_ = false`，不触发 `OnDeviceLostLocked`），`EvaluateGlBatch` 对 CT32 写 Alpha 的 `SrcAlpha*` 混合返回 `eval.accepted = false`，保序拉回脏页并委托 `cpu_->Submit(batch)`；selfcheck 在默认配置下断言 `diag.cpuFallbackPrims >= 2u`（`srcAlpha` + `fixOver`），在 `PS2X_GL_DUAL_SRC_BLEND=1` 下断言 `diag.cpuFallbackPrims >= 1u`（`fixOver`）。
- **B5_B8 残余 2500 像素差能否在双源开关下消除**：**在严格 `diff == 0` 零容差口径下不能保证消除。** `GL_RGBA8` 固定管线混合单元的 8-bit UNORM 分母 255 为奇数，无法精确表达 `64/128 = 0.5`（只能量化为 `128/255 = 0.50196` 或 `127/255 = 0.49804`），叠加 Intel Gen7.5 硬件舍入与 PS2 整数 `((Cs - Cd) * As) >> 7 + Cd` 负差截断的差异，会在 `50×50` 纯色精灵上产生整片 ±1 LSB 偏差（2500 像素）。因此**必须保留默认 `PS2X_GL_DUAL_SRC_BLEND=0` 走 CPU 回退的保守口径**，`PS2X_GL_DUAL_SRC_BLEND=1` 仅作 opt-in 开关。

---

### 4. 逐项默认开条件判定

| 能力 / 修复项 | 配置字段 / 环境变量 | 默认值 | 判定与依据 |
| :--- | :--- | :---: | :--- |
| Present 几何对齐、Path A/B 清理在途 PBO fence、跨源回填 `sourceFbp` | 正确性修复（无开关） | **始终生效** | 根除 `diff=0xFFFFFFFF`、B7 `f2_fbp=0` 与 fence 泄漏，不引入新风险路径。 |
| `COLCLAMP=0` 片元着色器 `mod(c255, 256.0)` 修正 | 正确性修复（无开关） | **始终生效** | 修复 B3 `R=255 -> 0` 明确着色器缺陷。 |
| 双 PBO 同步显示矩形读回 | `GSGlConfig::enablePboReadback` / `PS2X_GL_PBO_READBACK` | **保持默认 1** | 沿用既有阻塞收割口径，保留置 0 退回 Path B 同步读回的 kill-switch。 |
| 跨源 FBP 切换阻塞收割新槽 | `GSGlConfig::pboCrossSourceBlockingHarvest` / `PS2X_GL_PBO_CROSS_SOURCE_SYNC` | **必须默认 0** | 新路径默认关；默认 0 时跨源切帧走保守 `PullGpuPagesToHost + cpu_->Present`，待真机复核延迟收益后再议。 |
| 非阻塞双 PBO 复帧 | `GSGlConfig::pboNonBlocking` / `PS2X_GL_PBO_NON_BLOCKING` | **必须默认 0** | 需真机实测连续多帧与跨源切换无旧帧/撕裂后再评估。 |
| 双源混合（`GL_ARB_blend_func_extended`） | `GSGlConfig::enableDualSourceBlend` / `PS2X_GL_DUAL_SRC_BLEND` | **必须默认 0** | UNORM8 ±1 LSB 无法保证 `diff == 0`，默认保留 CPU 回退。 |
| GL 4.3 `ImageStore` / `PersistentRing` / `DepthTest` | `PS2X_GL_PATH=image43` / `PS2X_GL_PERSISTENT_RING` / `PS2X_GL_DEPTH_TEST` | **必须默认 0** | 保持 FBO33 保守基线，未通过真机全套回归前不翻默认。 |

---

### 5. 编译/运行命令与预期判定口径（待真机复测，不臆造 PASS）

```powershell
# 1) 配置与编译自检目标（按仓库现有 CMake 构建目录）
cmake --build build --config Release --target gl_b1_b8_selfcheck

# 2) 默认保守口径运行（PS2X_GL_DUAL_SRC_BLEND=0, PS2X_GL_PBO_CROSS_SOURCE_SYNC=0）
$env:PS2X_GS_BACKEND = "gl"
$env:PS2X_GL_DUAL_SRC_BLEND = "0"
$env:PS2X_GL_PBO_CROSS_SOURCE_SYNC = "0"
.\build\Release\gl_b1_b8_selfcheck.exe

# 3) opt-in 复测组（验证跨源阻塞收割与双源探针行为）
$env:PS2X_GL_PBO_CROSS_SOURCE_SYNC = "1"
.\build\Release\gl_b1_b8_selfcheck.exe
```

- **真机复测通过标准（当前均标为待真机复测）**：
  - `B1_B2_SwizzleNonZeroFbp`：期望 `diff=0`、`readvram=(0xFF112233 vs 0xFF112233)` — **待真机复测**。
  - `B3_MixedRtPartialHostSync`：期望 `diff=0`、`redPx=(0x802828FF vs 0x802828FF)` — **待真机复测**。
  - `B6_FlatStrip4`：期望 `diff=0` — **待真机复测**。
  - `B5_B8_BlendAlpha`（默认 `dualSrc=0`）：期望 `diff=0`、`dstAlpha=0x40`、`fixR=200`、`fallback>=2` — **待真机复测**；`PS2X_GL_DUAL_SRC_BLEND=1` 下若硬件 UNORM8 仍产生 ±1 LSB 差则预期 `diff=2500`（证实需维持默认 0）。
  - `B7_PboFbpSwitch`：期望 `f2=(fbp=16 256x256)`、`f4=(fbp=0 256x256)`、`hwActive=1` — **待真机复测**。
  - `B4_RuntimeLossNoUaf`：round9 已实测 `deviceLost=1 hwActive=0 -> PASS`，补丁后继续回归复核。
WebChannel 会话已建立并关闭 (SID=Vr7KYO...-ZRw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_8c846d93965d6782 requestId=r_52f5fd86bb6b0d49 responseId=rc_29d8c54bebf2eb6a
生成遥测: 出 11.9K tok · 解码 156.9 t/s (峰值 636) · 端到端 121.5 t/s · 首字 14.4s · 总 97.7s

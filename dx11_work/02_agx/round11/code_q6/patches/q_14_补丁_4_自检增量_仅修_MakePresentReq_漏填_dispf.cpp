// 完整替换 dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp 中的 MakePresentReq：
GSPresentationRequest MakePresentReq(uint32_t fbp, uint32_t fbw, uint8_t psm, uint32_t w, uint32_t h)
{
    GSPresentationRequest req{};
    req.hasPreferredSource = true;
    req.preferredSource = GSFrameReg{fbp, fbw, psm, 0u};
    req.preferredDestFbp = fbp;
    req.pmode = 1ull;
    // 补齐 DISPFB1（fbp[8:0] | fbw[14:9] | psm[19:15]），保证 CPU 与 GL 呈现同一非零 FBP，
    // 消除 B1_B2 中 CPU 读 fbp=0（把 texBp=64 当 (128,0)）而 GL 读 fbp=32 的错源失配。
    req.dispfb1 = (static_cast<uint64_t>(fbp & 0x1FFu)) |
                  (static_cast<uint64_t>(fbw & 0x3Fu) << 9u) |
                  (static_cast<uint64_t>(psm & 0x1Fu) << 15u);
    // DISPLAY1: magh=0(1x), magv=0(1x), dw=w-1, dh=h-1
    req.display1 = (static_cast<uint64_t>(w - 1u) << 32u) | (static_cast<uint64_t>(h - 1u) << 44u);
    return req;
}
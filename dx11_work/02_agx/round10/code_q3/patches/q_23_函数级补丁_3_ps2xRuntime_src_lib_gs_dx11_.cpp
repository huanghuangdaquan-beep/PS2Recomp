PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    // 默认 0 开关：直走现有 CPU-delegate 路径，零额外拷贝与行为变化
    PresentationFrame frame = cpuDelegate_.Present(request);
    if (!config_.usePresentHelper)
    {
        return frame;
    }

    // D9 一期事实边界：HEAD DX11 尚无 GPU 线性 RGBA 帧源，helper 仅对 CPU-delegate 产出的
    // 线性 RGBA8888 缓冲执行能力封装、SSE2 全不透明探测与 epoch/收缩自检，不改变默认呈现结果
    if (frame.pixels.empty() || frame.width == 0u || frame.height == 0u)
    {
        return frame;
    }
    const size_t expectedBytes =
        static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * sizeof(uint32_t);
    if (frame.pixels.size() < expectedBytes)
    {
        return frame;
    }

    uint64_t displaySig = (static_cast<uint64_t>(frame.width) << 32u) | static_cast<uint64_t>(frame.height);
    displaySig ^= static_cast<uint64_t>(frame.displayFbp) * 0x9E3779B97F4A7C15ull;

    ps2x::gs::dx11::PresentFrameInput helperIn{};
    helperIn.srcPixels = reinterpret_cast<const uint32_t *>(frame.pixels.data());
    helperIn.width = frame.width;
    helperIn.height = frame.height;
    helperIn.srcStridePixels = frame.width;
    helperIn.surfaceWidth = frame.width;
    helperIn.surfaceHeight = frame.height;
    helperIn.vramWriteEpoch = vramWriteEpoch_;
    helperIn.displaySignature = displaySig;
    helperIn.isLinearRgba32 = true;

    const ps2x::gs::dx11::PresentFrameResult helperOut = presentHelper_.PreparePresent(helperIn);
    if (helperOut.pixels != nullptr &&
        helperOut.width == frame.width &&
        helperOut.height == frame.height &&
        helperOut.path == ps2x::gs::dx11::PresentPathTaken::StagedConverted)
    {
        std::memcpy(frame.pixels.data(), helperOut.pixels, expectedBytes);
    }
    return frame;
}
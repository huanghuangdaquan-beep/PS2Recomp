// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp :: GSDx11Backend::Present
// 插入位置：完成显示帧线性 RGBA 源准备后、回填 PresentationFrame 返回前
if (config_.usePresentHelper && !deviceLost_)
{
    ps2x::gs::dx11::PresentFrameInput pin{};
    pin.srcPixels = reinterpret_cast<const uint32_t *>(linearRgbaSrcPtr);
    pin.width = dispWidth;
    pin.height = dispHeight;
    pin.srcStridePixels = dispStridePixels;
    pin.surfaceWidth = surfaceWidth;
    pin.surfaceHeight = surfaceHeight;
    pin.vramWriteEpoch = vramWriteEpoch_;
    pin.displaySignature = ComputeDisplayRegSignature(request);
    pin.isLinearRgba32 = (dispPsm == 0u); // 仅 PSMCT32 线性帧参与直传评估

    const auto pres = presentHelper_.PreparePresent(pin);
    if (pres.pixels != nullptr)
    {
        frame.pixels = pres.pixels;
        frame.width = pres.width;
        frame.height = pres.height;
        frame.strideBytes = pres.strideBytes;
        return frame;
    }
}
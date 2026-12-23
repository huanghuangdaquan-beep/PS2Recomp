uint64_t dispMask[8]{};
uint64_t pullMask[8]{};
GSDx11PresentHelper::ComputeDisplayPageMask(dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, dispMask);

GSDx11PresentStateKey pkey{dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, vramWriteEpoch_, gpuDrawEpoch_};
const GSDx11PresentMode mode = presentHelper_.ResolvePresentMode(
    pkey, dispMask, gpuDirtyPageMask_, config_.enablePresentReuse, /*hasGpuPresentTexture=*/false, pullMask);

bool ok = false;
if (mode == GSDx11PresentMode::ReuseLastFrame)
{
    ok = presentHelper_.HasValidCache();
}
else if (mode == GSDx11PresentMode::DirectCpuVram)
{
    ok = presentHelper_.DecodeVramDisplayToRgba8(vram_, vramSize_, dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, pkey);
}
else if (mode == GSDx11PresentMode::StagingMaskedPull && PullGpuMaskedLocked(pullMask))
{
    ok = presentHelper_.DecodeVramDisplayToRgba8(vram_, vramSize_, dispFbpPages, dispFbwBlocks, dispPsm, dispW, dispH, pkey);
}
if (!ok) return cpuFallback_.Present(request); // 任一异常或未支持 PSM 无损回退 CPU
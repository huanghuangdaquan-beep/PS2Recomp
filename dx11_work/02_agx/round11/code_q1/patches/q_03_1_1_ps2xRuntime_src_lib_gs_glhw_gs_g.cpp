// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (Present 上方匿名命名空间内插入) ===
void NormalizePresentationAlpha(std::vector<uint8_t> &rgbaPixels) noexcept
{
    // 与 GSCpuBackend::Present 保持同一显示输出契约：仅归一化 PresentationFrame，不改动 VRAM/RT 内 Alpha
    const size_t n = rgbaPixels.size();
    for (size_t i = 3u; i < n; i += 4u)
    {
        rgbaPixels[i] = 0xFFu;
    }
}
// 完整替换位置：src/lib/ps2_ipu.cpp -> Ps2Ipu::emitMacroblock
void Ps2Ipu::emitMacroblock(const uint8_t *luma, const uint8_t *cb, const uint8_t *cr, bool rgb16, bool dither)
{
    static constexpr int kDither[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    const auto &ffCfg = ps2x::getFfmpegRuntimeConfig();

    // 仅在 32-bit RGBA 且未设置 TH0/TH1 透明阈值时允许进入 FFmpeg 快路径；
    // RGB5A1 抖动与 TH0/TH1 属于 PS2 IPU 专有语义，始终走手写路径。
    const bool canUseFfmpegFast = ffCfg.ipuFfmpegDecode && !rgb16 && m_threshold0 == 0u && m_threshold1 == 0u;
    if (canUseFfmpegFast && !ffCfg.ipuFfmpegAbVerify)
    {
        uint8_t fastPixels[1024];
        if (m_ffmpegAccel.convertMacroblockRgba32(luma, cb, cr, fastPixels))
        {
            m_output.insert(m_output.end(), fastPixels, fastPixels + sizeof(fastPixels));
            return;
        }
    }

    // 原有手写路径（作为默认路径、回退路径以及 A/B 基准路径）
    uint8_t pixels[1024];
    uint8_t *out = pixels;
    for (int y = 0; y < 16; ++y)
    {
        for (int x = 0; x < 16; ++x)
        {
            // ITU-R BT.601 studio range, in the IPU's 1/128 fixed-point coefficients.
            const int lum = 0x95 * (luma[y * 16 + x] - 16);
            const int u = cb[(y / 2) * 8 + x / 2] - 128;
            const int v = cr[(y / 2) * 8 + x / 2] - 128;
            int r = (lum + 0xCC * v) >> 7;
            int g = (lum - 0x68 * v - 0x32 * u) >> 7;
            int b = (lum + 0x102 * u) >> 7;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);

            uint8_t alpha = 0x80;
            if (static_cast<uint32_t>(r) < m_threshold0 && static_cast<uint32_t>(g) < m_threshold0 && static_cast<uint32_t>(b) < m_threshold0)
                alpha = 0;
            else if (static_cast<uint32_t>(r) < m_threshold1 && static_cast<uint32_t>(g) < m_threshold1 && static_cast<uint32_t>(b) < m_threshold1)
                alpha = 0x40;

            if (!rgb16)
            {
                *out++ = static_cast<uint8_t>(r);
                *out++ = static_cast<uint8_t>(g);
                *out++ = static_cast<uint8_t>(b);
                *out++ = alpha;
                continue;
            }
            if (dither)
            {
                const int offset = kDither[y & 3][x & 3];
                r = std::clamp(r + offset, 0, 255);
                g = std::clamp(g + offset, 0, 255);
                b = std::clamp(b + offset, 0, 255);
            }
            const uint16_t packed = static_cast<uint16_t>((r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | (alpha == 0x40 ? 0x8000 : 0));
            *out++ = static_cast<uint8_t>(packed & 0xFFu);
            *out++ = static_cast<uint8_t>(packed >> 8u);
        }
    }

    // A/B 对照模式：比对 FFmpeg 输出与手写基准，超差时采用手写输出确保零画面回归
    if (canUseFfmpegFast && ffCfg.ipuFfmpegAbVerify)
    {
        uint8_t fastPixels[1024];
        if (m_ffmpegAccel.convertMacroblockRgba32(luma, cb, cr, fastPixels) &&
            m_ffmpegAccel.verifyMacroblockAb(pixels, fastPixels, 3))
        {
            m_output.insert(m_output.end(), fastPixels, fastPixels + sizeof(fastPixels));
            return;
        }
    }

    m_output.insert(m_output.end(), pixels, out);
}
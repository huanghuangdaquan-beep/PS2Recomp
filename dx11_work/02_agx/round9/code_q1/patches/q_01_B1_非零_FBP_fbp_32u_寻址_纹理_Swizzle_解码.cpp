// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// 替换 DecodeDirectRectToRgba8 / DecodePalettedRectToR8 / EncodeRgba8RectToHostVram / DecodeHostVramRectToRgba8

void GSGlVram::DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                       const GSTexaReg &texa,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(width) * height * 4u);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 统一走 GSMem 块内 swizzle 解码，tbp0 单位为 256B 块，与 GSCpuBackend 完全同口径
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(y) * width + x) * 4u];
            switch (tex0.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, tex0.tbp0, bw, x, y);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = (texa.aem && dst[0] == 0u && dst[1] == 0u && dst[2] == 0u) ? 0u : texa.ta0;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, tex0.tbp0, bw, x, y));
                ExpandCt16ToRgba8(raw, texa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}

void GSGlVram::DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                      uint32_t width,
                                      uint32_t height,
                                      std::vector<uint8_t> &outIndices) const
{
    outIndices.resize(static_cast<size_t>(width) * height);
    const uint32_t bw = std::max<uint32_t>(1u, tex0.tbw);
    using namespace GSMem;

    // 调色板索引全部走 GSMem swizzle 读取，避免 T8/T4/T8H/T4HL/T4HH 与 CPU 错位
    for (uint32_t y = 0u; y < height; ++y)
    {
        for (uint32_t x = 0u; x < width; ++x)
        {
            uint8_t idx = 0u;
            switch (tex0.psm)
            {
            case GS_PSM_T8:
                idx = static_cast<uint8_t>(ReadT8(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4:
                idx = static_cast<uint8_t>(ReadT4(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T8H:
                idx = static_cast<uint8_t>(ReadT8H(hostVram_, tex0.tbp0, bw, x, y) & 0xFFu);
                break;
            case GS_PSM_T4HL:
                idx = static_cast<uint8_t>(ReadT4HL(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            case GS_PSM_T4HH:
                idx = static_cast<uint8_t>(ReadT4HH(hostVram_, tex0.tbp0, bw, x, y) & 0x0Fu);
                break;
            default:
                idx = 0u;
                break;
            }
            outIndices[static_cast<size_t>(y) * width + x] = idx;
        }
    }
}

void GSGlVram::EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         const uint8_t *rgbaPixels)
{
    // B1：rt.key.fbp 为页号（8KB），GSMem 接受块号（256B），必须乘 32u 对齐非零 FBP
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u;
    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const uint8_t *src = &rgbaPixels[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            const uint32_t r = src[0];
            const uint32_t g = src[1];
            const uint32_t b = src[2];
            const uint32_t a = src[3];
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
                WriteCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u) | (a << 24u));
                break;
            case GS_PSM_CT24:
                WriteCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          r | (g << 8u) | (b << 16u));
                break;
            case GS_PSM_CT16:
                WriteCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                          PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                          static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            case GS_PSM_CT16S:
                WriteCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy,
                           PackRgba8ToCt16(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                                            static_cast<uint8_t>(b), static_cast<uint8_t>(a)));
                break;
            default:
                break;
            }
        }
    }
}

void GSGlVram::DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                         uint32_t x0,
                                         uint32_t y0,
                                         uint32_t w,
                                         uint32_t h,
                                         std::vector<uint8_t> &outRgba) const
{
    outRgba.resize(static_cast<size_t>(w) * h * 4u);
    using namespace GSMem;
    const uint32_t baseBlocks = rt.key.fbp * 32u; // B1：页号转块号
    const GSTexaReg defaultTexa{0x80u, false, 0x80u};

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            uint8_t *dst = &outRgba[(static_cast<size_t>(row) * w + col) * 4u];
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (rt.key.psm)
            {
            case GS_PSM_CT32:
            {
                const uint32_t v = ReadCT32(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
                break;
            }
            case GS_PSM_CT24:
            {
                const uint32_t v = ReadCT24(hostVram_, baseBlocks, rt.key.fbw, gx, gy);
                dst[0] = static_cast<uint8_t>(v & 0xFFu);
                dst[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
                dst[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
                dst[3] = 0x80u;
                break;
            }
            case GS_PSM_CT16:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            case GS_PSM_CT16S:
            {
                const uint16_t raw = static_cast<uint16_t>(ReadCT16S(hostVram_, baseBlocks, rt.key.fbw, gx, gy));
                ExpandCt16ToRgba8(raw, defaultTexa, dst);
                break;
            }
            default:
                dst[0] = dst[1] = dst[2] = 0u;
                dst[3] = 0x80u;
                break;
            }
        }
    }
}
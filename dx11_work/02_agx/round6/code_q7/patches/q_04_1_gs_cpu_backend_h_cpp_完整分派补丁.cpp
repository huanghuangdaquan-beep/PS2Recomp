const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
            for (uint32_t y = 0; y < result.height; ++y)
                fillSpanFn(reinterpret_cast<uint32_t *>(result.pixels.data() + y * kHostFrameWidth * 4u),
                           result.width, bgRgba);
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u,
                                crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            const auto blendSpanFn =
                m_blendLinearRgba8Span32 ? m_blendLinearRgba8Span32 : &ps2x::gs::cpu::BlendLinearRgba8Span32Scalar;
            if (pmode.mmod)
            {
                for (uint32_t y = 0; y < height1; ++y)
                {
                    const uint8_t *srcRow = crt1.data() + static_cast<size_t>(y) * kHostFrameWidth * 4u;
                    uint8_t *dstRow = result.pixels.data() + static_cast<size_t>(y) * kHostFrameWidth * 4u;
                    blendSpanFn(dstRow, srcRow, width1, static_cast<uint8_t>(pmode.alp), pmode.amod != 0u);
                }
            }
            else
            {
                for (uint32_t y = 0; y < height1; ++y)
                    for (uint32_t x = 0; x < width1; ++x)
                    {
                        const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                        uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                        const uint32_t factor = std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                        dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                        dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                        dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                        dst[3] = pmode.amod ? dst[3] : src[3];
                    }
            }
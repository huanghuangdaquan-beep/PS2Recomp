const bool fastCt32BlockFill = (context.frame.psm == GS_PSM_CT32 && mask == 0u);
    const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        if (fastCt32BlockFill)
        {
            // PS2 PSMCT32 每个 8x8 像素块（64 uint32_t = 256B）在 VRAM 中严格连续；
            // 仅对 8x8 对齐整块调用 fillSpanFn，首尾非对齐行/列及越界回退标量，不破坏 swizzle。
            const uint32_t alignedX0 = (x0 + 7u) & ~7u;
            const uint32_t alignedX1 = (x1 + 1u) & ~7u;
            uint32_t y = first;
            while (y <= last)
            {
                if ((y & 7u) == 0u && y + 7u <= last && alignedX0 < alignedX1)
                {
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = x0; x < alignedX0; ++x)
                            write(m_vram, fbp, fbw, x, row, source);

                    for (uint32_t bx = alignedX0; bx < alignedX1; bx += 8u)
                    {
                        const uint32_t off = GSMem::TargetOffset<GSMem::PSM_CT32>(fbp, fbw, bx, y);
                        if (off + 256u <= m_vramSize)
                        {
                            fillSpanFn(reinterpret_cast<uint32_t *>(m_vram + off), 64u, source);
                        }
                        else
                        {
                            for (uint32_t row = y; row < y + 8u; ++row)
                                for (uint32_t x = bx; x < bx + 8u; ++x)
                                    write(m_vram, fbp, fbw, x, row, source);
                        }
                    }

                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = alignedX1; x <= x1; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    y += 8u;
                }
                else
                {
                    for (uint32_t x = x0; x <= x1; ++x)
                        write(m_vram, fbp, fbw, x, y, source);
                    ++y;
                }
            }
            return;
        }

        // CT24 / CT16 / CT16S / fbmsk!=0 全部走标量路径
        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
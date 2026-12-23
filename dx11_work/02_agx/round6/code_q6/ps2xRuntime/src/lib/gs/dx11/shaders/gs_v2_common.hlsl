// （续接上文 V2AddrLinearBytes 之后，直至 gs_v2_common.hlsl 文件末尾）

// 32-bit 颜色/深度 swizzle（显式 pagesPerRow = max(1u, bw64)，对齐 ps2_gs_psmct32.h / psmz32.h）
uint V2Addr32Swizzle(uint baseBlocks, uint bw64, uint x, uint y, bool isDepth)
{
    uint pagesPerRow = max(1u, bw64);
    uint page = (baseBlocks >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
    uint blk = (baseBlocks & 31u) + (isDepth ? kV2BlockZ32[(y >> 3u) & 3u][(x >> 3u) & 7u]
                                             : kV2BlockC32[(y >> 3u) & 3u][(x >> 3u) & 7u]);
    uint col = kV2Col32[y & 7u][x & 7u];
    uint pixelAddr = (page << 11u) + (blk << 6u) + col;
    return (pixelAddr << 2u) & (V2_VRAM_BYTES - 4u);
}

// 16-bit 颜色 swizzle（pagesPerRow = max(1u, bw64)，对齐 ps2_gs_psmct16.h / psmct16s.h）
uint V2Addr16Swizzle(uint baseBlocks, uint bw64, uint x, uint y, bool is16S)
{
    uint pagesPerRow = max(1u, bw64);
    uint page = (baseBlocks >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
    uint blk = (baseBlocks & 31u) + (is16S ? kV2BlockC16S[(y >> 3u) & 7u][(x >> 4u) & 3u]
                                           : kV2BlockC16[(y >> 3u) & 7u][(x >> 4u) & 3u]);
    uint col = ((y >> 1u) & 3u) * 32u + kV2Col16[y & 1u][x & 15u];
    uint pixelAddr = (page << 12u) + (blk << 7u) + col;
    return (pixelAddr << 1u) & (V2_VRAM_BYTES - 2u);
}

// T8 块内列序闭式映射（16x16 块分 4 列，每列 16x4 像素 = 64B）
uint V2SwizzleCol8(uint x, uint y)
{
    uint col = (y >> 2u) & 3u;
    uint ry  = y & 3u;
    uint rx  = x ^ ((col & 1u) << 2u); // 奇数列翻转 bit2，对齐 ps2_gs_psmt8.h
    uint byteInCol = ((ry & 2u) << 4u) | ((rx & 8u) << 1u) | ((ry & 1u) << 3u) |
                     ((rx & 2u) << 1u) | ((rx & 4u) >> 1u) | (rx & 1u);
    return (col << 6u) + byteInCol;
}

// T8 字节地址（修复 tbw<2 时 bw>>1==0 跨页行回绕：pagesPerRow = max(1u, bw64 >> 1u)）
uint V2AddrT8Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw64 >> 1u);
    uint page = (baseBlocks >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
    uint blk = (baseBlocks & 31u) + kV2BlockC32[(y >> 4u) & 3u][(x >> 4u) & 7u];
    uint col = V2SwizzleCol8(x & 15u, y & 15u);
    return ((page << 13u) + (blk << 8u) + col) & (V2_VRAM_BYTES - 1u);
}

// T4 块内列序闭式映射（32x16 块分 4 列，每列 32x4 像素 = 128 nibbles）
uint V2SwizzleCol4(uint x, uint y)
{
    uint col = (y >> 2u) & 3u;
    uint ry  = y & 3u;
    uint rx  = x ^ ((col & 1u) << 3u); // 奇数列翻转 bit3，对齐 ps2_gs_psmt4.h
    uint nibInCol = ((ry & 2u) << 5u) | ((rx & 16u) << 1u) | ((ry & 1u) << 4u) |
                    ((rx & 4u) << 1u) | ((rx & 8u) >> 1u) | (rx & 3u);
    return (col << 7u) + nibInCol;
}

// T4 像素（nibble）地址（修复 tbw<2：pagesPerRow = max(1u, bw64 >> 1u)）
uint V2AddrT4PixelSwizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw64 >> 1u);
    uint page = (baseBlocks >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
    uint blk = (baseBlocks & 31u) + kV2BlockC16[(y >> 4u) & 7u][(x >> 5u) & 3u];
    uint col = V2SwizzleCol4(x & 31u, y & 15u);
    return (page << 14u) + (blk << 9u) + col;
}

// 颜色缓冲地址分派（与 R6-D3 FLAG_SWIZZLE_C16 口径一致）
uint V2AddrColorBytes(uint baseBlocks, uint bw64, uint x, uint y, uint fbPsm, uint flags)
{
    if (fbPsm == V2_PSM_CT16)
        return ((flags & V2_FLAG_SWIZZLE_C16) != 0u) ? V2Addr16Swizzle(baseBlocks, bw64, x, y, false)
                                                     : V2AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    if (fbPsm == V2_PSM_CT16S)
        return ((flags & V2_FLAG_SWIZZLE_C16) != 0u) ? V2Addr16Swizzle(baseBlocks, bw64, x, y, true)
                                                     : V2AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    return V2Addr32Swizzle(baseBlocks, bw64, x, y, false);
}

// 深度缓冲地址分派（与 R6-D3 FLAG_SWIZZLE_Z32 口径一致）
uint V2AddrZBytes(uint baseBlocks, uint bw64, uint x, uint y, uint zPsm, uint flags)
{
    if ((zPsm == V2_PSM_Z32 || zPsm == V2_PSM_Z24) && ((flags & V2_FLAG_SWIZZLE_Z32) != 0u))
        return V2Addr32Swizzle(baseBlocks, bw64, x, y, true);
    return V2AddrLinearBytes(baseBlocks, bw64, x, y, V2IsPsm16(zPsm) ? 2u : 4u);
}

uint V2ReadVram16(uint byteAddr)
{
    uint wordVal = g_v2Vram[(byteAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint shift = (byteAddr & 2u) * 8u;
    return (wordVal >> shift) & 0xFFFFu;
}

void V2WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = (byteAddr >> 2u) & V2_VRAM_WORD_MASK;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_v2Vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_v2Vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

// 纹理寻址裁剪：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT
uint V2ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 V2ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_v2TexClamp.x & 3u;
    uint wmt = (g_v2TexClamp.x >> 2u) & 3u;
    uint minu = g_v2TexClamp.y & 0xFFFFu;
    uint maxu = (g_v2TexClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_v2TexClamp.z & 0xFFFFu;
    uint maxv = (g_v2TexClamp.z >> 16u) & 0xFFFFu;
    return uint2(V2ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 V2ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}
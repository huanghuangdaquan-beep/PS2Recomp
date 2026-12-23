生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 续写gs_v2_common中的V2Addr32Swizzle代码
模型输出:
### 1. 续完 V2 着色器（`gs_v2_common.hlsl` 续段 + `gs_v2_vs.hlsl` + `gs_v2_ps.hlsl`）

> 以下 `gs_v2_common.hlsl` 从上一条断点 `V2Addr32Swizzle` 处续接至文件末尾（保留全部常量、表、swizzle 寻址、原子写回与寻址裁剪函数），紧随其后给出完整 `gs_v2_vs.hlsl` 与 `gs_v2_ps.hlsl`。

=== FILE: src/lib/gs/dx11/shaders/gs_v2_common.hlsl ===
```hlsl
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
```

=== FILE: src/lib/gs/dx11/shaders/gs_v2_vs.hlsl ===
```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_vs.hlsl
// Target: vs_5_0
// 入口：
//   1) vsV2Main     : 48B 顶点直绘制（独立三角 VB Draw(3*N) / Sprite 静态 IB DrawIndexed(6*N)）
//   2) vsV2InstMain : UAV 实例化盒 DrawIndexedInstanced(6, N, 0, 0, 0)，偏移走 g_v2Flags.w + SV_InstanceID

#include "gs_v2_common.hlsl"

PsV2Input vsV2Main(VsV2Input vin)
{
    PsV2Input o;
    // PS2 GS 屏幕坐标 [0..2048] 直映 D3D11 NDC（z=0.0，深度测试在 PS 软路径完成）
    float ndcX = (vin.pos.x / 1024.0f) - 1.0f;
    float ndcY = 1.0f - (vin.pos.y / 1024.0f);
    o.position = float4(ndcX, ndcY, 0.0f, 1.0f);
    o.color    = vin.color * 255.0f; // R8G8B8A8_UNORM -> 0..255
    o.st       = vin.st;
    o.q        = vin.q;
    o.uv       = vin.uv;
    o.fog      = vin.fog;
    o.zDs      = vin.zDs;
    return o;
}

PsV2InstInput vsV2InstMain(uint vid : SV_VertexID, uint instId : SV_InstanceID)
{
    // D3D11 SM5.0 中 SV_InstanceID 始终从 0 开始，不叠加 StartInstanceLocation；
    // 必须用 g_v2Flags.w (baseInstanceOffset) 显式叠加，防止环形槽位 SLOTID 恒读 0。
    uint absIdx = g_v2Flags.w + instId;
    GsV2UavInstance inst = g_v2InstBuf[absIdx];

    float bx = ((vid & 1u) != 0u) ? float(inst.bbox.z + 1u) : float(inst.bbox.x);
    float by = ((vid & 2u) != 0u) ? float(inst.bbox.w + 1u) : float(inst.bbox.y);

    PsV2InstInput o;
    o.position = float4((bx / 1024.0f) - 1.0f, 1.0f - (by / 1024.0f), 0.0f, 1.0f);
    o.instIdx  = absIdx;
    return o;
}
```

=== FILE: src/lib/gs/dx11/shaders/gs_v2_ps.hlsl ===
```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_ps.hlsl
// Target: ps_5_0（无 RTV，纯 u0 UAV 写回，入口返回 void）
// 入口：
//   1) psV2Main     : 48B 顶点硬件光栅直插值（默认 V2 路径）
//   2) psV2InstMain : UAV 实例化盒路径（从 t3 StructuredBuffer 读取逐图元顶点并重心插值）

#include "gs_v2_common.hlsl"

uint4 V2LookupClut(uint rawIdx)
{
    uint psm = g_v2TexInfo.z;
    uint cpsm = g_v2TexClut.y;
    uint csa = g_v2TexClut.w;
    bool isCsm2 = (g_v2Flags.z & V2_CLUT_CSM2) != 0u;
    bool isT4 = V2IsT4Family(psm);
    bool isClut16 = (cpsm == V2_PSM_CT16 || cpsm == V2_PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        if (isClut16) idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        else if (isT4) idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        else idx = idx & 0xFFu;
    }

    uint packed = g_v2ClutTex.Load(int3(int(idx), int(g_v2Flags.y), 0));
    uint4 col = uint4(packed & 0xFFu, (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu, (packed >> 24u) & 0xFFu);

    bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
    uint ta0 = g_v2AlphaState.z & 0xFFu;
    uint ta1 = (g_v2AlphaState.z >> 8u) & 0xFFu;
    bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
    if (isClut16) col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    else if (cpsm == V2_PSM_CT24) col.a = (aem && rgbZero) ? 0u : ta0;
    return col;
}

uint4 V2FetchTexel(uint2 tc)
{
    uint psm = g_v2TexInfo.z;
    uint tbp0 = g_v2TexInfo.x;
    uint tbw = g_v2TexInfo.y;
    bool useSwizzle = (g_v2Flags.x & V2_FLAG_TEX_SWIZZLE) != 0u;
    bool useIdxTex = (g_v2Flags.z & V2_CLUT_USE_IDXTEX) != 0u;

    if (V2IsIndexedPsm(psm))
    {
        uint rawIdx = 0u;
        if (useIdxTex)
        {
            // 优先读取 C++ GSMem 解码后的精确 R8_UINT 索引纹理（与 Q2 保持一致）
            rawIdx = g_v2IdxTex.Load(int3(int(tc.x), int(tc.y), 0));
        }
        else if (psm == V2_PSM_T8H || psm == V2_PSM_T4HL || psm == V2_PSM_T4HH)
        {
            uint addr = useSwizzle ? V2Addr32Swizzle(tbp0, tbw, tc.x, tc.y, false)
                                   : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 4u);
            uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
            rawIdx = (psm == V2_PSM_T8H) ? ((w >> 24u) & 0xFFu)
                   : (psm == V2_PSM_T4HL) ? ((w >> 24u) & 0xFu)
                                          : ((w >> 28u) & 0xFu);
        }
        else if (psm == V2_PSM_T8)
        {
            uint addr = useSwizzle ? V2AddrT8Swizzle(tbp0, tbw, tc.x, tc.y)
                                   : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 1u);
            uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
            rawIdx = (w >> ((addr & 3u) * 8u)) & 0xFFu;
        }
        else // PSM_T4
        {
            uint pxAddr = useSwizzle ? V2AddrT4PixelSwizzle(tbp0, tbw, tc.x, tc.y)
                                     : (tbp0 * 512u + tc.y * max(tbw, 1u) * 64u + tc.x);
            uint byteAddr = (pxAddr >> 1u) & (V2_VRAM_BYTES - 1u);
            uint w = g_v2VramRead[(byteAddr >> 2u) & V2_VRAM_WORD_MASK];
            uint b = (w >> ((byteAddr & 3u) * 8u)) & 0xFFu;
            rawIdx = ((pxAddr & 1u) != 0u) ? ((b >> 4u) & 0xFu) : (b & 0xFu);
        }
        return V2LookupClut(rawIdx);
    }

    uint4 col;
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
    {
        uint addr = useSwizzle ? V2Addr16Swizzle(tbp0, tbw, tc.x, tc.y, psm == V2_PSM_CT16S)
                               : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 2u);
        uint w = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
        uint raw16 = (w >> ((addr & 2u) * 8u)) & 0xFFFFu;
        col = V2UnpackPsmColor(raw16, psm);
        bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
        if (aem && ((raw16 >> 15u) == 0u) && col.r == 0u && col.g == 0u && col.b == 0u) col.a = 0u;
    }
    else
    {
        uint addr = useSwizzle ? V2Addr32Swizzle(tbp0, tbw, tc.x, tc.y, false)
                               : V2AddrLinearBytes(tbp0, tbw, tc.x, tc.y, 4u);
        uint raw32 = g_v2VramRead[(addr >> 2u) & V2_VRAM_WORD_MASK];
        col = V2UnpackPsmColor(raw32, psm);
        if (psm == V2_PSM_CT24)
        {
            bool aem = (g_v2Flags.x & V2_FLAG_AEM) != 0u;
            if (aem && col.r == 0u && col.g == 0u && col.b == 0u) col.a = 0u;
        }
    }
    return col;
}

uint4 V2SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_v2TexSize.xy, uint2(1u, 1u));
    bool useLinear = ((g_v2Flags.x & V2_FLAG_LINEAR) != 0u) && (g_v2TexClamp.w < 2u);
    if (!useLinear)
    {
        return V2FetchTexel(V2ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim));
    }
    float fx = uCoord - 0.5f;
    float fy = vCoord - 0.5f;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));
    float ax = frac(fx);
    float ay = frac(fy);
    float4 c00 = float4(V2FetchTexel(V2ClampWrap(int2(x0, y0), dim)));
    float4 c10 = float4(V2FetchTexel(V2ClampWrap(int2(x0 + 1, y0), dim)));
    float4 c01 = float4(V2FetchTexel(V2ClampWrap(int2(x0, y0 + 1), dim)));
    float4 c11 = float4(V2FetchTexel(V2ClampWrap(int2(x0 + 1, y0 + 1), dim)));
    float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
    return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
}

void V2ShadeAndWrite(uint px, uint py, float4 cVert, float2 st, float q, float2 uv, float2 zDs)
{
    if (px < g_v2Scissor.x || px > g_v2Scissor.z || py < g_v2Scissor.y || py > g_v2Scissor.w) discard;

    // 1. 深度测试（与仓库 ZMSK 极性一致：M1 仅放行 ZMSK=1 && ZTST==1）
    uint zPsm = g_v2ZInfo.y;
    uint zBpp = V2IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = V2AddrZBytes(g_v2ZInfo.x, g_v2FbInfo.y, px, py, zPsm, g_v2Flags.x);
    uint zWord = g_v2Vram[(zAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint zOld = (zBpp == 2u) ? V2ReadVram16(zAddr)
                             : ((zPsm == V2_PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == V2_PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    uint zv = uint(max(0.0f, (zDs.x + zDs.y) + 0.5f)) & zMaskVal;
    uint ztst = g_v2ZInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2. 颜色与纹理合成
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));
    if ((g_v2Flags.x & V2_FLAG_TME) != 0u)
    {
        float uC, vC;
        if ((g_v2Flags.x & V2_FLAG_FST) != 0u)
        {
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float qSafe = (abs(q) > 1e-6f) ? q : 1e-6f;
            uC = (st.x / qSafe) * float(g_v2TexSize.x);
            vC = (st.y / qSafe) * float(g_v2TexSize.y);
        }
        uint4 texel = V2SampleTex(uC, vC);
        bool tcc = (g_v2AlphaState.w & 0xFFu) != 0u;
        uint tfx = (g_v2AlphaState.w >> 8u) & 0xFFu;
        if (tfx == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 3. 混合与写回 VRAM
    uint fbPsm = g_v2FbInfo.z;
    uint fbBpp = V2IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = V2AddrColorBytes(g_v2FbInfo.x, g_v2FbInfo.y, px, py, fbPsm, g_v2Flags.x);
    uint fbWord = g_v2Vram[(fbAddr >> 2u) & V2_VRAM_WORD_MASK];
    uint rawDst = (fbBpp == 2u) ? V2ReadVram16(fbAddr) : fbWord;
    uint4 dst = V2UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_v2Flags.x & V2_FLAG_ABE) != 0u)
    {
        uint aSel = g_v2AlphaState.x & 3u;
        uint bSel = (g_v2AlphaState.x >> 2u) & 3u;
        uint cSel = (g_v2AlphaState.x >> 4u) & 3u;
        uint dSel = (g_v2AlphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_v2AlphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    uint packed = V2PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
        V2WriteVram16Atomic(fbAddr, packed);
    else
        g_v2Vram[(fbAddr >> 2u) & V2_VRAM_WORD_MASK] =
            (fbPsm == V2_PSM_CT24) ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu)) : packed;

    if (g_v2ZInfo.w == 0u)
    {
        if (zBpp == 2u) V2WriteVram16Atomic(zAddr, zv);
        else g_v2Vram[(zAddr >> 2u) & V2_VRAM_WORD_MASK] =
            (zPsm == V2_PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

void psV2Main(PsV2Input pin)
{
    V2ShadeAndWrite(uint(pin.position.x), uint(pin.position.y),
                    pin.color, pin.st, pin.q, pin.uv, pin.zDs);
}

void psV2InstMain(PsV2InstInput pin)
{
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    GsV2UavInstance inst = g_v2InstBuf[pin.instIdx];

    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = inst.vPos[0].xy;
    float2 v1 = inst.vPos[1].xy;
    float2 v2 = inst.vPos[2].xy;

    // 对齐 R6-D1 重心与 1e-4 边容差
    float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
    if (abs(denom) < 0.001f) discard;
    float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    float invAbsDenom = 1.0f / abs(denom);
    float w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
    float w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
    float w2 = 1.0f - w0 - w1;
    if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;

    float4 cVert = ((g_v2Flags.x & V2_FLAG_IIP) != 0u)
                       ? (inst.vCol[0] * w0 + inst.vCol[1] * w1 + inst.vCol[2] * w2)
                       : inst.vCol[2];
    float2 st = inst.vTex[0].xy * w0 + inst.vTex[1].xy * w1 + inst.vTex[2].xy * w2;
    float2 uv = inst.vTex[0].zw * w0 + inst.vTex[1].zw * w1 + inst.vTex[2].zw * w2;
    float q = inst.vPos[0].z * w0 + inst.vPos[1].z * w1 + inst.vPos[2].z * w2;
    float2 zDs = inst.vZDs[0].xy * w0 + inst.vZDs[1].xy * w1 + inst.vZDs[2].xy * w2;

    V2ShadeAndWrite(px, py, cVert, st, q, uv, zDs);
}
```

---

### ② 状态键（BatchKey）全集、取值落点与拆批规则

#### 2.1 R2-30 状态键全集与当前代码取值落点

| 类别 | 键字段 | 类型 | 当前 eval/backend 取值来源 | 备注 |
| :--- | :--- | :--- | :--- | :--- |
| 帧缓冲 | `fbp`, `fbw`, `fpsm`, `fbmsk` | `u32, u32, u8, u32` | `batch.state.context.frame.{fbp, fbw, psm, fbmsk}` | `fbw==0` 置 `keyComplete=0` |
| 裁剪/偏移 | `scX0..scY1`, `xyOffX/Y` | `u16 × 6` | `gs.scissor.{x0,y0,x1,y1}`, `gs.xyoffset.{ofx,ofy}` | 越界或反序置 `keyComplete=0` |
| 深度 | `zbp`, `zpsm`, `zte`, `ztst`, `zmask` | `u32, u8 × 4` | `gs.zbuf.{zbp,psm,zmask}`, `DecodeTestReg(gs.test).ztst`, `(gs.test>>16)&1` | 保持仓库 ZMSK 极性（1=禁写放行） |
| 像素测试 | `ate`, `atst`, `aref`, `afail`, `date`, `datm`, `pabe`, `fba`, `dthe`, `colclamp`, `scanmsk`, `dimx`, `fogPack` | `u8 / u32 / u64` | `DecodeTestReg(gs.test)`, `st.pabe`, `DecodeFbaReg(gs.fba)`, `DecodeDtheReg(st.dthe)`, `DecodeColclampReg(st.colclamp)`, `DecodeScanmskReg(st.scanmsk)`, `st.dimx`(64-bit), `st.fogR/G/B` | 完整 64-bit `dimx`（R6-4） |
| 混合/Alpha | `abe`, `alphaWord`, `alphaKind`, `ta0`, `ta1`, `aem`, `primFlags` | `u8, u32, u8×5` | `st.prim.{abe,iip,tme,fge,fst,aa1,ctxt}`, `st.linearFilter`, `DecodeAlphaReg(gs.alpha)`, `st.texa.{ta0,ta1,aem}`, `GSDx11BlendMapping` | `alphaKind = supported\|blendOp<<1\|dualSource<<3` |
| 纹理配置 | `tbp0`, `tbw`, `tpsm`, `tw`, `th`, `texW`, `texH`, `tcc`, `tfx`, `clampPack`, `tex1Mmin`, `tex1Pack` | `u32 / u16 / u8 / u64` | `gs.tex0.*`, `st.textureWidth/Height`, `DecodeClampReg(gs.clamp)`, `DecodeTex1Reg(gs.tex1)` | `tex1Pack` 按 R6-4 显式掩码 `mxl/l/k` |
| **CLUT 隔离** | `cbp`, `cpsm`, `csm`, `csa`, `cld`, `cbw`, `cou`, `cov`, **`clutSlot`**, **`clutEpoch`**, **`vramWriteEpoch`** | `u32 / u8 / u64` | `gs.tex0.*`, `st.texclut.*`, `drawClutSlot`, `drawClutEpoch`, `vramWriteEpoch_` | **杜绝跨 CLUT 合批**；不用 `clutMemoEpoch_` |
| 完备哨兵 | `keyComplete` | `u8` | 构建期校验 | 缺字段置 `0`，`operator==` 恒返 `false` 保守拆批 |

#### 2.2 同态批拆分规则与 Tile 位图取舍
- **拆分触发**：① 状态键不等或 `keyComplete==0`；② `clutSlot` / `drawClutEpoch` / `vramWriteEpoch_` 变化；③ 批图元达 `maxPrims`（默认 256）或 `indexedSpriteMode_` 切换；④ UAV 软路径下新图元 bbox 与批内任意已入队图元相交（HW_RT 路径跳过）；⑤ 外部强同步边界（`LoadClut` 未命中、`BeginTransfer`、`UploadImage`、`Flush`、`TextureFlush`、`Sync`、`Present`、`ClearFramebuffer`、`WriteVram`、或 `hwEvaluate` 拒回 CPU 之前）。
- **Tile 位图 vs 全对 bbox**：采用 **Union AABB $O(1)$ 快筛 + `primBoxes_` 全对精确判定**。`maxPrims=256` 时 `primBoxes_` 仅 4 KiB（全驻 Haswell 32 KiB L1D），零假阳性误拆；32×32 tile 位图会对相邻 1px 不相交的 UI 字形产生假阳性拆批，在 i3-4170 + HD 4400 上额外 D3D11 Draw 开销远大于 L1D 扫描。

---

### ③ Batcher V2 完整实现、提交路径与 HD 4400 实例化核对

#### 3.1 HD 4400（FL11_1，驱动 20.19.15.4531）实例化核对与回退判据
- FL11_1 硬件原生支持 `DrawInstanced` / `DrawIndexedInstanced`。
- **已知坑**：D3D11 SM5.0 中 **`SV_InstanceID` 永远从 0 开始，不叠加 `StartInstanceLocation`**（`StartInstanceLocation` 仅偏移 `D3D11_INPUT_PER_INSTANCE_DATA` VB）。因此 `StructuredBuffer` 实例化必须将环形起始偏移写入 `g_v2Flags.w`（`baseInstanceOffset`），而 `DrawIndexedInstanced(6, N, 0, 0, 0)` 传 `StartInstanceLocation=0`。
- **回退判据**：`FeatureLevel < D3D_FEATURE_LEVEL_10_0`、或 `uavInstBuf_` / `VsV2Inst()` / `PsV2Inst()` 创建失败、或 `config_.useBatcherV2UavInst == false`（默认）时，自动回退至**独立三角 VB `Draw(3*N, startVertex)`**。

#### 3.2 Batcher V2 完整源文件

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.h ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/gs_types.h"

#include <cstddef>
#include <cstdint>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

// 48B 严格 16B 对齐顶点（与 gs_v2_common.hlsl VsV2Input 逐字节对齐）
struct alignas(16) GSDx11BatchVertexV2
{
    float pos[2];
    float zDs[2];
    uint32_t colorRgba;
    float fog;
    float st[2];
    float q;
    uint32_t primFlags;
    float uv[2];
};
static_assert(sizeof(GSDx11BatchVertexV2) == 48u, "GSDx11BatchVertexV2 must be 48B");

// 80B 严格 16B 对齐批常量（register(b0)）
struct alignas(16) GSDx11BatchCbV2
{
    uint32_t fbInfo[4];     // x=fbp<<5(块号, R6-1), y=fbw, z=fbPsm, w=fbmsk
    uint32_t zInfo[4];      // x=zbp<<5(块号, R6-1), y=zPsm, z=ztst, w=zmask
    uint32_t scissor[4];    // x0, y0, x1, y1
    uint32_t alphaState[4]; // x=abcd, y=fix, z=ta0|ta1<<8, w=tcc|(tfx<<8)
    uint32_t flags[4];      // x=V2_FLAG_*, y=clutSlot, z=V2_CLUT_*, w=baseInstanceOffset
};
static_assert(sizeof(GSDx11BatchCbV2) == 80u, "GSDx11BatchCbV2 must be 80B");

// 64B 严格 16B 对齐纹理常量（register(b1)）
struct alignas(16) GSDx11TexSampleCbV2
{
    uint32_t texInfo[4];    // x=tbp0Blocks, y=tbw, z=texPsm, w=texFlags
    uint32_t texSize[4];    // x=texW, y=texH, z=tw, w=th
    uint32_t texClut[4];    // x=cbp, y=cpsm, z=cou, w=csa
    uint32_t texClamp[4];   // x=wms|wmt<<2, y=minu|maxu<<16, z=minv|maxv<<16, w=tex1.mmin
};
static_assert(sizeof(GSDx11TexSampleCbV2) == 64u, "GSDx11TexSampleCbV2 must be 64B");

// 208B 严格 16B 对齐 UAV 实例化盒元素（register(t3)）
struct alignas(16) GSDx11UavInstanceV2
{
    uint32_t bbox[4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    float vZDs[3][4];
};
static_assert(sizeof(GSDx11UavInstanceV2) == 208u, "GSDx11UavInstanceV2 must be 208B");

struct GSDx11BatchKey
{
    uint32_t fbp = 0u, fbw = 0u, fbmsk = 0u, zbp = 0u;
    uint16_t scX0 = 0u, scY0 = 0u, scX1 = 0u, scY1 = 0u;
    uint16_t xyOffX = 0u, xyOffY = 0u;
    uint8_t fpsm = 0u, zpsm = 0u, zte = 0u, ztst = 0u, zmask = 0u;
    uint8_t ate = 0u, atst = 0u, aref = 0u, afail = 0u, date = 0u, datm = 0u;
    uint8_t pabe = 0u, fba = 0u, dthe = 0u, colclamp = 0u, scanmsk = 0u;
    uint8_t abe = 0u, alphaKind = 0u, ta0 = 0u, ta1 = 0u, aem = 0u, primFlags = 0u;
    uint32_t alphaWord = 0u, fogPack = 0u;
    uint64_t dimx = 0ull;

    uint32_t tbp0 = 0u, tbw = 0u, cbp = 0u, cbw = 0u, cou = 0u, cov = 0u;
    uint16_t texW = 0u, texH = 0u;
    uint8_t tpsm = 0u, tw = 0u, th = 0u, tcc = 0u, tfx = 0u;
    uint8_t cpsm = 0u, csm = 0u, csa = 0u, cld = 0u, tex1Mmin = 0u;
    uint32_t tex1Pack = 0u;
    uint64_t clampPack = 0ull;
    uint32_t clutSlot = 0u;       // 锁定 CLUT 槽号，严禁跨 CLUT 合批
    uint32_t clutEpoch = 0u;      // drawClutEpoch
    uint64_t vramWriteEpoch = 0ull;
    uint8_t keyComplete = 0u;     // 0=缺字段，强制保守拆批

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
    uint64_t Hash() const noexcept;
};

struct GSDx11BatchV2Stats
{
    uint64_t totalPrims = 0ull;
    uint64_t totalDraws = 0ull;
    uint64_t stateSplits = 0ull;
    uint64_t uavOverlapSplits = 0ull;
    uint64_t incompleteKeySplits = 0ull;
    uint64_t spillUploads = 0ull;
    uint64_t instancedDraws = 0ull;
    uint64_t spriteIbDraws = 0ull;
};

struct GSDx11BatchV2Submission
{
    GSDx11BatchKey key{};
    GSDx11BlendMapping blend{};
    GSPrimitiveBatch representative{};
    uint32_t primCount = 0u;
    uint32_t vertexCount = 0u;
    uint32_t startVertex = 0u;
    uint32_t baseInstance = 0u;
    bool indexedSprite = false;
    bool uavInstanced = false;
    ID3D11Buffer *vb = nullptr;
    ID3D11Buffer *ib = nullptr;
    ID3D11Buffer *batchCb = nullptr;
    ID3D11Buffer *texCb = nullptr;
    ID3D11ShaderResourceView *instSrv = nullptr;
};

class GSDx11BatcherV2
{
public:
    GSDx11BatcherV2() noexcept = default;
    ~GSDx11BatcherV2() { Shutdown(); }

    GSDx11BatcherV2(const GSDx11BatcherV2 &) = delete;
    GSDx11BatcherV2 &operator=(const GSDx11BatcherV2 &) = delete;

    bool Initialize(GSDx11Device &device, const GSDx11Config &config) noexcept;
    void Shutdown() noexcept;
    void EndFrame() noexcept;

    bool Ready() const noexcept { return ready_; }
    bool SupportsInstancing() const noexcept { return supportsInstancing_; }
    bool Empty() const noexcept { return primCount_ == 0u; }
    const GSDx11BatchV2Stats &Stats() const noexcept { return stats_; }
    const std::vector<GSPrimitiveBatch> &PendingSources() const noexcept { return pendingSources_; }

    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        const GSDx11BlendMapping &bm,
                                        uint32_t clutSlot,
                                        uint32_t clutEpoch,
                                        uint64_t vramWriteEpoch) noexcept;

    bool CanMerge(const GSPrimitiveBatch &batch,
                  const GSDx11BatchKey &key,
                  const GSDx11Bbox &box,
                  bool allowUavOverlap) noexcept;

    void Append(const GSPrimitiveBatch &batch,
                const GSDx11BatchKey &key,
                const GSDx11BlendMapping &bm,
                const GSDx11Bbox &box) noexcept;

    bool BuildAndUpload(GSDx11Device &device,
                        const GSDx11Config &config,
                        bool useIdxTex,
                        GSDx11BatchV2Submission &outSub) noexcept;

    void ClearPending() noexcept;

private:
    static void SplitDoubleToDs(double val, float &hi, float &lo) noexcept;
    static uint32_t PackColorRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept;
    static GSDx11BatchVertexV2 MakeVertex(const GSVertex &v, uint32_t overrideColorRgba,
                                          bool useOverrideColor, double overrideZ,
                                          bool useOverrideZ) noexcept;
    bool HasUavBoxConflict(const GSDx11Bbox &box) const noexcept;
    bool UploadVertices(ID3D11DeviceContext *ctx, ID3D11Buffer *&outVb, uint32_t &outStartVertex) noexcept;
    bool UploadUavInstances(ID3D11DeviceContext *ctx, uint32_t &outBaseInstance) noexcept;

    GSDx11Config config_{};
    bool ready_ = false;
    bool supportsInstancing_ = false;
    uint32_t maxPrims_ = 256u;
    uint32_t maxRingVerts_ = 16384u;
    uint32_t ringVertCursor_ = 0u;
    uint32_t maxRingInsts_ = 4096u;
    uint32_t ringInstCursor_ = 0u;

    GSDx11BatchKey activeKey_{};
    GSDx11BlendMapping activeBlend_{};
    GSPrimitiveBatch representative_{};
    uint32_t primCount_ = 0u;
    bool indexedSpriteMode_ = false;
    GSDx11Bbox unionBox_{};
    std::vector<GSDx11Bbox> primBoxes_;
    std::vector<GSDx11BatchVertexV2> vertices_;
    std::vector<GSDx11UavInstanceV2> uavInstances_;
    std::vector<GSPrimitiveBatch> pendingSources_;

    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> spillVb_;
    uint32_t spillVbCapVerts_ = 0u;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> texCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticSpriteIb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticUavQuadIb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> uavInstBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> uavInstSrv_;

    GSDx11BatchV2Stats stats_{};
};
```

=== FILE: src/lib/gs/dx11/gs_dx11_batcher.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp
#include "gs_dx11_batcher.h"

#include "runtime/gs/dx11/gs_dx11_regs.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr uint32_t kMaxStaticSprites = 4096u;

inline uint64_t Fnv1aMix(uint64_t h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
    return h;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    if (keyComplete == 0u || o.keyComplete == 0u) return false; // 缺字段强制拆批
    return fbp == o.fbp && fbw == o.fbw && fbmsk == o.fbmsk && zbp == o.zbp &&
           scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fpsm == o.fpsm && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe && fba == o.fba &&
           dthe == o.dthe && colclamp == o.colclamp && scanmsk == o.scanmsk &&
           abe == o.abe && alphaKind == o.alphaKind && ta0 == o.ta0 && ta1 == o.ta1 &&
           aem == o.aem && primFlags == o.primFlags &&
           alphaWord == o.alphaWord && fogPack == o.fogPack && dimx == o.dimx &&
           tbp0 == o.tbp0 && tbw == o.tbw && cbp == o.cbp && cbw == o.cbw &&
           cou == o.cou && cov == o.cov && texW == o.texW && texH == o.texH &&
           tpsm == o.tpsm && tw == o.tw && th == o.th && tcc == o.tcc && tfx == o.tfx &&
           cpsm == o.cpsm && csm == o.csm && csa == o.csa && cld == o.cld &&
           tex1Mmin == o.tex1Mmin && tex1Pack == o.tex1Pack && clampPack == o.clampPack &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && vramWriteEpoch == o.vramWriteEpoch;
}

uint64_t GSDx11BatchKey::Hash() const noexcept
{
    uint64_t h = 14695981039346656037ull;
    h = Fnv1aMix(h, (static_cast<uint64_t>(fbp) << 32u) | fbw);
    h = Fnv1aMix(h, (static_cast<uint64_t>(fbmsk) << 32u) | zbp);
    h = Fnv1aMix(h, (static_cast<uint64_t>(scX0) << 48u) | (static_cast<uint64_t>(scY0) << 32u) |
                        (static_cast<uint64_t>(scX1) << 16u) | scY1);
    h = Fnv1aMix(h, (static_cast<uint64_t>(alphaWord) << 32u) | fogPack);
    h = Fnv1aMix(h, dimx);
    h = Fnv1aMix(h, (static_cast<uint64_t>(tbp0) << 32u) | tbw);
    h = Fnv1aMix(h, clampPack);
    h = Fnv1aMix(h, (static_cast<uint64_t>(clutSlot) << 32u) | clutEpoch);
    h = Fnv1aMix(h, vramWriteEpoch);
    h = Fnv1aMix(h, (static_cast<uint64_t>(primFlags) << 16u) | (static_cast<uint64_t>(fpsm) << 8u) | keyComplete);
    return h;
}

GSDx11BatchKey GSDx11BatcherV2::BuildBatchKey(const GSPrimitiveBatch &batch,
                                              const GSDx11BlendMapping &bm,
                                              uint32_t clutSlot,
                                              uint32_t clutEpoch,
                                              uint64_t vramWriteEpoch) noexcept
{
    const auto &st = batch.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    GSDx11BatchKey k{};
    k.fbp = gs.frame.fbp; k.fbw = gs.frame.fbw; k.fpsm = gs.frame.psm; k.fbmsk = gs.frame.fbmsk;
    k.zbp = gs.zbuf.zbp; k.zpsm = gs.zbuf.psm;
    k.zte = static_cast<uint8_t>((gs.test >> 16u) & 1ull);
    k.ztst = test.ztst;
    k.zmask = gs.zbuf.zmask ? 1u : 0u;

    k.scX0 = gs.scissor.x0; k.scY0 = gs.scissor.y0; k.scX1 = gs.scissor.x1; k.scY1 = gs.scissor.y1;
    k.xyOffX = gs.xyoffset.ofx; k.xyOffY = gs.xyoffset.ofy;

    k.ate = test.ate ? 1u : 0u; k.atst = test.atst; k.aref = test.aref; k.afail = test.afail;
    k.date = test.date ? 1u : 0u; k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;
    k.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    k.dthe = DecodeDtheReg(st.dthe) ? 1u : 0u;
    k.colclamp = DecodeColclampReg(st.colclamp) ? 1u : 0u;
    k.scanmsk = DecodeScanmskReg(st.scanmsk);

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = static_cast<uint8_t>((bm.supported ? 1u : 0u) |
                                       ((static_cast<uint32_t>(bm.blendOp) & 0x3u) << 1u) |
                                       (bm.dualSource ? 0x08u : 0u));
    k.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) |
                                        (alpha.d << 6u) | (alpha.fix << 8u));
    k.ta0 = st.texa.ta0; k.ta1 = st.texa.ta1; k.aem = st.texa.aem ? 1u : 0u;
    k.primFlags = static_cast<uint8_t>((st.prim.iip ? 1u : 0u) | ((st.prim.tme ? 1u : 0u) << 1u) |
                                       ((st.prim.fge ? 1u : 0u) << 2u) | ((st.prim.fst ? 1u : 0u) << 3u) |
                                       ((st.prim.aa1 ? 1u : 0u) << 4u) | ((st.prim.ctxt ? 1u : 0u) << 5u) |
                                       ((st.linearFilter ? 1u : 0u) << 6u));
    k.fogPack = static_cast<uint32_t>(st.fogR) | (static_cast<uint32_t>(st.fogG) << 8u) |
                (static_cast<uint32_t>(st.fogB) << 16u);
    k.dimx = st.dimx;

    bool complete = (k.fbw != 0u) && (k.scX0 <= k.scX1) && (k.scY0 <= k.scY1);
    if (st.prim.tme)
    {
        k.tbp0 = gs.tex0.tbp0; k.tbw = gs.tex0.tbw; k.tpsm = gs.tex0.psm;
        k.tw = gs.tex0.tw; k.th = gs.tex0.th;
        k.texW = st.textureWidth; k.texH = st.textureHeight;
        k.tcc = gs.tex0.tcc; k.tfx = gs.tex0.tfx;
        k.cbp = gs.tex0.cbp; k.cpsm = gs.tex0.cpsm; k.csm = gs.tex0.csm;
        k.csa = gs.tex0.csa; k.cld = gs.tex0.cld;
        k.cbw = st.texclut.cbw; k.cou = st.texclut.cou; k.cov = st.texclut.cov;
        k.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                      (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                      (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
        k.tex1Mmin = t1.mmin;
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
        k.clutSlot = clutSlot;
        k.clutEpoch = clutEpoch;
        k.vramWriteEpoch = vramWriteEpoch;
        if (k.tbw == 0u || k.texW == 0u || k.texH == 0u) complete = false;
    }
    k.keyComplete = complete ? 1u : 0u;
    return k;
}

bool GSDx11BatcherV2::Initialize(GSDx11Device &device, const GSDx11Config &config) noexcept
{
    Shutdown();
    config_ = config;
    ID3D11Device *dev = device.Device();
    if (dev == nullptr) return false;

    maxPrims_ = std::clamp(config.useBatcherV2MaxPrims, 1u, 1024u);
    supportsInstancing_ = (device.FeatureLevel() >= D3D_FEATURE_LEVEL_10_0);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = maxRingVerts_ * static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2));
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&vbDesc, nullptr, ringVb_.GetAddressOf()))) return false;

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<uint32_t>(sizeof(GSDx11BatchCbV2));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbDesc, nullptr, batchCb_.GetAddressOf()))) return false;

    cbDesc.ByteWidth = static_cast<uint32_t>(sizeof(GSDx11TexSampleCbV2));
    if (FAILED(dev->CreateBuffer(&cbDesc, nullptr, texCb_.GetAddressOf()))) return false;

    if (config.useBatcherV2SpriteIb)
    {
        std::vector<uint16_t> idx(kMaxStaticSprites * 6u);
        for (uint32_t i = 0u; i < kMaxStaticSprites; ++i)
        {
            const uint16_t b = static_cast<uint16_t>(i * 4u);
            idx[i * 6u + 0u] = b + 0u; idx[i * 6u + 1u] = b + 1u; idx[i * 6u + 2u] = b + 2u;
            idx[i * 6u + 3u] = b + 0u; idx[i * 6u + 4u] = b + 2u; idx[i * 6u + 5u] = b + 3u;
        }
        D3D11_BUFFER_DESC ibDesc{static_cast<UINT>(idx.size() * sizeof(uint16_t)),
                                 D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
        D3D11_SUBRESOURCE_DATA init{idx.data(), 0u, 0u};
        if (FAILED(dev->CreateBuffer(&ibDesc, &init, staticSpriteIb_.GetAddressOf())))
            staticSpriteIb_.Reset();
    }

    if (config.useBatcherV2UavInst && supportsInstancing_)
    {
        const uint16_t quadIdx[6] = {0u, 1u, 2u, 2u, 1u, 3u};
        D3D11_BUFFER_DESC qibDesc{sizeof(quadIdx), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
        D3D11_SUBRESOURCE_DATA qInit{quadIdx, 0u, 0u};

        D3D11_BUFFER_DESC instDesc{};
        instDesc.ByteWidth = maxRingInsts_ * static_cast<uint32_t>(sizeof(GSDx11UavInstanceV2));
        instDesc.Usage = D3D11_USAGE_DYNAMIC;
        instDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        instDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        instDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        instDesc.StructureByteStride = static_cast<uint32_t>(sizeof(GSDx11UavInstanceV2));

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = DXGI_FORMAT_UNKNOWN;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        srvDesc.Buffer.FirstElement = 0u;
        srvDesc.Buffer.NumElements = maxRingInsts_;

        if (FAILED(dev->CreateBuffer(&qibDesc, &qInit, staticUavQuadIb_.GetAddressOf())) ||
            FAILED(dev->CreateBuffer(&instDesc, nullptr, uavInstBuf_.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(uavInstBuf_.Get(), &srvDesc, uavInstSrv_.GetAddressOf())))
        {
            staticUavQuadIb_.Reset(); uavInstBuf_.Reset(); uavInstSrv_.Reset();
            supportsInstancing_ = false;
        }
    }

    primBoxes_.reserve(maxPrims_);
    vertices_.reserve(maxPrims_ * 6u);
    uavInstances_.reserve(maxPrims_);
    pendingSources_.reserve(maxPrims_);
    ready_ = true;
    return true;
}

void GSDx11BatcherV2::Shutdown() noexcept
{
    ClearPending();
    uavInstSrv_.Reset(); uavInstBuf_.Reset(); staticUavQuadIb_.Reset();
    staticSpriteIb_.Reset(); texCb_.Reset(); batchCb_.Reset();
    spillVb_.Reset(); ringVb_.Reset();
    spillVbCapVerts_ = 0u; ringVertCursor_ = 0u; ringInstCursor_ = 0u;
    ready_ = false;
}

void GSDx11BatcherV2::EndFrame() noexcept
{
    ringVertCursor_ = 0u;
    ringInstCursor_ = 0u;
}

void GSDx11BatcherV2::ClearPending() noexcept
{
    primCount_ = 0u;
    indexedSpriteMode_ = false;
    unionBox_ = GSDx11Bbox{};
    primBoxes_.clear();
    vertices_.clear();
    uavInstances_.clear();
    pendingSources_.clear();
}

void GSDx11BatcherV2::SplitDoubleToDs(double val, float &hi, float &lo) noexcept
{
    hi = static_cast<float>(val);
    lo = static_cast<float>(val - static_cast<double>(hi));
}

uint32_t GSDx11BatcherV2::PackColorRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertexV2 GSDx11BatcherV2::MakeVertex(const GSVertex &v, uint32_t overrideColorRgba,
                                                bool useOverrideColor, double overrideZ,
                                                bool useOverrideZ) noexcept
{
    GSDx11BatchVertexV2 out{};
    out.pos[0] = v.x; out.pos[1] = v.y;
    SplitDoubleToDs(useOverrideZ ? overrideZ : v.z, out.zDs[0], out.zDs[1]);
    out.colorRgba = useOverrideColor ? overrideColorRgba : PackColorRgba(v.r, v.g, v.b, v.a);
    out.fog = static_cast<float>(v.fog);
    out.st[0] = v.s; out.st[1] = v.t; out.q = v.q;
    out.primFlags = 0u;
    out.uv[0] = static_cast<float>(v.u); out.uv[1] = static_cast<float>(v.v);
    return out;
}

bool GSDx11BatcherV2::HasUavBoxConflict(const GSDx11Bbox &box) const noexcept
{
    if (!unionBox_.valid || !box.valid) return false;
    if (!bboxIntersects(unionBox_, box)) return false; // O(1) Union AABB 快筛
    for (const auto &existing : primBoxes_)
    {
        if (bboxIntersects(existing, box)) return true;
    }
    return false;
}

bool GSDx11BatcherV2::CanMerge(const GSPrimitiveBatch &batch,
                               const GSDx11BatchKey &key,
                               const GSDx11Bbox &box,
                               bool allowUavOverlap) noexcept
{
    if (primCount_ == 0u) return true;
    if (key.keyComplete == 0u || activeKey_.keyComplete == 0u) { ++stats_.incompleteKeySplits; return false; }
    if (key != activeKey_) { ++stats_.stateSplits; return false; }
    if (primCount_ >= maxPrims_) return false;

    const bool wantSpriteIb = config_.useBatcherV2SpriteIb && (staticSpriteIb_ != nullptr) &&
                              (batch.state.prim.type == GS_PRIM_SPRITE) && (batch.vertexCount == 2u);
    if (wantSpriteIb != indexedSpriteMode_) { ++stats_.stateSplits; return false; }
    if (indexedSpriteMode_ && primCount_ >= kMaxStaticSprites) return false;
    if (!allowUavOverlap && HasUavBoxConflict(box)) { ++stats_.uavOverlapSplits; return false; }
    return true;
}

void GSDx11BatcherV2::Append(const GSPrimitiveBatch &batch,
                             const GSDx11BatchKey &key,
                             const GSDx11BlendMapping &bm,
                             const GSDx11Bbox &box) noexcept
{
    if (primCount_ == 0u)
    {
        activeKey_ = key; activeBlend_ = bm; representative_ = batch; unionBox_ = box;
        indexedSpriteMode_ = config_.useBatcherV2SpriteIb && (staticSpriteIb_ != nullptr) &&
                             (batch.state.prim.type == GS_PRIM_SPRITE) && (batch.vertexCount == 2u);
    }
    else if (box.valid)
    {
        if (!unionBox_.valid) unionBox_ = box;
        else
        {
            unionBox_.minX = std::min(unionBox_.minX, box.minX);
            unionBox_.minY = std::min(unionBox_.minY, box.minY);
            unionBox_.maxX = std::max(unionBox_.maxX, box.maxX);
            unionBox_.maxY = std::max(unionBox_.maxY, box.maxY);
        }
    }

    primBoxes_.push_back(box);
    pendingSources_.push_back(batch);

    const bool flat = !batch.state.prim.iip;
    const uint8_t ptype = batch.state.prim.type;

    auto emitTri = [&](const GSVertex &a, const GSVertex &b, const GSVertex &c,
                       uint32_t flatCol, bool useFlat) {
        vertices_.push_back(MakeVertex(a, flatCol, useFlat, 0.0, false));
        vertices_.push_back(MakeVertex(b, flatCol, useFlat, 0.0, false));
        vertices_.push_back(MakeVertex(c, flatCol, useFlat, 0.0, false));

        if (config_.useBatcherV2UavInst && supportsInstancing_ && uavInstBuf_ != nullptr)
        {
            GSDx11UavInstanceV2 inst{};
            inst.bbox[0] = static_cast<uint32_t>(box.minX); inst.bbox[1] = static_cast<uint32_t>(box.minY);
            inst.bbox[2] = static_cast<uint32_t>(box.maxX); inst.bbox[3] = static_cast<uint32_t>(box.maxY);
            const GSVertex *vs[3] = {&a, &b, &c};
            for (uint32_t k = 0u; k < 3u; ++k)
            {
                inst.vPos[k][0] = vs[k]->x; inst.vPos[k][1] = vs[k]->y;
                inst.vPos[k][2] = vs[k]->q; inst.vPos[k][3] = static_cast<float>(vs[k]->fog);
                inst.vCol[k][0] = static_cast<float>(vs[k]->r); inst.vCol[k][1] = static_cast<float>(vs[k]->g);
                inst.vCol[k][2] = static_cast<float>(vs[k]->b); inst.vCol[k][3] = static_cast<float>(vs[k]->a);
                inst.vTex[k][0] = vs[k]->s; inst.vTex[k][1] = vs[k]->t;
                inst.vTex[k][2] = static_cast<float>(vs[k]->u); inst.vTex[k][3] = static_cast<float>(vs[k]->v);
                SplitDoubleToDs(vs[k]->z, inst.vZDs[k][0], inst.vZDs[k][1]);
            }
            uavInstances_.push_back(inst);
        }
    };

    if (ptype == GS_PRIM_SPRITE && batch.vertexCount >= 2u)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const uint32_t col1 = PackColorRgba(v1.r, v1.g, v1.b, v1.a);
        GSVertex tl = v0, tr = v1, br = v1, bl = v0;
        tr.x = v1.x; tr.y = v0.y; tr.s = v1.s; tr.t = v0.t; tr.u = v1.u; tr.v = v0.v;
        bl.x = v0.x; bl.y = v1.y; bl.s = v0.s; bl.t = v1.t; bl.u = v0.u; bl.v = v1.v;
        if (indexedSpriteMode_)
        {
            vertices_.push_back(MakeVertex(tl, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(tr, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(br, col1, true, v1.z, true));
            vertices_.push_back(MakeVertex(bl, col1, true, v1.z, true));
        }
        else
        {
            tl.z = tr.z = bl.z = v1.z;
            tl.r = tr.r = bl.r = v1.r; tl.g = tr.g = bl.g = v1.g;
            tl.b = tr.b = bl.b = v1.b; tl.a = tr.a = bl.a = v1.a;
            emitTri(tl, tr, br, col1, true);
            emitTri(tl, br, bl, col1, true);
        }
    }
    else if (ptype == GS_PRIM_TRIANGLESTRIP && batch.vertexCount >= 3u)
    {
        for (uint32_t k = 0u; k + 2u < batch.vertexCount; ++k)
        {
            const GSVertex &prov = batch.vertices[k + 2u];
            const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
            if ((k & 1u) == 0u) emitTri(batch.vertices[k], batch.vertices[k + 1u], prov, flatCol, flat);
            else emitTri(batch.vertices[k + 1u], batch.vertices[k], prov, flatCol, flat);
        }
    }
    else if (ptype == GS_PRIM_TRIANGLEFAN && batch.vertexCount >= 3u)
    {
        for (uint32_t k = 0u; k + 2u < batch.vertexCount; ++k)
        {
            const GSVertex &prov = batch.vertices[k + 2u];
            const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
            emitTri(batch.vertices[0], batch.vertices[k + 1u], prov, flatCol, flat);
        }
    }
    else if (batch.vertexCount >= 3u)
    {
        const GSVertex &prov = batch.vertices[2];
        const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
        emitTri(batch.vertices[0], batch.vertices[1], prov, flatCol, flat);
    }

    ++primCount_;
}

bool GSDx11BatcherV2::UploadVertices(ID3D11DeviceContext *ctx, ID3D11Buffer *&outVb, uint32_t &outStartVertex) noexcept
{
    const uint32_t count = static_cast<uint32_t>(vertices_.size());
    if (count == 0u) return false;

    if (count > maxRingVerts_)
    {
        if (count > spillVbCapVerts_)
        {
            Microsoft::WRL::ComPtr<ID3D11Device> dev;
            ctx->GetDevice(dev.GetAddressOf());
            const uint32_t needBytes = ((count * static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2)) + 65535u) & ~65535u);
            D3D11_BUFFER_DESC desc{needBytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0u, 0u};
            spillVb_.Reset();
            if (FAILED(dev->CreateBuffer(&desc, nullptr, spillVb_.GetAddressOf()))) return false;
            spillVbCapVerts_ = needBytes / static_cast<uint32_t>(sizeof(GSDx11BatchVertexV2));
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(spillVb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
        std::memcpy(mapped.pData, vertices_.data(), count * sizeof(GSDx11BatchVertexV2));
        ctx->Unmap(spillVb_.Get(), 0u);
        outVb = spillVb_.Get();
        outStartVertex = 0u;
        ++stats_.spillUploads;
        return true;
    }

    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (ringVertCursor_ + count > maxRingVerts_)
    {
        ringVertCursor_ = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(ringVb_.Get(), 0u, mapType, 0u, &mapped))) return false;
    std::memcpy(static_cast<GSDx11BatchVertexV2 *>(mapped.pData) + ringVertCursor_,
                vertices_.data(), count * sizeof(GSDx11BatchVertexV2));
    ctx->Unmap(ringVb_.Get(), 0u);

    outVb = ringVb_.Get();
    outStartVertex = ringVertCursor_;
    ringVertCursor_ += count;
    return true;
}

bool GSDx11BatcherV2::UploadUavInstances(ID3D11DeviceContext *ctx, uint32_t &outBaseInstance) noexcept
{
    const uint32_t count = static_cast<uint32_t>(uavInstances_.size());
    if (count == 0u || count > maxRingInsts_ || uavInstBuf_ == nullptr) return false;

    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (ringInstCursor_ + count > maxRingInsts_)
    {
        ringInstCursor_ = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(uavInstBuf_.Get(), 0u, mapType, 0u, &mapped))) return false;
    std::memcpy(static_cast<GSDx11UavInstanceV2 *>(mapped.pData) + ringInstCursor_,
                uavInstances_.data(), count * sizeof(GSDx11UavInstanceV2));
    ctx->Unmap(uavInstBuf_.Get(), 0u);

    outBaseInstance = ringInstCursor_;
    ringInstCursor_ += count;
    return true;
}

bool GSDx11BatcherV2::BuildAndUpload(GSDx11Device &device,
                                     const GSDx11Config &config,
                                     bool useIdxTex,
                                     GSDx11BatchV2Submission &outSub) noexcept
{
    if (!ready_ || primCount_ == 0u) return false;
    ID3D11DeviceContext *ctx = device.Context();
    if (ctx == nullptr) return false;

    const bool wantUavInst = config.useBatcherV2UavInst && supportsInstancing_ &&
                             !indexedSpriteMode_ && (uavInstBuf_ != nullptr) &&
                             !uavInstances_.empty() && (uavInstances_.size() <= maxRingInsts_);

    uint32_t baseInst = 0u;
    ID3D11Buffer *vb = nullptr;
    uint32_t startVert = 0u;
    if (wantUavInst) { if (!UploadUavInstances(ctx, baseInst)) return false; }
    else             { if (!UploadVertices(ctx, vb, startVert)) return false; }

    // R6-1：fbp/zbp 显式 <<5 转块单位
    GSDx11BatchCbV2 cb{};
    cb.fbInfo[0] = activeKey_.fbp << 5u; cb.fbInfo[1] = activeKey_.fbw;
    cb.fbInfo[2] = activeKey_.fpsm;      cb.fbInfo[3] = activeKey_.fbmsk;
    cb.zInfo[0] = activeKey_.zbp << 5u;  cb.zInfo[1] = activeKey_.zpsm;
    cb.zInfo[2] = activeKey_.ztst;       cb.zInfo[3] = activeKey_.zmask;
    cb.scissor[0] = activeKey_.scX0;     cb.scissor[1] = activeKey_.scY0;
    cb.scissor[2] = activeKey_.scX1;     cb.scissor[3] = activeKey_.scY1;
    cb.alphaState[0] = activeKey_.alphaWord & 0xFFu;
    cb.alphaState[1] = (activeKey_.alphaWord >> 8u) & 0xFFu;
    cb.alphaState[2] = static_cast<uint32_t>(activeKey_.ta0) | (static_cast<uint32_t>(activeKey_.ta1) << 8u);
    cb.alphaState[3] = static_cast<uint32_t>(activeKey_.tcc) | (static_cast<uint32_t>(activeKey_.tfx) << 8u);
    cb.flags[0] = (activeKey_.abe ? 1u : 0u) |
                  ((activeKey_.primFlags & 1u) ? 2u : 0u) |
                  ((activeKey_.primFlags & 2u) ? 4u : 0u) |
                  ((activeKey_.primFlags & 4u) ? 8u : 0u) |
                  (activeKey_.aem ? 16u : 0u) |
                  ((activeKey_.primFlags & 64u) ? 32u : 0u) |
                  ((activeKey_.primFlags & 8u) ? 64u : 0u) |
                  (config.enableEdgeCoverage ? 128u : 0u) |
                  (config.useBatcherV2Swizzle ? (1u << 8u) : 0u) |
                  (config.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (config.enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = activeKey_.clutSlot;
    cb.flags[2] = (activeKey_.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = baseInst; // 替代 StartInstanceLocation，供 vsV2InstMain 叠加

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(batchCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    ctx->Unmap(batchCb_.Get(), 0u);

    if ((activeKey_.primFlags & 2u) != 0u)
    {
        GSDx11TexSampleCbV2 tcb{};
        tcb.texInfo[0] = activeKey_.tbp0; tcb.texInfo[1] = activeKey_.tbw;
        tcb.texInfo[2] = activeKey_.tpsm;
        tcb.texInfo[3] = (config.useBatcherV2Swizzle ? 1u : 0u) | (activeKey_.aem ? 2u : 0u);
        tcb.texSize[0] = activeKey_.texW; tcb.texSize[1] = activeKey_.texH;
        tcb.texSize[2] = activeKey_.tw;   tcb.texSize[3] = activeKey_.th;
        tcb.texClut[0] = activeKey_.cbp;  tcb.texClut[1] = activeKey_.cpsm;
        tcb.texClut[2] = activeKey_.cou;  tcb.texClut[3] = activeKey_.csa;
        tcb.texClamp[0] = static_cast<uint32_t>(activeKey_.clampPack & 0xFu);
        tcb.texClamp[1] = static_cast<uint32_t>(((activeKey_.clampPack >> 8u) & 0xFFFFu) |
                                                (((activeKey_.clampPack >> 24u) & 0xFFFFu) << 16u));
        tcb.texClamp[2] = static_cast<uint32_t>(((activeKey_.clampPack >> 40u) & 0xFFFFu) |
                                                (((activeKey_.clampPack >> 56u) & 0xFFFFu) << 16u));
        tcb.texClamp[3] = activeKey_.tex1Mmin;

        if (FAILED(ctx->Map(texCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped))) return false;
        std::memcpy(mapped.pData, &tcb, sizeof(tcb));
        ctx->Unmap(texCb_.Get(), 0u);
    }

    outSub.key = activeKey_; outSub.blend = activeBlend_; outSub.representative = representative_;
    outSub.primCount = wantUavInst ? static_cast<uint32_t>(uavInstances_.size()) : primCount_;
    outSub.vertexCount = static_cast<uint32_t>(vertices_.size());
    outSub.startVertex = startVert; outSub.baseInstance = baseInst;
    outSub.indexedSprite = indexedSpriteMode_; outSub.uavInstanced = wantUavInst;
    outSub.vb = vb;
    outSub.ib = wantUavInst ? staticUavQuadIb_.Get() : (indexedSpriteMode_ ? staticSpriteIb_.Get() : nullptr);
    outSub.batchCb = batchCb_.Get(); outSub.texCb = texCb_.Get();
    outSub.instSrv = wantUavInst ? uavInstSrv_.Get() : nullptr;

    stats_.totalPrims += primCount_;
    ++stats_.totalDraws;
    if (wantUavInst) ++stats_.instancedDraws;
    else if (indexedSpriteMode_) ++stats_.spriteIbDraws;
    return true;
}
```

---

### ④ 既有修复兼容与后端 / Config 接入补丁

- **既有修复显式保留**：R6-1（`fbp<<5u`/`zbp<<5u` 同步用于页估计与 `GSDx11BatchCbV2`）、Q1（`device_->Ready()` 粘性检测 + `OnDeviceLost` + `pendingSources_` 保序回放 CPU）、Q2（`EnsureCsm2ForDraw`/`Csm1Slot`/`EnsureIndexedTexSrv`/`InvalidateVramCache` 全保留）、`nullSrvs[4]={}` 4 元素数组解绑、`tbw<2` 页宽对齐（`max(1u, bw>>1u)`）。

#### 4.1 新配置项定义与读取落点
- **落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（`struct GSDx11Config` 末尾）与 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（`ParseAllConfigFromEnv()` `return cfg;` 之前）：
```cpp
// gs_dx11_config.h
    bool useBatcherV2 = false;            // env: PS2X_DX11_BATCHER_V2 (默认 0)
    bool useBatcherV2SpriteIb = false;    // env: PS2X_DX11_BATCHER_V2_SPRITE_IB (默认 0)
    bool useBatcherV2UavInst = false;     // env: PS2X_DX11_BATCHER_V2_UAV_INST (默认 0)
    bool useBatcherV2Swizzle = true;      // env: PS2X_DX11_TEX_SWIZZLE (默认 1)
    uint32_t useBatcherV2MaxPrims = 256u; // env: PS2X_DX11_BATCHER_V2_MAX_PRIMS (1..1024, 默认 256)

// gs_dx11_config.cpp
    cfg.useBatcherV2 = ParseBoolEnv("PS2X_DX11_BATCHER_V2", false);
    cfg.useBatcherV2SpriteIb = ParseBoolEnv("PS2X_DX11_BATCHER_V2_SPRITE_IB", false);
    cfg.useBatcherV2UavInst = ParseBoolEnv("PS2X_DX11_BATCHER_V2_UAV_INST", false);
    cfg.useBatcherV2Swizzle = ParseBoolEnv("PS2X_DX11_TEX_SWIZZLE", true);
    cfg.useBatcherV2MaxPrims = ParseUintEnv("PS2X_DX11_BATCHER_V2_MAX_PRIMS", 256u, 1u, 1024u);
```

#### 4.2 `GSDx11Shaders::InitializeV2()` 落点
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.cpp`（在 `Initialize()` 末尾仅 `config_.useBatcherV2` 为真时调用，失败不阻断 V1）：
```cpp
bool GSDx11Shaders::InitializeV2() noexcept
{
    ID3D11Device *dev = device_.Device();
    if (dev == nullptr) return false;

    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, psBlob, vsInstBlob, psInstBlob;
    if (!CompileShaderFile("gs_v2_vs.hlsl", "vsV2Main", "vs_5_0", vsBlob.GetAddressOf()) ||
        !CompileShaderFile("gs_v2_ps.hlsl", "psV2Main", "ps_5_0", psBlob.GetAddressOf()))
        return false;

    static constexpr D3D11_INPUT_ELEMENT_DESC kV2Layout[] = {
        {"POSITION",  0u, DXGI_FORMAT_R32G32_FLOAT,   0u,  0u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  0u, DXGI_FORMAT_R32G32_FLOAT,   0u,  8u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"COLOR",     0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 16u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  1u, DXGI_FORMAT_R32_FLOAT,      0u, 20u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  2u, DXGI_FORMAT_R32G32_FLOAT,   0u, 24u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  3u, DXGI_FORMAT_R32_FLOAT,      0u, 32u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  4u, DXGI_FORMAT_R32_UINT,       0u, 36u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
        {"TEXCOORD",  5u, DXGI_FORMAT_R32G32_FLOAT,   0u, 40u, D3D11_INPUT_PER_VERTEX_DATA, 0u},
    };
    if (FAILED(dev->CreateInputLayout(kV2Layout, static_cast<UINT>(std::size(kV2Layout)),
                                      vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                      layoutV2_.GetAddressOf())) ||
        FAILED(dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vsV2_.GetAddressOf())) ||
        FAILED(dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, psV2_.GetAddressOf())))
    {
        layoutV2_.Reset(); vsV2_.Reset(); psV2_.Reset();
        return false;
    }

    if (config_.useBatcherV2UavInst &&
        CompileShaderFile("gs_v2_vs.hlsl", "vsV2InstMain", "vs_5_0", vsInstBlob.GetAddressOf()) &&
        CompileShaderFile("gs_v2_ps.hlsl", "psV2InstMain", "ps_5_0", psInstBlob.GetAddressOf()))
    {
        (void)dev->CreateVertexShader(vsInstBlob->GetBufferPointer(), vsInstBlob->GetBufferSize(), nullptr, vsV2Inst_.GetAddressOf());
        (void)dev->CreatePixelShader(psInstBlob->GetBufferPointer(), psInstBlob->GetBufferSize(), nullptr, psV2Inst_.GetAddressOf());
    }
    v2Ready_ = true;
    return true;
}
```

#### 4.3 `GSDx11Backend` 挂载与 `FlushBatcherV2Locked()` 落点
- **落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`（私有区追加 `batcherV2_` / `batcherV2Ready_` / `IsBatcherV2Active()` / `FlushBatcherV2Locked()`），及 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`：
```cpp
// 1. TryInitializeDevice() 末尾插入：
    batcherV2Ready_ = false;
    if (config_.useBatcherV2 && shaders_->ReadyV2())
    {
        batcherV2_ = std::make_unique<GSDx11BatcherV2>();
        batcherV2Ready_ = batcherV2_->Initialize(*device_, config_);
        if (!batcherV2Ready_) batcherV2_.reset(); // 静默退回旧 56B/416B 路径
    }

// 2. Submit() 内 pending_.push_back(...) 处替换（保留全部 Q1/Q2/R6-1）：
    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    if (IsBatcherV2Active())
    {
        const GSDx11BatchKey key = GSDx11BatcherV2::BuildBatchKey(batch, bm, drawClutSlot, drawClutEpoch, vramWriteEpoch_);
        if (!batcherV2_->CanMerge(batch, key, box, config_.enableHwRt))
        {
            if (!FlushBatcherV2Locked())
            {
                if (cpu_) cpu_->Submit(batch);
                return;
            }
        }
        batcherV2_->Append(batch, key, bm, box);
    }
    else
    {
        pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
    }

// 3. FlushPending() 首行插入（开关=0 零改动旧路径）：
    if (IsBatcherV2Active())
    {
        if (!batcherV2_->Empty()) (void)FlushBatcherV2Locked();
        return;
    }

// 4. FlushBatcherV2Locked() 完整函数体：
bool GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (!batcherV2_ || batcherV2_->Empty()) return true;
    auto replayAllToCpu = [&]() {
        for (const auto &src : batcherV2_->PendingSources())
            if (cpu_) cpu_->Submit(src);
        batcherV2_->ClearPending();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() || !shaders_ || !shaders_->ReadyV2() || !vram_ || !vram_->Ready())
    {
        replayAllToCpu();
        return false;
    }
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
        vram_->CopyTextureMirror();
    }
    vram_->UnbindUav();

    const GSPrimitiveBatch &rep = batcherV2_->PendingSources().front();
    const auto &st = rep.state;
    const auto &gs = st.context;
    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) { replayAllToCpu(); return false; }
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) { replayAllToCpu(); return false; }
    }

    GSDx11BatchV2Submission sub{};
    if (!batcherV2_->BuildAndUpload(*device_, config_, isIndexed, sub))
    {
        OnDeviceLost("FlushBatcherV2Locked upload failed");
        replayAllToCpu();
        return false;
    }

    ID3D11DeviceContext *ctx = device_->Context();
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ID3D11Buffer *cbs[2] = {sub.batchCb, sub.texCb};
    ctx->VSSetConstantBuffers(0u, 2u, cbs);
    ctx->PSSetConstantBuffers(0u, 2u, cbs);

    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        config_.enableTextureSampling ? vram_->VramReadSrv() : nullptr,
        idxSrv,
        sub.instSrv,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);
    if (sub.uavInstanced) ctx->VSSetShaderResources(3u, 1u, &sub.instSrv);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(sub.blend); bs != nullptr)
    {
        const float bf[4] = {sub.blend.blendFactor, sub.blend.blendFactor, sub.blend.blendFactor, sub.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
        ctx->OMSetDepthStencilState(ds, 0u);

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    if (sub.uavInstanced && shaders_->VsV2Inst() != nullptr && shaders_->PsV2Inst() != nullptr)
    {
        // 路径 3：实例化盒静态 IB + DrawIndexedInstanced（StartInstanceLocation=0，偏移走 g_v2Flags.w）
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2Inst(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2Inst(), nullptr, 0u);
        ctx->DrawIndexedInstanced(6u, sub.primCount, 0u, 0, 0u);
    }
    else if (sub.indexedSprite && sub.ib != nullptr)
    {
        // 路径 2：纯 Sprite 静态 IB DrawIndexed(6*N)
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->IASetIndexBuffer(sub.ib, DXGI_FORMAT_R16_UINT, 0u);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->DrawIndexed(sub.primCount * 6u, 0u, static_cast<INT>(sub.startVertex));
    }
    else
    {
        // 路径 1（默认）：独立三角 48B VB Draw(3*N, startVertex)
        const UINT stride = static_cast<UINT>(sizeof(GSDx11BatchVertexV2)), offset = 0u;
        ctx->IASetInputLayout(shaders_->LayoutV2());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0u, 1u, &sub.vb, &stride, &offset);
        ctx->VSSetShader(shaders_->VsV2(), nullptr, 0u);
        ctx->PSSetShader(shaders_->PsV2(), nullptr, 0u);
        ctx->Draw(sub.vertexCount, sub.startVertex);
    }

    // 显式 4 槽空数组解绑，修复 &nullSrv 栈越界 UB
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    ctx->VSSetShaderResources(0u, 4u, nullSrvs);

    vram_->GpuColorPages().orWith(batchColorPages_);
    vram_->GpuZPages().orWith(batchZPages_);
    gpuWroteSinceSync_ = true;
    batcherV2_->ClearPending();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
    return true;
}
```
> 同步在 `Present()` / `Reset()` 末尾补 `if (batcherV2_) batcherV2_->EndFrame();`，在 `OnDeviceLost()` / 析构函数补 `if (batcherV2_) batcherV2_->Shutdown();`，并将 `gs_dx11_batcher.cpp` 与 `gs_v2_{common,vs,ps}.hlsl` 加入 `ps2xRuntime/CMakeLists.txt` 的 `PS2X_ENABLE_DX11` 块。

---

### ⑤ 验收口径与风险 / 回退判据

- **验收口径**：
  1. `PS2X_DX11_BATCHER_V2=0`（默认）：`batcherV2_` 零分配，旧路径像素哈希与统计逐比特一致。
  2. `PS2X_DX11_BATCHER_V2=1`：跨 CLUT 切换 `stateSplits` 递增、零误合批；缺字段键 `incompleteKeySplits` 递增并拆批；A-B-C 跨接重叠 `uavOverlapSplits==1` 且 C 正确覆写 A；`WARP` + `HD 4400 (20.19.15.4531)` 双端退出码 `0`、无 TDR / DeviceLost。
  3. `avgBatch`（目标区间 `15~50+`）与 Draw 次数（目标区间 `1,000–2,000`）均标记为**待实测**，以实机 `GSDx11BatchV2Stats` 为准，不预设数字。
- **风险与回退判据**：
  - **布局/槽位错位致 `SLOTID` 恒 0**：V2 着色器与 `t0..t3` 彻底隔离，实例化偏移走 `g_v2Flags.w`；`InitializeV2()` 失败置 `batcherV2Ready_=false` 退回 V1 56B/416B。
  - **状态键不全致整批颜色/混合串扰**：`keyComplete==0` 强制拆批；若比对误差 >0，置 `PS2X_DX11_BATCHER_V2=0` 立即回退旧路径。
  - **HD 4400 弱驱动实例化或 `NO_OVERWRITE` 停顿**：`useBatcherV2UavInst` 默认 `0`（优先独立三角 `Draw(3*N)`）；任一 Map/绘制失败走 `OnDeviceLost` + `pendingSources_` 保序回放 CPU。
WebChannel 会话已建立并关闭 (SID=h72wg4...YYKg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_a4a6a1cec7e9bbe3 requestId=r_4d03f9e171004605 responseId=rc_d5b6170999fa7c6f
生成遥测: 出 21.7K tok · 解码 155.6 t/s (峰值 838) · 端到端 106.9 t/s · 首字 55.8s · 总 202.6s

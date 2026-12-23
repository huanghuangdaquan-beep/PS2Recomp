// Read-only VRAM (t0) + CLUT (t1) sampling helper for DX11 GS backend.
// Strict SRV/UAV separation: t0 binds gpuReadBuf_ (SRV-only mirror), never writable u0.

StructuredBuffer<uint> g_vramRead : register(t0);
Texture1D<float4> g_clutTex : register(t1);
SamplerState g_pointSampler : register(s0);

cbuffer TexSampleCB : register(b1)
{
    uint g_tbp0Blocks;
    uint g_tbwBlocks;
    uint g_texPsm;
    uint g_texFlags;    // bit0:tme, bit1:tcc, bit2:fst, bit3:linear, bit4:aem, bit5:isPaletted

    uint g_texWidth;
    uint g_texHeight;
    uint g_tfx;
    uint g_clampMode;   // bits[1:0]=WMS, bits[3:2]=WMT

    uint g_csaOffset;
    uint g_ta0;
    uint g_ta1;
    uint g_texPad0;
};

static const uint GS_PSM_CT32  = 0u;
static const uint GS_PSM_CT24  = 1u;
static const uint GS_PSM_CT16  = 2u;
static const uint GS_PSM_CT16S = 10u;
static const uint GS_PSM_T8    = 19u;
static const uint GS_PSM_T4    = 20u;

static const uint kVramWordMask = 0xFFFFFu; // 1,048,576 uint32 words (4 MiB)

int WrapOrClampCoord(int c, uint size, uint mode)
{
    if (mode == 0u)
    {
        // REPEAT (power-of-two texture dimensions on PS2)
        return c & int(size - 1u);
    }
    // CLAMP
    return clamp(c, 0, int(size - 1u));
}

float4 UnpackRgba8(uint packed)
{
    return float4(
        float(packed & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 8u) & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 16u) & 0xFFu) * (1.0f / 255.0f),
        float((packed >> 24u) & 0xFFu) * (1.0f / 255.0f));
}

float4 UnpackRgba16(uint raw16, uint ta0, uint ta1, bool aem)
{
    uint r5 = raw16 & 0x1Fu;
    uint g5 = (raw16 >> 5u) & 0x1Fu;
    uint b5 = (raw16 >> 10u) & 0x1Fu;
    bool aBit = (raw16 & 0x8000u) != 0u;

    uint r8 = (r5 << 3u) | (r5 >> 2u);
    uint g8 = (g5 << 3u) | (g5 >> 2u);
    uint b8 = (b5 << 3u) | (b5 >> 2u);
    uint a8 = aBit ? ta1 : ta0;
    if (!aBit && aem && (raw16 & 0x7FFFu) == 0u)
    {
        a8 = 0u;
    }

    return float4(
        float(r8) * (1.0f / 255.0f),
        float(g8) * (1.0f / 255.0f),
        float(b8) * (1.0f / 255.0f),
        float(a8) * (1.0f / 255.0f));
}

// Note: linear-pitch byte addressing matches hostVram linear view;
// if gpuBuf_ stores PS2 swizzled pages, replace linear offset with the repo's exact swizzle LUT.
float4 FetchTexelRaw(int tx, int ty)
{
    uint wms = g_clampMode & 3u;
    uint wmt = (g_clampMode >> 2u) & 3u;
    uint x = uint(WrapOrClampCoord(tx, g_texWidth, wms));
    uint y = uint(WrapOrClampCoord(ty, g_texHeight, wmt));

    uint baseBytes = g_tbp0Blocks * 256u;
    uint stridePixels = max(1u, g_tbwBlocks) * 64u;
    bool aem = ((g_texFlags >> 4u) & 1u) != 0u;

    if (g_texPsm == GS_PSM_CT32 || g_texPsm == GS_PSM_CT24)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x) * 4u;
        uint packed = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        float4 c = UnpackRgba8(packed);
        if (g_texPsm == GS_PSM_CT24)
        {
            bool zeroRgb = (packed & 0x00FFFFFFu) == 0u;
            uint a8 = (aem && zeroRgb) ? 0u : g_ta0;
            c.a = float(a8) * (1.0f / 255.0f);
        }
        return c;
    }

    if (g_texPsm == GS_PSM_CT16 || g_texPsm == GS_PSM_CT16S)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x) * 2u;
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 2u) * 8u;
        uint raw16 = (word >> shift) & 0xFFFFu;
        return UnpackRgba16(raw16, g_ta0, g_ta1, aem);
    }

    if (g_texPsm == GS_PSM_T8)
    {
        uint byteAddr = baseBytes + (y * stridePixels + x);
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 3u) * 8u;
        uint idx = (word >> shift) & 0xFFu;
        return g_clutTex.Load(int2(int(idx), 0));
    }

    if (g_texPsm == GS_PSM_T4)
    {
        uint nibbleAddr = baseBytes * 2u + (y * stridePixels + x);
        uint byteAddr = nibbleAddr >> 1u;
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint byteShift = (byteAddr & 3u) * 8u;
        uint byteVal = (word >> byteShift) & 0xFFu;
        uint idx4 = ((nibbleAddr & 1u) != 0u) ? ((byteVal >> 4u) & 0xFu) : (byteVal & 0xFu);
        uint clutIdx = (g_csaOffset + idx4) & 0xFFu;
        return g_clutTex.Load(int2(int(clutIdx), 0));
    }

    return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float4 SampleGsTexture(float2 uvTexels, float2 stOverQ, float qVal)
{
    bool isFst = ((g_texFlags >> 2u) & 1u) != 0u;
    bool isLinear = ((g_texFlags >> 3u) & 1u) != 0u;

    float2 tc;
    if (isFst)
    {
        tc = uvTexels;
    }
    else
    {
        float safeQ = (abs(qVal) > 1e-6f) ? qVal : 1.0f;
        float2 st = stOverQ / safeQ;
        tc = st * float2(float(g_texWidth), float(g_texHeight));
    }

    if (!isLinear)
    {
        int2 p = int2(floor(tc));
        return FetchTexelRaw(p.x, p.y);
    }

    float2 f = tc - 0.5f;
    int2 p0 = int2(floor(f));
    float2 fracPart = f - float2(p0);
    float4 c00 = FetchTexelRaw(p0.x,      p0.y);
    float4 c10 = FetchTexelRaw(p0.x + 1,  p0.y);
    float4 c01 = FetchTexelRaw(p0.x,      p0.y + 1);
    float4 c11 = FetchTexelRaw(p0.x + 1,  p0.y + 1);
    return lerp(lerp(c00, c10, fracPart.x), lerp(c01, c11, fracPart.x), fracPart.y);
}

float4 ApplyGsTexFunction(float4 vertColor, float4 texColor)
{
    bool tcc = ((g_texFlags >> 1u) & 1u) != 0u;
    float4 outColor;

    // PS2 2x modulation scale: (Cv * Ct) >> 7 => saturate(vert * tex * (255/128))
    const float kPs2ModScale = 255.0f / 128.0f;

    if (g_tfx == 0u)
    {
        // MODULATE
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale);
        outColor.a = tcc ? saturate(vertColor.a * texColor.a * kPs2ModScale) : vertColor.a;
    }
    else if (g_tfx == 1u)
    {
        // DECAL
        outColor.rgb = texColor.rgb;
        outColor.a = tcc ? texColor.a : vertColor.a;
    }
    else if (g_tfx == 2u)
    {
        // HIGHLIGHT
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale + vertColor.aaa);
        outColor.a = tcc ? saturate(vertColor.a + texColor.a) : vertColor.a;
    }
    else
    {
        // HIGHLIGHT2
        outColor.rgb = saturate(vertColor.rgb * texColor.rgb * kPs2ModScale + vertColor.aaa);
        outColor.a = tcc ? texColor.a : vertColor.a;
    }
    return outColor;
}
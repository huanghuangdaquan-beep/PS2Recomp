// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon；回执阶段 STREAMING，正文自检完整，待编译验证）
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）
// 已由 C++ hwEvaluate 回退 CPU，本着色器不处理：
//   DATE / ATE / AFAIL!=KEEP / PABE / FBA / FGE / DTHE / COLCLAMP=MASK / FBMSK / 线点精灵
// 【待实测风险】：
//   1) INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；2) ZTST 反深度前提；
//   3) TEX1.mmin 过滤口径；4) HIGHLIGHT(tfx>=2) 归一化；
//   5) 深度管线缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z 比较口径）

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

uint4 FetchIndexedTexel(uint2 tc)
{
    uint psm = g_texInfo.z;
    uint cpsm = g_texClut.y;
    uint csa = g_texClut.w;
    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;

    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
    uint rawIdx = useIdxTex
                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));

    bool isT4 = IsT4FamilyPsm(psm);
    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
        if (isClut16)
        {
            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        }
        else if (isT4)
        {
            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        }
        else
        {
            idx = idx & 0xFFu;
        }
    }
    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
    if (isClut16)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    else if (cpsm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (aem && rgbZero) ? 0u : ta0;
    }
    return col;
}

uint4 SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_texSize.xy, uint2(1u, 1u));
    uint psm = g_texInfo.z;
    // 线性过滤仅在 FLAG_LINEAR 开启且 TEX1.mmin 非 min 档时启用
    bool useLinear = ((g_flags.x & FLAG_LINEAR) != 0u) && (g_texClamp.w < 2u);

    if (IsIndexedTexPsm(psm))
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchIndexedTexel(tc);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0), dim)));
        float4 c10 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim)));
        float4 c01 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim)));
        float4 c11 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim)));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    if (psm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (aem && rgbZero) ? 0u : ta0;
    }
    else if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    return outCol;
}

void psMain(GsvIn pin)
{
    // 1. Scissor 裁剪
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    // 像素中心重心坐标
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;
    float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area == 0.0f) discard;

    float w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
    float w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
    float w0 = 1.0f - w1 - w2;
    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;

    // 双单精度 Z 重心插值 + 整数 Z 测试
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = AddrLinearBytes(g_zInfo.x, g_fbInfo.y, px, py, zBpp);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ((zWord >> ((zAddr & 2u) * 8u)) & 0xFFFFu)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2-3. 顶点颜色插值 + 纹理取样与合成
    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL（tfx>=2 HIGHLIGHT 已由 C++ 侧回退）
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 【待实测】FGE 雾化一期由 C++ 准入层回退；pin.fog 仅保留透传占位

    // 4. 混合（Cs/Cd/0/FIX；不支持组合已在准入层回退，此处保守默认）
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = (fbPsm == PSM_CT16 || fbPsm == PSM_CT16S)
                      ? AddrLinearBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbBpp)
                      : AddrC32Swizzle(g_fbInfo.x, g_fbInfo.y, px, py);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ((fbWord >> ((fbAddr & 2u) * 8u)) & 0xFFFFu) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    // 5. 写回 VRAM（FBMSK 已在准入层拦截；32-bit 单图元无竞争直写，16-bit 原子 RMW）
    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    // 写回深度（g_zInfo.w == 0 即 zmask==false 时写入）
    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

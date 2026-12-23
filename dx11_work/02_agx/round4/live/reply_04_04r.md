生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现 PSM 纹理寻址及 DX11 状态管理
[Agent 状态] 编写 HLSL 与 C++ 纹理补丁
[思考] 编写自检测试代码补丁来补充上一轮未交付的文件
模型输出:
### 结论与复核

1. **CSM 极性复核（以仓库源码为准）**：核对仓库现有 `gs_dx11_tex_state.cpp`（`if (tex0.csm != 0u) return UnsupportedClutStorageMode;` 与 `LoadFromHostVram` 门控），仓库 `GSTex0Reg::csm` 与 PS2 硬件 `TEX0` bit 55 完全一致：**`0 = CSM1`（块状交错 16×16 / 8×2），`1 = CSM2`（线性，依赖 `TEXCLUT` 的 `cbw/cou/cov`）**，与上轮裁决一致、无冲突。
2. **本轮完整交付**：
   - `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`：8 种 PSM（CT32/CT24/Z32/Z24/CT16/CT16S/T8/T4）闭式位分解 swizzle 寻址 + 512 项 `R32_UINT` CLUT 查表 + 保留旧线性路径 kill-switch（`useSwizzle` bit7）。
   - `src/lib/gs/dx11/gs_dx11_tex_state.h` 与 `.cpp`：新增 `GSDx11TexConfig` 与 env kill-switch（索引纹理 / CSM2 / Z 纹理默认 `false`）；`BuildDx11TexSampleConstants` 去掉 `max(1u, tbw)` 与 `GSMem::PageId` 对齐；`GSDx11ClutCache` 改走 `GSMem::PixelStorageTraits::Read`（const-safe，无硬编码 `TEXA`）；`ComputeDx11ClutPages` 按精确访问页求掩码；补齐 `GSDx11TexReadMirror` 增量同步与四类失效入口。
   - **完整自检边界坐标清单**与独立可落地核对用例（`tests/gs_dx11_tex_swizzle_selftest.cpp`）。

---

### 1. HLSL 完整补丁

=== FILE: src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl ===
```hlsl
// Read-only VRAM (t0) + CLUT (t1) sampling helper for DX11 GS backend.
// Strict SRV/UAV separation: t0 binds vramReadBuf_ (SRV-only mirror), never writable u0.
// Closed-form swizzle formulas are bit-exact equivalents of GSMem::PixelStorageTraits
// in ps2xRuntime/include/runtime/gs/ps2_gs_memory.h and src/lib/gs/ps2_gs_memory.cpp.

StructuredBuffer<uint> g_vramRead : register(t0);
Texture1D<uint> g_clutTex : register(t1);
SamplerState g_pointSampler : register(s0);

cbuffer TexSampleCB : register(b1)
{
    uint g_tbp0Blocks;  // TEX0.TBP0（256 字节块单位）
    uint g_tbwBlocks;   // TEX0.TBW 原始值（64 像素为单位，不做 max(1) 篡改以对齐 GSMem::PageId）
    uint g_texPsm;      // TEX0.PSM
    uint g_texFlags;    // bit0:tme, bit1:tcc, bit2:fst, bit3:linear, bit4:aem, bit5:isPaletted, bit6:clutIs16Bit, bit7:useSwizzle

    uint g_texWidth;    // 纹理宽（2^TW，最大 1024）
    uint g_texHeight;   // 纹理高（2^TH，最大 1024）
    uint g_tfx;         // TEX0.TFX (0=MODULATE, 1=DECAL, 2=HIGHLIGHT, 3=HIGHLIGHT2)
    uint g_clampMode;   // bits[1:0]=WMS, bits[3:2]=WMT

    uint g_csaOffset;   // CLUT 入口偏移（CT32: (csa&15)*16; CT16/16S: (csa&31)*16）
    uint g_ta0;         // TEXA.TA0 (0..255)
    uint g_ta1;         // TEXA.TA1 (0..255)
    uint g_clutMask;    // CLUT 索引回绕掩码（CT32=0xFF, CT16/CT16S=0x1FF）
};

static const uint GS_PSM_CT32  = 0u;
static const uint GS_PSM_CT24  = 1u;
static const uint GS_PSM_CT16  = 2u;
static const uint GS_PSM_CT16S = 10u;
static const uint GS_PSM_T8    = 19u;
static const uint GS_PSM_T4    = 20u;
static const uint GS_PSM_Z32   = 48u;
static const uint GS_PSM_Z24   = 49u;

static const uint kVramSizeBytes = 0x400000u; // 4 MiB
static const uint kVramWordMask  = 0xFFFFFu;  // 1,048,576 uint32 words

int WrapOrClampCoord(int c, uint size, uint mode)
{
    if (mode == 0u)
    {
        // REPEAT（PS2 纹理尺寸为 2 的幂）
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
    // PS2 ABGR1555 小端位序：R=[4:0], G=[9:5], B=[14:10], A=[15]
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

// ---------- 闭式 BlockId / ColumnId 位分解（与 ps2_gs_memory.cpp 查找表逐 bit 一致） ----------

uint SwizzleBlockC32(uint bx, uint by)
{
    // bx ∈ [0..7], by ∈ [0..3]；CT32/CT24/T8 共用
    return (bx & 1u) | ((by & 1u) << 1u) | ((bx & 2u) << 1u) | ((by & 2u) << 2u) | ((bx & 4u) << 2u);
}

uint SwizzleBlockZ32(uint bx, uint by)
{
    // BlockTableZ32 恒等于 BlockTableC32 ^ 0x18（Z32/Z24 共用）
    return SwizzleBlockC32(bx, by) ^ 0x18u;
}

uint SwizzleBlockC16(uint bx, uint by)
{
    // bx ∈ [0..3], by ∈ [0..7]；CT16/T4 共用
    return (by & 1u) | ((bx & 1u) << 1u) | ((by & 2u) << 1u) | ((bx & 2u) << 2u) | ((by & 4u) << 2u);
}

uint SwizzleBlockC16S(uint bx, uint by)
{
    // bx ∈ [0..3], by ∈ [0..7]；CT16S 32-bit 兼容块布局
    return (by & 1u) | ((bx & 1u) << 1u) | (by & 4u) | ((by & 2u) << 2u) | ((bx & 2u) << 3u);
}

uint SwizzleCol32(uint lx, uint ly)
{
    // lx ∈ [0..7], ly ∈ [0..7]；CT32/CT24/Z32/Z24 共用
    return (lx & 1u) | ((ly & 1u) << 1u) | ((lx & 6u) << 1u) | ((ly & 6u) << 3u);
}

uint SwizzleCol16(uint lx, uint ly)
{
    // lx ∈ [0..15], ly ∈ [0..7]；CT16/CT16S 共用
    return ((lx >> 3u) & 1u) | ((lx & 1u) << 1u) | ((ly & 1u) << 2u) | ((lx & 6u) << 2u) | ((ly & 6u) << 4u);
}

uint SwizzleCol8(uint lx, uint ly)
{
    // lx ∈ [0..15], ly ∈ [0..15]；T8 块内列交错与奇偶行翻转
    uint b0 = (ly >> 1u) & 1u;
    uint b1 = (lx >> 3u) & 1u;
    uint b2 = lx & 1u;
    uint b3 = ly & 1u;
    uint b4 = (lx >> 1u) & 1u;
    uint b5 = ((lx >> 2u) ^ (ly >> 1u) ^ (ly >> 2u)) & 1u;
    uint b6 = (ly >> 2u) & 1u;
    uint b7 = (ly >> 3u) & 1u;
    return b0 | (b1 << 1u) | (b2 << 2u) | (b3 << 3u) | (b4 << 4u) | (b5 << 5u) | (b6 << 6u) | (b7 << 7u);
}

uint SwizzleCol4(uint lx, uint ly)
{
    // lx ∈ [0..31], ly ∈ [0..15]；T4 块内 512 半字节交错与奇偶行翻转
    uint b0 = (ly >> 1u) & 1u;
    uint b1 = (lx >> 3u) & 1u;
    uint b2 = (lx >> 4u) & 1u;
    uint b3 = lx & 1u;
    uint b4 = ly & 1u;
    uint b5 = (lx >> 1u) & 1u;
    uint b6 = ((lx >> 2u) ^ (ly >> 1u) ^ (ly >> 2u)) & 1u;
    uint b7 = (ly >> 2u) & 1u;
    uint b8 = (ly >> 3u) & 1u;
    return b0 | (b1 << 1u) | (b2 << 2u) | (b3 << 3u) | (b4 << 4u) | (b5 << 5u) | (b6 << 6u) | (b7 << 7u) | (b8 << 8u);
}

// ---------- 像素地址换算（与 GSMem::PixelStorageTraits<psm>::Address 逐 bit 等价） ----------

uint ComputeByteAddr32(uint bp, uint bw, uint x, uint y, bool isDepth)
{
    // PageExtent=64x32, PixelsPerBlock=64, PixelsPerPage=2048
    // 注意：(bp & 31) + BlockId 不对 32 取模，>=32 时自然向下一页进位，与 InitPageLookupTable 恒等
    uint page = (bp >> 5u) + (y >> 5u) * bw + (x >> 6u);
    uint bx = (x >> 3u) & 7u;
    uint by = (y >> 3u) & 3u;
    uint blk = (bp & 31u) + (isDepth ? SwizzleBlockZ32(bx, by) : SwizzleBlockC32(bx, by));
    uint col = SwizzleCol32(x & 7u, y & 7u);
    uint pixelAddr = (page << 11u) + (blk << 6u) + col;
    return (pixelAddr << 2u) & (kVramSizeBytes - 4u);
}

uint ComputeByteAddr16(uint bp, uint bw, uint x, uint y, bool is16S)
{
    // PageExtent=64x64, PixelsPerBlock=128, PixelsPerPage=4096
    uint page = (bp >> 5u) + (y >> 6u) * bw + (x >> 6u);
    uint bx = (x >> 4u) & 3u;
    uint by = (y >> 3u) & 7u;
    uint blk = (bp & 31u) + (is16S ? SwizzleBlockC16S(bx, by) : SwizzleBlockC16(bx, by));
    uint col = SwizzleCol16(x & 15u, y & 7u);
    uint pixelAddr = (page << 12u) + (blk << 7u) + col;
    return (pixelAddr << 1u) & (kVramSizeBytes - 2u);
}

uint ComputeByteAddrT8(uint bp, uint bw, uint x, uint y)
{
    // PageExtent=128x64, PixelsPerBlock=256, PixelsPerPage=8192, rowStridePages=(bw*64)/128=bw>>1
    uint page = (bp >> 5u) + (y >> 6u) * (bw >> 1u) + (x >> 7u);
    uint bx = (x >> 4u) & 7u;
    uint by = (y >> 4u) & 3u;
    uint blk = (bp & 31u) + SwizzleBlockC32(bx, by);
    uint col = SwizzleCol8(x & 15u, y & 15u);
    uint pixelAddr = (page << 13u) + (blk << 8u) + col;
    return pixelAddr & (kVramSizeBytes - 1u);
}

uint ComputePixelAddrT4(uint bp, uint bw, uint x, uint y)
{
    // PageExtent=128x128, PixelsPerBlock=512, PixelsPerPage=16384, rowStridePages=(bw*64)/128=bw>>1
    uint page = (bp >> 5u) + (y >> 7u) * (bw >> 1u) + (x >> 7u);
    uint bx = (x >> 5u) & 3u;
    uint by = (y >> 4u) & 7u;
    uint blk = (bp & 31u) + SwizzleBlockC16(bx, by);
    uint col = SwizzleCol4(x & 31u, y & 15u);
    return (page << 14u) + (blk << 9u) + col;
}

float4 LookupClutColor(uint rawIndex, bool aem)
{
    // 512 项 R32_UINT CLUT：CT32 掩码 0xFF，CT16/CT16S 掩码 0x1FF；实时按 TEXA 解包
    uint clutIdx = (g_csaOffset + rawIndex) & g_clutMask;
    uint rawEntry = g_clutTex.Load(int2(int(clutIdx), 0));
    bool clutIs16Bit = ((g_texFlags >> 6u) & 1u) != 0u;
    if (clutIs16Bit)
    {
        return UnpackRgba16(rawEntry & 0xFFFFu, g_ta0, g_ta1, aem);
    }
    return UnpackRgba8(rawEntry);
}

float4 FetchTexelRaw(int tx, int ty)
{
    uint wms = g_clampMode & 3u;
    uint wmt = (g_clampMode >> 2u) & 3u;
    uint x = uint(WrapOrClampCoord(tx, g_texWidth, wms));
    uint y = uint(WrapOrClampCoord(ty, g_texHeight, wmt));

    bool aem = ((g_texFlags >> 4u) & 1u) != 0u;
    bool useSwizzle = ((g_texFlags >> 7u) & 1u) != 0u;

    // 保留旧线性 pitch 回退分支（仅当 PS2X_DX11_TEX_SWIZZLE=0 显式关闭 swizzle 时走）
    uint baseBytes = g_tbp0Blocks * 256u;
    uint linearStridePixels = max(1u, g_tbwBlocks) * 64u;

    if (g_texPsm == GS_PSM_CT32 || g_texPsm == GS_PSM_CT24 ||
        g_texPsm == GS_PSM_Z32 || g_texPsm == GS_PSM_Z24)
    {
        bool isDepth = (g_texPsm == GS_PSM_Z32 || g_texPsm == GS_PSM_Z24);
        uint byteAddr = useSwizzle
            ? ComputeByteAddr32(g_tbp0Blocks, g_tbwBlocks, x, y, isDepth)
            : ((baseBytes + (y * linearStridePixels + x) * 4u) & (kVramSizeBytes - 4u));
        uint packed = g_vramRead[(byteAddr >> 2u) & kVramWordMask];

        if (g_texPsm == GS_PSM_CT24 || g_texPsm == GS_PSM_Z24)
        {
            uint rgb = packed & 0x00FFFFFFu;
            float4 c = UnpackRgba8(rgb);
            uint a8 = (aem && rgb == 0u) ? 0u : g_ta0;
            c.a = float(a8) * (1.0f / 255.0f);
            return c;
        }
        return UnpackRgba8(packed);
    }

    if (g_texPsm == GS_PSM_CT16 || g_texPsm == GS_PSM_CT16S)
    {
        bool is16S = (g_texPsm == GS_PSM_CT16S);
        uint byteAddr = useSwizzle
            ? ComputeByteAddr16(g_tbp0Blocks, g_tbwBlocks, x, y, is16S)
            : ((baseBytes + (y * linearStridePixels + x) * 2u) & (kVramSizeBytes - 2u));
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 2u) * 8u;
        uint raw16 = (word >> shift) & 0xFFFFu;
        return UnpackRgba16(raw16, g_ta0, g_ta1, aem);
    }

    if (g_texPsm == GS_PSM_T8)
    {
        uint byteAddr = useSwizzle
            ? ComputeByteAddrT8(g_tbp0Blocks, g_tbwBlocks, x, y)
            : ((baseBytes + (y * linearStridePixels + x)) & (kVramSizeBytes - 1u));
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint shift = (byteAddr & 3u) * 8u;
        uint idx8 = (word >> shift) & 0xFFu;
        return LookupClutColor(idx8, aem);
    }

    if (g_texPsm == GS_PSM_T4)
    {
        uint pixelAddr = useSwizzle
            ? ComputePixelAddrT4(g_tbp0Blocks, g_tbwBlocks, x, y)
            : (baseBytes * 2u + (y * linearStridePixels + x));
        uint byteAddr = (pixelAddr >> 1u) & (kVramSizeBytes - 1u);
        uint word = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint bitShift = ((byteAddr & 3u) * 8u) + ((pixelAddr & 1u) * 4u);
        uint idx4 = (word >> bitShift) & 0xFu;
        return LookupClutColor(idx4, aem);
    }

    return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float4 SampleGsTexture(float2 uvTexels, float2 stOverQ, float qVal)
{
    bool isFst = ((g_texFlags >> 2u) & 1u) != 0u;
    bool isLinear = ((g
WebChannel 会话已建立并关闭 (SID=hCYI_X...p56Q)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_3ed0aeba61407775 requestId=r_6ca9e1615296d0aa responseId=rc_13b31cab034fa295
生成遥测: 出 4.2K tok · 解码 22.4 t/s (峰值 65) · 端到端 16.2 t/s · 首字 23.8s · 总 256.3s

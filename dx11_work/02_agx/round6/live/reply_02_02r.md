生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 继续编写你的代码实现
模型输出:
### 结论续接（直接落地全部 5 项交付）
- 裁决延续上一轮：非索引 CT32/CT24/CT16/CT16S 走 **C++ `GSMem` 解 swizzle 上传 + HLSL `g_texTex.Load` / 4-tap `ClampWrap` 采样**（`PS2X_DX11_TEX_MIRROR_LAYOUT=0` 默认关）；CT16/CT16S/Z32 走 **`AddrC16Swizzle` / `AddrC16SSwizzle` / `AddrZ32Swizzle`**（`PS2X_DX11_SWIZZLE_C16=0`、`PS2X_DX11_SWIZZLE_Z32=0` 默认关，关时沿用 `AddrLinearBytes`）。

---

### 1. HLSL 完整地址函数与 16 位半字读写辅助（完整文件）

=== FILE: src/lib/gs/dx11/shaders/gs_uav_common.hlsl ===
```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// SM5.0 M1 UAV 公共头：禁用 fp64、禁用 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_T8H   = 27u;
static const uint PSM_T4HL  = 36u;
static const uint PSM_T4HH  = 44u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

static const uint FLAG_ABE               = 1u << 0u;
static const uint FLAG_IIP               = 1u << 1u;
static const uint FLAG_TME               = 1u << 2u;
static const uint FLAG_FGE               = 1u << 3u;
static const uint FLAG_AEM               = 1u << 4u;
static const uint FLAG_LINEAR            = 1u << 5u;
static const uint FLAG_FST               = 1u << 6u;
// R6-D1：边覆盖/重心对齐门控位（PS2X_DX11_EDGE_COVERAGE，默认 0）
static const uint FLAG_EDGE_COVERAGE     = 1u << 7u;
// R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + Load 采样门控位（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
static const uint FLAG_TEX_MIRROR_LAYOUT = 1u << 8u;
// R6-D3：CT16/CT16S 与 Z32/Z24 swizzle 地址门控位（PS2X_DX11_SWIZZLE_C16 / PS2X_DX11_SWIZZLE_Z32，默认 0）
static const uint FLAG_SWIZZLE_C16       = 1u << 9u;
static const uint FLAG_SWIZZLE_Z32       = 1u << 10u;

// g_flags.z 子标志
static const uint CLUT_FLAG_CSM2       = 1u << 0u;
static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;

cbuffer GsDrawCB : register(b0)
{
    uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
    uint4  g_zInfo;       // x=zbp(块号), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4  g_scissor;     // x=x0, y=y0, z=x1, w=y1
    uint4  g_texInfo;     // x=tbp0(字节), y=tex0.tbw, z=tex0.psm, w=tex0.tfx
    uint4  g_texSize;     // x=textureWidth, y=textureHeight, z=tex0.tw, w=tex0.th
    uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
    uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
    uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
    uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
    uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
    float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
    float4 g_vCol[3];     // rgba (0..255)
    float4 g_vTex[3];     // xy=st, zw=uv
    uint4  g_vZBits[3];   // x=double lo32, y=double hi32, zw=0
};

RWStructuredBuffer<uint> g_vram : register(u0);
Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
SamplerState             g_sampPoint  : register(s0);
SamplerState             g_sampLinear : register(s1);

struct VsInput
{
    float2 pos   : POSITION;
    float4 color : COLOR;
    float2 tex   : TEXCOORD0;
    float  q     : TEXCOORD1;
    uint2  uv    : TEXCOORD2;
    float  fog   : TEXCOORD3;
    float2 zDs   : TEXCOORD4; // 双单精度 Z (hi, lo)
};

struct GsvIn
{
    float4 position : SV_Position;
    float4 color    : COLOR;
    float2 tex      : TEXCOORD0;
    float  q        : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float  fog      : TEXCOORD3;
    float2 zDs      : TEXCOORD4;
};

// --- Double-Single (48-bit 有效尾数，替代 Haswell 缺失的 fp64 shader ops) ---
float2 dsTwoSum(float a, float b)
{
    float s = a + b;
    float v = s - a;
    float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    s.y += t.x;
    s = dsTwoSum(s.x, s.y);
    s.y += t.y;
    return dsTwoSum(s.x, s.y);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    float p = a * b;
    float split = 4097.0f;
    float ca = split * a;
    float ah = ca - (ca - a);
    float al = a - ah;
    float cb = split * b;
    float bh = cb - (cb - b);
    float bl = b - bh;
    float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    p.y += a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, p.y);
}

float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}

// --- 纹理寻址：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT ---
uint ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_texClamp.x & 3u;
    uint wmt = (g_texClamp.x >> 2u) & 3u;
    uint minu = g_texClamp.y & 0xFFFFu;
    uint maxu = (g_texClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_texClamp.z & 0xFFFFu;
    uint maxv = (g_texClamp.z >> 16u) & 0xFFFFu;
    return uint2(ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}

// --- PSM 通道布局与 VRAM 地址辅助 ---
bool IsPsm16(uint psm)
{
    return psm == PSM_CT16 || psm == PSM_CT16S || psm == PSM_Z16 || psm == PSM_Z16S;
}

uint4 PsmChannelMask(uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S) return uint4(0x1Fu, 0x1Fu, 0x1Fu, 0x1u);
    if (psm == PSM_CT24) return uint4(0xFFu, 0xFFu, 0xFFu, 0x0u);
    return uint4(0xFFu, 0xFFu, 0xFFu, 0xFFu);
}

uint PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 UnpackPsmColor(uint raw, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u ? ((g_alphaState.z >> 8u) & 0xFFu) : (g_alphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == PSM_CT24) ? (g_alphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

uint AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    // 线性地址占位（新 swizzle 开关关闭时保持旧行为零改动）
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

// CT32/CT24 块表（ps2_gs_memory.cpp BlockTableC32）
static const uint kC32BlockTable[4][8] =
{
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};

// Z32/Z24 块表（ps2_gs_memory.cpp BlockTableZ32，与 C32 共享 kC32ColTable）
static const uint kZ32BlockTable[4][8] =
{
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
};

// C32/Z32 共享列序表（ps2_gs_memory.cpp ColumnTable32）
static const uint kC32ColTable[8][8] =
{
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};

// CT16 块表（ps2_gs_memory.cpp BlockTableC16，64x64 页内 8 行 x 4 列共 32 块，每块 16x8 像素）
static const uint kC16BlockTable[8][4] =
{
    {  0u,  2u,  8u, 10u },
    {  1u,  3u,  9u, 11u },
    {  4u,  6u, 12u, 14u },
    {  5u,  7u, 13u, 15u },
    { 16u, 18u, 24u, 26u },
    { 17u, 19u, 25u, 27u },
    { 20u, 22u, 28u, 30u },
    { 21u, 23u, 29u, 31u }
};

// CT16S 块表（ps2_gs_memory.cpp BlockTableC16S）
static const uint kC16SBlockTable[8][4] =
{
    {  0u,  2u, 16u, 18u },
    {  1u,  3u, 17u, 19u },
    {  8u, 10u, 24u, 26u },
    {  9u, 11u, 25u, 27u },
    {  4u,  6u, 20u, 22u },
    {  5u,  7u, 21u, 23u },
    { 12u, 14u, 28u, 30u },
    { 13u, 15u, 29u, 31u }
};

// 16 位列序折叠表（与 ps2_gs_psmct16.h columnTable16 一致；((py>>1)&3)*32 叠加即等价 8x16 ColumnTable16）
static const uint kC16ColTable[2][16] =
{
    { 0u, 2u, 8u, 10u, 16u, 18u, 24u, 26u, 1u, 3u, 9u, 11u, 17u, 19u, 25u, 27u },
    { 4u, 6u, 12u, 14u, 20u, 22u, 28u, 30u, 5u, 7u, 13u, 15u, 21u, 23u, 29u, 31u }
};

uint AddrC32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks / 32u;
    uint row = (y / 32u) * max(bw64, 1u);
    uint col = x / 64u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks % 32u;
    uint px = x % 64u;
    uint py = y % 32u;
    uint yBlock = (py / 8u) % 4u;
    uint xBlock = px / 8u;
    uint blockId = kC32BlockTable[yBlock][xBlock];
    uint colId = kC32ColTable[py % 8u][px % 8u];

    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// Z32/Z24 swizzle 字节地址（64x32 页、8x8 块、4B/像素，掩码 0x3FFFFF）
uint AddrZ32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 5u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x1Fu;
    uint blockId = kZ32BlockTable[py >> 3u][px >> 3u];
    uint colId = kC32ColTable[py & 7u][px & 7u];

    // (block0 + blockId) 跨 32 块时自动进位到下一页（32*64*4 = 8192B）
    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// CT16 swizzle 字节地址（64x64 页、16x8 块、2B/像素，返回 2 字节对齐地址，掩码 0x3FFFFF）
uint AddrC16Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    // 16 位页高为 64 像素（y >> 6），页宽为 64 像素（x >> 6）
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16BlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    // 1 页 = 4096 像素，1 块 = 128 像素；bit1 决定 32 位字内低/高半字
    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// CT16S swizzle 字节地址（64x64 页、16x8 块、BlockTableC16S 块序，掩码 0x3FFFFF）
uint AddrC16SSwizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks >> 5u;
    uint row = (y >> 6u) * max(bw64, 1u);
    uint col = x >> 6u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks & 0x1Fu;
    uint px = x & 0x3Fu;
    uint py = y & 0x3Fu;
    uint blockId = kC16SBlockTable[(py >> 3u) & 7u][(px >> 4u) & 3u];
    uint colPx = ((py >> 1u) & 3u) * 32u + kC16ColTable[py & 1u][px & 0xFu];

    uint slot = (block0 + blockId) * 128u + colPx;
    uint pixelAddr = page * 4096u + slot;
    return (pixelAddr * 2u) & 0x3FFFFFu;
}

// 16 位半字读取辅助（与 WriteVram16Atomic 高低半字 shift 完全对称）
uint ReadVram16(uint byteAddr)
{
    uint wordVal = g_vram[byteAddr >> 2u];
    uint shift = (byteAddr & 2u) * 8u;
    return (wordVal >> shift) & 0xFFFFu;
}

// 16 位原子半字 RMW（byteAddr bit1==0 写低 16 位，bit1==1 写高 16 位）
void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

// 颜色目标地址分派（FLAG_SWIZZLE_C16 对应 C++ cfg.enableSwizzleC16，关时沿用 AddrLinearBytes）
uint AddrColorBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint fbPsm, uint flags)
{
    if (fbPsm == PSM_CT16)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16Swizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    if (fbPsm == PSM_CT16S)
    {
        return ((flags & FLAG_SWIZZLE_C16) != 0u)
                   ? AddrC16SSwizzle(baseBlocks, bw64, x, y)
                   : AddrLinearBytes(baseBlocks, bw64, x, y, 2u);
    }
    return AddrC32Swizzle(baseBlocks, bw64, x, y);
}

// 深度目标地址分派（FLAG_SWIZZLE_Z32 对应 C++ cfg.enableSwizzleZ32，关时沿用 AddrLinearBytes）
uint AddrZBufferBytes(uint baseBlocks, uint bw64, uint x, uint y, uint zPsm, uint flags)
{
    if ((zPsm == PSM_Z32 || zPsm == PSM_Z24) && ((flags & FLAG_SWIZZLE_Z32) != 0u))
    {
        return AddrZ32Swizzle(baseBlocks, bw64, x, y);
    }
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    return AddrLinearBytes(baseBlocks, bw64, x, y, zBpp);
}
```

---

### 2. 上传侧镜像布局补丁与采样侧 PS 完整文件

#### 2A. C++ 上传侧解 swizzle 与 CB 标志位注入（函数级补丁）

**落点 1**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，CB 组装函数（紧接 `FLAG_EDGE_COVERAGE` 置位之后）插入：
```cpp
// 与 gs_uav_common.hlsl FLAG_* 逐位对应，三项均默认 false（旧路径零改动）
if (cfg_.enableTexMirrorLayout) cb.flags[0] |= (1u << 8u);  // FLAG_TEX_MIRROR_LAYOUT
if (cfg_.enableSwizzleC16)      cb.flags[0] |= (1u << 9u);  // FLAG_SWIZZLE_C16
if (cfg_.enableSwizzleZ32)      cb.flags[0] |= (1u << 10u); // FLAG_SWIZZLE_Z32
```

**落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（或 `gs_dx11_vram.cpp` 非索引纹理上传 helper），当 `cfg_.enableTexMirrorLayout == true` 时调用下方完整函数解 swizzle 后上传至 `DXGI_FORMAT_R8G8B8A8_UNORM` SRV（关时保持旧上传路径）：
```cpp
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdint>
#include <vector>

// R6-D2：经 GSMem 逐像素解 swizzle 生成行优先 RGBA8（R8G8B8A8_UNORM），
// 与 CPU Oracle（GSMem::ReadTexture）共享同一套页/块/列查找表，HLSL 不重复维护寻址。
void DecodeNonIndexedTextureToRgba8(const uint8_t *hostVram,
                                    const GSTex0Reg &tex0,
                                    uint32_t texW,
                                    uint32_t texH,
                                    std::vector<uint32_t> &outRgba8)
{
    outRgba8.resize(static_cast<size_t>(texW) * static_cast<size_t>(texH));
    // tex0.tbp0 为 256B 块号，tex0.tbw 为 64px 页宽单位
    const uint32_t bp = tex0.tbp0;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);

    for (uint32_t y = 0u; y < texH; ++y)
    {
        uint32_t *dstRow = outRgba8.data() + static_cast<size_t>(y) * texW;
        for (uint32_t x = 0u; x < texW; ++x)
        {
            uint32_t packed = 0u;
            switch (psm)
            {
            case GS_PSM_CT32:
                // 小端内存序为 R,G,B,A，直接匹配 DXGI_FORMAT_R8G8B8A8_UNORM
                packed = GSMem::ReadCT32(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
                break;
            case GS_PSM_CT24:
                // 高 8 位 alpha 由 PS 按当前 TEXA(ta0/aem) 实时展开
                packed = GSMem::ReadCT24(const_cast<uint8_t *>(hostVram), bp, bw, x, y) & 0x00FFFFFFu;
                break;
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint32_t raw16 = (psm == GS_PSM_CT16)
                                           ? GSMem::ReadCT16(const_cast<uint8_t *>(hostVram), bp, bw, x, y)
                                           : GSMem::ReadCT16S(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
                const uint32_t r = (raw16 & 0x1Fu) << 3u;
                const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
                // bit15 展开为 0xFF/0x00，交由 PS 按 >=0x80 实时套用 ta1/ta0/aem
                const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
                packed = r | (g << 8u) | (b << 16u) | (a << 24u);
                break;
            }
            default:
                packed = 0u;
                break;
            }
            dstRow[x] = packed;
        }
    }
}

// 上传到 D3D11 R8G8B8A8_UNORM SRV 纹理的左上角 [0..texW, 0..texH] 子矩形（复用大槽位亦不缩放错位）
void UploadDecodedNonIndexedTexture(ID3D11DeviceContext *ctx,
                                    ID3D11Texture2D *texSrvTex,
                                    const std::vector<uint32_t> &rgba8,
                                    uint32_t texW,
                                    uint32_t texH)
{
    D3D11_BOX dstBox{};
    dstBox.left = 0u;
    dstBox.top = 0u;
    dstBox.front = 0u;
    dstBox.right = texW;
    dstBox.bottom = texH;
    dstBox.back = 1u;
    ctx->UpdateSubresource(texSrvTex, 0u, &dstBox, rgba8.data(), texW * 4u, 0u);
}
```

#### 2B. 采样侧完整 PS（完整文件）

=== FILE: src/lib/gs/dx11/shaders/gs_uav_ps.hlsl ===
```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）
// 已由 C++ hwEvaluate 回退 CPU，本着色器不处理：
//   DATE / ATE / AFAIL!=KEEP / PABE / FBA / FGE / DTHE / COLCLAMP=MASK / FBMSK / 线点精灵

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

uint4 ApplyNonIndexedTexAlpha(uint4 outCol, uint psm)
{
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

// R6-D2：按整数 texel 坐标读取已解 swizzle 的 R8G8B8A8_UNORM 纹理，不依赖槽位物理尺寸
uint4 FetchNonIndexedTexel(uint2 tc, uint psm)
{
    float4 sampled = g_texTex.Load(int3(int(tc.x), int(tc.y), 0));
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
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

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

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

    // R6-D2 门控路径（PS2X_DX11_TEX_MIRROR_LAYOUT=1）：整数 Load + 4-tap ClampWrap 双线性
    if ((g_flags.x & FLAG_TEX_MIRROR_LAYOUT) != 0u)
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchNonIndexedTexel(tc, psm);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0), dim), psm));
        float4 c10 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim), psm));
        float4 c01 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim), psm));
        float4 c11 = float4(FetchNonIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim), psm));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    // 现状路径（PS2X_DX11_TEX_MIRROR_LAYOUT=0 默认零改动）
    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    return ApplyNonIndexedTexAlpha(outCol, psm);
}

void psMain(GsvIn pin)
{
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        float denom = (v1.y - v2.y) * (v0.x - v2.x) + (v2.x - v1.x) * (v0.y - v2.y);
        if (abs(denom) < 0.001f) discard;

        float winding = (denom < 0.0f) ? -1.0f : 1.0f;
        float invAbsDenom = 1.0f / abs(denom);
        w0 = (((v1.y - v2.y) * (p.x - v2.x) + (v2.x - v1.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w1 = (((v2.y - v0.y) * (p.x - v2.x) + (v0.x - v2.x) * (p.y - v2.y)) * winding) * invAbsDenom;
        w2 = 1.0f - w0 - w1;
        if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) discard;
    }
    else
    {
        float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
        if (area == 0.0f) discard;

        w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
        w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
        w0 = 1.0f - w1 - w2;
        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;
    }

    // 双单精度 Z 重心插值 + 整数 Z 测试
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_Z32 分派 Z32/Z24 swizzle 或旧线性地址
    uint zAddr = AddrZBufferBytes(g_zInfo.x, g_fbInfo.y, px, py, zPsm, g_flags.x);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ReadVram16(zAddr)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 顶点颜色插值 + 纹理取样与合成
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
        else // DECAL
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 混合与颜色目标读回
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    // R6-D3：按 FLAG_SWIZZLE_C16 分派 CT16/CT16S swizzle 或旧线性地址
    uint fbAddr = AddrColorBufferBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbPsm, g_flags.x);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ReadVram16(fbAddr) : fbWord;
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

    // 写回颜色 VRAM（16 位原子半字 RMW，32/24 位按字写回）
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
```

---

### 3. C++ 侧地址分派与新 Config 字段补丁

#### 3A. `gs_dx11_config.h` 字段定义（插入 `struct GSDx11Config` 中 `enableEdgeCoverage` 之后）
```cpp
    // R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + HLSL Load 采样（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
    bool enableTexMirrorLayout = false;
    // R6-D3：CT16 / CT16S swizzle 地址（PS2X_DX11_SWIZZLE_C16，默认 0）
    bool enableSwizzleC16 = false;
    // R6-D3：Z32 / Z24 swizzle 地址（PS2X_DX11_SWIZZLE_Z32，默认 0）
    bool enableSwizzleZ32 = false;
```

#### 3B. `gs_dx11_config.cpp` 完整文件

=== FILE: src/lib/gs/dx11/gs_dx11_config.cpp ===
```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>

namespace
{
std::string ReadEnvRaw(const char *name)
{
    if (name == nullptr) return {};
#if defined(_MSC_VER)
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *val = std::getenv(name);
    return val != nullptr ? std::string(val) : std::string{};
#endif
}

std::string NormalizeToken(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) s.pop_back();
    for (char &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool ParseBoolEnv(const char *name, bool defaultVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty()) return defaultVal;
    if (t == "1" || t == "true" || t == "yes" || t == "on") return true;
    if (t == "0" || t == "false" || t == "no" || t == "off") return false;
    return defaultVal;
}

uint32_t ParseUintClampedEnv(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty() || t[0] == '-' || t[0] == '+') return defaultVal;
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(t.c_str(), &endPtr, 10);
    if (endPtr == t.c_str() || *endPtr != '\0') return defaultVal;
    const uint32_t val = static_cast<uint32_t>(
        std::min<unsigned long>(parsed, std::numeric_limits<uint32_t>::max()));
    return std::clamp(val, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
{
    if (v <= 1u) return 1u;
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

GSDx11Config ParseAllConfigFromEnv()
{
    GSDx11Config cfg{};
    const std::string backendTok = NormalizeToken(ReadEnvRaw("PS2X_GS_BACKEND"));
    if (backendTok == "dx11") cfg.backend = GSDx11BackendChoice::Dx11;
    else if (backendTok == "cpu") cfg.backend = GSDx11BackendChoice::Cpu;

    cfg.enableCompare = ParseBoolEnv("PS2X_GS_COMPARE", false);
    cfg.compareTolerance = ParseUintClampedEnv("PS2X_GS_COMPARE_TOLERANCE", 0u, 0u, 255u);

    const std::string failTok = NormalizeToken(ReadEnvRaw("PS2X_GS_FAIL_TEST"));
    if (failTok == "context") cfg.failTest = GSDx11FailTestMode::Context;
    else if (failTok == "shaders") cfg.failTest = GSDx11FailTestMode::Shaders;

    cfg.enableHwRt = ParseBoolEnv("PS2X_GS_DX11_HW_RT", false);
    cfg.enableBatching = ParseBoolEnv("PS2X_GS_DX11_BATCH", false);
    cfg.enableRingReuse = ParseBoolEnv("PS2X_GS_DX11_RING_REUSE", false);
    cfg.enableD1D2 = ParseBoolEnv("PS2X_GS_DX11_D1D2", false);
    cfg.enableGpuTiming = ParseBoolEnv("PS2X_GS_DX11_GPU_TIMING", false);

    const uint32_t rawClut = ParseUintClampedEnv("PS2X_GS_DX11_CLUT_SLOTS", 64u, 8u, 256u);
    cfg.clutSlots = std::clamp(RoundUpPow2(rawClut), 8u, 256u);

    cfg.enablePerfProbe = ParseBoolEnv("PS2X_GS_DX11_PERF_PROBE", false);
    cfg.diagIntervalFrames = ParseUintClampedEnv("PS2X_GS_DX11_DIAG_INTERVAL", 60u, 1u, 3600u);
    cfg.errCheckBudget = ParseUintClampedEnv("PS2X_GS_DX11_ERR_CHECK_BUDGET", 64u, 1u, 4096u);
    cfg.enablePerfLadder = ParseBoolEnv("PS2X_GS_DX11_PERF_LADDER", false);
    cfg.targetFps = ParseUintClampedEnv("PS2X_GS_DX11_TARGET_FPS", 60u, 15u, 240u);
    cfg.enableCpuAsync = ParseBoolEnv("PS2X_GS_DX11_CPU_ASYNC", false);
    cfg.useWarpAdapter = ParseBoolEnv("PS2X_GS_DX11_WARP", false);

    if (ParseBoolEnv("PS2X_GS_DX11", false) || ParseBoolEnv("PS2X_DX11", false))
        cfg.backend = GSDx11BackendChoice::Dx11;
    if (!ReadEnvRaw("PS2X_DX11_BATCH").empty())
        cfg.enableBatching = ParseBoolEnv("PS2X_DX11_BATCH", cfg.enableBatching);
    cfg.batchMaxPrims = ParseUintClampedEnv("PS2X_DX11_BATCH_MAX", 256u, 1u, 256u);
    if (!ReadEnvRaw("PS2X_DX11_STAT_EVERY").empty())
    {
        const uint32_t statN = ParseUintClampedEnv("PS2X_DX11_STAT_EVERY", 10u, 0u, 3600u);
        cfg.diagIntervalFrames = (statN == 0u) ? 1u : statN;
    }
    cfg.skipEmptyMask = ParseUintClampedEnv("PS2X_DX11_SKIP_EMPTY", 0u, 0u, 15u);
    cfg.enableDynamicRing = ParseBoolEnv("PS2X_DX11_DYNAMIC_RING", false);

    uint32_t probe = ParseUintClampedEnv("PS2X_DX11_PERF_PROBE", cfg.enablePerfProbe ? 1u : 0u, 0u, 2u);
    if (probe == 0u && ParseBoolEnv("PS2X_DX11_NULL_PS", false)) probe = 1u;
    cfg.perfProbeMode = static_cast<uint8_t>(probe);
    cfg.enablePerfProbe = (cfg.perfProbeMode > 0u);

    cfg.enableFrameDiag = ParseBoolEnv("PS2X_DX11_FRAME_DIAG", false);
    cfg.enablePrimDiag = ParseBoolEnv("PS2X_DX11_PRIM_DIAG", false);
    cfg.enableCoveredPx = ParseBoolEnv("PS2X_DX11_COVERED_PX", false);
    cfg.enableHwRtSurvey = ParseBoolEnv("PS2X_DX11_HW_RT_SURVEY", false);
    cfg.surveyEvery = ParseUintClampedEnv("PS2X_DX11_SURVEY_EVERY", 60u, 1u, 3600u);
    cfg.enableUpdDiag = ParseBoolEnv("PS2X_DX11_UPD_DIAG", false);
    cfg.updEvery = ParseUintClampedEnv("PS2X_DX11_UPD_EVERY", 60u, 1u, 3600u);

    cfg.enableShaderCache = ParseBoolEnv("PS2X_DX11_SHADER_CACHE", false);
    cfg.presentFallback = ParseBoolEnv("PS2X_GS_PRESENT_FALLBACK", true);
    cfg.skipVk = ParseBoolEnv("PS2X_DX11_SKIP_VK", false);
    const uint32_t minRing = 16u * 1024u * 1024u;
    const uint32_t maxRing = 64u * 1024u * 1024u;
    cfg.ringBytes = ParseUintClampedEnv("PS2X_DX11_RING_BYTES", 32u * 1024u * 1024u, minRing, maxRing);

    cfg.batchFlushDrain = ParseBoolEnv("PS2X_DX11_BATCH_DRAIN", true);
    cfg.preciseDirtyPages = ParseBoolEnv("PS2X_DX11_PRECISE_PAGES", true);
    cfg.sameStateBatching = ParseBoolEnv("PS2X_DX11_SAME_STATE_BATCH", false);
    cfg.enableTextureSampling = ParseBoolEnv("PS2X_DX11_TEXTURE_SAMPLE", true);
    cfg.enableClutSample = ParseBoolEnv("PS2X_DX11_CLUT_SAMPLE", false);
    cfg.enableCsm2Clut = ParseBoolEnv("PS2X_DX11_CLUT_CSM2", false);
    cfg.hwBlendOpen = ParseBoolEnv("PS2X_DX11_HW_BLEND", false);
    cfg.regionPresentPull = ParseBoolEnv("PS2X_DX11_REGION_PULL", true);
    cfg.asyncPull = ParseBoolEnv("PS2X_DX11_ASYNC_PULL", false);
    cfg.statsLogging = ParseBoolEnv("PS2X_DX11_STATS", false);
    cfg.enableEdgeCoverage = ParseBoolEnv("PS2X_DX11_EDGE_COVERAGE", false);
    // R6-D2/D3：三项新门控开关默认均关，保留旧路径零改动
    cfg.enableTexMirrorLayout = ParseBoolEnv("PS2X_DX11_TEX_MIRROR_LAYOUT", false);
    cfg.enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16", false);
    cfg.enableSwizzleZ32 = ParseBoolEnv("PS2X_DX11_SWIZZLE_Z32", false);
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
}
```

#### 3C. `gs_dx11_vram.cpp`（506–583 行 `ComputePixelOffset` / `ReadVram` / `WriteVram` 完整函数级补丁）

**落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp` 第 506–583 行，替换 `ComputePixelOffset` / `ReadVram` / `WriteVram`（需在 `GSDx11Vram` 初始化时从 `GSDx11Config` 传入 `enableSwizzleC16_` 与 `enableSwizzleZ32_`，默认均为 `false`）：

```cpp
#include "runtime/gs/ps2_gs_memory.h"

#include <cstring>

uint32_t GSDx11Vram::ComputePixelOffset(uint32_t psm,
                                        uint32_t baseBlocks,
                                        uint32_t bw64,
                                        uint32_t x,
                                        uint32_t y) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            // 与 HLSL AddrC32Swizzle / AddrC16Swizzle / AddrC16SSwizzle / AddrZ32Swizzle 逐位一致
            return fn(baseBlocks, bw64, x, y);
        }
    }

    // 开关关闭时保持现状线性占位口径，旧行为零改动
    const uint32_t bpp = (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
                          maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
                             ? 2u
                             : 4u;
    const uint32_t stride = (bw64 != 0u ? bw64 : 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return 0u;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        uint16_t val16 = 0u;
        std::memcpy(&val16, hostVram_ + (offset & (vramSize_ - 2u)), sizeof(val16));
        return static_cast<uint32_t>(val16);
    }
    uint32_t val32 = 0u;
    std::memcpy(&val32, hostVram_ + (offset & (vramSize_ - 4u)), sizeof(val32));
    return (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24) ? (val32 & 0x00FFFFFFu) : val32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        const uint16_t val16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + (offset & (vramSize_ - 2u)), &val16, sizeof(val16));
        return;
    }
    const uint32_t aligned = offset & (vramSize_ - 4u);
    if (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24)
    {
        uint32_t oldVal = 0u;
        std::memcpy(&oldVal, hostVram_ + aligned, sizeof(oldVal));
        const uint32_t merged = (oldVal & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + aligned, &merged, sizeof(merged));
        return;
    }
    std::memcpy(hostVram_ + aligned, &value, sizeof(value));
}
```

---

### 4. 自检扩展（完整文件：`dx11_compare_selfcheck.cpp`）

=== FILE: ../dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp ===
```cpp
// round5-fix DX11 渲染级逐像素对比自检（独立于 runtime 构建，直构后端）。
// R6-D2/D3：拆分 edgeDiff(cpuOnly+dxOnly) 与 colorDiff(bothDiffColor) 并单记 firstColorDiff；
//           补齐 G_Solid_CT16 / H_Solid_CT16S / I_Z32_WriteTest 用例。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;
// Z32 独立页基址（放在 4x8=32 页颜色缓冲之后，避免与 FBP=0 混叠）
constexpr uint32_t kZbp = 32u;
constexpr uint32_t kBg = 0xFF604020u;

constexpr uint32_t PackBg16(uint32_t rgba) noexcept
{
    const uint32_t r5 = ((rgba >> 0u) & 0xFFu) >> 3u;
    const uint32_t g5 = ((rgba >> 8u) & 0xFFu) >> 3u;
    const uint32_t b5 = ((rgba >> 16u) & 0xFFu) >> 3u;
    const uint32_t a1 = (((rgba >> 24u) & 0xFFu) >= 0x80u) ? 1u : 0u;
    return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
}

uint32_t ExpectedBgForPsm(uint8_t psm) noexcept
{
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return PackBg16(kBg);
    if (psm == GS_PSM_CT24) return kBg & 0x00FFFFFFu;
    return kBg;
}

uint32_t ReadVramByPsm(uint8_t *vram, uint8_t psm, uint32_t bpBlocks, uint32_t bw, uint32_t x, uint32_t y) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:  return GSMem::ReadCT32(vram, bpBlocks, bw, x, y);
    case GS_PSM_CT24:  return GSMem::ReadCT24(vram, bpBlocks, bw, x, y) & 0x00FFFFFFu;
    case GS_PSM_CT16:  return GSMem::ReadCT16(vram, bpBlocks, bw, x, y) & 0xFFFFu;
    case GS_PSM_CT16S: return GSMem::ReadCT16S(vram, bpBlocks, bw, x, y) & 0xFFFFu;
    case GS_PSM_Z32:   return GSMem::ReadZ32(vram, bpBlocks, bw, x, y);
    case GS_PSM_Z24:   return GSMem::ReadZ24(vram, bpBlocks, bw, x, y) & 0x00FFFFFFu;
    default:           return 0u;
    }
}

uint32_t MaskValueForPsm(uint8_t psm, uint32_t val) noexcept
{
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return val & 0xFFFFu;
    if (psm == GS_PSM_CT24 || psm == GS_PSM_Z24) return val & 0x00FFFFFFu;
    return val;
}

GSPrimitiveBatch MakeBaseTriangle() noexcept
{
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.iip = false;
    batch.state.prim.tme = false;
    batch.state.prim.fge = false;
    batch.state.prim.abe = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;
    batch.state.colclamp = 1u;
    batch.state.dthe = 0u;
    batch.state.pabe = false;
    batch.state.scanmsk = 0u;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakeRequest(uint8_t psm) noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(psm) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = psm;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

struct Bbox
{
    int32_t minX = INT32_MAX, minY = INT32_MAX, maxX = INT32_MIN, maxY = INT32_MIN;
    uint32_t count = 0u;
    void Add(int32_t x, int32_t y) noexcept
    {
        minX = std::min(minX, x); minY = std::min(minY, y);
        maxX = std::max(maxX, x); maxY = std::max(maxY, y);
        ++count;
    }
};

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint64_t edgeDiff = 0u;      // 边覆盖差 = cpuOnly + dxOnly
    uint64_t colorDiff = 0u;     // 颜色差 = bothDiffColor
    uint64_t zDiff = 0u;         // 深度缓冲差异像素数
    uint32_t firstX = UINT32_MAX, firstY = UINT32_MAX, firstCpu = 0u, firstDx = 0u;
    uint32_t firstColorX = UINT32_MAX, firstColorY = UINT32_MAX, firstColorCpu = 0u, firstColorDx = 0u;
    uint64_t accepted = 0u;
    uint64_t fallback = 0u;
    bool dxActive = false;
    bool dxLost = false;
    uint64_t snapMismatch = 0u;
    Bbox cpuOnly;
    Bbox dxOnly;
    uint64_t bothDiffColor = 0u;
    uint64_t bothSame = 0u;
};

CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch, bool checkZ = false)
{
    CompareResult res{};
    const uint8_t fbPsm = static_cast<uint8_t>(batch.state.context.frame.psm & 0x3Fu);
    const uint8_t zPsm = static_cast<uint8_t>(batch.state.context.zbuf.psm & 0x3Fu);
    const uint32_t zbpBlocks = static_cast<uint32_t>(batch.state.context.zbuf.zbp) << 5u;
    const uint32_t bgVal = ExpectedBgForPsm(fbPsm);
    GSPresentationRequest req = MakeRequest(fbPsm);

    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.ClearFramebuffer(batch.state.context, kBg);
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    std::vector<uint8_t> dxVram(kVramBytes, 0u);
    GSDx11Config dxCfg = LoadGSDx11ConfigFromEnv();
    dxCfg.enableTextureSampling = true;
    dxCfg.enableCompare = true;
    dxCfg.asyncPull = false;
    GSDx11Backend dxBackend(dxCfg);
    dxBackend.Initialize(dxVram.data(), static_cast<uint32_t>(dxVram.size()));
    dxBackend.ClearFramebuffer(batch.state.context, kBg);
    dxBackend.Submit(batch);
    dxBackend.Flush();
    dxBackend.Present(req);

    res.dxActive = dxBackend.IsDxReady();
    res.dxLost = dxBackend.IsDeviceLost();
    res.accepted = dxBackend.AcceptedCount();
    res.fallback = dxBackend.FallbackCount();

    std::vector<uint8_t> snap;
    dxBackend.SnapshotVram(snap);

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.total;
            const uint32_t cpuPx = ReadVramByPsm(cpuVram.data(), fbPsm, kFbpBlocks, kFbw, x, y);
            const uint32_t dxHost = MaskValueForPsm(fbPsm, dxBackend.ReadVram(fbPsm, kFbpBlocks, kFbw, x, y));
            const uint32_t dxSnap = ReadVramByPsm(snap.data(), fbPsm, kFbpBlocks, kFbw, x, y);
            if (dxHost != dxSnap) ++res.snapMismatch;

            const bool cpuNonBg = cpuPx != bgVal;
            const bool dxNonBg = dxHost != bgVal;
            if (cpuNonBg && dxNonBg)
            {
                if (cpuPx == dxHost) ++res.bothSame;
                else
                {
                    ++res.bothDiffColor;
                    ++res.colorDiff;
                    if (res.colorDiff == 1u)
                    {
                        res.firstColorX = x; res.firstColorY = y;
                        res.firstColorCpu = cpuPx; res.firstColorDx = dxHost;
                    }
                }
            }
            else if (cpuNonBg && !dxNonBg) { res.cpuOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y)); ++res.edgeDiff; }
            else if (!cpuNonBg && dxNonBg) { res.dxOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y)); ++res.edgeDiff; }

            if (cpuPx != dxHost)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x; res.firstY = y;
                    res.firstCpu = cpuPx; res.firstDx = dxHost;
                }
            }

            if (checkZ)
            {
                const uint32_t cpuZ = ReadVramByPsm(cpuVram.data(), zPsm, zbpBlocks, kFbw, x, y);
                const uint32_t dxZ = MaskValueForPsm(zPsm, dxBackend.ReadVram(zPsm, zbpBlocks, kFbw, x, y));
                if (cpuZ != dxZ) ++res.zDiff;
            }
        }
    }

    const bool passed = (res.diff == 0u) && (!checkZ || res.zDiff == 0u);
    std::printf("[dx11-compare] %s: dxActive=%d lost=%d accepted=%llu fallback=%llu diff=%llu/%llu",
                tag, res.dxActive ? 1 : 0, res.dxLost ? 1 : 0,
                static_cast<unsigned long long>(res.accepted),
                static_cast<unsigned long long>(res.fallback),
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u)
        std::printf(" firstDiff=(%u,%u) cpu=0x%08X dx=0x%08X", res.firstX, res.firstY, res.firstCpu, res.firstDx);
    if (res.colorDiff > 0u)
        std::printf(" firstColorDiff=(%u,%u) cpu=0x%08X dx=0x%08X",
                    res.firstColorX, res.firstColorY, res.firstColorCpu, res.firstColorDx);
    std::printf(" | edgeDiff=%llu colorDiff=%llu cpuOnly=%u dxOnly=%u bothDiffColor=%llu bothSame=%llu snapMismatch=%llu",
                static_cast<unsigned long long>(res.edgeDiff),
                static_cast<unsigned long long>(res.colorDiff),
                res.cpuOnly.count, res.dxOnly.count,
                static_cast<unsigned long long>(res.bothDiffColor),
                static_cast<unsigned long long>(res.bothSame),
                static_cast<unsigned long long>(res.snapMismatch));
    if (checkZ) std::printf(" zDiff=%llu", static_cast<unsigned long long>(res.zDiff));
    if (res.dxOnly.count > 0u)
        std::printf(" dxOnlyBbox=[%d,%d..%d,%d]", res.dxOnly.minX, res.dxOnly.minY, res.dxOnly.maxX, res.dxOnly.maxY);
    if (res.cpuOnly.count > 0u)
        std::printf(" cpuOnlyBbox=[%d,%d..%d,%d]", res.cpuOnly.minX, res.cpuOnly.minY, res.cpuOnly.maxX, res.cpuOnly.maxY);
    std::printf(" -> %s\n", passed ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u; gs.tex0.tbw = 4u; gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u; gs.tex0.th = 4u; gs.tex0.tcc = 0u; gs.tex0.tfx = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

GSPrimitiveBatch MakeClutBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u; gs.tex0.tbw = 4u; gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u; gs.tex0.th = 4u; gs.tex0.cbp = 0u; gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u; gs.tex0.cld = 1u; gs.tex0.tcc = 0u; gs.tex0.tfx = 0u;
    b.state.texclut.cbw = 4u; b.state.texclut.cou = 0u; b.state.texclut.cov = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i) b.vertices[i].a = 200u;
    return b;
}

GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}

GSPrimitiveBatch MakeZWriteBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zmask = false;
    return b;
}

// Case G：CT16 纯色三角（fbmsk 低 3 位无效位 0x00070707，验证 EffectiveFbMask 放行与 AddrC16Swizzle）
GSPrimitiveBatch MakeCt16Batch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.frame.psm = GS_PSM_CT16;
    b.state.context.frame.fbmsk = 0x00070707u;
    return b;
}

// Case H：CT16S 纯色三角（验证 BlockTableC16S 与 16 位原子半字写回）
GSPrimitiveBatch MakeCt16SBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.frame.psm = GS_PSM_CT16S;
    b.state.context.frame.fbmsk = 0u;
    return b;
}

// Case I：Z32 独立页深度比对（当前 B1 门控下回退 CPU，开放 Z 写后直测 AddrZ32Swizzle）
GSPrimitiveBatch MakeZ32SwizzleBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zbp = kZbp;
    b.state.context.zbuf.psm = GS_PSM_Z32;
    b.state.context.zbuf.zmask = false;
    b.vertices[0].z = 1048576.0;
    b.vertices[1].z = 2097152.0;
    b.vertices[2].z = 3145728.0;
    return b;
}
} // namespace

int main()
{
    const CompareResult a = CompareCase("A_Solid", MakeBaseTriangle());
    const CompareResult b = CompareCase("B_Textured_CT32", MakeTexturedBatch());
    const CompareResult c = CompareCase("C_T8_CLUT", MakeClutBatch());
    const CompareResult d = CompareCase("D_ABE", MakeAbeBatch());
    const CompareResult e = CompareCase("E_xyOffset", MakeOffsetBatch());
    const CompareResult f = CompareCase("F_ZWrite", MakeZWriteBatch());
    const CompareResult g = CompareCase("G_Solid_CT16", MakeCt16Batch());
    const CompareResult h = CompareCase("H_Solid_CT16S", MakeCt16SBatch());
    const CompareResult i = CompareCase("I_Z32_WriteTest", MakeZ32SwizzleBatch(), true);

    const uint64_t gpuAccepted = a.accepted + b.accepted + c.accepted + d.accepted +
                                 e.accepted + f.accepted + g.accepted + h.accepted + i.accepted;
    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) &&
                         (d.diff == 0u) && (e.diff == 0u) && (f.diff == 0u) &&
                         (g.diff == 0u) && (h.diff == 0u) && (i.diff == 0u && i.zDiff == 0u);

    std::printf("[dx11-compare] STATUS: %s gpuAccepted=%llu\n", allPass ? "PASS" : "DIFF",
                static_cast<unsigned long long>(gpuAccepted));
    std::fflush(stdout);
    if (gpuAccepted == 0u) return 3;
    return allPass ? 0 : 4;
}
```

---

### 5. 收尾：CPU 端逐位对照 Oracle 清单与 ④ 准入白名单 / `fbmsk` 现状核对

#### CPU 端逐位对照 Oracle 清单
- `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp`：
  - `GSMem::InitLookupTables()`（177–194 行）：构建 `PageTableC32/Z32/C16/C16S/Z16/Z16S/P8/P4`。
  - `GSMem::ReadTexture(TexturePageCache&, const u8*, u32 psm, u32 bp, u32 bw, u32 x, u32 y)`（196–229 行）：纹理采样总入口。
  - `GSMem::TargetPixelOffset(u32 psm)`（352–375 行）：返回 `PixelOffsetFn`（签名 `u32(u32 bp, u32 bw, u32 x, u32 y)`），覆盖 `C32/C24/C16/C16S/Z32/Z24/Z16/Z16S`，可直接与 HLSL `Addr*Swizzle` 做 4MiB 字节偏移逐位比对。
  - `GSMem::ReadCT32/WriteCT32`、`ReadCT24/WriteCT24`、`ReadCT16/WriteCT16`、`ReadCT16S/WriteCT16S`、`ReadZ32/WriteZ32`、`ReadZ24/WriteZ24`、`ReadZ16/WriteZ16`、`ReadZ16S/WriteZ16S`（377–510 行）：逐像素 VRAM 读写 Oracle。
- `ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h`：
  - `GSPSMCT32::addrPSMCT32(uint32_t block, uint32_t width, uint32_t x, uint32_t y)`（29–39 行）：CT32/CT24 纯算术字节偏移 Oracle。
- `ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h`：
  - `GSPSMCT16::addrPSMCT16Like`、`addrPSMCT16`、`addrPSMCT16S`、`addrPSMZ16`、`addrPSMZ16S`（58–94 行）：16 位颜色/深度纯算术字节偏移 Oracle。
- `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`：
  - `GSCpuBackend::Submit` / `ClearFramebuffer` / `ReadVram` / `WriteVram`：端到端光栅化、纹理采样、混合与写回 Oracle。

#### ④ `gs_dx11_eval.cpp` 准入白名单、`fbmsk` 掩码口径与当前地址错位组合
- **白名单现状**：
  - `IsSupportedFbPsm`（26–30 行）：`M1Uav` 放行 `CT32 / CT24 / CT16 / CT16S`；`HwRtExperimental` 仅放行 `CT32`。
  - `IsSupportedZPsm`（32–35 行）：放行 `Z32 / Z24`；`Z16 / Z16S` 拒绝（`ZPsm`）。
  - `IsSupportedTexPsm`（37–46 行）：放行 `CT32 / CT24 / CT16 / CT16S` 及索引族（索引族另受 `enableClutSample` 门控）。
  - `EffectiveFbMask`（66–71 行）：`CT32` 全 32 位；`CT24` 掩 `0x00FFFFFFu`；`CT16 / CT16S` 掩 `0x80F8F8F8u`（低位丢弃 bit 允许非零，仍可准入）。
- **当前即便准入也会地址错位的组合**：
  1. **`M1Uav` + `frame.psm = CT16 / CT16S`**（`fbmsk & 0x80F8F8F8u == 0`、`zmask=1`、`ztst=1`）：**现已放行**，在 `PS2X_DX11_SWIZZLE_C16=0` 时走 `AddrLinearBytes`，颜色读写地址全盘错位。
  2. **`M1Uav` + `tme=1` + 非索引 `CT32 / CT24 / CT16 / CT16S`**（`enableTextureSampling=true`）：**现已放行**，在 `PS2X_DX11_TEX_MIRROR_LAYOUT=0` 时镜像布局与 `SampleLevel` 归一化坐标错位。
  3. **`M1Uav` + `zbuf.psm = Z32 / Z24`**：当前被 B1 门控（`!gs.zbuf.zmask || test.ztst != 1u` 拒绝）遮蔽未触发写错；**后续一旦放开只读 Z 测试或 Z 写回**，在 `PS2X_DX11_SWIZZLE_Z32=0` 时 `AddrLinearBytes` 会立即导致 Z 读写地址错位。
WebChannel 会话已建立并关闭 (SID=1JzQZU...9w9w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_13d6846aea8df2a6 requestId=r_d7c0e97a2df409d7 responseId=rc_7666043a78c7b4a6
生成遥测: 出 19.3K tok · 解码 150.8 t/s (峰值 479) · 端到端 125.5 t/s · 首字 19.4s · 总 153.6s

# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q2（R6-D2 + R6-D3）非索引 CT32 纹理镜像布局残差 547；CT16 / CT16S / Z32 swizzle 地址移植

## 已核对的自检数字（HEAD 0681ef2，`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` 实跑日志）

原始日志行：
```
[gs:prim] idx=1 type=3 tme=1 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=4 psm=0x0 tw=4 th=4 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(4,4) stq1=(0.333333,0.333333,1) v2=(120,140) uv2=(8,8) stq2=(0.666667,0.666667,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] B_Textured_CT32: dxActive=1 lost=0 accepted=1 fallback=0 diff=800/65536 firstDiff=(100,100) cpu=0xFF2D1E3F dx=0xFF2D1E3F | cpuOnly=253 dxOnly=0 bothDiffColor=547 bothSame=0 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
```

- 图元：type=3 三角，tme=1；tex0 tbp0=0、tbw=4、psm=0x0(CT32)、tw=4、th=4、tcc=0、tfx=0；uv0=(0,0)、uv1=(4,4)、uv2=(8,8)；顶点 v0=(100,100)、v1=(140,100)、v2=(120,140)，纯色 255,60,60,255。
- 结果口径：diff=800；firstDiff=(100,100)，cpu 与 dx 同色 0xFF2D1E3F；**cpuOnly=253、dxOnly=0、bothDiffColor=547、bothSame=0**；cpuOnlyBbox=[114,102..138,138]；snapMismatch=0。
- 拆分：cpuOnly=253 与 A_Solid 同源（边覆盖/拓扑，见 Q1 回执）；**bothDiffColor=547 是双方都覆盖但颜色不一致**——非索引 CT32 纹理镜像/块序与 CPU 逐块采样不一致；bothSame=0 说明纹理命中像素无一颜色对齐。注意 firstDiff=(100,100) 落在三角形左上顶点附近，且日志里 cpu/dx 显示同值 0xFF2D1E3F 是自检打印口径（PackedName 复用同一 buf），不能据此判颜色一致。

## 现状源码（原样贴入，逐字为准；行号以贴入文件为准）


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// 来源：reply_14（r_5cb8f14a4dfdf1f6/rc_20850cfdd5fa1644，4 Neon，COMPLETED 整文件）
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

static const uint FLAG_ABE       = 1u << 0u;
static const uint FLAG_IIP       = 1u << 1u;
static const uint FLAG_TME       = 1u << 2u;
static const uint FLAG_FGE       = 1u << 3u;
static const uint FLAG_AEM       = 1u << 4u;
static const uint FLAG_LINEAR    = 1u << 5u;
static const uint FLAG_FST       = 1u << 6u;
// R6-D1：边覆盖/重心对齐门控位（由 PS2X_DX11_EDGE_COVERAGE 控制，默认 0）
static const uint FLAG_EDGE_COVERAGE = 1u << 7u;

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
// 【待实测】整数 Z 比较口径、深度管线缺口（VS z=0.0 / PS 不写 SV_Depth）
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

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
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
    // 【实现待定】线性地址占位；完整 PS2 页/块 swizzle 映射待与 GSCpuBackend 对齐
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

// R7-4：CT32/CT24 PS2 页/块/列 swizzle 地址，与 PixelStorageTraits<C32>::Address 对齐。
// 表值取自 GSMem::BlockTableC32 / ColumnTable32（ps2_gs_memory.cpp）。
static const uint kC32BlockTable[4][8] =
{
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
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

// 16-bit 原子半字 RMW（带 out 原值参数）
void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl -----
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

    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
    if ((g_flags.x & FLAG_EDGE_COVERAGE) != 0u)
    {
        // R6-D1：逐行对齐 gs_cpu_backend.cpp DrawTriangle ——
        // 1) 以 v2 为基准顶点求 denom，退化阈值 abs(denom) < 0.001f；
        // 2) winding * invAbsDenom 乘法顺序求 w0/w1，w2 = 1 - w0 - w1；
        // 3) kEdgeEpsilon = 1.0e-4f 内扩容差，消除贴边/接缝漏像素。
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
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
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

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp -----
#include <array>

#include "runtime/gs/ps2_gs_memory.h"

namespace GSMem
{
    using C32Traits  = PixelStorageTraits<C32>;
    using Z32Traits  = PixelStorageTraits<Z32>;
    using C16Traits  = PixelStorageTraits<C16>;
    using C16STraits = PixelStorageTraits<C16S>;
    using Z16Traits  = PixelStorageTraits<Z16>;
    using Z16STraits = PixelStorageTraits<Z16S>;
    using P8Traits   = PixelStorageTraits<P8>;
    using P4Traits   = PixelStorageTraits<P4>;

    using C32PageLookupTable    = C32Traits::PageLookupTableT;
    using C32BlockLookupTableT  = C32Traits::BlockLookupTableT;
    using Z32PageLookupTableT = Z32Traits::PageLookupTableT;
    using Z32BlockLookupTableT = Z32Traits::BlockLookupTableT;

    // column table is shared
    using C32ColumnLookupTableT = C32Traits::ColumnLookupTableT;

    using C16PageLookupTable   = C16Traits::PageLookupTableT;
    using C16BlockLookupTable  = C16Traits::BlockLookupTableT;
    using Z16PageLookupTable   = Z16Traits::PageLookupTableT;
    using Z16BlockLookupTable  = Z16Traits::BlockLookupTableT;

    using C16SPageLookupTable  = C16STraits::PageLookupTableT;
    using C16SBlockLookupTable = C16STraits::BlockLookupTableT;
    using Z16SPageLookupTable  = Z16STraits::PageLookupTableT;
    using Z16SBlockLookupTable = Z16STraits::BlockLookupTableT;

    // column table is shared
    using C16ColumnLookupTable = C16Traits::ColumnLookupTableT;

    using P8PageLookupTable   = P8Traits::PageLookupTableT;
    using P8BlockLookupTable  = P8Traits::BlockLookupTableT;
    using P8ColumnLookupTable = P8Traits::ColumnLookupTableT;

    using P4PageLookupTable   = P4Traits::PageLookupTableT;
    using P4BlockLookupTable  = P4Traits::BlockLookupTableT;
    using P4ColumnLookupTable = P4Traits::ColumnLookupTableT;

    static constexpr C32BlockLookupTableT BlockTableC32
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21 },
        {  2,  3,  6,  7, 18, 19, 22, 23 },
        {  8,  9, 12, 13, 24, 25, 28, 29 },
        { 10, 11, 14, 15, 26, 27, 30, 31 }
    }};

    static constexpr Z32BlockLookupTableT BlockTableZ32
    {{
        { 24, 25, 28, 29,  8,  9, 12, 13 },
        { 26, 27, 30, 31, 10, 11, 14, 15 },
        { 16, 17, 20, 21,  0,  1,  4,  5 },
        { 18, 19, 22, 23,  2,  3,  6,  7 }
    }};

    static constexpr C16BlockLookupTable BlockTableC16
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    static constexpr C16SBlockLookupTable BlockTableC16S
    {{
        {  0,  2, 16, 18 },
        {  1,  3, 17, 19 },
        {  8, 10, 24, 26 },
        {  9, 11, 25, 27 },
        {  4,  6, 20, 22 },
        {  5,  7, 21, 23 },
        { 12, 14, 28, 30 },
        { 13, 15, 29, 31 }
    }};

    static constexpr Z16BlockLookupTable BlockTableZ16
    {{
        { 24, 26, 16, 18 },
        { 25, 27, 17, 19 },
        { 28, 30, 20, 22 },
        { 29, 31, 21, 23 },
        {  8, 10,  0,  2 },
        {  9, 11,  1,  3 },
        { 12, 14,  4,  6 },
        { 13, 15,  5,  7 }
    }};

    static constexpr Z16SBlockLookupTable BlockTableZ16S
    {{
        { 24, 26,  8, 10 },
        { 25, 27,  9, 11 },
        { 16, 18,  0,  2 },
        { 17, 19,  1,  3 },
        { 28, 30, 12, 14 },
        { 29, 31, 13, 15 },
        { 20, 22,  4,  6 },
        { 21, 23,  5,  7 }
    }};

    static constexpr P8BlockLookupTable BlockTableP8
    {{
        {  0,  1,  4,  5, 16, 17, 20, 21},
        {  2,  3,  6,  7, 18, 19, 22, 23},
        {  8,  9, 12, 13, 24, 25, 28, 29},
        { 10, 11, 14, 15, 26, 27, 30, 31}
    }};

    static constexpr P4BlockLookupTable BlockTableP4
    {{
        {  0,  2,  8, 10 },
        {  1,  3,  9, 11 },
        {  4,  6, 12, 14 },
        {  5,  7, 13, 15 },
        { 16, 18, 24, 26 },
        { 17, 19, 25, 27 },
        { 20, 22, 28, 30 },
        { 21, 23, 29, 31 }
    }};

    // column layout is shared between c32 and z32
    static constexpr C32ColumnLookupTableT ColumnTable32
    {{
        {  0,  1,  4,  5,  8,  9, 12, 13 },
        {  2,  3,  6,  7, 10, 11, 14, 15 },
        { 16, 17, 20, 21, 24, 25, 28, 29 },
        { 18, 19, 22, 23, 26, 27, 30, 31 },
        { 32, 33, 36, 37, 40, 41, 44, 45 },
        { 34, 35, 38, 39, 42, 43, 46, 47 },
        { 48, 49, 52, 53, 56, 57, 60, 61 },
        { 50, 51, 54, 55, 58, 59, 62, 63 },
    }};

    static constexpr C16ColumnLookupTable ColumnTable16
    {{
        {   0,   2,   8,  10,  16,  18,  24,  26,   1,   3,   9,  11,  17,  19,  25,  27 },
        {   4,   6,  12,  14,  20,  22,  28,  30,   5,   7,  13,  15,  21,  23,  29,  31 },
        {  32,  34,  40,  42,  48,  50,  56,  58,  33,  35,  41,  43,  49,  51,  57,  59 },
        {  36,  38,  44,  46,  52,  54,  60,  62,  37,  39,  45,  47,  53,  55,  61,  63 },
        {  64,  66,  72,  74,  80,  82,  88,  90,  65,  67,  73,  75,  81,  83,  89,  91 },
        {  68,  70,  76,  78,  84,  86,  92,  94,  69,  71,  77,  79,  85,  87,  93,  95 },
        {  96,  98, 104, 106, 112, 114, 120, 122,  97,  99, 105, 107, 113, 115, 121, 123 },
        { 100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127 }
    }};

    static constexpr P8ColumnLookupTable ColumnTable8
    {{
        {   0,   4,  16,  20,  32,  36,  48,  52,   2,   6,  18,  22,  34,  38,  50,  54 },
        {   8,  12,  24,  28,  40,  44,  56,  60,  10,  14,  26,  30,  42,  46,  58,  62 },
        {  33,  37,  49,  53,   1,   5,  17,  21,  35,  39,  51,  55,   3,   7,  19,  23 },
        {  41,  45,  57,  61,   9,  13,  25,  29,  43,  47,  59,  63,  11,  15,  27,  31 },
        {  96, 100, 112, 116,  64,  68,  80,  84,  98, 102, 114, 118,  66,  70,  82,  86 },
        { 104, 108, 120, 124,  72,  76,  88,  92, 106, 110, 122, 126,  74,  78,  90,  94 },
        {  65,  69,  81,  85,  97, 101, 113, 117,  67,  71,  83,  87,  99, 103, 115, 119 },
        {  73,  77,  89,  93, 105, 109, 121, 125,  75,  79,  91,  95, 107, 111, 123, 127 },
        { 128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182 },
        { 136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190 },
        { 161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151 },
        { 169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159 },
        { 224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214 },
        { 232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222 },
        { 193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247 },
        { 201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255 }
    }};

    static constexpr P4ColumnLookupTable ColumnTable4
    {{
        {   0,   8,  32,  40,  64,  72,  96, 104,   2,  10,  34,  42,  66,  74,  98, 106,   4,  12,  36,  44,  68,  76, 100, 108,   6,  14,  38,  46,  70,  78, 102, 110 },
        {  16,  24,  48,  56,  80,  88, 112, 120,  18,  26,  50,  58,  82,  90, 114, 122,  20,  28,  52,  60,  84,  92, 116, 124,  22,  30,  54,  62,  86,  94, 118, 126 },
        {  65,  73,  97, 105,   1,   9,  33,  41,  67,  75,  99, 107,   3,  11,  35,  43,  69,  77, 101, 109,   5,  13,  37,  45,  71,  79, 103, 111,   7,  15,  39,  47 },
        {  81,  89, 113, 121,  17,  25,  49,  57,  83,  91, 115, 123,  19,  27,  51,  59,  85,  93, 117, 125,  21,  29,  53,  61,  87,  95, 119, 127,  23,  31,  55,  63 },
        { 192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174 },
        { 208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190 },
        { 129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239 },
        { 145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255 },
        { 256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366 },
        { 272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382 },
        { 321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303 },
        { 337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319 },
        { 448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430 },
        { 464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446 },
        { 385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495 },
        { 401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511 },
    }};

    // this is going to be massive (an entire page of addess lookups)
    C32PageLookupTable  PageTableC32{ };
    Z32PageLookupTableT PageTableZ32{ };
    C16PageLookupTable  PageTableC16{ };
    C16SPageLookupTable PageTableC16S{ };
    Z16PageLookupTable  PageTableZ16{ };
    Z16SPageLookupTable PageTableZ16S{ };
    static P8PageLookupTable   PageTableP8{ };
    static P4PageLookupTable   PageTableP4{ };

    void InitLookupTables()
    {
        // 32 bit
        PixelStorageTraits<C32>::InitPageLookupTable(PageTableC32, BlockTableC32, ColumnTable32);
        PixelStorageTraits<Z32>::InitPageLookupTable(PageTableZ32, BlockTableZ32, ColumnTable32);

        // 16 bit
        PixelStorageTraits<C16>::InitPageLookupTable(PageTableC16, BlockTableC16, ColumnTable16);
        PixelStorageTraits<C16S>::InitPageLookupTable(PageTableC16S, BlockTableC16S, ColumnTable16);
        PixelStorageTraits<Z16>::InitPageLookupTable(PageTableZ16, BlockTableZ16, ColumnTable16);
        PixelStorageTraits<Z16S>::InitPageLookupTable(PageTableZ16S, BlockTableZ16S, ColumnTable16);

        // 8 bit
        PixelStorageTraits<P8>::InitPageLookupTable(PageTableP8, BlockTableP8, ColumnTable8);

        // 4 bit
        PixelStorageTraits<P4>::InitPageLookupTable(PageTableP4, BlockTableP4, ColumnTable4);
    }

    u32 ReadTexture(TexturePageCache& cache, const u8* data, u32 psm, u32 bp, u32 bw, u32 x, u32 y)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C24:
            return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case C16:
            return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y, &cache);
        case C16S:
            return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y, &cache);
        case P8:
            return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y, &cache);
        case P4:
            return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y, &cache);
        case P8H:
            return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HL:
            return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case P4HH:
            return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y, &cache);
        case Z32:
            return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z24:
            return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y, &cache);
        case Z16:
            return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y, &cache);
        case Z16S:
            return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y, &cache);
        default:
            return 0u;
        }
    }

    namespace
    {
        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN u32 FetchTexel(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 x, u32 y)
        {
            return PixelStorageTraits<psm>::Read(table, data, bp, bw, x, y, &cache);
        }

        // The address arithmetic of PixelStorageTraits::Read/Write, without the access.
        template <PixelStorageMode psm, const auto& table>
        u32 PixelOffset(u32 bp, u32 bw, u32 x, u32 y)
        {
            using Traits = PixelStorageTraits<psm>;
            const u32 pixel_addr = Traits::Address(table, bp, bw, x, y);
            const u32 bits = pixel_addr * UnpackedBitWidth(psm) + Traits::BitOffset();
            return (bits / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
        }

        u32 FetchNothing(TexturePageCache&, const u8*, u32, u32, u32, u32)
        {
            return 0u;
        }

        template <PixelStorageMode psm, const auto& table>
        PS2_FLATTEN void FetchQuad(TexturePageCache& cache, const u8* data, u32 bp, u32 bw, u32 u0, u32 u1, u32 v0, u32 v1, u32* out)
        {
            using Traits = PixelStorageTraits<psm>;
            constexpr Extent2D extent = Traits::PageExtent();
            const u32 x = u0 % extent.x;
            const u32 y = v0 % extent.y;
            if (u1 == u0 + 1u && v1 == v0 + 1u && x + 1u < extent.x && y + 1u < extent.y)
            {
                // Neighbours within one page tile share the page lookup; a base pointer that is not page
                // aligned can still spread them over two 8 KB pages, so check before resolving once.
                const auto& block = table[bp % Traits::BlocksPerPage()];
                const u32 page = static_cast<u32>(Traits::PageId(bp, bw, u0, v0)) * static_cast<u32>(Traits::PixelsPerPage());
                const u32 addresses[4] = {page + block[y][x], page + block[y][x + 1u], page + block[y + 1u][x], page + block[y + 1u][x + 1u]};
                u32 bits[4];
                u32 bytes[4];
                for (int i = 0; i < 4; ++i)
                {
                    bits[i] = static_cast<u32>(addresses[i] * UnpackedBitWidth(psm) + Traits::BitOffset());
                    bytes[i] = (bits[i] / 8) & (MEMORY_SIZE - sizeof(typename Traits::PackedT));
                }
                const u32 page0 = bytes[0] / TexturePageCache::kPageSize;
                if (bytes[1] / TexturePageCache::kPageSize == page0 && bytes[2] / TexturePageCache::kPageSize == page0 &&
                    bytes[3] / TexturePageCache::kPageSize == page0)
                {
                    // The other three reads would hit the page without changing anything but the recorded reads.
                    const u8* pageBytes = cache.Resolve(data, bytes[0]) - (bytes[0] % TexturePageCache::kPageSize);
                    cache.ResolveAgain(3u);
                    for (int i = 0; i < 4; ++i)
                    {
                        typename Traits::PackedT v;
                        std::memcpy(&v, pageBytes + (bytes[i] % TexturePageCache::kPageSize), sizeof(v));
                        switch (psm)
                        {
                        case C24:
                        case Z24:
                            out[i] = v & 0x00FFFFFFu;
                            break;
                        case P4:
                        case P4HL:
                        case P4HH:
                            out[i] = (v >> (bits[i] % 8)) & 0x0Fu;
                            break;
                        default:
                            out[i] = v;
                            break;
                        }
                    }
                    return;
                }
            }
            out[0] = Traits::Read(table, data, bp, bw, u0, v0, &cache);
            out[1] = Traits::Read(table, data, bp, bw, u1, v0, &cache);
            out[2] = Traits::Read(table, data, bp, bw, u0, v1, &cache);
            out[3] = Traits::Read(table, data, bp, bw, u1, v1, &cache);
        }

        void FetchNoQuad(TexturePageCache&, const u8*, u32, u32, u32, u32, u32, u32, u32* out)
        {
            out[0] = out[1] = out[2] = out[3] = 0u;
        }
    }

    TextureFetchFn TextureFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchTexel<C32, PageTableC32>;
        case C24:
            return FetchTexel<C24, PageTableC32>;
        case C16:
            return FetchTexel<C16, PageTableC16>;
        case C16S:
            return FetchTexel<C16S, PageTableC16S>;
        case P8:
            return FetchTexel<P8, PageTableP8>;
        case P4:
            return FetchTexel<P4, PageTableP4>;
        case P8H:
            return FetchTexel<P8H, PageTableC32>;
        case P4HL:
            return FetchTexel<P4HL, PageTableC32>;
        case P4HH:
            return FetchTexel<P4HH, PageTableC32>;
        case Z32:
            return FetchTexel<Z32, PageTableZ32>;
        case Z24:
            return FetchTexel<Z24, PageTableZ32>;
        case Z16:
            return FetchTexel<Z16, PageTableZ16>;
        case Z16S:
            return FetchTexel<Z16S, PageTableZ16S>;
        default:
            return FetchNothing;
        }
    }

    TextureQuadFetchFn TextureQuadFetcher(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return FetchQuad<C32, PageTableC32>;
        case C24:
            return FetchQuad<C24, PageTableC32>;
        case C16:
            return FetchQuad<C16, PageTableC16>;
        case C16S:
            return FetchQuad<C16S, PageTableC16S>;
        case P8:
            return FetchQuad<P8, PageTableP8>;
        case P4:
            return FetchQuad<P4, PageTableP4>;
        case P8H:
            return FetchQuad<P8H, PageTableC32>;
        case P4HL:
            return FetchQuad<P4HL, PageTableC32>;
        case P4HH:
            return FetchQuad<P4HH, PageTableC32>;
        case Z32:
            return FetchQuad<Z32, PageTableZ32>;
        case Z24:
            return FetchQuad<Z24, PageTableZ32>;
        case Z16:
            return FetchQuad<Z16, PageTableZ16>;
        case Z16S:
            return FetchQuad<Z16S, PageTableZ16S>;
        default:
            return FetchNoQuad;
        }
    }

    PixelOffsetFn TargetPixelOffset(u32 psm)
    {
        switch (static_cast<PixelStorageMode>(psm & 0x3Fu))
        {
        case C32:
            return PixelOffset<C32, PageTableC32>;
        case C24:
            return PixelOffset<C24, PageTableC32>;
        case C16:
            return PixelOffset<C16, PageTableC16>;
        case C16S:
            return PixelOffset<C16S, PageTableC16S>;
        case Z32:
            return PixelOffset<Z32, PageTableZ32>;
        case Z24:
            return PixelOffset<Z24, PageTableZ32>;
        case Z16:
            return PixelOffset<Z16, PageTableZ16>;
        case Z16S:
            return PixelOffset<Z16S, PageTableZ16S>;
        default:
            return nullptr;
        }
    }

    void WriteCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C32>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C24>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z32>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z24>::Write(PageTableZ32, data, bp, bw, x, y, value);
    }

    void WriteCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16>::Write(PageTableC16, data, bp, bw, x, y, value);
    }

    void WriteCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<C16S>::Write(PageTableC16S, data, bp, bw, x, y, value);
    }

    void WriteZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16>::Write(PageTableZ16, data, bp, bw, x, y, value);
    }

    void WriteZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<Z16S>::Write(PageTableZ16S, data, bp, bw, x, y, value);
    }

    void WriteP8(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8>::Write(PageTableP8, data, bp, bw, x, y, value);
    }

    void WriteP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P8H>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4>::Write(PageTableP4, data, bp, bw, x, y, value);
    }

    void WriteP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HL>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
        PixelStorageTraits<P4HH>::Write(PageTableC32, data, bp, bw, x, y, value);
    }

    void WriteNull(u8* data, u32 bp, u32 bw, u32 x, u32 y, u32 value)
    {
    }

    u32 ReadCT32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C32>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ32(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z32>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C24>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadZ24(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z24>::Read(PageTableZ32, data, bp, bw, x, y);
    }

    u32 ReadCT16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16>::Read(PageTableC16, data, bp, bw, x, y);
    }

    u32 ReadCT16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<C16S>::Read(PageTableC16S, data, bp, bw, x, y);
    }

    u32 ReadZ16(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16>::Read(PageTableZ16, data, bp, bw, x, y);
    }

    u32 ReadZ16S(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<Z16S>::Read(PageTableZ16S, data, bp, bw, x, y);
    }

    u32 ReadP8(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8>::Read(PageTableP8, data, bp, bw, x, y);
    }

    u32 ReadP8H(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P8H>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4>::Read(PageTableP4, data, bp, bw, x, y);
    }

    u32 ReadP4HL(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HL>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadP4HH(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return PixelStorageTraits<P4HH>::Read(PageTableC32, data, bp, bw, x, y);
    }

    u32 ReadNull(u8* data, u32 bp, u32 bw, u32 x, u32 y)
    {
        return 0;
    }
}



----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h -----
#ifndef PS2_GS_PSMCT32_H
#define PS2_GS_PSMCT32_H

#include <cstdint>

namespace GSPSMCT32
{

    static constexpr uint8_t blockTable32[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };

    static constexpr uint8_t columnTable32[8][8] = {
        {0, 1, 4, 5, 8, 9, 12, 13},
        {2, 3, 6, 7, 10, 11, 14, 15},
        {16, 17, 20, 21, 24, 25, 28, 29},
        {18, 19, 22, 23, 26, 27, 30, 31},
        {32, 33, 36, 37, 40, 41, 44, 45},
        {34, 35, 38, 39, 42, 43, 46, 47},
        {48, 49, 52, 53, 56, 57, 60, 61},
        {50, 51, 54, 55, 58, 59, 62, 63},
    };

    inline uint32_t addrPSMCT32(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = (width != 0u) ? width : 1u;
        const uint32_t page = (block >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable32[(y >> 3u) & 3u][(x >> 3u) & 7u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 13u) + pageOffset + localBlock * 256u +
               static_cast<uint32_t>(columnTable32[y & 0x7u][x & 0x7u]) * 4u;
    }

}

#endif

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h -----
#ifndef PS2_GS_PSMCT16_H
#define PS2_GS_PSMCT16_H

#include <cstdint>

namespace GSPSMCT16
{

    static constexpr uint8_t blockTable16[8][4] = {
        {0, 2, 8, 10},
        {1, 3, 9, 11},
        {4, 6, 12, 14},
        {5, 7, 13, 15},
        {16, 18, 24, 26},
        {17, 19, 25, 27},
        {20, 22, 28, 30},
        {21, 23, 29, 31},
    };

    static constexpr uint8_t blockTable16S[8][4] = {
        {0, 2, 16, 18},
        {1, 3, 17, 19},
        {8, 10, 24, 26},
        {9, 11, 25, 27},
        {4, 6, 20, 22},
        {5, 7, 21, 23},
        {12, 14, 28, 30},
        {13, 15, 29, 31},
    };

    static constexpr uint8_t blockTableZ16[8][4] = {
        {24, 26, 16, 18},
        {25, 27, 17, 19},
        {28, 30, 20, 22},
        {29, 31, 21, 23},
        {8, 10, 0, 2},
        {9, 11, 1, 3},
        {12, 14, 4, 6},
        {13, 15, 5, 7},
    };

    static constexpr uint8_t blockTableZ16S[8][4] = {
        {24, 26, 8, 10},
        {25, 27, 9, 11},
        {16, 18, 0, 2},
        {17, 19, 1, 3},
        {28, 30, 12, 14},
        {29, 31, 13, 15},
        {20, 22, 4, 6},
        {21, 23, 5, 7},
    };

    static constexpr uint8_t columnTable16[2][16] = {
        {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},
        {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
    };

    inline uint32_t addrPSMCT16Like(uint32_t block,
                                    uint32_t width,
                                    uint32_t x,
                                    uint32_t y,
                                    const uint8_t (&blockTable)[8][4])
    {
        const uint32_t pagesPerRow = (width != 0u) ? width : 1u;
        const uint32_t page = (block >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable[(y >> 3u) & 0x7u][(x >> 4u) & 0x3u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        const uint32_t columnOffset = ((y >> 1u) & 0x3u) * 64u;
        return (page << 13u) + pageOffset + localBlock * 256u + columnOffset +
               static_cast<uint32_t>(columnTable16[y & 0x1u][x & 0x0Fu]) * 2u;
    }

    inline uint32_t addrPSMCT16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16);
    }

    inline uint32_t addrPSMCT16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTable16S);
    }

    inline uint32_t addrPSMZ16(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16);
    }

    inline uint32_t addrPSMZ16S(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        return addrPSMCT16Like(block, width, x, y, blockTableZ16S);
    }

}

#endif

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
// 版本：v2（来源：第 29 轮结论 r_c5f0a34c1f2f41a6/rc_a37b293a1fad4530，4 Neon；按 B1/B2/B3/B4 落地）
// 相对 v1：
//   B1(A5) 深度门收窄：M1/HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)；
//   B2(A6) M1 UAV 不写深度；写 Z 收窄到二期 HW_RT（PS 输出 SV_Depth=float(zv)/16777216.0）；
//   B3     alphaOver128 初值由 tme 误取改为 false，逐顶点判 a>128；
//   B4     A2 tme 早拒保留；dual-source 单 RTV、ATST 整数比较口径保留。
// v1 来源：reply_08（r_38d48eb1817d208b/rc_75565f37b87333d6）+ reply_26（A2，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "runtime/gs/dx11/gs_dx11_eval.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
};

bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental) return psm == GS_PSM_CT32;
    return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
}

bool IsSupportedZPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsSupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsIndexedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
}

uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
{
    if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return fbmsk & 0x80F8F8F8u;
    return fbmsk;
}

GSDx11PageSet EstimateTexPages(const GSTex0Reg &tex0, uint16_t texW, uint16_t texH) noexcept
{
    const uint32_t baseByte = tex0.tbp0 * 256u;
    const uint32_t stridePx = std::max<uint32_t>(static_cast<uint32_t>(tex0.tbw) * 64u, texW);
    const uint32_t totalPx = stridePx * static_cast<uint32_t>(texH);
    uint32_t sizeBytes = totalPx * 4u;
    if (tex0.psm == GS_PSM_T4) sizeBytes = (totalPx + 1u) / 2u;
    else if (tex0.psm == GS_PSM_T8) sizeBytes = totalPx;
    else if (tex0.psm == GS_PSM_CT16 || tex0.psm == GS_PSM_CT16S) sizeBytes = totalPx * 2u;
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept { return {false, r}; }
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    return idx < std::size(kReasonNames) ? kReasonNames[idx] : "UNKNOWN";
}

GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11Bbox box{};
    if (batch.vertexCount < 3u) return box;
    // 【实现待定】核实 gs_frontend 是否已对 GSVertex::x/y 减去 xyoffset
    const auto &v0 = batch.vertices[0];
    const auto &v1 = batch.vertices[1];
    const auto &v2 = batch.vertices[2];
    if (!std::isfinite(v0.x) || !std::isfinite(v0.y) ||
        !std::isfinite(v1.x) || !std::isfinite(v1.y) ||
        !std::isfinite(v2.x) || !std::isfinite(v2.y)) return box;

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.x, v1.x, v2.x}))), sc.x0);
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.x, v1.x, v2.x}))), sc.x1);
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.y, v1.y, v2.y}))), sc.y0);
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.y, v1.y, v2.y}))), sc.y1);
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    return a.valid && b.valid && a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1 || a.hasZ != b.hasZ)
        return false;
    return !a.hasZ || (a.zbp == b.zbp && a.zpsm == b.zpsm);
}

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128) noexcept
{
    GSDx11BlendMapping out{};
    if (!prim.abe)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::One;
        out.destBlend = GSDx11BlendFactor::Zero;
        return out;
    }

    // C==1(Ad)、选择子==3、FIX>0x80、As>128 均强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u) return out;
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    const auto make = [&](GSDx11BlendOp op, GSDx11BlendFactor src, GSDx11BlendFactor dst,
                          float factor, bool dual) noexcept {
        out.supported = true;
        out.blendOp = op;
        out.srcBlend = src;
        out.destBlend = dst;
        out.blendFactor = factor;
        out.dualSource = dual;
        return out;
    };

    const float fixF = static_cast<float>(alpha.fix) / 128.0f;
    const auto srcA = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 要求双源能力
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        return supportsDualSource
                   ? make(GSDx11BlendOp::Add, GSDx11BlendFactor::Src1Alpha, GSDx11BlendFactor::InvSrc1Alpha, 0.0f, true)
                   : out;
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::InvBlendFactor, fixF, false);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    return out;
}

GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept
{
    // 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
    switch (ztst)
    {
    case 0u: return GSDx11ComparisonFunc::Never;
    case 1u: return GSDx11ComparisonFunc::Always;
    case 2u: return GSDx11ComparisonFunc::GreaterEqual;
    case 3u: return GSDx11ComparisonFunc::Greater;
    default: return GSDx11ComparisonFunc::Always; // 非法 ztst 保守回落 Always
    }
}

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU，
    // 避免 TRIANGLELIST 拓扑下把非三角图元当三角发射产生杂散三角形。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4：纹理采样只读副本路径未解锁（enableTextureSample=false）时，带纹理图元早拒并完整
    // 回退 GSCpuBackend，避免采样黑块；下方纹理 PSM/配置/页重叠检查保留为路径放开时的判定。
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    // P1-1：CLUT 索引采样未解锁（enableClutSample=false）时，T8/T4 继续回退 CPU。
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    // agx round5 复核（P0-1）：xyoffset 须在变换层按减号扣减；该扣减未实现前，
    // 非零 xyoffset 图元回退 CPU，避免顶点未平移导致出 NDC / 越界污染。
    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // B1(A5) 深度门收窄：一期 M1 UAV 与二期 HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)，
    // 其余（只读 Z 测试 / ztst=0 / ztst=2,3）一律回退 CPU。
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (!IsSupportedZPsm(gs.zbuf.psm)) return Reject(GSDx11RejectReason::ZPsm);
    if (!gs.zbuf.zmask || test.ztst != 1u)
    {
        return Reject(GSDx11RejectReason::ZWriteOrTest);
    }
    // B2(A6)：M1 UAV 路径不写深度（PS 只写颜色 UAV）。写 Z 仅在二期 HW_RT 开放：
    //   PS 必须输出 SV_Depth = float(zv)/16777216.0；VS bbox 四边形 z 不得取 0.0，
    //   否则整批像素被系统性错拒。整数 Z 归一化 / 反深度翻转在 HW_RT 未完成前，
    //   mapDepthFunc 不套用深度比较。

    if (test.date) return Reject(GSDx11RejectReason::Date);
    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false; // B3：初值不取 tme；逐顶点判 a>128
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        // 待实测风险：TEX1.mmin、HIGHLIGHT(tfx>=2) 归一化、VS 齐次除法
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }

    if (!computePrimBbox(batch).valid) return Reject(GSDx11RejectReason::DegenerateOrCulled);
    if (needDualSource && !ctx.supportsDualSourceBlend) return Reject(GSDx11RejectReason::CapabilityMissing);
    return {true, GSDx11RejectReason::Ok};
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础解析
//       + reply_21（补读同步追加上游别名与新项，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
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

    // ---- 补读同步追加（reply_21）：上游别名 + 新诊断项 ----
    // 别名：PS2X_GS_DX11=1（GS 后端）与 PS2X_DX11=1（present 路径口径，sec_4.2）同义启用 DX11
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

    // v2：DXBC 磁盘缓存（默认 OFF）、Present 回退帧、跳过 VK（仅口径）、环形缓冲容量
    cfg.enableShaderCache = ParseBoolEnv("PS2X_DX11_SHADER_CACHE", false);
    cfg.presentFallback = ParseBoolEnv("PS2X_GS_PRESENT_FALLBACK", true);
    cfg.skipVk = ParseBoolEnv("PS2X_DX11_SKIP_VK", false);
    const uint32_t minRing = 16u * 1024u * 1024u;
    const uint32_t maxRing = 64u * 1024u * 1024u;
    cfg.ringBytes = ParseUintClampedEnv("PS2X_DX11_RING_BYTES", 32u * 1024u * 1024u, minRing, maxRing);

    // round2 增量：新行为默认 ON，env 可回退（旧实现保留在分支里）
    cfg.batchFlushDrain = ParseBoolEnv("PS2X_DX11_BATCH_DRAIN", true);
    cfg.preciseDirtyPages = ParseBoolEnv("PS2X_DX11_PRECISE_PAGES", true);
    // agx round5 复核（P1-4）：回放逐像素验证前合批保守默认关；env 置 1 可显式放开。
    cfg.sameStateBatching = ParseBoolEnv("PS2X_DX11_SAME_STATE_BATCH", false);
    cfg.enableTextureSampling = ParseBoolEnv("PS2X_DX11_TEXTURE_SAMPLE", true);
    cfg.enableClutSample = ParseBoolEnv("PS2X_DX11_CLUT_SAMPLE", false);
    cfg.enableCsm2Clut = ParseBoolEnv("PS2X_DX11_CLUT_CSM2", false);
    // agx round5 复核（P1-2）：混合双源/alpha>128 翻倍尚未真机逐像素实测，
    // 未实测前默认关，保守回退 CPU 混合；env PS2X_DX11_HW_BLEND=1 可显式开启。
    cfg.hwBlendOpen = ParseBoolEnv("PS2X_DX11_HW_BLEND", false);
    cfg.regionPresentPull = ParseBoolEnv("PS2X_DX11_REGION_PULL", true);
    cfg.asyncPull = ParseBoolEnv("PS2X_DX11_ASYNC_PULL", false);
    cfg.statsLogging = ParseBoolEnv("PS2X_DX11_STATS", false);
    // R6-D1：PS2X_DX11_EDGE_COVERAGE，默认 0(false)；显式置 1/true 时启用完整 bbox 四边形与 CPU 同口径重心容差
    cfg.enableEdgeCoverage = ParseBoolEnv("PS2X_DX11_EDGE_COVERAGE", false);
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
}

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp -----
// round5-fix DX11 渲染级逐像素对比自检（独立于 runtime 构建，直构后端）。
// 同一份 4MiB VRAM、同一组 GSBatch，分别喂 GSCpuBackend（参考）与 GSDx11Backend，
// Submit -> Flush -> Present 后逐像素比较帧矩形 CT32 内容。
// R7-8：非零底色预填；同时比对 ReadVram(host) 与 SnapshotVram(snap)；区分 FALLBACK/PASS/DIFF；
//       强制 enableCompare=true（同步回读比对）、asyncPull=false；无任何 GPU 放行时退出码 3。
// R7-4 探针：统计 cpuOnly / dxOnly / bothDiffColor / bothSame 像素数与 cpuOnly、dxOnly bbox，
//       首差异坐标与双方原始 RGBA，用于区分坐标/覆盖偏移与块级 swizzle 地址偏差。
// 用例：A 纯色三角 / B CT32 纹理 / C T8+CLUT / D ABE 混合 / E xyoffset 非零 / F Z 写测。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <climits>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;
// 非零底色（packed 0xAABBGGRR）：0x20,0x40,0x60,0xFF
constexpr uint32_t kBg = 0xFF604020u;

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

GSPresentationRequest MakeRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = GS_PSM_CT32;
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
    uint32_t firstX = UINT32_MAX;
    uint32_t firstY = UINT32_MAX;
    uint32_t firstCpu = 0u;
    uint32_t firstDx = 0u;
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

CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch)
{
    CompareResult res{};
    GSPresentationRequest req = MakeRequest();

    // ---- CPU 参考后端（非零底色预填）----
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.ClearFramebuffer(batch.state.context, kBg);
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    // ---- DX11 后端（强制 enableCompare / 同步路径）----
    std::vector<uint8_t> dxVram(kVramBytes, 0u);
    GSDx11Config dxCfg = LoadGSDx11ConfigFromEnv();
    dxCfg.enableTextureSampling = true;
    dxCfg.enableCompare = true;   // R7-8：回放比对口径，强制同步回读，不走异步
    dxCfg.asyncPull = false;
    // enableClutSample / enableCsm2Clut 保持 env 默认（默认关，保守回退 CPU）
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
            const uint32_t cpuPx = GSMem::ReadCT32(cpuVram.data(), kFbpBlocks, kFbw, x, y);
            const uint32_t dxHost = dxBackend.ReadVram(GS_PSM_CT32, kFbpBlocks, kFbw, x, y);
            const uint32_t dxSnap = GSMem::ReadCT32(snap.data(), kFbpBlocks, kFbw, x, y);
            if (dxHost != dxSnap) ++res.snapMismatch;

            const bool cpuNonBg = cpuPx != kBg;
            const bool dxNonBg = dxHost != kBg;
            if (cpuNonBg && dxNonBg)
            {
                if (cpuPx == dxHost) ++res.bothSame; else ++res.bothDiffColor;
            }
            else if (cpuNonBg && !dxNonBg) res.cpuOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y));
            else if (!cpuNonBg && dxNonBg) res.dxOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y));

            if (cpuPx != dxHost)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x;
                    res.firstY = y;
                    res.firstCpu = cpuPx;
                    res.firstDx = dxHost;
                }
            }
        }
    }

    std::printf("[dx11-compare] %s: dxActive=%d lost=%d accepted=%llu fallback=%llu diff=%llu/%llu",
                tag, res.dxActive ? 1 : 0, res.dxLost ? 1 : 0,
                static_cast<unsigned long long>(res.accepted),
                static_cast<unsigned long long>(res.fallback),
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u)
        std::printf(" firstDiff=(%u,%u) cpu=0x%08X dx=0x%08X", res.firstX, res.firstY,
                    res.firstCpu, res.firstDx);
    std::printf(" | cpuOnly=%u dxOnly=%u bothDiffColor=%llu bothSame=%llu snapMismatch=%llu",
                res.cpuOnly.count, res.dxOnly.count,
                static_cast<unsigned long long>(res.bothDiffColor),
                static_cast<unsigned long long>(res.bothSame),
                static_cast<unsigned long long>(res.snapMismatch));
    if (res.dxOnly.count > 0u)
        std::printf(" dxOnlyBbox=[%d,%d..%d,%d]", res.dxOnly.minX, res.dxOnly.minY, res.dxOnly.maxX, res.dxOnly.maxY);
    if (res.cpuOnly.count > 0u)
        std::printf(" cpuOnlyBbox=[%d,%d..%d,%d]", res.cpuOnly.minX, res.cpuOnly.minY, res.cpuOnly.maxX, res.cpuOnly.maxY);
    std::printf(" -> %s\n", res.diff == 0u ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

// Case B：CT32 纹理三角（tme=1，简单 UV）。
GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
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

// Case C：T8 索引纹理 + CLUT（tme=1，psm=T8；CLUT 采样默认关时 DX11 回退 CPU）。
GSPrimitiveBatch MakeClutBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.cbp = 0u;
    gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u;
    gs.tex0.cld = 1u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    b.state.texclut.cbw = 4u;
    b.state.texclut.cou = 0u;
    b.state.texclut.cov = 0u;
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

// Case D：ABE 混合（CS*As + Cd，alpha a=0,b=2,c=0,d=2 -> AdditiveSrcAlpha）。
GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i) b.vertices[i].a = 200u;
    return b;
}

// Case E：非零 xyoffset（12.4 定点，16 = 1.0 像素）。
GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}

// Case F：Z 写测（zmask=0 禁写 Z；ATE/ZTE 仍开，深度只读测试）。
GSPrimitiveBatch MakeZWriteBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zmask = false;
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

    const uint64_t gpuAccepted = a.accepted + b.accepted + c.accepted + d.accepted + e.accepted + f.accepted;
    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) &&
                         (d.diff == 0u) && (e.diff == 0u) && (f.diff == 0u);

    std::printf("[dx11-compare] STATUS: %s gpuAccepted=%llu\n", allPass ? "PASS" : "DIFF",
                static_cast<unsigned long long>(gpuAccepted));
    std::fflush(stdout);
    if (gpuAccepted == 0u) return 3;   // R7-8：没有任何 GPU 放行，自检不能当通过证据
    return allPass ? 0 : 4;
}

----- END FILE -----


## 要回答的问题（逐条给结论 + 代码）

### ① 非索引 CT32 纹理镜像布局差异表与修复补丁
- 非索引 CT32 纹理在 PS2 VRAM 内的镜像布局（8×8 块内 64 像素列序、块间排布、tbw 行跨度、行列翻转关系）与 CPU 采样函数（`GSMem::ReadTexture` / `PixelStorageTraits<C32>::Read`，`ps2_gs_memory.cpp` 45–51、130–140、223–229）逐块映射表。
- 指出现状错位在哪一步：上传侧（hostVram → gpuBuf_/texBuf_ 镜像）与采样侧（PS `g_texTex` 采样、`SampleTex` 111–116）各自的问题；给出上传侧补丁与采样侧补丁，说明选哪一侧对齐、理由（能否在 C++ 侧经 GSMem 解 swizzle 后再上传 HLSL 不重复发明寻址）。
- 门控开关 **`PS2X_DX11_TEX_MIRROR_LAYOUT`，默认 0**；关时沿用现状上传/采样，旧行为零改动。

### ② CT16 / CT16S / Z32 swizzle 地址函数移植
- 现状 HLSL 仅有 `AddrC32Swizzle`（`gs_uav_common.hlsl` 227–245）；缺 CT16/CT16S/Z32 地址函数。参照 CPU 表：
  - `BlockTableC16`（`ps2_gs_memory.cpp` 61–71）、`BlockTableC16S`（73–83）、`BlockTableZ32`（53–59）、`ColumnTable32`（130–140，Z32 与 C32 共享）、`ColumnTable16`（142–152）；
  - 头文件 `ps2_gs_psmct16.h` 的 `addrPSMCT16Like`（58–72）给出 16 位页/块/列换算口径，注意 16 位页几何为 64×64 像素、块 16×8。
- 给出完整 HLSL：`AddrC16Swizzle` / `AddrC16SSwizzle` / `AddrZ32Swizzle`（块序表、列序表、页/行/列号换算、字节地址掩码 0x3FFFFF）；说明按 16 位单元还是 32 位字实现、回写打包顺序如何对应 `WriteVram16Atomic`（高低半字）。
- 调用点：PS 颜色写回（`psMain` 216–250）、Z 写回（252–257）；若存在 CS 或路径同步点一并列出；C++ 侧 `ComputePixelOffset`/`ReadVram`/`WriteVram`（`gs_dx11_vram.cpp` 506–583）如涉及 swizzle 也给补丁。
- 门控开关 **`PS2X_DX11_SWIZZLE_C16`** 与 **`PS2X_DX11_SWIZZLE_Z32`**，默认 0；关时走现状 `AddrLinearBytes` 占位口径。

### ③ 自检扩展用例
- 说明 `dx11_compare_selfcheck.cpp` 如何补 CT16 / CT16S / Z32 用例（batch 构造、PSM 选择、fbmsk 掩码口径、比对方式）；并把"边覆盖差（cpuOnly/dxOnly）"与"颜色差（bothDiffColor）"拆成两个可分别计数的指标，日志字段怎么加（现状 175–182 行口径）。

### ④ Oracle 与准入现状核对
- CPU 端可作逐位对照的函数/文件清单；CT16/CT16S/Z32 在准入白名单与 fbmsk 掩码口径（`gs_dx11_eval.cpp` 29、32–35、41、69）的现状说明，哪些组合当前即便准入也会地址错位。

## 交付格式

- 先结论（定位到哪个失败点 / 裁决），再代码；代码内关键行加中文注释说明原理。
- 给完整文件时逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，语言标注 `cpp`/`h`/`hlsl`；给函数级补丁时标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不省略 include、成员声明、常量与注释。
- 每条补丁必须能对照现有接口签名落地；新配置项给字段定义、env 名、默认值；所有新行为默认关；不得引入游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸的特化捷径。

生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 设计 V2 顶点着色器布局并配置状态键合批逻辑
[Agent 状态] 设计 48B/80B 顶点常量缓冲布局
[Agent 状态] 实现状态键全集比较与哈希函数
[Agent 状态] 挂载 BatcherV2 成员并编写提交路径
[Agent 状态] 集成 R6-D1/Q1/Q2 修复并保留配置开关
[思考] 编写用于渲染管线的C++与HLSL源代码
模型输出:
### 总裁决与核心结论

Round5 Q4 暴露的 6 项硬冲突中，**根因是 V2 48B 顶点 / 80B 常量缓冲与现状 V1 `gs_uav_{vs,ps}.hlsl`（56B `VsInputCpu` + 416B `GsDrawCbCpu`）强耦合**。本轮落地策略为**着色器层彻底隔离 + 状态键全量闭环 + 默认全关零改动旧路径**：

1. **布局与着色器隔离**：新建独立 V2 着色器族 `gs_v2_common.hlsl` / `gs_v2_vs.hlsl` / `gs_v2_ps.hlsl`，匹配 **48B `GSDx11BatchVertexV2`** + **80B `GSDx11BatchCbV2` (`b0`)** + **64B `GSDx11TexSampleCbV2` (`b1`)**，与 V1 56B/416B 管线完全共存、按 `config_.useBatcherV2` 分派，消除 InputLayout 错位与 `t0/t1/t2` 槽位冲突（R2-34）。
2. **状态键与防跨 CLUT 闭环**：`GSDx11BatchKey` 补齐 R2-30 全部字段（含 R6-4 64-bit `dimx`、`tex1Pack` 掩码、`clutSlot`、`drawClutEpoch`、`vramWriteEpoch`），新增 `keyComplete` 哨兵位——任一关键状态缺失时 `operator==` 恒返 `false` 强制保守拆批。
3. **提交路径与 HD 4400 实例化裁决**：UAV 软路径默认走**独立三角 VB `Draw(3*N, startVertex)`**（比实例化盒减少约 50% 像素过绘，契合 DDR3-1333 UMA）；纯 Sprite 批可选 4 顶点静态 IB `DrawIndexed(6*N)`；实例化盒（`useBatcherV2UavInst` 默认 0）明确规避 **D3D11 `SV_InstanceID` 不加 `StartInstanceLocation`** 的语义坑，改由 `g_flags.w` 传递 `baseInstanceOffset` 并传 `StartInstanceLocation=0`。
4. **既有修复零回退**：显式保留 R6-1（`fbp << 5u` / `zbp << 5u` 块单位换算）、Q1（粘性 `OnDeviceLost` + 有序 CPU 回放）、Q2（`EnsureCsm2ForDraw` / `Csm1Slot` / `InvalidateVramCache`）、`nullSrvs[4]={}` 4 元素数组解绑、以及 `pagesPerRow = max(1u, ...)`（修 `tbw < 2` 回绕）。所有 V2 开关默认 `0`，旧 `FlushPending()` 路径逐字零改动。

---

### ① 48B / 80B 对齐布局设计 & V2 着色器

#### 1.1 48B 顶点布局 `GSDx11BatchVertexV2`（对齐 16B，映射现有 40B `GsHwVertex` / 56B `VsInputCpu`）

| 字段 | C++ 类型 | 偏移 (B) | 大小 (B) | DXGI_FORMAT / HLSL 语义 | 用途与旧布局映射 |
| :--- | :--- | :---: | :---: | :--- | :--- |
| `pos[2]` | `float[2]` | 0 | 8 | `R32G32_FLOAT` / `POSITION` | GS 屏幕坐标 `(x, y)` ← `VsInputCpu::pos` |
| `zDs[2]` | `float[2]` | 8 | 8 | `R32G32_FLOAT` / `TEXCOORD0` | 双单精度 Z `(hi, lo)`（48-bit 尾数，免 fp64）← `VsInputCpu::zDs`（替代 CB `vZBits`） |
| `colorRgba` | `uint32_t` | 16 | 4 | `R8G8B8A8_UNORM` / `COLOR0` | 打包 `R\|G<<8\|B<<16\|A<<24` ← `VsInputCpu::color[4]`（16B→4B；`IIP=0` 时 CPU 预广播 `v2` 色到 3 顶点，消除 D3D11 leading-vertex 差异） |
| `fog` | `float` | 20 | 4 | `R32_FLOAT` / `TEXCOORD1` | 雾化系数 `0..255` ← `VsInputCpu::fog` |
| `st[2]` | `float[2]` | 24 | 8 | `R32G32_FLOAT` / `TEXCOORD2` | 透视纹理坐标 `(s, t)` ← `VsInputCpu::tex` |
| `q` | `float` | 32 | 4 | `R32_FLOAT` / `TEXCOORD3` | 齐次坐标 `q` ← `VsInputCpu::q` |
| `primFlags` | `uint32_t` | 36 | 4 | `R32_UINT` / `TEXCOORD4` | 图元辅助标记（兼 8B 对齐填充） |
| `uv[2]` | `float[2]` | 40 | 8 | `R32G32_FLOAT` / `TEXCOORD5` | 非透视纹理坐标 `(u, v)`（12.4 原始值，PS `/16.0`）← `VsInputCpu::uv[2]` |

#### 1.2 80B 批常量缓冲 `GSDx11BatchCbV2`（`b0`）与 64B 纹理常量缓冲 `GSDx11TexSampleCbV2`（`b1`）

| 寄存器 / 缓冲 | 字段 | 偏移 (B) | 大小 (B) | 用途与旧 416B `GsDrawCbCpu` 映射 |
| :--- | :--- | :---: | :---: | :--- |
| `b0` (`80B`) | `fbInfo[4]` | 0 | 16 | `x=fbp<<5`（块号，R6-1）, `y=fbw`, `z=fbPsm`, `w=fbmsk` ← `GsDrawCbCpu::fbInfo` |
| `b0` (`80B`) | `zInfo[4]` | 16 | 16 | `x=zbp<<5`（块号，R6-1）, `y=zPsm`, `z=ztst`, `w=zmask(0写/1禁写)` ← `GsDrawCbCpu::zInfo` |
| `b0` (`80B`) | `scissor[4]` | 32 | 16 | `x0, y0, x1, y1` ← `GsDrawCbCpu::scissor` |
| `b0` (`80B`) | `alphaState[4]` | 48 | 16 | `x=a\|b<<2\|c<<4\|d<<6`, `y=fix`, `z=ta0\|ta1<<8`, `w=tcc\|(tfx<<8)` ← `GsDrawCbCpu::alphaState` + `texInfo.w` |
| `b0` (`80B`) | `flags[4]` | 64 | 16 | `x=V2_FLAG_*`, `y=clutSlot`, `z=CLUT_FLAG_*`, `w=baseInstanceOffset` ← `GsDrawCbCpu::flags` |
| `b1` (`64B`) | `texInfo[4]` | 0 | 16 | `x=tbp0`(块号), `y=tbw`, `z=texPsm`, `w=texFlags` ← `GsDrawCbCpu::texInfo` |
| `b1` (`64B`) | `texSize[4]` | 16 | 16 | `x=texW`, `y=texH`, `z=tw`, `w=th` ← `GsDrawCbCpu::texSize` |
| `b1` (`64B`) | `texClut[4]` | 32 | 16 | `x=cbp`, `y=cpsm`, `z=cou`, `w=csa` ← `GsDrawCbCpu::texClut` |
| `b1` (`64B`) | `texClamp[4]` | 48 | 16 | `x=wms\|wmt<<2`, `y=minu\|maxu<<16`, `z=minv\|maxv<<16`, `w=tex1.mmin` ← `GsDrawCbCpu::texClamp` |

#### 1.3 SRV / UAV 槽位隔离表（避免 R2-34 冲突）

| 槽位 | V1 (`gs_uav_ps.hlsl`) | V2 (`gs_v2_ps.hlsl` / `gs_v2_vs.hlsl`) | 隔离保障 |
| :--- | :--- | :--- | :--- |
| `b0` / `b1` | `b0=GsDrawCB(416B)` / 无 | `b0=GsV2BatchCB(80B)` / `b1=GsV2TexSampleCB(64B)` | 独立 CB 环，互不复用 |
| `u0` | `g_vram` (`RWStructuredBuffer<uint>`) | `g_vram` (`RWStructuredBuffer<uint>`) | 每次 Draw 后 `UnbindUav()` |
| `t0` | `g_clutTex` (`Texture2D<uint>` 512×slots) | `g_v2ClutTex` (`Texture2D<uint>` 512×slots) | 复用 `clutState_->ClutSrv()`，布局一致 |
| `t1` | `g_texTex` (`Texture2D` RGBA8) | `g_v2VramRead` (`StructuredBuffer<uint>` 4MiB 镜像) | 仅 V2 Shader 绑定；Draw 后 4 槽清零 |
| `t2` | `g_idxTex` (`Texture2D<uint>` R8_UINT) | `g_v2IdxTex` (`Texture2D<uint>` R8_UINT，可选回退) | 同类型兼容 |
| `t3` | 未使用 | `g_v2InstBuf` (`StructuredBuffer<GsV2UavInstance>`) | 仅 `useBatcherV2UavInst=1` 绑定 |

#### 1.4 FL11_1 / HD 4400 布局限制与退回 56B/416B 判据
- FL11_1 要求 cbuffer 为 16B 倍数（80B、64B 均合法），VB 步长 48B 亦为 16B 倍数且远低于 2048B 上限，无硬布局限制。
- **退回复用现状 56B/416B 布局的判据**：① `GSDx11Shaders::InitializeV2()` 编译或 `CreateInputLayout` 失败；② `batcherV2_->Initialize()` 缓冲创建失败；③ 需要 V1 `FLAG_EDGE_COVERAGE` 1e-4 重心容差逐像素对标（V2 独立三角 VB 走 D3D11 硬件 top-left 光栅规则）。任一触发时将 `batcherV2Ready_ = false`，自动静默回落旧 `pending_` + 56B/416B 路径，不触发 `OnDeviceLost`。

#### 1.5 新建 V2 着色器完整文件

=== FILE: src/lib/gs/dx11/shaders/gs_v2_common.hlsl ===
```hlsl
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_common.hlsl
// Target: SM5.0 (vs_5_0 / ps_5_0), FL11_0/11_1 (HD 4400 兼容：零 fp64、零 ROV)
// V2 独立公共头：48B 顶点 + 80B b0 + 64B b1 + t0..t3/u0 隔离槽位

static const uint V2_PSM_CT32  = 0u;
static const uint V2_PSM_CT24  = 1u;
static const uint V2_PSM_CT16  = 2u;
static const uint V2_PSM_CT16S = 10u;
static const uint V2_PSM_T8    = 19u;
static const uint V2_PSM_T4    = 20u;
static const uint V2_PSM_T8H   = 27u;
static const uint V2_PSM_T4HL  = 36u;
static const uint V2_PSM_T4HH  = 44u;
static const uint V2_PSM_Z32   = 48u;
static const uint V2_PSM_Z24   = 49u;
static const uint V2_PSM_Z16   = 50u;
static const uint V2_PSM_Z16S  = 58u;

static const uint V2_VRAM_BYTES     = 4194304u; // 4 MiB PS2 GS VRAM
static const uint V2_VRAM_WORD_MASK = 1048575u; // (4 MiB / 4) - 1

// g_v2Flags.x 位定义（与 C++ GSDx11BatchCbV2::flags[0] 逐位一致）
static const uint V2_FLAG_ABE           = 1u << 0u;
static const uint V2_FLAG_IIP           = 1u << 1u;
static const uint V2_FLAG_TME           = 1u << 2u;
static const uint V2_FLAG_FGE           = 1u << 3u;
static const uint V2_FLAG_AEM           = 1u << 4u;
static const uint V2_FLAG_LINEAR        = 1u << 5u;
static const uint V2_FLAG_FST           = 1u << 6u;
static const uint V2_FLAG_EDGE_COVERAGE = 1u << 7u;
static const uint V2_FLAG_TEX_SWIZZLE   = 1u << 8u;
static const uint V2_FLAG_SWIZZLE_C16   = 1u << 9u;
static const uint V2_FLAG_SWIZZLE_Z32   = 1u << 10u;

// g_v2Flags.z 子标志
static const uint V2_CLUT_CSM2       = 1u << 0u;
static const uint V2_CLUT_USE_IDXTEX = 1u << 1u;

// 80B 严格 16B 对齐批常量缓冲（b0）
cbuffer GsV2BatchCB : register(b0)
{
    uint4 g_v2FbInfo;     // x=fbpBlocks(fbp<<5), y=fbw(64px), z=fbPsm, w=fbmsk
    uint4 g_v2ZInfo;      // x=zbpBlocks(zbp<<5), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4 g_v2Scissor;    // x=x0, y=y0, z=x1, w=y1
    uint4 g_v2AlphaState; // x=a|b<<2|c<<4|d<<6, y=fix, z=ta0|ta1<<8, w=tcc|(tfx<<8)
    uint4 g_v2Flags;      // x=V2_FLAG_*, y=clutSlot, z=V2_CLUT_*, w=baseInstanceOffset
};

// 64B 严格 16B 对齐纹理常量缓冲（b1）
cbuffer GsV2TexSampleCB : register(b1)
{
    uint4 g_v2TexInfo;    // x=tbp0Blocks, y=tbw, z=texPsm, w=texFlags
    uint4 g_v2TexSize;    // x=texW, y=texH, z=tw, w=th
    uint4 g_v2TexClut;    // x=cbp, y=cpsm, z=cou, w=csa
    uint4 g_v2TexClamp;   // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
};

// UAV 实例化盒数据结构（208B，16B 对齐，仅 useBatcherV2UavInst=1 使用）
struct GsV2UavInstance
{
    uint4  bbox;          // minX, minY, maxX, maxY
    float4 vPos[3];       // xy=屏幕坐标, z=q, w=fog
    float4 vCol[3];       // rgba (0..255)
    float4 vTex[3];       // xy=st, zw=uv
    float4 vZDs[3];       // xy=zDs(hi,lo), zw=0
};

RWStructuredBuffer<uint>            g_v2Vram     : register(u0);
Texture2D<uint>                     g_v2ClutTex  : register(t0); // 512 x clutSlots R32_UINT
StructuredBuffer<uint>              g_v2VramRead : register(t1); // 4 MiB 只读 VRAM 镜像
Texture2D<uint>                     g_v2IdxTex   : register(t2); // 可选 R8_UINT 索引纹理回退
StructuredBuffer<GsV2UavInstance>   g_v2InstBuf  : register(t3); // 实例化盒缓冲

// 48B 顶点输入（与 C++ GSDx11BatchVertexV2 逐字节一致）
struct VsV2Input
{
    float2 pos       : POSITION;
    float2 zDs       : TEXCOORD0;
    float4 color     : COLOR0;     // R8G8B8A8_UNORM -> 0..1
    float  fog       : TEXCOORD1;
    float2 st        : TEXCOORD2;
    float  q         : TEXCOORD3;
    uint   primFlags : TEXCOORD4;
    float2 uv        : TEXCOORD5;
};

struct PsV2Input
{
    float4 position  : SV_Position;
    float4 color     : COLOR0;     // 0..255（VS 侧乘 255，减少 PS 乘法）
    float2 st        : TEXCOORD0;
    float  q         : TEXCOORD1;
    noperspective float2 uv : TEXCOORD2; // FST 非透视插值
    float  fog       : TEXCOORD3;
    float2 zDs       : TEXCOORD4;
};

struct PsV2InstInput
{
    float4 position        : SV_Position;
    nointerpolation uint instIdx : TEXCOORD0; // 绝对实例索引 = baseInstanceOffset + SV_InstanceID
};

// --- PSM 与打包辅助 ---
bool V2IsPsm16(uint psm)
{
    return psm == V2_PSM_CT16 || psm == V2_PSM_CT16S || psm == V2_PSM_Z16 || psm == V2_PSM_Z16S;
}

bool V2IsIndexedPsm(uint psm)
{
    return psm == V2_PSM_T8 || psm == V2_PSM_T4 || psm == V2_PSM_T8H ||
           psm == V2_PSM_T4HL || psm == V2_PSM_T4HH;
}

bool V2IsT4Family(uint psm)
{
    return psm == V2_PSM_T4 || psm == V2_PSM_T4HL || psm == V2_PSM_T4HH;
}

uint V2PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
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

uint4 V2UnpackPsmColor(uint raw, uint psm)
{
    if (psm == V2_PSM_CT16 || psm == V2_PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u
                     ? ((g_v2AlphaState.z >> 8u) & 0xFFu)
                     : (g_v2AlphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == V2_PSM_CT24) ? (g_v2AlphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

// --- PS2 GSMem Swizzle 表（与 ps2_gs_memory.cpp / ps2_gs_psm*.h 逐 bit 对齐） ---
static const uint kV2BlockC32[4][8] = {
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
static const uint kV2BlockZ32[4][8] = {
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
};
static const uint kV2Col32[8][8] = {
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};
static const uint kV2BlockC16[8][4] = {
    {  0u,  2u,  8u, 10u }, {  1u,  3u,  9u, 11u },
    {  4u,  6u, 12u, 14u }, {  5u,  7u, 13u, 15u },
    { 16u, 18u, 24u, 26u }, { 17u, 19u, 25u, 27u },
    { 20u, 22u, 28u, 30u }, { 21u, 23u, 29u, 31u }
};
static const uint kV2BlockC16S[8][4] = {
    {  0u,  2u, 16u, 18u }, {  1u,  3u, 17u, 19u },
    {  8u, 10u, 24u, 26u }, {  9u, 11u, 25u, 27u },
    {  4u,  6u, 20u, 22u }, {  5u,  7u, 21u, 23u },
    { 12u, 14u, 28u, 30u }, { 13u, 15u, 29u, 31u }
};
static const uint kV2Col16[2][16] = {
    { 0u, 2u, 8u, 10u, 16u, 18u, 24u, 26u, 1u, 3u, 9u, 11u, 17u, 19u, 25u, 27u },
    { 4u, 6u, 12u, 14u, 20u, 22u, 28u, 30u, 5u, 7u, 13u, 15u, 21u, 23u, 29u, 31u }
};

uint V2AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & (V2_VRAM_BYTES - 1u);
}

// 32-bit 颜色/深度 swizzle（显式 pagesPerRow = max(1u, bw64)）
uint V2Addr32Swizzle(uint baseBlocks, uint bw64, uint x, uint y, bool isDepth)
WebChannel 会话已建立并关闭 (SID=C2r49a...h-rQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_a4a6a1cec7e9bbe3 requestId=r_3ef9eda5dccba5a6 responseId=rc_6b44ed2cfb72cdbb
生成遥测: 出 5.0K tok · 解码 77.6 t/s (峰值 631) · 端到端 25.3 t/s · 首字 83.7s · 总 198.0s

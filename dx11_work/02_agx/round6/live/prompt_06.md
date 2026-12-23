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


# Q6（R6-D6）Batcher V2：先建对齐 48B/80B 新着色器，再按状态键修 batcher

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 本工程**未见独立 batcher 文件**（`src/lib/gs/dx11/` 下无 `*batcher*`）；合批逻辑在 `gs_dx11_backend.cpp` / `gs_dx11_eval.cpp` 内。现状 RING 顶点结构 40B（`sizeof(GsHwVertex)=40`，对齐量改 16B，见 `gs_dx11_ring.h`）。
- round5 Q4 定稿裁决（参考回执 `reply_04_04b.md`）：V2 不可原样合入，硬冲突包括——
  1. VB 48B / CB 80B 与现有着色器 56B `VsInputCpu` + 416B `GsDrawCbCpu` 失配（InputLayout 错位/全黑/崩溃）；
  2. 状态键漏 `clutSlot`、用 `clutMemoEpoch_` 代 `drawClutEpoch`，违反禁跨 CLUT 合批；
  3. 槽位冲突：现状 t0=CLUT/t1=Tex/t2=IdxTex，V2 tex_sample 用 t0=vramRead/t1=CLUT/b1=TexSampleCB，须着色器层隔离；
  4. `nullSrv` 单指针 + NumViews=4 栈越界；
  5. HLSL `tbw<2` 寻址未对齐 `pagesPerRow=max(1,...)`；
  6. 现有 UAV 软路径：STRIP/FAN/SPRITE→LIST 展开；独立三角 VB `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`。
- 合批目标（R2-29）：`avgBatch 1.044 → 15~50+`，Draw 33k → 1,000–2,000；HW_RT 路径由 ROP/Early-Z 保序，不必按 bbox 拆批。
- 状态键完整性（R2-30）：fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子/tex 配置；本轮核对当前 eval 上下文哪些能取到。
- 目标硬件：HD4400（FL11_1）；实例化 `DrawInstanced` + StartInstanceLocation 在该级 GPU/驱动的可用性与已知坑要明确。
- 依赖前提：R6-D1/D2 覆盖与颜色正确先达标；本补丁所有新路径默认关，旧 `FlushPending`/现有提交路径零改动。

## 要回答的问题（逐条先结论后完整代码，补丁可对照现有签名落地）

### ① 48B / 80B 对齐布局设计
- 两种对齐布局分别容纳哪些顶点/实例字段？与现有 40B `GsHwVertex`、56B `VsInputCpu`、416B `GsDrawCbCpu` 如何映射？给出字段表（类型/偏移/对齐/用途）。
- 新建 v2 VS/PS（HLSL 完整文件）：顶点输入布局、常量缓冲布局、SRV/UAV 槽位分配（与现状 t0/t1/t2 隔离，避免 R2-34 槽位冲突）；v2 着色器与现有着色器共存，按开关分派。
- 若 48B/80B 在 FL11_1 上有布局限制，说明退回复用现状 56B/416B 布局的判据与做法。

### ② 状态键（BatchKey）全集与取值落点
- 按 R2-30 列全状态键清单：fbp/fbw/psm/scissor(xyoffset)/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子(ta0/ta1/aem)/tex 配置(tbp0/tbw/psm/tw/th/tcc/tfx/clut 槽位/clutEpoch)；逐项标注在当前 eval/backend 结构里的取值来源与类型。
- 给出 BatchKey 结构（位打包/比较哈希）、相等判定、哈希函数完整实现；`clutSlot`/`drawClutEpoch` 必须入键，杜绝跨 CLUT 误合批；key 缺字段时保守拆批。
- 同态批拆分：状态变化、CLUT 切换、纹理页切换、bbox 冲突时的拆批规则；tile 位图或现状全对 bbox 的取舍。

### ③ batcher 槽位分配与提交路径
- V2 后端成员挂载点（`gs_dx11_backend.h/.cpp`）：batcher 对象、VB/IB/CB、实例化静态 IB；开关 `useBatcherV2` / `useBatcherV2SpriteIb` / `useBatcherV2UavInst` 默认 0。
- UAV 软路径三条提交方式的完整落点：STRIP/FAN/SPRITE→LIST 展开、独立三角 VB `Draw(3*N)`、实例化盒静态 IB + `DrawIndexedInstanced`（StartInstanceLocation 用法）；冲突拆批兜底。
- FL11_1/HD4400 实例化可用性核对：`DrawInstanced`/`DrawIndexedInstanced`/`StartInstanceLocation` 是否支持；不支持时回退到非实例化路径的判据。

### ④ 与既有修复的兼容（不得回退）
- 显式保留并接入：R6-1 单位换算、Q1 设备丢失处理、Q2 CLUT 校验与 `InvalidateVramCache`、`nullSrvs[4]={}` 栈越界修复、`tbw<2` 页宽对齐。
- 新 config 字段定义、env 名、默认值、读取落点（`gs_dx11_config.cpp`/`.h`）；开关=0 走旧提交路径，旧行为零改动。

### ⑤ 验收与风险
- 验收口径：avgBatch/Draw 次数目标区间（15~50+、1k–2k）为待实测，不预设数字；跨 CLUT 不误合批、状态键不全时拆批、HD4400 无 TDR/DeviceLost；WARP + HD4400 双端退出码 0。
- 风险：布局/槽位错位致 SLOTID 恒 0；状态键不全致整批颜色/混合串扰；实例化在弱驱动回退。列出回退判据。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`hlsl`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留能力探测与旧路径回退。

## 现状源码与参考回执 FILE 块


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_vram.h"
#include "gs_dx11_clut_state.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace
{
struct VsInputCpu
{
    float pos[2];
    float color[4];
    float tex[2];
    float q;
    uint32_t uv[2];
    float fog;
    float zDs[2];
};
static_assert(sizeof(VsInputCpu) == 56u, "VsInputCpu must match HLSL VsInput");

struct alignas(16) GsDrawCbCpu
{
    uint32_t fbInfo[4];
    uint32_t zInfo[4];
    uint32_t scissor[4];
    uint32_t texInfo[4];
    uint32_t texSize[4];
    uint32_t texClut[4];
    uint32_t texClamp[4];
    uint32_t alphaState[4];
    uint32_t flags[4];
    uint32_t bbox[4];
    uint32_t mask[4][4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    uint32_t vZBits[3][4];
};
static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");

bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。

// P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
{
    GSDx11PageSet out{};
    if (regs == nullptr) return out;
    for (int slot = 0; slot < 2; ++slot)
    {
        const uint64_t dispfb = slot == 0 ? regs->dispfb1 : regs->dispfb2;
        const uint64_t display = slot == 0 ? regs->display1 : regs->display2;
        const uint32_t fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        const uint32_t fbw = static_cast<uint32_t>((dispfb >> 9) & 0x3Fu);
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        if (fbw == 0u) continue;
        const uint32_t dw = static_cast<uint32_t>((display >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display >> 23) & 0x0Fu);
        const uint32_t width = (dw + 1u) / (magh + 1u);
        const uint32_t height = dh + 1u;
        const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
        for (uint32_t y = 0u; y < height && y < 1024u; ++y)
        {
            for (uint32_t x = 0u; x < width && x < 2048u; ++x)
            {
                uint32_t byteOff;
                if (offset != nullptr)
                    byteOff = offset(fbp, fbw, x, y);
                else
                    byteOff = fbp * 256u + y * fbw * 64u * 4u + x * 4u;
                out.set(GSDx11PageSet::pageOfOffset(byteOff));
            }
        }
    }
    return out;
}

// R2-3：合批状态签名。连续图元该签名一致才合并进一次 Draw；任一 OM/纹理/混合状态
// 不同即拆批（避免把两套 OM 状态混在一次 Draw 里）。
// round2-fix P1-3：字段表与 FillCbFromBatch 实际打入 CB 的字段对齐，避免两份口径漂移。
struct DrawStateSig
{
    // 帧缓冲 / 深度目标
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    // 纹理基址/尺寸/CLUT 族
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
    // 纹理寻址 clamp
    uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
    // texa / tex1
    uint32_t texaPack = 0;  // ta0|(ta1<<8)
    uint32_t tex1Mmin = 0;
    // 混合 / prim 标志
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
    uint64_t dimx = 0;     // round6 R6-4：DIMX 完整 64 位（16 个 4-bit 槽），不再截断为 32 位
    uint32_t ctxt = 0;
    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.texClutCbw = batch.state.texclut.cbw;
    s.texClutCov = batch.state.texclut.cov;
    s.clutSlot = clutSlot;
    s.clutEpoch = clutEpoch;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                       ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    // round3 B4：补齐漏键字段
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    // round6 R6-4：mxl/l/k 显式掩码，避免上游脏高位污染相邻位；mmin 已单独存 tex1Mmin 入键比较。
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                  (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                  (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = batch.state.dimx;
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex, bool enableEdgeCoverage,
                     bool enableTexMirrorLayout, bool enableSwizzleC16, bool enableSwizzleZ32) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    // R6-D1/D2/D3：bit7=EDGE_COVERAGE、bit8=TEX_MIRROR_LAYOUT、bit9=SWIZZLE_C16、bit10=SWIZZLE_Z32；
    // 不改变 sizeof(GsDrawCbCpu)==416u，所有新位默认 0（旧路径零改动）
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (enableEdgeCoverage ? 128u : 0u) |
                  (enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

void FillVertsFromBatch(VsInputCpu *verts, const GSPrimitiveBatch &b) noexcept
{
    // P0-2：TRIANGLELIST 拓扑，每图元 3 顶点（v0,v1,v2），图元间不插入连接点。
    for (uint32_t k = 0u; k < 3u; ++k)
    {
        const auto &sv = b.vertices[k];
        verts[k] = VsInputCpu{{sv.x, sv.y}, {float(sv.r), float(sv.g), float(sv.b), float(sv.a)},
                              {sv.s, sv.t}, sv.q, {sv.u, sv.v}, float(sv.fog), {float(sv.z), 0.0f}};
    }
}
} // namespace

GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
    : config_(config), cpu_(std::make_unique<GSCpuBackend>())
{
    lastError_[0] = '\0';
}

GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

void GSDx11Backend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (cpu_) cpu_->SetRasterThreads(participants);
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        return false;
    }
    vram_->SetSwizzleFlags(config_.enableSwizzleC16, config_.enableSwizzleZ32);
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!cpu_) cpu_ = std::make_unique<GSCpuBackend>();
    cpu_->SetAsync(config_.enableCpuAsync);
    if (displayRegs_ != nullptr) cpu_->SetDisplayRegisters(displayRegs_);
    cpu_->Initialize(vram, vramSize);

    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    deviceLost_ = false;

    if (TryInitializeDevice(vram, vramSize))
    {
        dxReady_ = true;
    }
    else
    {
        dxReady_ = false;
        if (constRing_) constRing_->Shutdown();
        if (vertexRing_) vertexRing_->Shutdown();
        if (shaders_) shaders_->Shutdown();
        if (vram_) vram_->Shutdown();
        if (device_) device_->Shutdown();
    }
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        return;
    }

    uint32_t drawClutSlot = clutSlotCursor_;
    uint32_t drawClutEpoch = clutEpoch_;

    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        bool clutOk = (clutState_ && clutState_->Ready());
        if (clutOk && gs.tex0.csm != 0u)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CSM2 预检回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit csm2 precheck device lost");
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        else if (clutOk && gs.tex0.csm == 0u)
        {
            // R7-3：CSM1 绑定取 CLUT 模块自跟踪的 CSM1 槽/代次，不沿用可能被 CSM2 污染的游标。
            drawClutSlot = clutState_->Csm1Slot();
            drawClutEpoch = clutState_->Csm1Epoch();
            clutSlotCursor_ = drawClutSlot;
            clutEpoch_ = drawClutEpoch;
        }
        if (clutOk)
        {
            // R7-7：索引纹理读取前，若存在在途异步槽，先排干避免读到未回收旧 hostVram_。
            if (vram_ && vram_->HasInFlightPull())
            {
                FlushPending();
                vram_->PullGpu();
                if (device_ && !device_->Ready()) OnDeviceLost("Submit index-tex drain device lost");
            }
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            return;
        }
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：zbuf.zbp 为页单位，同样 <<5 转块单位再入 estimate。
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // v2/A7：CLUT 备忘录追加比较纹理基址/宽度/PSM，避免 tbp0/tbw/psm 变化时误判同 CLUT
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
    {
        uint32_t newSlot = clutSlotCursor_;
        uint32_t newEpoch = clutEpoch_;
        if (clutState_->LoadClut(tex0, texclut, static_cast<uint32_t>(vramWriteEpoch_), newSlot, newEpoch))
        {
            clutSlotCursor_ = newSlot;
            clutEpoch_ = newEpoch;
        }
    }
    else
    {
        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
        ++clutEpoch_;
    }
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽与残留 GPU 脏页，
        // 否则随后 PushGpu 会用旧 hostVram_ 覆写并剔除未收割的显示页/离屏脏页。
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽与残留 GPU 脏页，避免旧 hostVram_ 覆写在途显示页。
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}

void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->Flush();
    if (device_ && dxReady_ && !deviceLost_)
    {
        device_->NoteFlush();
        if (device_->CheckDeviceRemoved()) OnDeviceLost(device_->LastError());
    }
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1：只要存在在途异步槽或残留 GPU 脏页，Sync 都必须排干；不能只看 gpuWroteSinceSync_，
        // 否则 Present 异步回读后未收割的槽与离屏脏页会被后续 Sync 跳过。
        const bool needPull = gpuWroteSinceSync_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            // 仅在排干确认无在途槽且无残留脏页时才清标记；异步路径可能仍有在途槽，保留标记。
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
                gpuWroteSinceSync_ = false;
        }
    }
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页 PullGpu 回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        // P1-5：显示区域（display1/2 矩形）∩ GPU 脏页集再回拷；无 GPU 写（脏页空）则跳过。
        // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            // R7-1：异步回读或保留离屏脏页时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页才清标记。
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("ReadVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("SnapshotVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSDx11Backend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
    }
    vram_->UnbindUav();

    // R6-D1：开关开启时用 4 顶点 TRIANGLESTRIP 展开完整 g_bbox 四边形，
    // 消除 Draw(3)+TRIANGLELIST 导致的右下半盒截断；开关关闭时保持旧 Draw(3) 零改动。
    const bool useFullBboxQuad = config_.enableEdgeCoverage;
    const uint32_t drawVertCount = useFullBboxQuad ? 4u : 3u;

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(drawVertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u) | (useFullBboxQuad ? 128u : 0u) |
                  (config_.enableTexMirrorLayout ? (1u << 8u) : 0u) |
                  (config_.enableSwizzleC16 ? (1u << 9u) : 0u) |
                  (config_.enableSwizzleZ32 ? (1u << 10u) : 0u);
    cb.flags[1] = item.clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (isIndexed ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
    cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
    cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
    cb.bbox[3] = static_cast<uint32_t>(item.bbox.maxY);
    // cb.mask[4][4] 已零初始化，保留 16B 步长掩码槽供后续扩展

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);
    if (useFullBboxQuad)
    {
        // 占位填充第 4 顶点，防止 IA 读取 vid=3 时触发 D3D11 调试层越界告警
        verts[3] = verts[2];
    }

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(useFullBboxQuad
                                    ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                    : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(drawVertCount, 0u); // 单图元：旧路径 3 顶点 TRIANGLELIST；R6-D1 开 4 顶点 TRIANGLESTRIP

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];

    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }

    // 同状态组共享一次 RS/IA Layout/VS/PS/Samplers/SRVs/Blend/Depth/UAV 绑定
    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {
        gClutSrv,
        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
        gIdxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    bool ok = true;
    const UINT stride = sizeof(VsInputCpu);
    if (config_.enableEdgeCoverage)
    {
        // R6-D1：M1 UAV 路径下 PS 从 GsDrawCB 读取单三角形顶点与 bbox，
        // 组内逐图元更新 CB 并以 TRIANGLESTRIP + Draw(4,0) 展开完整 bbox，
        // 同步修复单图元半盒截断与多图元合批只写 first.batch 的缺陷。
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for (size_t i = 0u; i < count; ++i)
        {
            const PendingBatch &cur = items[start + i];
            GSDx11RingSlice vSlice{}, cSlice{};
            if (!vertexRing_->Alloc(4u, vSlice)) { ok = false; break; }
            if (!constRing_->Alloc(1u, cSlice))
            {
                vertexRing_->UnmapSlice(vSlice);
                ok = false;
                break;
            }

            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, cur.batch, cur.bbox, cur.clutSlot, gIsIndexed, true,
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            FillVertsFromBatch(verts, cur.batch);
            verts[3] = verts[2];

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(4u, 0u);
        }
    }
    else
    {
        // 现状路径（PS2X_DX11_EDGE_COVERAGE=0 默认零改动）
        const uint32_t vertCount = 3u * static_cast<uint32_t>(count);
        GSDx11RingSlice vSlice{}, cSlice{};
        if (!vertexRing_->Alloc(vertCount, vSlice))
        {
            ok = false;
        }
        else if (!constRing_->Alloc(1u, cSlice))
        {
            vertexRing_->UnmapSlice(vSlice);
            ok = false;
        }
        else
        {
            GsDrawCbCpu cb{};
            FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed, false,
                            config_.enableTexMirrorLayout, config_.enableSwizzleC16,
                            config_.enableSwizzleZ32);
            std::memcpy(cSlice.mapped, &cb, sizeof(cb));

            auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
            for (size_t i = 0u; i < count; ++i)
                FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

            vertexRing_->UnmapSlice(vSlice);
            constRing_->UnmapSlice(cSlice);

            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const UINT offset = vSlice.offset;
            ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);
            ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);
            ctx->Draw(vertCount, 0u);
        }
    }

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return ok;
}

void GSDx11Backend::FlushPending() noexcept
{
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            vram_->CopyTextureMirror(); // P1-1：flush 边界同步只读纹理镜像
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->GpuColorPages().orWith(batchColorPages_);
        vram_->GpuZPages().orWith(batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)
{
    return std::make_unique<GSDx11Backend>(config);
}

std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)
{
    const GSDx11Config &cfg = LoadGSDx11ConfigFromEnv();
    if (cfg.backend == GSDx11BackendChoice::Dx11)
    {
        auto dx = std::make_unique<GSDx11Backend>(cfg);
        if (displayRegs != nullptr) dx->SetDisplayRegisters(displayRegs);
        return dx;
    }
    auto cpu = std::make_unique<GSCpuBackend>();
    if (displayRegs != nullptr) cpu->SetDisplayRegisters(displayRegs);
    return cpu;
}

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


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h
// 来源：reply_10（r_5e5800b734a8246c/rc_e951ee9bdeef0505，4 Neon，COMPLETED）
#pragma once

#include "gs_dx11_device.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <cstdint>
#include <d3d11_1.h>
#include <wrl/client.h>

// 切片生命周期仅到 UnmapSlice() / 下一次 Alloc() / EndFrame() 前有效
struct GSDx11RingSlice
{
    ID3D11Buffer *buffer = nullptr;
    uint32_t offset = 0u;
    uint32_t size = 0u;
    void *mapped = nullptr;
};

struct GSDx11RingStats
{
    uint64_t wrapCount = 0ull;
    uint64_t discardCount = 0ull;
    uint64_t mapFailCount = 0ull;
};

class GSDx11RingBuffer
{
public:
    GSDx11RingBuffer(GSDx11Device &device,
                     const GSDx11Config &config,
                     D3D11_BIND_FLAG bind,
                     uint32_t elementStride,
                     uint32_t capacityElements,
                     const char *debugName = nullptr) noexcept;
    ~GSDx11RingBuffer();

    GSDx11RingBuffer(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer &operator=(const GSDx11RingBuffer &) = delete;
    GSDx11RingBuffer(GSDx11RingBuffer &&) = delete;
    GSDx11RingBuffer &operator=(GSDx11RingBuffer &&) = delete;

    bool EnsureCreated() noexcept;
    void EndFrame() noexcept;
    void Shutdown() noexcept;

    bool Alloc(uint32_t elements, GSDx11RingSlice &out) noexcept;
    void UnmapSlice(const GSDx11RingSlice &slice) noexcept;

    uint32_t UsedBytes() const noexcept { return usedBytes_; }
    uint32_t CapacityBytes() const noexcept { return capacityBytes_; }
    bool RingReuseEnabled() const noexcept;
    ID3D11Buffer *Buffer() const noexcept { return buffer_.Get(); }
    ID3D11ShaderResourceView *Srv() const noexcept { return srv_.Get(); }
    const GSDx11RingStats &Stats() const noexcept { return stats_; }
    const char *LastError() const noexcept { return lastError_; }

private:
    static uint32_t AlignUpSafe(uint32_t value, uint32_t alignment) noexcept;
    void recordError(const char *stage, HRESULT hr) noexcept;

    GSDx11Device &device_;
    GSDx11Config config_{};
    D3D11_BIND_FLAG bind_ = D3D11_BIND_VERTEX_BUFFER;
    uint32_t elementStride_ = 16u;
    uint32_t capacityElements_ = 0u;
    uint32_t alignment_ = 16u;
    uint32_t capacityBytes_ = 0u;
    uint32_t usedBytes_ = 0u;
    bool mapped_ = false;
    const char *debugName_ = nullptr;

    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    GSDx11RingStats stats_{};
    char lastError_[128]{};
};

----- END FILE -----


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
// R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + Load 采样门控位（PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
static const uint FLAG_TEX_MIRROR_LAYOUT = 1u << 8u;
// R6-D3：CT16/CT16S 与 Z32/Z24 swizzle 地址门控位（PS2X_DX11_SWIZZLE_C16 / PS2X_DX11_SWIZZLE_Z32，默认 0）
static const uint FLAG_SWIZZLE_C16       = 1u << 9u;
static const uint FLAG_SWIZZLE_Z32      = 1u << 10u;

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

// Z32/Z24 块表（ps2_gs_memory.cpp BlockTableZ32，与 C32 共享 kC32ColTable）
static const uint kZ32BlockTable[4][8] =
{
    { 24u, 25u, 28u, 29u,  8u,  9u, 12u, 13u },
    { 26u, 27u, 30u, 31u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u,  0u,  1u,  4u,  5u },
    { 18u, 19u, 22u, 23u,  2u,  3u,  6u,  7u }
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


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon）
// Target: vs_5_0, Entry: vsMain
// 单图元 Draw(4, 1) TRIANGLESTRIP：按 SV_VertexID 展开 g_bbox 四边形，NDC Y = 1 - y/1024
// 顶点主数据源为 GsDrawCB 中 g_vPos/g_vCol/g_vTex/g_vZBits[3]（供 PS 精确重心插值）；
// VsInput 保留用于与 C++ 环缓冲输入布局对齐并透传参考属性，VS 阶段不做插值裁剪。

#include "gs_uav_common.hlsl"

GsvIn vsMain(VsInput vin, uint vid : SV_VertexID)
{
    float bx = ((vid & 1u) != 0u) ? float(g_bbox.z + 1u) : float(g_bbox.x);
    float by = ((vid & 2u) != 0u) ? float(g_bbox.w + 1u) : float(g_bbox.y);

    // 【待实测】VS 是否需齐次除法；当前按 2048x2048 GS 屏幕坐标直映 NDC，z=0.0
    float ndcX = (bx / 1024.0f) - 1.0f;
    float ndcY = 1.0f - (by / 1024.0f);

    GsvIn o;
    o.position = float4(ndcX, ndcY, 0.0f, 1.0f);
    o.color    = vin.color;
    o.tex      = vin.tex;
    o.q        = vin.q;
    o.uv       = float2(vin.uv);
    o.fog      = vin.fog;
    o.zDs      = vin.zDs;
    return o;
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


----- FILE: dx11_work/02_agx/round5/live/reply_04_04b.md -----
生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 通过对照清单集成 batcherV2 与纹理状态机
[Agent 状态] 建立 DX11 batcherV2 对照接入表
[Agent 状态] 配置 batcherV2 共存开关与条件准入
[Agent 状态] 同步 tex_state 寻址与 GSMem 位对齐
[Agent 状态] 实现 UAV 软路径与实例盒绘制
[Agent 状态] 进行 batcherV2 开关切换验证
[思考] 分析清单
模型输出:
### 裁决结论（直接合入阻断点）

Round4 抽取的 V2 代码**不可直接按原样合入**，存在 6 处编译/运行期硬冲突，必须在合入前按本清单逐项修正：
1. **顶点/常量布局与现有着色器失配**：V2 `GSDx11BatchVertex`（48B）与 `GSDx11BatchConstants`（80B）被直接绑定到现状 `shaders_->Layout()/Vs()/Ps()`（期望 56B `VsInputCpu` + 416B `GsDrawCbCpu` 且 PS 从 `b0` 的 `g_vPos[0..2]` 手算重心坐标），直接运行会触发 InputLayout 错位与全黑/崩溃。
2. **文件截断与符号缺失**：`gs_dx11_batcher.cpp` 在 `Upload(` 处截断且缺少 `staticUavQuadIb_` 声明与创建；`gs_dx11_tex_sample.hlsl` 在 `SampleGsTexture` 截断；`gs_dx11_tex_state.{h,cpp}` 为增量片段且引用了仓库不存在的 `GSMem::PixelStorageTraits` / `PageTableC32` / `GSDx11PageMask`；`EnqueueBatcherV2Locked` 引用了不存在的 `GSDx11BlendMapping::kind`。
3. **跨 CLUT 合批与 R6-1/Q1/Q2 回归**：V2 `GSDx11BatchKey` 漏掉 `clutSlot`，且用 `clutMemoEpoch_` 代替 `drawClutEpoch`，违背“禁止跨 CLUT 合批”红线；V2 的 `Submit()` 补丁丢失了 R6-1（`fbp << 5u` / `zbp << 5u`）、Q1 设备丢失检测、Q2 CLUT 校验与 `InvalidateVramCache()`。
4. **栈越界 UB**：V2 `FlushBatcherV2Locked` 调用 `ctx->PSSetShaderResources(0u, 4u, &nullSrv)` 传单指针地址却声明 `NumViews = 4u`。
5. **HLSL `tbw < 2` 寻址错误**：`ComputeByteAddrT8` / `ComputePixelAddrT4` 使用 `(bw >> 1u)`、`ComputeByteAddr32/16` 直接用 `bw`，未对齐仓库 `ps2_gs_psm*.h` 的 `pagesPerRow = max(1u, ...)`，`tbw == 1` 时 T8/T4 跨页行全部回绕覆写第 0 页。
6. **CLUT/纹理寄存器槽位冲突**：现状 `gs_uav_ps.hlsl` 用 `t0=CLUT(512×slots)`、`t1=Tex`、`t2=IdxTex(R8_UINT)`；V2 `gs_dx11_tex_sample.hlsl` 用 `t0=vramRead(StructuredBuffer)`、`t1=CLUT(1D 512)`、`b1=TexSampleCB`，二者必须在着色器层隔离。

---

### 合入对照总表

| 文件 / 模块 | 现状（HEAD=dd71039） | Round4 V2 提议 | 处置 | 前置条件 |
| :--- | :--- | :--- | :--- | :--- |
| `src/lib/gs/dx11/gs_dx11_batcher.h` | 无 | `GSDx11BatchAccumulator` / `GSDx11BatchVertexRing` / `GSDx11ParamDedup` / `GSDx11BatchKey` | **直接新增（修正后）** | 补 `staticUavQuadIb_`、`clutSlot`、修正 `tex1Pack` 掩码与 `alphaKind` 打包 |
| `src/lib/gs/dx11/gs_dx11_batcher.cpp` | 无 | 合并 `gs_dx11_batcher.cpp` + `continuation_from_Upload.cpp` | **直接新增（合并清洗）** | 去掉末尾 Markdown 文本与遥测日志；补齐 `staticUavQuadIb_` 创建与销毁 |
| `include/runtime/gs/dx11/gs_dx11_config.h` + `src/lib/gs/dx11/gs_dx11_config.cpp` | `enableBatching` / `sameStateBatching` / `enableTextureSampling` / `enableClutSample` / `enableCsm2Clut` | 追加 `useBatcherV2` / `useBatcherV2SpriteIb` / `useBatcherV2UavInst`；另起 `GSDx11TexConfig` | **共存（仅追加 V2 开关）** | 弃用 `gs_dx11_tex_state` 独立 env 读取，全部统一收口到 `GSDx11Config` |
| `include/runtime/gs/dx11/gs_dx11_backend.h` + `src/lib/gs/dx11/gs_dx11_backend.cpp` | `pending_` + `FlushPending` + `BindAndDrawBatch` + `BindAndDrawGroup` + `DrawStateSig` | 共存 `batcherV2_` + `FlushBatcherV2Locked` | **共存（默认走旧路径）** | 开关=0 零改动旧 `FlushPending`；修复 R6-1/Q1/Q2 回归与 `&nullSrv` UB |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 仅放行 `GS_PRIM_TRIANGLE` (3 顶点)；`ZMSK=1 && ZTST==1` | 同仓库门禁口径（预留 Sprite 展开） | **共存（门控扩展）** | 默认不放行 Sprite；仅在 `useBatcherV2 && enableV2Sprite` 时放开 `GS_PRIM_SPRITE` |
| `src/lib/gs/dx11/gs_dx11_tex_state.{h,cpp}` | 已有 `gs_dx11_clut_state.cpp` + `gs_dx11_vram.cpp` + `gs_dx11_pages.h` (`GSDx11PageSet`) | 增量片段：`GSDx11TexReadMirror` / `GSDx11ClutCache` / `GSDx11PageMask` | **弃用整文件，按函数吸收** | 复用现状 `GSDx11PageSet`、`GSDx11ClutState`、`GSDx11Vram`；仅吸收按需页区段 `CopySubresourceRegion` 镜像同步与 `TexSampleCB` 构建 |
| `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl` | `gs_uav_ps.hlsl` 采样 `t0/t1/t2` | 闭式 swizzle 读 `StructuredBuffer<uint>` | **共存（修复截断后新增）** | 补全 `SampleGsTexture`、修 `max(1u, ...)`、补 `T8H/T4HL/T4HH` 与 `REGION_CLAMP/REPEAT`，仅由 V2 Shader `#include` |
| `shaders/gs_v2_vs.hlsl` & `gs_v2_ps.hlsl`（需新建） | 现状 `gs_uav_vs/ps.hlsl` 绑定 56B VB + 416B CB | Round4 未提供独立 V2 shader | **前置新增（阻塞 V2=1 绘制）** | 与 `GSDx11BatchVertex`(48B) + `GSDx11BatchConstants`(80B) + `gs_dx11_tex_sample.hlsl` 对齐，或退回让 V2 复用现状 56B/416B 布局 |
| `ps2xRuntime/CMakeLists.txt` | `PS2X_ENABLE_DX11` 列 8 个 `.cpp` + 3 个 `.hlsl` | 新增 V2 编译单元与 shader 拷贝 | **增量追加** | `gs_dx11_batcher.cpp` 加入 `target_sources`；新 `.hlsl` 加入 `PS2X_DX11_SHADERS` |

---

### 1. 文件清单与 CMake 接入

#### 1.1 编译单元与 Include 路径
- **直接新增（修复后）**：
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h`（私有头，位于已在 CMake `PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11` 搜索路径内）
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp`（合并原文件与 `continuation_from_Upload.cpp`，删去截断日志与末尾 Markdown）
  - `ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`（补全截断尾部并修正寻址 bug）
- **不直接新增的文件**：
  - `gs_dx11_tex_state.{h,cpp}`：它与现状 `gs_dx11_clut_state.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_pages.h` 职责高度重叠且依赖不存在的 `GSMem::PixelStorageTraits`。应将其中有价值的两项逻辑——**按 `dirty ∩ needed` 合并连续页区段做 `CopySubresourceRegion`**（放进 `GSDx11Vram`）与 **`BuildDx11TexSampleConstants`**（放进 `gs_dx11_batcher.cpp` 或独立小头）——吸收进现状模块。
- **重复 / 冲突口径裁决（以哪边为准）**：
  - **页位图类型**：以现状 `GSDx11PageSet`（`include/runtime/gs/dx11/gs_dx11_pages.h`）为准，弃用 `GSDx11PageMask`。
  - **状态签名字段**：以现状 `DrawStateSig`（含 R6-4 `dimx` 64-bit、`tex1Pack` 显式掩码、Q2 `clutSlot/clutEpoch`）为基准，`GSDx11BatchKey` 必须补齐 `clutSlot` 与掩码。
  - **配置结构体与 env**：以现状 `GSDx11Config` + `LoadGSDx11ConfigFromEnv()` 为唯一真值源，弃用 `GSDx11TexConfig` 与重复的 `ReadEnvBool`。
  - **CB 与顶点布局**：旧路径（开关=0）保持 `VsInputCpu`(56B) + `GsDrawCbCpu`(416B) + `gs_uav_{vs,ps}.hlsl` 不变；V2 路径（开关=1）必须使用独立的 V2 InputLayout + V2 VS/PS（或先以 `VsInputCpu`+`GsDrawCbCpu` 仅做批合集验证，严禁把 48B VB / 80B CB 喂给现状 `gs_uav_ps.hlsl`）。

#### 1.2 CMake 接入补丁
- **落点**：`ps2xRuntime/CMakeLists.txt`，`if(WIN32 AND PS2X_ENABLE_DX11)` 块内 `target_sources` 与 `PS2X_DX11_SHADERS` 替换：

```cmake
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_backend.cpp
        src/lib/gs/dx11/gs_dx11_batcher.cpp
        src/lib/gs/dx11/gs_dx11_clut_state.cpp
        src/lib/gs/dx11/gs_dx11_config.cpp
        src/lib/gs/dx11/gs_dx11_device.cpp
        src/lib/gs/dx11/gs_dx11_eval.cpp
        src/lib/gs/dx11/gs_dx11_ring.cpp
        src/lib/gs/dx11/gs_dx11_shaders.cpp
        src/lib/gs/dx11/gs_dx11_vram.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_DX11=1)
    target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler dxguid)

    set(PS2X_DX11_SHADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl
    )
endif()
```

---

### 2. 共存开关与准入回退链

#### 2.1 配置字段与环境变量定义
- **落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（`struct GSDx11Config` 末尾追加）与 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（`ParseAllConfigFromEnv()` 末尾追加）：

```cpp
// ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h（struct GSDx11Config 末尾）
    // Q4 batcherV2 共存开关：默认全部 OFF，保持现状 FlushPending / BindAndDrawGroup 逐字不变
    bool useBatcherV2 = false;          // PS2X_DX11_BATCHER_V2: 0..1（总开关，默认 0）
    bool useBatcherV2SpriteIb = false;  // PS2X_DX11_BATCHER_V2_SPRITE_IB: 0..1（仅纯 Sprite 批静态 IB，默认 0）
    bool useBatcherV2UavInst = false;   // PS2X_DX11_BATCHER_V2_UAV_INST: 0..1（UAV 实例化盒，默认 0）
    bool useBatcherV2Swizzle = true;    // PS2X_DX11_TEX_SWIZZLE: 0..1（V2 闭式 swizzle 开关，默认 1）

// ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp（ParseAllConfigFromEnv() 末尾 return cfg; 之前）
    cfg.useBatcherV2 = ParseBoolEnv("PS2X_DX11_BATCHER_V2", false);
    cfg.useBatcherV2SpriteIb = ParseBoolEnv("PS2X_DX11_BATCHER_V2_SPRITE_IB", false);
    cfg.useBatcherV2UavInst = ParseBoolEnv("PS2X_DX11_BATCHER_V2_UAV_INST", false);
    cfg.useBatcherV2Swizzle = ParseBoolEnv("PS2X_DX11_TEX_SWIZZLE", true);
```

#### 2.2 `PS2X_DX11_BATCHER_V2=0`（默认）零旁路保证
- `TryInitializeDevice()`：仅在 `config_.useBatcherV2 == true` 时初始化 `batchRingV2_` 与 V2 着色器/InputLayout；开关=0 时 `batcherV2Ready_` 恒为 `false`，零额外显存/缓冲分配。
- `IsBatcherV2Active()`：`return config_.useBatcherV2 && batcherV2Ready_;` 恒为 `false`。
- `Submit()` / `FlushPending()`：`pending_` 永远独占主路径，`DrawStateSig`、`BindAndDrawBatch`、`BindAndDrawGroup`、Q1/Q2、R6-1 页估计逻辑完全不被旁路。

#### 2.3 `PS2X_DX11_BATCHER_V2=1` 准入与回退链
1. **初始化降级**：`batchRingV2_.Initialize` 或 V2 shader 创建失败 → `batcherV2Ready_ = false`，自动静默降级回现状 `pending_` + `FlushPending()`，不触发 `OnDeviceLost`。
2. **单图元准入**：仍先经 `hwEvaluate(batch, evalCtx)`（保留 `ZMSK=1 && ZTST==1`、R2-4 纹理/混合门、Q2 CLUT 校验）；未通过则先 `FlushPending()`（排空 V2 队列）+ `PullGpu()` + 检查设备丢失 → 回退 `cpu_->Submit(batch)` + 标脏 `HostNewer().setAll()` + `++vramWriteEpoch_` + `InvalidateVramCache()`。
3. **主环溢出降级**：`batchRingV2_.Upload` 返回 `Overflow` → 自动转 `UploadSpill`（独立 64 KiB 对齐动态 VB），不影响主环。
4. **绘制/映射失败保序回退**：`UploadBatchConstants` / `UploadSpill` / `UploadUavInstances` 失败 → `OnDeviceLost(...)` + 按 `pendingV2Source_` 原始提交顺序重放全部未提交图元给 `cpu_->Submit(...)`，随后进入粘性 CPU 接管。

#### 2.4 修正后的关键函数级补丁

**补丁 A：修复 `gs_dx11_batcher.h` 缺失字段与 `clutSlot`**
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h`
  1. `GSDx11BatchKey` 末尾追加 `uint32_t clutSlot = 0u;`（阻断跨 CLUT 槽合批）；
  2. `GSDx11BatchVertexRing` `public:` 追加 `ID3D11Buffer *StaticUavQuadIndexBuffer() const noexcept { return staticUavQuadIb_.Get(); }`，`private:` 追加 `Microsoft::WRL::ComPtr<ID3D11Buffer> staticUavQuadIb_;`；
  3. `GSDx11BatchAccumulator::BuildBatchKey` 签名增加 `uint32_t clutSlot` 参数。

```cpp
// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp
// 替换 GSDx11BatchAccumulator::BuildBatchKey（修复 tex1Pack 脏高位掩码与 clutSlot 缺失）
GSDx11BatchKey GSDx11BatchAccumulator::BuildBatchKey(const GSPrimitiveBatch &batch,
                                                     uint8_t alphaKind,
                                                     uint32_t clutSlot,
                                                     uint64_t clutEpoch,
                                                     uint64_t texCacheEpoch) noexcept
{
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const uint64_t test = ctx.test;
    const uint64_t alpha = ctx.alpha;
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(ctx.tex1);

    GSDx11BatchKey k{};
    k.fbp = ctx.frame.fbp;
    k.fbw = ctx.frame.fbw; // 保持原值，不篡改 fbw=0（hwEvaluate 已拦截）
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = static_cast<uint8_t>((test >> 16u) & 0x1ull);
    k.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    k.zmask = ctx.zbuf.zmask ? 1u : 0u; // 仓库 ZMSK 极性：1=放行，原样入键

    k.ate = static_cast<uint8_t>(test & 0x1ull);
    k.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    k.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    k.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    k.date = static_cast<uint8_t>((test >> 14u) & 0x1ull);
    k.datm = static_cast<uint8_t>((test >> 15u) & 0x1ull);
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = alphaKind;
    k.csel = static_cast<uint8_t>(alpha & 0x3ull);
    k.bsel = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    k.asel = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    k.dsel = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    k.alphaFix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx; // 完整 64-bit DIMX（对齐 R6-4）

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.ctxt = st.prim.ctxt ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;
    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.cld = ctx.tex0.cld;
        k.cbw = st.texclut.cbw;
        k.cou = st.texclut.cou;
        k.cov = st.texclut.cov;
        k.clamp = ctx.clamp;
        k.tex1Mmin = t1.mmin;
        // R6-4：显式掩码 mxl/l/k，避免上游脏高位污染相邻字段
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = clutSlot; // 锁定提交时刻 CLUT 槽号，严禁跨 CLUT 合批
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}
```

**补丁 B：修复 `GSDx11Backend::Submit` 接入点（保留 Q1/Q2/R6-1，消除 V2 补丁回归）**
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，`GSDx11Backend::Submit` 内 `pending_.push_back(...)` 处替换（其余 Q1/Q2/R6-1 逻辑**原样保留**）：

```cpp
    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    if (IsBatcherV2Active())
    {
        // V2 路径：携带已校验的 drawClutSlot / drawClutEpoch 入队，确保与旧路径相同的 CLUT 隔离语义
        EnqueueBatcherV2Locked(batch, bm, box, drawClutSlot, drawClutEpoch);
    }
    else
    {
        // 旧路径（PS2X_DX11_BATCHER_V2=0 默认）：逐字不变
        pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
    }
```

- **落点**：`EnqueueBatcherV2Locked` 中 `alphaKind` 打包（替代不存在的 `bm.kind`）与 `FlushBatcherV2Locked` 中 SRV 解绑修复：

```cpp
// 替代不存在的 bm.kind：按有效混合配置打包为 8-bit 键
const uint8_t alphaKind = static_cast<uint8_t>(
    (bm.supported ? 1u : 0u) |
    ((static_cast<uint32_t>(bm.blendOp) & 0x3u) << 1u) |
    (bm.dualSource ? 0x08u : 0u));

// FlushBatcherV2Locked 中解绑 SRV（修复 &nullSrv 单指针传 NumViews=4 栈越界 UB）
ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
ctx->PSSetShaderResources(0u, 4u, nullSrvs);
```

---

### 3. UAV 软路径拓扑改法

1. **拓扑统一为 `TRIANGLELIST`（展开规则与绕序/重复顶点口径）**：
   - **独立三角形（`GS_PRIM_TRIANGLE`）**：原样 3 顶点 `(v0, v1, v2)`，provoking vertex = `v2`（`iip == 0` 时全三角取 `v2` 颜色）。
   - **三角形带（`GS_PRIM_TRIANGLESTRIP`）**：第 `k` 个三角（`k = 0, 1, ...`，对应输入顶点 `i = k + 2`）：
     - `k` 为偶数：输出 `(v[i-2], v[i-1], v[i])`；
     - `k` 为奇数：输出 `(v[i-1], v[i-2], v[i])`（翻转前两点保持绕序一致，防止背面剔除/面积符号翻转）；
     - 无论奇偶，provoking vertex 恒为当前顶点 `v[i]`。
   - **三角形扇（`GS_PRIM_TRIANGLEFAN`）**：第 `k` 个三角（`i = k + 2`）输出 `(v[0], v[i-1], v[i])`，provoking vertex 恒为 `v[i]`。
   - **精灵（`GS_PRIM_SPRITE`，2 顶点 `v0=TL, v1=BR`）**：
     - 展开 4 角点 `TL(v0.x,v0.y), TR(v1.x,v0.y), BR(v1.x,v1.y), BL(v0.x,v1.y)`；**4 角点的 `z` 与 `rgba` 全部强制取 `v1`（PS2 硬件规范）**，`s/u` 沿 X 插值、`t/v` 沿 Y 插值。
     - 非索引模式：写 6 顶点 `(TL, TR, BR, TL, BR, BL)`，`Draw(6*N)`；
     - 静态 IB 模式（`PS2X_DX11_BATCHER_V2_SPRITE_IB=1`）：写 4 顶点 `(TL, TR, BR, BL)`，配合 24 KiB `IMMUTABLE` IB `{0,1,2, 0,2,3}`，`DrawIndexed(6*N)`（减少 1/3 VB 带宽，契合 DDR3-1333 UMA）。
     - 共对角线 `(TL, BR)` 由 DX11 top-left fill rule 保证零像素重绘、零裂缝。
   - **注意**：`gs_frontend` 若已在前端将 STRIP/FAN 拆为独立 3 顶点 `GS_PRIM_TRIANGLE`，后端仅需对 `GS_PRIM_SPRITE` 做上述展开；若直接放行 SPRITE，需在 `gs_dx11_eval.cpp` 中增加 `ctx.enableBatcherV2Sprite` 门控（默认 `false`），不影响旧路径。
2. **独立三角 VB `Draw(3*N)` vs UAV 实例化盒 `DrawIndexedInstanced(6, N)` 取舍**：
   - **现状 `gs_uav_ps.hlsl` 限制**：当前 PS 在 `b0` 中只有 1 组 `g_vPos[3]`，直接 `DrawIndexedInstanced(6, N)` 会让所有实例都画第 0 个三角；必须把逐图元顶点改存 `StructuredBuffer<PrimData>` 并按 `SV_InstanceID` 读取。
   - **HD 4400（DDR3-1333 UMA）性能取舍**：实例化盒按 bbox 光栅化，斜向三角形会有约 50% 无效 PS 线程（overdraw + 额外 `StructuredBuffer` 读），而 **独立三角 VB 直 `Draw(3*N)`**（由硬件光栅器直接剔除三角外像素并插值 `pos/color/st/q/uv/z`，PS 只做纹理采样 + 混合 + UAV swizzle 写回）PS 调用减半且省去 `PrimData` 缓冲。因此 **优先采用独立三角 VB `Draw(3*N)`**，`useBatcherV2UavInst` 保持默认 `false`。

---

### 4. `tex_state` / HLSL 闭式 Swizzle 与仓库 GSMem 逐 Bit 对齐

#### 4.1 逐项对齐表

| 对齐项 | 仓库 GSMem (`ps2_gs_psm*.h`) | V2 `gs_dx11_tex_sample.hlsl` / `tex_state.cpp` | 一致性 | 处置 |
| :--- | :--- | :--- | :--- | :--- |
| **CT32/CT24 `blockTable32` & `columnTable32`** | `blockTable32[4][8]`、`columnTable32[8][8]` | `SwizzleBlockC32`、`SwizzleCol32` | **逐 bit 一致** | 保留 HLSL 公式 |
| **CT16/CT16S `blockTable16/16S` & `columnTable16`** | `blockTable16/16S[8][4]`、`columnTable16[2][16]` + `((y>>1)&3)*64` | `SwizzleBlockC16/16S`、`SwizzleCol16` | **逐 bit 一致** | 保留 HLSL 公式 |
| **T8 `blockTable8` & `columnTable8`** | `blockTable8[4][8]`、`columnTable8[16][16]` | `SwizzleBlockC32`、`SwizzleCol8` | **逐 bit 一致** | 保留 HLSL 公式 |
| **T4 `blockTable4` & `columnTable4`** | `blockTable4[8][4]`、`columnTable4[16][32]` | `SwizzleBlockC16`、`SwizzleCol4` | **逐 bit 一致** | 保留 HLSL 公式 |
| **非页对齐 `bp & 31` 进位** | `pageOffset = (blockId >> 5) << 13` | `(bp & 31) + SwizzleBlock` 不取模自然进位 | **逐 bit 一致** | 保留 HLSL 公式 |
| **`pagesPerRow` 零值保底（CT32/CT16）** | `(width != 0u) ? width : 1u` | HLSL 直接用 `bw` | **不一致** | **改 HLSL**：`max(1u, bw)` |
| **`pagesPerRow` 零值保底（T8/T4，`tbw=1`）** | `((width >> 1u) != 0u) ? (width >> 1u) : 1u` | HLSL 直接用 `(bw >> 1u)`；C++ `ComputeDx11TexPages` 用 `(tbw*64)/128`（`tbw=1` 得 0） | **严重 Bug** | **同时改 HLSL 与 C++**：`max(1u, bw >> 1u)` |
| **T8H / T4HL / T4HH 高位通道** | `gs_dx11_eval.cpp` + `gs_uav_ps.hlsl` 支持 | V2 `IsDx11SupportedTexPsm` 拒绝，HLSL 无分支 | **不一致** | **改 HLSL**：复用 `ComputeByteAddr32(..., false)` 取高 8/4 bit |
| **CLUT `cpsm == CT24`** | `gs_dx11_eval.cpp` 允许，PS 按 `ta0/aem` 展开 | V2 `ReadClutPixelSwizzled` 缺失 CT24 | **不一致** | **改 C++**：补 CT24 读取（按 C32 读后掩码 `0x00FFFFFFu`） |
| **CLAMP 模式（WMS/WMT）** | 现状 `gs_uav_ps.hlsl` 支持 0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT（无镜像） | V2 仅支持 0/1，无 `minu/maxu/minv/maxv` | **不一致** | **改 HLSL + CB**：`TexSampleCB` 追加 `uint4 g_clampRegion` 或在 C++ 门禁明确拒 `wms>1 \|\| wmt>1` 回退 CPU |
| **线性过滤（`linearFilter`）** | 索引纹理手动 4-tap `lerp`，受 `TEX1.mmin < 2` 门控 | `SampleGsTexture` 被截断 | **缺失** | **改 HLSL**：补全 4-tap `FetchTexelRaw` 双线性插值（`fx = u - 0.5f`，逐 tap `WrapOrClampCoord`） |

#### 4.2 `gs_dx11_tex_sample.hlsl` 修正补丁（修复 `max(1u, ...)`、补 `T8H/T4HL/T4HH` 与截断的 `SampleGsTexture`）
- **落点**：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`，替换常量区、`ComputeByteAddr*`、`FetchTexelRaw` 尾部与 `SampleGsTexture`：

```hlsl
// 1. 常量区追加高位索引 PSM（与 ps2_gs_memory.h 一致）
static const uint GS_PSM_T8H  = 27u;
static const uint GS_PSM_T4HL = 36u;
static const uint GS_PSM_T4HH = 44u;

// 2. 替换 4 个地址函数：补齐 pagesPerRow = max(1u, ...)，与 ps2_gs_psm*.h 逐 bit 对齐
uint ComputeByteAddr32(uint bp, uint bw, uint x, uint y, bool isDepth)
{
    uint pagesPerRow = max(1u, bw); // 对齐 GSPSMCT32::addrPSMCT32 的 (width != 0) ? width : 1
    uint page = (bp >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
    uint bx = (x >> 3u) & 7u;
    uint by = (y >> 3u) & 3u;
    uint blk = (bp & 31u) + (isDepth ? SwizzleBlockZ32(bx, by) : SwizzleBlockC32(bx, by));
    uint col = SwizzleCol32(x & 7u, y & 7u);
    uint pixelAddr = (page << 11u) + (blk << 6u) + col;
    return (pixelAddr << 2u) & (kVramSizeBytes - 4u);
}

uint ComputeByteAddr16(uint bp, uint bw, uint x, uint y, bool is16S)
{
    uint pagesPerRow = max(1u, bw); // 对齐 GSPSMCT16::addrPSMCT16Like
    uint page = (bp >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
    uint bx = (x >> 4u) & 3u;
    uint by = (y >> 3u) & 7u;
    uint blk = (bp & 31u) + (is16S ? SwizzleBlockC16S(bx, by) : SwizzleBlockC16(bx, by));
    uint col = SwizzleCol16(x & 15u, y & 7u);
    uint pixelAddr = (page << 12u) + (blk << 7u) + col;
    return (pixelAddr << 1u) & (kVramSizeBytes - 2u);
}

uint ComputeByteAddrT8(uint bp, uint bw, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw >> 1u); // 修复 tbw==1 时 bw>>1==0 导致跨页行回绕的 Bug
    uint page = (bp >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
    uint bx = (x >> 4u) & 7u;
    uint by = (y >> 4u) & 3u;
    uint blk = (bp & 31u) + SwizzleBlockC32(bx, by);
    uint col = SwizzleCol8(x & 15u, y & 15u);
    uint pixelAddr = (page << 13u) + (blk << 8u) + col;
    return pixelAddr & (kVramSizeBytes - 1u);
}

uint ComputePixelAddrT4(uint bp, uint bw, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw >> 1u); // 对齐 GSPSMT4::addrPSMT4
    uint page = (bp >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
    uint bx = (x >> 5u) & 3u;
    uint by = (y >> 4u) & 7u;
    uint blk = (bp & 31u) + SwizzleBlockC16(bx, by);
    uint col = SwizzleCol4(x & 31u, y & 15u);
    return (page << 14u) + (blk << 9u) + col;
}

// 3. 在 FetchTexelRaw 末尾（return float4(1,1,1,1) 之前）追加 T8H/T4HL/T4HH 高位通道分支
    if (g_texPsm == GS_PSM_T8H || g_texPsm == GS_PSM_T4HL || g_texPsm == GS_PSM_T4HH)
    {
        // 高位索引格式共享 CT32 寻址布局，索引位于 32-bit 像素的高 8 位
        uint byteAddr = useSwizzle
            ? ComputeByteAddr32(g_tbp0Blocks, g_tbwBlocks, x, y, false)
            : ((baseBytes + (y * linearStridePixels + x) * 4u) & (kVramSizeBytes - 4u));
        uint packed = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint rawIdx = (g_texPsm == GS_PSM_T8H)  ? ((packed >> 24u) & 0xFFu)
                    : (g_texPsm == GS_PSM_T4HL) ? ((packed >> 24u) & 0xFu)
                                                : ((packed >> 28u) & 0xFu);
        return LookupClutColor(rawIdx, aem);
    }

// 4. 补全截断的 SampleGsTexture（与现状 gs_uav_ps.hlsl 过滤口径对齐：仅 REPEAT/CLAMP + 手动 4-tap 双线性）
float4 SampleGsTexture(float2 uvTexels, float2 stOverQ, float qVal)
{
    bool isFst = ((g_texFlags >> 2u) & 1u) != 0u;
    bool isLinear = ((g_texFlags >> 3u) & 1u) != 0u;

    float2 coord;
    if (isFst)
    {
        coord = uvTexels; // 调用方已按 /16.0 换算为像素坐标
    }
    else
    {
        float safeQ = (abs(qVal) > 1e-6f) ? qVal : 1e-6f;
        coord = (stOverQ / safeQ) * float2(float(g_texWidth), float(g_texHeight));
    }

    if (!isLinear)
    {
        return FetchTexelRaw(int(floor(coord.x)), int(floor(coord.y)));
    }

    // 原始 VRAM StructuredBuffer 无法使用硬件双线性采样器，必须逐 tap 做 wrap/clamp 后手动插值
    float2 f = coord - 0.5f;
    int x0 = int(floor(f.x));
    int y0 = int(floor(f.y));
    float2 a = frac(f);
    float4 c00 = FetchTexelRaw(x0, y0);
    float4 c10 = FetchTexelRaw(x0 + 1, y0);
    float4 c01 = FetchTexelRaw(x0, y0 + 1);
    float4 c11 = FetchTexelRaw(x0 + 1, y0 + 1);
    return lerp(lerp(c00, c10, a.x), lerp(c01, c11, a.x), a.y);
}
```

---

### 5. UAV 冲突拆批与跨批资源生命周期

1. **Tile 位图 vs 现状全对 bbox 取舍**：
   - **现状 / V2 方案（Union AABB $O(1)$ 快筛 + `primBoxes_` 全对精确检测）**：`batchMaxPrims <= 256` 时 `primBoxes_` 仅占 `256 × 16B = 4 KiB`（全驻 Haswell 32 KiB L1D），最坏情况扫描耗时远小于 1 µs，且**零假阳性**（相邻 1 px 的 UI 字形/图标不会误拆）。
   - **Tile 位图方案**（如 `32×32` tile → `64×64 = 512B` 位图）：虽检测恒定 $O(\text{tiles})$，但会对落入同一 tile 却不相交的小图元产生**假阳性拆批**；在 i3-4170 2C4T + HD 4400 上，多一次 D3D11 Draw 的驱动开销远大于 L1D 扫 bbox。
   - **结论**：保留 V2 的 **Union AABB + 全对精确 bbox**；仅当未来 `batchMaxPrims > 512` 时，才把 `64×64` tile 位图作为**二级快筛**（位图无交直接放行，有交再精确复核 bbox）。
2. **触发拆批的完整条件**：
   - `GSDx11BatchKey` 任一字段变化（FB/Z/Scissor/XYOffset/Test/Alpha/Fog/Dimx/Tex0/Tex1/Clamp/TexA/**`clutSlot`**/`clutEpoch`/`texCacheEpoch`）；
   - `primCount_ >= maxPrims_` 或 `vertices_.size() + expandedVerts > maxVertices_`；
   - `indexedSpriteMode_` 切换（纯 Sprite 静态 IB 批与通用三角批不可混批）；
   - `UavSoft` 路径下 `HasUavBoxConflict(newBox) == true`；
   - 外部强同步边界：`LoadClut`（未命中备忘录）、`BeginTransfer`、`UploadImage`、`Flush`、`TextureFlush`、`Sync`、`Present`、`ClearFramebuffer`、`WriteVram`、以及任意图元被 `hwEvaluate` 拒回 CPU 之前。
3. **跨批资源生命周期**：
   - `ringVb_`：批内 `MAP_WRITE_NO_OVERWRITE` 顺序推进，回绕时 `MAP_WRITE_DISCARD` 触发驱动重命名，绝不覆盖在途顶点；单批超容量走独立 `drawSpillVb_`（`WRITE_DISCARD`）。
   - `staticSpriteIb_` / `staticUavQuadIb_`：`D3D11_USAGE_IMMUTABLE`，设备存活期零 Map/零拷贝。
   - `vramReadBuf_`（SRV 镜像）：按 `sampleMirrorDirty_ ∩ neededPages` 合并连续 8 KiB 页区间做 `CopySubresourceRegion`，**不把 `TextureFlush()` 当 no-op**；每次 Draw 结束后必须先 `UnbindUav()` 再清 `t0..t3`，防止 D3D11 SRV/UAV hazard 静默解绑。
   - `clutTex_`：单槽更新前必须先 `FlushPending()`，多槽模式通过 `clutSlot` + `clutEpoch` 锁死在 `GSDx11BatchKey` 内，杜绝跨 CLUT 合批。

---

### 6. 验证方式与未验证风险

#### 验证方式
1. **旧路径不变性自检（`PS2X_DX11_BATCHER_V2=0`）**：
   - 开启 `PS2X_GS_BACKEND=dx11 PS2X_GS_COMPARE=1 PS2X_GS_COMPARE_TOLERANCE=0`，验证与 `HEAD=dd71039` 相比：`acceptedCount / fallbackCount / rejectCounts` 与帧哈希逐像素一致，且 `batchRingV2_` 未分配。
   - 组合验证 `PS2X_DX11_SAME_STATE_BATCH=0/1`、`PS2X_DX11_CLUT_SAMPLE=0/1` 无回归。
2. **V2 路径单元测试与用例覆盖（`PS2X_DX11_BATCHER_V2=1`）**：
   - **拓扑与绕序**：连续三角形、非重叠 Sprite（`SPRITE_IB=0` vs `1` 逐像素一致）、退化/屏外裁剪图元。
   - **UAV 冲突拆批**：构造 A-B-C 三图元（A 与 B 不相交、A 与 C 相交），确认 `uavOverlapSplits == 1` 且 C 正确覆盖 A。
   - **跨 CLUT 隔离**：同一 VRAM epoch 下连续 `LoadClut` 切槽并画 T8/T4，确认 `stateChangeFlushes` 递增、零跨 CLUT 合批。
   - **Swizzle 逐 bit 自检**：用确定性 LCG 填充 4 MiB VRAM，遍历 `CT32/CT24/CT16/CT16S/T8/T4/T8H/T4HL/T4HH` × `tbw ∈ {0,1,2,4}` × `tbp0 ∈ {0,1,31,32,16383}`，逐像素比对 Host `GSMem` 与 HLSL `FetchTexelRaw`，要求 RGBA 误差 = 0。
   - **主环溢出与 DeviceLost**：将 `ringCap` 设小触发 `UploadSpill`，以及注入 `PS2X_GS_FAIL_TEST=shaders`，确认保序回退 CPU 无丢图元。

#### 已知未验证风险（V2 仍默认关闭）
- **V2 独立着色器尚未落地**：需先补齐匹配 `GSDx11BatchVertex`(48B) + `GSDx11BatchConstants`(80B) 的 `gs_v2_{vs,ps}.hlsl`，才能在运行期打开 `PS2X_DX11_BATCHER_V2=1`。
- **沿用 `gs_uav_ps.hlsl` 头注释未验项**：`INV_SRC_ALPHA` 与翻倍 alpha 非线性偏差；`ZTST` 反深度归一化未完成前严禁放行 `GEQUAL/GREATER`（且 UAV 路径 `g_zInfo.w` 写 Z 逻辑未验，不可开放）；`TEX1.mmin >= 2` 过滤与 `HIGHLIGHT (tfx >= 2)` 归一化仍由 `hwEvaluate` 拦截回退 CPU。
- **HD 4400（驱动 20.19.15.4531）实测风险**：`MAP_WRITE_NO_OVERWRITE` 在部分老 Intel 核显驱动上的隐式同步开销、以及 `StructuredBuffer<uint>` 4-tap swizzle 采样在 DDR3-1333 UMA 下的吞吐上限，需在开关=1 真机跑完后按实测帧时决定是否默认开启。
WebChannel 会话已建立并关闭 (SID=ZRqiYs...hdhg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_a86f339ff524c956 requestId=r_3fdba3df2ea34668 responseId=rc_3046b1ce3126bda9
生成遥测: 出 9.8K tok · 解码 53.3 t/s (峰值 240) · 端到端 35.7 t/s · 首字 84.5s · 总 275.9s

----- END FILE -----


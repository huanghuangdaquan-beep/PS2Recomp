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


# Q4【DX11 batcher V2 合入对照清单】

## 背景

- 现状 HEAD=dd71039：`GSDx11Backend` 自写 `FlushPending` / `DrawStateSig` / `BindAndDrawGroup`（TRIANGLELIST、全对 bbox 拆批、签名已补 `dimx` uint64、xyoffset/aref/datm/aem/colclamp/fogPack/ctxt 等）。准入仅放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU。
- round4 抽取的 V2 提议（未合入，见文末 FILE 块）：`gs_dx11_batcher.{h,cpp}`（含 continuation_from_Upload）、`gs_dx11_tex_state.{h,cpp}`、`shaders/gs_dx11_tex_sample.hlsl`；另有 blend_depth/present/stats/sync_safety 等模块在 round4 回复正文描述过、未单独抽文件，以仓库现状为准。
- 仓库 GSMem 寻址口径：`ps2xRuntime/include/runtime/gs/ps2_gs_psm*.h` 的 `TargetPixelOffset/BlockOffset`、`PixelStorageTraits::Read`；`tbp0/cbp` 为 256B 块号，`tbw/cbw` 为 64px 宽单位。

## 请给一份"合入对照清单"（不是直接重写整个后端）

1. **文件清单与 CMake 接入**：哪些 round4 文件可直接新增进 `PS2X_ENABLE_DX11` 构建；哪些函数与现状 `FlushPending/BindAndDrawGroup/BindAndDrawBatch` 替换、哪些共存；重复/冲突的类名、CB 布局、签名字段以哪边为准；新增文件的 include 路径与编译单元。
2. **共存开关**：`PS2X_DX11_BATCHER_V2` 默认 **0** 时如何保证旧路径逐字不变（旧 `FlushPending` 不被 V2 路径旁路、签名/合批判定仍走现状）；开关=1 时 V2 路径的准入回退链。
3. **UAV 软路径拓扑改法**：V2 的 TRIPLESTRIP/TRIANGLEFAN/SPRITE → TRIANGLELIST 展开；独立三角 VB 直 `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`；与现状全对 bbox 拆批的取舍；展开顶点的 winding/重复顶点口径。
4. **tex_state / HLSL 闭式 swizzle 与仓库 GSMem 逐 bit 对齐**：列出 `TargetPixelOffset/BlockOffset/PixelStorageTraits` 与 HLSL 采样索引/CLUT 寻址的对应点；哪些不一致必须改 HLSL、哪些改 C++；T8/T4/T8H/T4HL/T4HH 高位通道、镜像/repeat/clamp、线性过滤口径。
5. **UAV 冲突拆批**：tile 位图方案 vs 现状全对 bbox；状态变化（纹理/CLUT/混合/深度/签名）触发拆批的条件；跨批资源生命周期。
6. **风险与回退**：V2 路径已知未验项（HLSL 风险见 `gs_uav_ps.hlsl` 头注释）；开关关闭时的行为保证；不要引入游戏特化。

## 交付格式

- 先给对照表（文件/模块 | 现状 | V2 提议 | 处置：直接新增 / 替换 / 共存 / 弃用 | 前置条件）。
- 对必须改的接口/签名/CB 布局给函数级补丁；纯清单条目说明理由即可，不要省略已引用文件的 include/常量。
- 给验证方式（旧路径开关 0 自检不变；V2 开关 1 用例覆盖）与未验证风险。

## 现状与参考 FILE 块

### 现状仓库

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
                     uint32_t clutSlot, bool useIdxTex) noexcept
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
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u);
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
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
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
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        if (clutOk)
        {
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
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
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
        gpuWroteSinceSync_ = false;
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
            gpuWroteSinceSync_ = false;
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
    // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ReadVram device lost");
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
    // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("SnapshotVram device lost");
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

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(3u, vSlice)) return false;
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
                  (st.prim.fst ? 64u : 0u);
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

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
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

    ctx->Draw(3u, 0u); // 单图元 3 顶点三角（TRIANGLELIST）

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
    const uint32_t vertCount = 3u * static_cast<uint32_t>(count);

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

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(vertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    for (size_t i = 0u; i < count; ++i)
        FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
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

    ctx->Draw(vertCount, 0u);

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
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


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础结构
//       + reply_21（补读同步追加字段，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
#pragma once

#include <cstdint>

enum class GSDx11BackendChoice : uint8_t
{
    Cpu = 0,
    Dx11 = 1,
};

enum class GSDx11FailTestMode : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
};

struct GSDx11Config
{
    GSDx11BackendChoice backend = GSDx11BackendChoice::Cpu; // PS2X_GS_BACKEND: "cpu"|"dx11"
    bool enableCompare = false;                             // PS2X_GS_COMPARE: 0..1
    uint32_t compareTolerance = 0;                          // PS2X_GS_COMPARE_TOLERANCE: 0..255
    GSDx11FailTestMode failTest = GSDx11FailTestMode::None; // PS2X_GS_FAIL_TEST: ""|"context"|"shaders"

    // 未验证路径，默认全部 OFF
    bool enableHwRt = false;                                // PS2X_GS_DX11_HW_RT: 0..1
    bool enableBatching = false;                            // PS2X_GS_DX11_BATCH: 0..1
    bool enableRingReuse = false;                           // PS2X_GS_DX11_RING_REUSE: 0..1
    bool enableD1D2 = false;                                // PS2X_GS_DX11_D1D2: 0..1
    bool enableGpuTiming = false;                           // PS2X_GS_DX11_GPU_TIMING: 0..1

    uint32_t clutSlots = 64;                                // PS2X_GS_DX11_CLUT_SLOTS: [8,256] pow2
    bool enablePerfProbe = false;                           // PS2X_GS_DX11_PERF_PROBE: 0..1
    uint32_t diagIntervalFrames = 60;                       // PS2X_GS_DX11_DIAG_INTERVAL: [1,3600]
    uint32_t errCheckBudget = 64;                           // PS2X_GS_DX11_ERR_CHECK_BUDGET: [1,4096]

    bool enablePerfLadder = false;                          // PS2X_GS_DX11_PERF_LADDER: 0..1
    uint32_t targetFps = 60;                                // PS2X_GS_DX11_TARGET_FPS: [15,240]
    bool enableCpuAsync = false;                            // PS2X_GS_DX11_CPU_ASYNC: 0..1
    bool useWarpAdapter = false;                            // PS2X_GS_DX11_WARP: 0..1

    // ---- 补读同步追加（reply_21；上游 sec_4.1/4.2 开关口径，一期默认 OFF）----
    uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX: clamp [1,256]（BATCH=0 时不生效）
    uint32_t skipEmptyMask = 0u;       // PS2X_DX11_SKIP_EMPTY: 0..15 (b0:sprOut b1:sprEmp b2:triDeg b3:triBox; 一期默认0只计数)
    bool enableDynamicRing = false;    // PS2X_DX11_DYNAMIC_RING: primsBuf DYNAMIC+DISCARD 替代 UpdateSubresource
    uint8_t perfProbeMode = 0u;         // PS2X_DX11_PERF_PROBE(0|1|2) / PS2X_DX11_NULL_PS=1(=1); 1/2态【实现待定】
    // 一期诊断开关（默认 OFF，关闭时零 QPC；具体采样字段【实现待定】）
    bool enableFrameDiag = false;       // PS2X_DX11_FRAME_DIAG（增 prims/draws/coveredPx/area/kicks/64哈希/>500ms尖刺）
    bool enablePrimDiag = false;        // PS2X_DX11_PRIM_DIAG（每60帧 Top-3(type,fb,zb,tex)与邻帧顶点哈希）
    bool enableCoveredPx = false;      // PS2X_DX11_COVERED_PX（CPU 几何覆盖估计计入 coveredPx_）
    bool enableHwRtSurvey = false;     // PS2X_DX11_HW_RT_SURVEY（纯计数调研：ZTST/zmask/ABE/ALPHA/ATST/AFAIL/PSM/页重叠）
    uint32_t surveyEvery = 60u;        // PS2X_DX11_SURVEY_EVERY: [1,3600]
    bool enableUpdDiag = false;        // PS2X_DX11_UPD_DIAG（上传路径 QPC 分解）
    uint32_t updEvery = 60u;           // PS2X_DX11_UPD_EVERY: [1,3600]
    // PS2X_DX11_INST_SLOT：一期不做；PS2X_DX11_PRESENT_INTERVAL：二期交换链【实现待定】

    // ---- v2 第二轮补读同步（第 29 轮口径）----
    bool enableShaderCache = false;       // PS2X_DX11_SHADER_CACHE: 0..1（DXBC 磁盘缓存，默认 OFF）
    bool presentFallback = true;          // PS2X_GS_PRESENT_FALLBACK: 非黑像素≤256 时用上下文帧
    bool skipVk = false;                 // PS2X_DX11_SKIP_VK: 本项目无 VK，仅记录口径，不接 Vulkan
    uint32_t ringBytes = 32u * 1024u * 1024u; // PS2X_DX11_RING_BYTES: clamp 16..64 MiB，320B 对齐

    // ---- round2 增量（digest R2-21..R2-81）：新行为默认 ON，env 可回退旧行为 ----
    // R2-1：不在每图元 Flush/Sync/PushGpu，排空只在批边界做一次。
    //       PS2X_DX11_BATCH_DRAIN=0 回退到旧的每图元排空（旧代码保留）。
    bool batchFlushDrain = true;
    // R2-2：脏页按 bbox 像素区间逐行估算，不再整行 fbw*64*bpp 标脏。
    //       PS2X_DX11_PRECISE_PAGES=0 回退整行估算（旧 EstimateTargetPages 保留）。
    bool preciseDirtyPages = true;
    // R2-3：同状态键连续图元合批进一次 Draw(4*n)，状态变化才 flush。
    //       PS2X_DX11_SAME_STATE_BATCH=0 回退逐图元 Draw。
    bool sameStateBatching = false;   // PS2X_DX11_SAME_STATE_BATCH: 0..1（回放验证前保守默认关）
    // R2-4：纹理采样只读副本（SRV）路径；round2-fix 默认 ON，关闭时 tme 仍回退 CPU。
    bool enableTextureSampling = true;  // PS2X_DX11_TEXTURE_SAMPLE: 0..1
    // R2-4：CLUT 256×1 查找表采样（T8/T4 索引）；round2-fix 仍默认 OFF（调色板路径未验）。
    bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1
    bool enableCsm2Clut = false;        // PS2X_DX11_CLUT_CSM2: 0..1（默认 0，CSM2 保守回退 CPU）
    // R2-4：放开混合门（走已有 mapBlend/blend state）；round2-fix 默认 ON，不支持组合仍回退。
    bool hwBlendOpen = false;           // PS2X_DX11_HW_BLEND: 0..1（混合未实测前保守默认关）
    // R2-5：Present 仅回拷显示区域/无 GPU 脏页时跳过 PullGpu；PS2X_DX11_REGION_PULL=0 恢复整块回拷。
    bool regionPresentPull = true;
    // Q1：Present 显示路径用双 staging + EVENT 非阻塞异步回读；其他路径/回放比对强制同步。
    //       PS2X_DX11_ASYNC_PULL=1 放开；默认 0 保守同步路径不变。enableCompare 开启时强制同步。
    bool asyncPull = false;
    // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
    bool statsLogging = false;
};

const GSDx11Config &LoadGSDx11ConfigFromEnv();

inline bool IsDx11BackendRequestedFromEnv() noexcept
{
    return LoadGSDx11ConfigFromEnv().backend == GSDx11BackendChoice::Dx11;
}

inline const char *FailTestModeName(GSDx11FailTestMode mode) noexcept
{
    switch (mode)
    {
    case GSDx11FailTestMode::Context: return "context";
    case GSDx11FailTestMode::Shaders: return "shaders";
    case GSDx11FailTestMode::None:
    default: return "none";
    }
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


### round4 V2 抽取（未合入）

----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h -----
#pragma once

#include "runtime/gs/gs_types.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <wrl/client.h>
#endif

#include <array>
#include <cstdint>
#include <vector>

enum class GSDx11RasterPath : uint8_t
{
    UavSoft = 0, // UAV 软件光栅路径：无 ROP 保序，保留全对 bbox 冲突拆批，统一 TRIANGLELIST
    HwRt = 1,    // 硬件 RTV 光栅路径：ROP/Early-Z 严格保序，不因 bbox 重叠拆批，统一 TRIANGLELIST
};

// LIST 拓扑下受影响顶点数/索引数常量集中定义（彻底消除 TRIANGLESTRIP 魔数 4u）
struct GSDx11ListGeometryLimits
{
    static constexpr uint32_t kTriangleVertexCount = 3u;
    static constexpr uint32_t kSpriteListVertexCount = 6u;     // 非索引 LIST：2 三角形共 6 顶点
    static constexpr uint32_t kSpriteIndexedVertexCount = 4u;  // 静态 IB 模式：4 角点
    static constexpr uint32_t kSpriteIndexedIndexCount = 6u;   // 静态 IB 模式：{0,1,2, 0,2,3}
    static constexpr uint32_t kUavQuadListVertexCount = 6u;    // UAV 实例盒：由原 STRIP 4 顶点改为 LIST 6 顶点
    static constexpr uint32_t kMaxIndexedSprites = 2048u;      // 2048*4 = 8192 < 65535，安全避开 R16_UINT 0xFFFF
    static constexpr uint32_t kDefaultMaxVertices = 12288u;    // 3 与 6 的公倍数（4096 三角形或 2048 Sprite）
    static constexpr uint32_t kDefaultMaxPrims = 256u;         // 对齐 config_.batchMaxPrims 上限
};

// 16B 对齐批顶点（禁止拿 sizeof(Vertex) 当 alignment；对齐量固定为 2 的幂 16B）
struct alignas(16) GSDx11BatchVertex
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float q = 1.0f;

    float s = 0.0f;
    float t = 0.0f;
    uint32_t rgba = 0u;
    uint32_t fogAndFlags = 0u;

    float uvScaleX = 1.0f;
    float uvScaleY = 1.0f;
    uint32_t pad0 = 0u;
    uint32_t pad1 = 0u;
};

static_assert(alignof(GSDx11BatchVertex) == 16u, "GSDx11BatchVertex must be 16-byte aligned");
static_assert(sizeof(GSDx11BatchVertex) == 48u, "GSDx11BatchVertex size must be 48 bytes");

// UAV 非重叠实例数据（若启用实例盒发射，配合 TRIANGLELIST DrawInstanced(6, instanceCount, 0, 0)）
struct alignas(16) GSDx11UavInstanceBox
{
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
};

static_assert(alignof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox must be 16-byte aligned");
static_assert(sizeof(GSDx11UavInstanceBox) == 16u, "GSDx11UavInstanceBox size must be 16 bytes");

struct GSDx11ClippedBox
{
    bool valid = false;
    int32_t minX = 0;
    int32_t minY = 0;
    int32_t maxX = 0;
    int32_t maxY = 0;

    bool Overlaps(const GSDx11ClippedBox &o) const noexcept
    {
        if (!valid || !o.valid)
        {
            return false;
        }
        return !(maxX < o.minX || o.maxX < minX || maxY < o.minY || o.maxY < minY);
    }

    void Expand(const GSDx11ClippedBox &o) noexcept
    {
        if (!o.valid)
        {
            return;
        }
        if (!valid)
        {
            *this = o;
            return;
        }
        minX = (o.minX < minX) ? o.minX : minX;
        minY = (o.minY < minY) ? o.minY : minY;
        maxX = (o.maxX > maxX) ? o.maxX : maxX;
        maxY = (o.maxY > maxY) ? o.maxY : maxY;
    }
};

// 完整合批状态键（与仓库 DrawStateSig B4 口径完全对齐，并保留 epoch 字段防止两套键漂移）
struct GSDx11BatchKey
{
    // Frame / Scissor / XYOffset / Misc
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t fpsm = 0u;
    uint32_t fbmsk = 0u;
    uint16_t scissorX0 = 0u;
    uint16_t scissorY0 = 0u;
    uint16_t scissorX1 = 0u;
    uint16_t scissorY1 = 0u;
    uint16_t xyOffX = 0u;
    uint16_t xyOffY = 0u;
    uint64_t fba = 0u;
    uint64_t scanmsk = 0u;

    // Depth（仓库 ZMSK 极性：zmask=1 允许写入；键原样记录，门禁由 hwEvaluate 裁决）
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    uint8_t zte = 0u;
    uint8_t ztst = 0u;
    uint8_t zmask = 0u;

    // Alpha test / DATE / PABE
    uint8_t ate = 0u;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    uint8_t date = 0u;
    uint8_t datm = 0u;
    uint8_t pabe = 0u;

    // Alpha blend / Fog / Color clamp / Dither
    uint8_t abe = 0u;
    uint8_t alphaKind = 0u;
    uint8_t csel = 0u;
    uint8_t bsel = 0u;
    uint8_t asel = 0u;
    uint8_t dsel = 0u;
    uint8_t alphaFix = 0u;
    uint8_t fge = 0u;
    uint8_t fogR = 0u;
    uint8_t fogG = 0u;
    uint8_t fogB = 0u;
    uint64_t colclamp = 0u;
    uint64_t dthe = 0u;
    uint64_t dimx = 0u;

    // Primitive & Texture configuration（补齐 texclut/cld/tex1/ctxt，含 CLUT 与纹理失效序号）
    uint8_t iip = 0u;
    uint8_t tme = 0u;
    uint8_t fst = 0u;
    uint8_t aa1 = 0u;
    uint8_t ctxt = 0u;
    uint8_t linearFilter = 0u;
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t tpsm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint8_t cld = 0u;
    uint8_t cbw = 0u;
    uint8_t cou = 0u;
    uint16_t cov = 0u;
    uint64_t clamp = 0u;
    uint32_t tex1Mmin = 0u;
    uint32_t tex1Pack = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint64_t clutEpoch = 0u;
    uint64_t texCacheEpoch = 0u;

    bool operator==(const GSDx11BatchKey &o) const noexcept;
    bool operator!=(const GSDx11BatchKey &o) const noexcept { return !(*this == o); }
};

// 单批共享常量槽（16B 对齐，整批所有图元复用同一槽位）
struct alignas(16) GSDx11BatchConstants
{
    float rtWidth = 640.0f;
    float rtHeight = 448.0f;
    float xyOffsetX = 0.0f;
    float xyOffsetY = 0.0f;

    uint32_t fst = 0u;
    uint32_t tme = 0u;
    uint32_t tfx = 0u;
    uint32_t tcc = 1u;

    uint32_t ate = 0u;
    uint32_t atst = 1u;
    uint32_t aref = 0u;
    uint32_t afail = 0u;

    uint32_t fge = 0u;
    uint32_t colclamp = 1u;
    uint32_t alphaKind = 0u;
    uint32_t alphaFix = 0u;

    float fogR = 0.0f;
    float fogG = 0.0f;
    float fogB = 0.0f;
    float zScale = 1.0f;
};

static_assert((sizeof(GSDx11BatchConstants) % 16u) == 0u, "CB must be 16-byte multiple");

enum class GSDx11RingStatus : uint8_t
{
    Ok = 0,
    Overflow = 1,
    DeviceLost = 2,
    InvalidRequest = 3,
};

struct GSDx11BatchStats
{
    uint64_t batchesSubmitted = 0u;
    uint64_t indexedSpriteBatches = 0u;
    uint64_t primsMerged = 0u;
    uint64_t verticesSubmitted = 0u;
    uint64_t indicesSubmitted = 0u;
    uint64_t culledByScissor = 0u;
    uint64_t stateChangeFlushes = 0u;
    uint64_t uavOverlapSplits = 0u;
    uint64_t ringOverflows = 0u;
    uint64_t spillDraws = 0u;
};

#ifdef _WIN32
// -----------------------------------------------------------------------------
// 安全动态顶点环 + 溢出 Spill VB + 静态 Sprite IB（2 的幂对齐、显式溢出、不越界回绕）
// -----------------------------------------------------------------------------
class GSDx11BatchVertexRing
{
public:
    static constexpr uint32_t kMinAlignment = 16u;

    bool Initialize(ID3D11Device *device, uint32_t capacityBytes);
    void Shutdown() noexcept;

    // 写入动态环：段内 WRITE_NO_OVERWRITE，回绕时 WRITE_DISCARD；超容量显式返回 Overflow
    GSDx11RingStatus Upload(ID3D11Device *device,
                            ID3D11DeviceContext *ctx,
                            const void *data,
                            uint32_t byteSize,
                            uint32_t alignmentBytes,
                            ID3D11Buffer *&outBuffer,
                            uint32_t &outByteOffset);

    // 溢出通道：按需扩容独立的 drawSpillVb_，与主环完全隔离
    GSDx11RingStatus UploadSpill(ID3D11Device *device,
                                 ID3D11DeviceContext *ctx,
                                 const void *data,
                                 uint32_t byteSize,
                                 ID3D11Buffer *&outBuffer,
                                 uint32_t &outByteOffset);

    // UAV 实例盒上传辅助（16B 对齐；若超主环容量自动走独立 spill，避免破坏主顶点流）
    GSDx11RingStatus UploadUavInstances(ID3D11Device *device,
                                        ID3D11DeviceContext *ctx,
                                        const GSDx11UavInstanceBox *boxes,
                                        uint32_t instanceCount,
                                        ID3D11Buffer *&outBuffer,
                                        uint32_t &outByteOffset,
                                        bool &outUsedSpill);

    // 上传本批共享常量槽（整批 1 次 Map(DISCARD)）
    bool UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb);
    ID3D11Buffer *ConstantBuffer() const noexcept { return batchCb_.Get(); }
    ID3D11Buffer *StaticSpriteIndexBuffer() const noexcept { return staticSpriteIb_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> ringVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> drawSpillVb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> batchCb_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> staticSpriteIb_;
    uint32_t capacityBytes_ = 0u;
    uint32_t cursorBytes_ = 0u;
    uint32_t spillCapacityBytes_ = 0u;
};

// -----------------------------------------------------------------------------
// 参数级状态与绑定去重器（只比较单个 setter 参数，不做整管线跳过）
// -----------------------------------------------------------------------------
class GSDx11ParamDedup
{
public:
    void InvalidateAll() noexcept;

    void SetShaders(ID3D11DeviceContext *ctx, ID3D11VertexShader *vs, ID3D11PixelShader *ps) noexcept;
    void SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                   ID3D11InputLayout *il,
                                   D3D11_PRIMITIVE_TOPOLOGY topo) noexcept;
    void SetVertexBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *vb, uint32_t stride, uint32_t offset) noexcept;
    void SetIndexBuffer(ID3D11DeviceContext *ctx, ID3D11Buffer *ib, DXGI_FORMAT fmt, uint32_t offset) noexcept;
    void SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept;
    void SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept;
    void SetScissorRect(ID3D11DeviceContext *ctx, int32_t left, int32_t top, int32_t right, int32_t bottom) noexcept;

private:
    ID3D11VertexShader *vs_ = nullptr;
    ID3D11PixelShader *ps_ = nullptr;
    ID3D11InputLayout *il_ = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11Buffer *vb0_ = nullptr;
    uint32_t vbStride_ = 0u;
    uint32_t vbOffset_ = 0xFFFFFFFFu;
    ID3D11Buffer *ib_ = nullptr;
    DXGI_FORMAT ibFmt_ = DXGI_FORMAT_UNKNOWN;
    uint32_t ibOffset_ = 0xFFFFFFFFu;
    ID3D11Buffer *cb0_ = nullptr;
    bool vpValid_ = false;
    float vpW_ = 0.0f;
    float vpH_ = 0.0f;
    bool scValid_ = false;
    int32_t scL_ = 0;
    int32_t scT_ = 0;
    int32_t scR_ = 0;
    int32_t scB_ = 0;
};
#endif

// -----------------------------------------------------------------------------
// 同状态图元合批累积器（全 TRIANGLELIST；HW_RT 不拆批；UAV 软路径全对 bbox 精确拆批）
// -----------------------------------------------------------------------------
class GSDx11BatchAccumulator
{
public:
    explicit GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch = GSDx11ListGeometryLimits::kDefaultMaxVertices,
                                    uint32_t maxPrimsPerBatch = GSDx11ListGeometryLimits::kDefaultMaxPrims);

    void ConfigureLimits(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch) noexcept;
    void Reset() noexcept;
    bool Empty() const noexcept { return !active_ || vertices_.empty(); }
    const GSDx11BatchKey &Key() const noexcept { return key_; }
    const GSDx11ClippedBox &BatchBox() const noexcept { return batchBox_; }
    const std::vector<GSDx11BatchVertex> &Vertices() const noexcept { return vertices_; }
    const std::vector<GSDx11UavInstanceBox> &UavBoxes() const noexcept { return uavBoxes_; }
    uint32_t PrimitiveCount() const noexcept { return primCount_; }
    bool IsIndexedSpriteBatch() const noexcept { return indexedSpriteMode_ && primCount_ > 0u; }
    uint32_t DrawVertexCount() const noexcept { return static_cast<uint32_t>(vertices_.size()); }
    uint32_t DrawIndexCount() const noexcept
    {
        return indexedSpriteMode_ ? (primCount_ * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount) : 0u;
    }
    const GSDx11BatchStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSDx11BatchStats{}; }

    // 计算当前图元在指定模式下展开的顶点数（非索引 LIST：三角 3 / Sprite 6；静态 IB Sprite：4）
    static uint32_t ExpandedVertexCount(const GSPrimitiveBatch &batch, bool allowIndexedSprite) noexcept;

    // 裁剪 bbox 并剔除屏外/退化图元
    static GSDx11ClippedBox ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept;
    static GSDx11BatchKey BuildBatchKey(const GSPrimitiveBatch &batch,
                                        uint8_t alphaKind,
                                        uint64_t clutEpoch,
                                        uint64_t texCacheEpoch) noexcept;

    // 判定新图元是否可直接并入当前批次（false 表示需要先 Flush 再开新批）
    bool CanMerge(const GSDx11BatchKey &newKey,
                  const GSDx11ClippedBox &newBox,
                  bool isSprite,
                  bool allowIndexedSprite,
                  GSDx11RasterPath path) const noexcept;

    // 展开并追加图元（全 TRIANGLELIST 口径；纯 Sprite 且开启静态 IB 时按 4 顶点紧凑写入）
    bool AppendPrimitive(const GSPrimitiveBatch &batch,
                         const GSDx11BatchKey &newKey,
                         const GSDx11ClippedBox &newBox,
                         GSDx11RasterPath path,
                         bool allowIndexedSprite,
                         bool recordDiagnostics);

    void RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept;
    void RecordCulledPrimitive(bool recordDiagnostics) noexcept;
    void RecordSplitReason(bool stateChanged, bool uavOverlap, bool recordDiagnostics) noexcept;

private:
    bool HasUavBoxConflict(const GSDx11ClippedBox &newBox) const noexcept;

    bool active_ = false;
    bool indexedSpriteMode_ = false;
    uint32_t maxVertices_ = GSDx11ListGeometryLimits::kDefaultMaxVertices;
    uint32_t maxPrims_ = GSDx11ListGeometryLimits::kDefaultMaxPrims;
    uint32_t primCount_ = 0u;
    GSDx11BatchKey key_{};
    GSDx11ClippedBox batchBox_{};
    std::vector<GSDx11ClippedBox> primBoxes_; // UAV 全对相交精确检测表（避免 Union AABB 假阳性拆批）
    std::vector<GSDx11BatchVertex> vertices_;
    std::vector<GSDx11UavInstanceBox> uavBoxes_;
    GSDx11BatchStats stats_{};
};
----- END FILE -----


----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp -----
#include "gs_dx11_batcher.h"

#include "runtime/gs/dx11/gs_dx11_regs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
bool IsPow2(uint32_t v) noexcept
{
    return v != 0u && (v & (v - 1u)) == 0u;
}

uint32_t AlignUpPow2(uint32_t v, uint32_t alignPow2) noexcept
{
    return (v + alignPow2 - 1u) & ~(alignPow2 - 1u);
}

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

GSDx11BatchVertex PackVertex(const GSVertex &src, const GSDrawState &st, const GSVertex &prov) noexcept
{
    GSDx11BatchVertex out{};
    out.x = src.x;
    out.y = src.y;
    out.z = static_cast<float>(src.z);
    out.q = st.prim.fst ? 1.0f : src.q;
    if (st.prim.fst)
    {
        out.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        out.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        out.s = src.s;
        out.t = src.t;
    }
    const GSVertex &col = st.prim.iip ? src : prov;
    out.rgba = PackRgba8(col.r, col.g, col.b, col.a);
    out.fogAndFlags = static_cast<uint32_t>(src.fog);
    out.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, st.textureWidth));
    out.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, st.textureHeight));
    return out;
}
} // namespace

bool GSDx11BatchKey::operator==(const GSDx11BatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && ctxt == o.ctxt &&
           linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           cld == o.cld && cbw == o.cbw && cou == o.cou && cov == o.cov &&
           clamp == o.clamp && tex1Mmin == o.tex1Mmin && tex1Pack == o.tex1Pack &&
           ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

#ifdef _WIN32
bool GSDx11BatchVertexRing::Initialize(ID3D11Device *device, uint32_t capacityBytes)
{
    Shutdown();
    if (device == nullptr || capacityBytes < 65536u)
    {
        return false;
    }

    // 向上取 64KB 对齐（保证 16B 对齐与合理 DMA 粒度）
    capacityBytes_ = AlignUpPow2(capacityBytes, 65536u);

    D3D11_BUFFER_DESC vbDesc{};
    vbDesc.ByteWidth = capacityBytes_;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&vbDesc, nullptr, &ringVb_)))
    {
        Shutdown();
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = static_cast<UINT>(sizeof(GSDx11BatchConstants));
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device->CreateBuffer(&cbDesc, nullptr, &batchCb_)))
    {
        Shutdown();
        return false;
    }

    // 预烘焙静态 Sprite 索引缓冲（TRIANGLELIST：每 Sprite 4 顶点映射 6 索引 {0,1,2, 0,2,3}）
    // 2048 * 6 * 2B = 24 KiB IMMUTABLE，每帧零 Map/拷贝，适合 HD4400 / DDR3-1333 UMA
    std::vector<uint16_t> spriteIndices;
    spriteIndices.resize(static_cast<size_t>(GSDx11ListGeometryLimits::kMaxIndexedSprites) *
                         GSDx11ListGeometryLimits::kSpriteIndexedIndexCount);
    for (uint32_t s = 0u; s < GSDx11ListGeometryLimits::kMaxIndexedSprites; ++s)
    {
        const uint16_t base = static_cast<uint16_t>(s * GSDx11ListGeometryLimits::kSpriteIndexedVertexCount);
        const size_t dst = static_cast<size_t>(s) * GSDx11ListGeometryLimits::kSpriteIndexedIndexCount;
        spriteIndices[dst + 0u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 1u] = static_cast<uint16_t>(base + 1u); // tr
        spriteIndices[dst + 2u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 3u] = static_cast<uint16_t>(base + 0u); // tl
        spriteIndices[dst + 4u] = static_cast<uint16_t>(base + 2u); // br
        spriteIndices[dst + 5u] = static_cast<uint16_t>(base + 3u); // bl
    }

    D3D11_BUFFER_DESC ibDesc{};
    ibDesc.ByteWidth = static_cast<UINT>(spriteIndices.size() * sizeof(uint16_t));
    ibDesc.Usage = D3D11_USAGE_IMMUTABLE;
    ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA ibInit{};
    ibInit.pSysMem = spriteIndices.data();
    if (FAILED(device->CreateBuffer(&ibDesc, &ibInit, &staticSpriteIb_)))
    {
        Shutdown();
        return false;
    }

    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
    return true;
}

void GSDx11BatchVertexRing::Shutdown() noexcept
{
    staticSpriteIb_.Reset();
    batchCb_.Reset();
    drawSpillVb_.Reset();
    ringVb_.Reset();
    capacityBytes_ = 0u;
    cursorBytes_ = 0u;
    spillCapacityBytes_ = 0u;
}

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
WebChannel 会话已建立并关闭 (SID=kXz1bj...KLfQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_d8560f8d22d1c323 requestId=r_500cc37efaeafd1f responseId=rc_2c250e1ff2e89a8e
生成遥测: 出 10.2K tok · 解码 16.0 t/s (峰值 583) · 端到端 13.5 t/s · 首字 69.0s · 总 752.1s
----- END FILE -----


----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.continuation_from_Upload.cpp -----
// 注：若需 UAV 实例盒 DrawIndexedInstanced(6, instCount, ...)，在 Initialize() 中同步创建以下静态单矩形 IB：
//   static constexpr uint16_t kUavQuadIdx[6] = {0u, 1u, 2u, 0u, 2u, 3u}; // TRIANGLELIST 两三角
//   D3D11_BUFFER_DESC qibDesc{sizeof(kUavQuadIdx), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0u, 0u, 0u};
//   D3D11_SUBRESOURCE_DATA qibInit{kUavQuadIdx, 0u, 0u};
//   device->CreateBuffer(&qibDesc, &qibInit, &staticUavQuadIb_);

GSDx11RingStatus GSDx11BatchVertexRing::Upload(ID3D11Device *device,
                                               ID3D11DeviceContext *ctx,
                                               const void *data,
                                               uint32_t byteSize,
                                               uint32_t alignmentBytes,
                                               ID3D11Buffer *&outBuffer,
                                               uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr || !ringVb_)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    const uint32_t safeAlign = (alignmentBytes >= kMinAlignment && IsPow2(alignmentBytes))
                                   ? alignmentBytes
                                   : kMinAlignment;

    // 单次请求超过主环容量时显式返回 Overflow，交由 UploadSpill 独立扩容，绝不越界回绕
    if (byteSize > capacityBytes_)
    {
        return GSDx11RingStatus::Overflow;
    }

    uint32_t alignedOffset = AlignUpPow2(cursorBytes_, safeAlign);
    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (alignedOffset > capacityBytes_ || (capacityBytes_ - alignedOffset) < byteSize)
    {
        // 主环回绕：使用 WRITE_DISCARD 通知驱动重命名底层缓冲，避免覆盖 GPU 在途顶点
        alignedOffset = 0u;
        mapType = D3D11_MAP_WRITE_DISCARD;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(ringVb_.Get(), 0u, mapType, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
                   ? GSDx11RingStatus::DeviceLost
                   : GSDx11RingStatus::Overflow;
    }

    std::memcpy(static_cast<uint8_t *>(mapped.pData) + alignedOffset, data, byteSize);
    ctx->Unmap(ringVb_.Get(), 0u);

    cursorBytes_ = alignedOffset + byteSize;
    outBuffer = ringVb_.Get();
    outByteOffset = alignedOffset;
    return GSDx11RingStatus::Ok;
}

GSDx11RingStatus GSDx11BatchVertexRing::UploadSpill(ID3D11Device *device,
                                                    ID3D11DeviceContext *ctx,
                                                    const void *data,
                                                    uint32_t byteSize,
                                                    ID3D11Buffer *&outBuffer,
                                                    uint32_t &outByteOffset)
{
    outBuffer = nullptr;
    outByteOffset = 0u;
    if (device == nullptr || ctx == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    if (data == nullptr || byteSize == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }

    // 64KiB 向上对齐扩容独立溢出 VB，与主环隔离
    const uint32_t neededCap = AlignUpPow2(std::max(byteSize, 65536u), 65536u);
    if (!drawSpillVb_ || spillCapacityBytes_ < neededCap)
    {
        drawSpillVb_.Reset();
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = neededCap;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&desc, nullptr, &drawSpillVb_)))
        {
            return GSDx11RingStatus::DeviceLost;
        }
        spillCapacityBytes_ = neededCap;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    const HRESULT hr = ctx->Map(drawSpillVb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped);
    if (FAILED(hr) || mapped.pData == nullptr)
    {
        return GSDx11RingStatus::DeviceLost;
    }
    std::memcpy(mapped.pData, data, byteSize);
    ctx->Unmap(drawSpillVb_.Get(), 0u);

    outBuffer = drawSpillVb_.Get();
    outByteOffset = 0u;
    return GSDx11RingStatus::Ok;
}

GSDx11RingStatus GSDx11BatchVertexRing::UploadUavInstances(ID3D11Device *device,
                                                           ID3D11DeviceContext *ctx,
                                                           const GSDx11UavInstanceBox *boxes,
                                                           uint32_t instanceCount,
                                                           ID3D11Buffer *&outBuffer,
                                                           uint32_t &outByteOffset,
                                                           bool &outUsedSpill)
{
    outUsedSpill = false;
    if (boxes == nullptr || instanceCount == 0u)
    {
        return GSDx11RingStatus::InvalidRequest;
    }
    // 16B/实例，超主环容量显式回退 spill，保证实例缓冲与顶点流同样不越界
    const uint32_t byteSize = instanceCount * static_cast<uint32_t>(sizeof(GSDx11UavInstanceBox));
    GSDx11RingStatus st = Upload(device, ctx, boxes, byteSize, kMinAlignment, outBuffer, outByteOffset);
    if (st == GSDx11RingStatus::Overflow)
    {
        outUsedSpill = true;
        st = UploadSpill(device, ctx, boxes, byteSize, outBuffer, outByteOffset);
    }
    return st;
}

bool GSDx11BatchVertexRing::UploadBatchConstants(ID3D11DeviceContext *ctx, const GSDx11BatchConstants &cb)
{
    if (ctx == nullptr || !batchCb_)
    {
        return false;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(batchCb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)) || mapped.pData == nullptr)
    {
        return false;
    }
    std::memcpy(mapped.pData, &cb, sizeof(GSDx11BatchConstants));
    ctx->Unmap(batchCb_.Get(), 0u);
    return true;
}

void GSDx11ParamDedup::InvalidateAll() noexcept
{
    vs_ = nullptr;
    ps_ = nullptr;
    il_ = nullptr;
    topo_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    vb0_ = nullptr;
    vbStride_ = 0u;
    vbOffset_ = 0xFFFFFFFFu;
    ib_ = nullptr;
    ibFmt_ = DXGI_FORMAT_UNKNOWN;
    ibOffset_ = 0xFFFFFFFFu;
    cb0_ = nullptr;
    vpValid_ = false;
    scValid_ = false;
}

void GSDx11ParamDedup::SetShaders(ID3D11DeviceContext *ctx,
                                  ID3D11VertexShader *vs,
                                  ID3D11PixelShader *ps) noexcept
{
    if (vs_ != vs)
    {
        ctx->VSSetShader(vs, nullptr, 0u);
        vs_ = vs;
    }
    if (ps_ != ps)
    {
        ctx->PSSetShader(ps, nullptr, 0u);
        ps_ = ps;
    }
}

void GSDx11ParamDedup::SetInputLayoutAndTopology(ID3D11DeviceContext *ctx,
                                                 ID3D11InputLayout *il,
                                                 D3D11_PRIMITIVE_TOPOLOGY topo) noexcept
{
    if (il_ != il)
    {
        ctx->IASetInputLayout(il);
        il_ = il;
    }
    if (topo_ != topo)
    {
        ctx->IASetPrimitiveTopology(topo);
        topo_ = topo;
    }
}

void GSDx11ParamDedup::SetVertexBuffer0(ID3D11DeviceContext *ctx,
                                        ID3D11Buffer *vb,
                                        uint32_t stride,
                                        uint32_t offset) noexcept
{
    if (vb0_ != vb || vbStride_ != stride || vbOffset_ != offset)
    {
        const UINT s = stride;
        const UINT o = offset;
        ctx->IASetVertexBuffers(0u, 1u, &vb, &s, &o);
        vb0_ = vb;
        vbStride_ = stride;
        vbOffset_ = offset;
    }
}

void GSDx11ParamDedup::SetIndexBuffer(ID3D11DeviceContext *ctx,
                                      ID3D11Buffer *ib,
                                      DXGI_FORMAT fmt,
                                      uint32_t offset) noexcept
{
    if (ib_ != ib || ibFmt_ != fmt || ibOffset_ != offset)
    {
        ctx->IASetIndexBuffer(ib, fmt, offset);
        ib_ = ib;
        ibFmt_ = fmt;
        ibOffset_ = offset;
    }
}

void GSDx11ParamDedup::SetConstantBuffer0(ID3D11DeviceContext *ctx, ID3D11Buffer *cb) noexcept
{
    if (cb0_ != cb)
    {
        ctx->VSSetConstantBuffers(0u, 1u, &cb);
        ctx->PSSetConstantBuffers(0u, 1u, &cb);
        cb0_ = cb;
    }
}

void GSDx11ParamDedup::SetViewport(ID3D11DeviceContext *ctx, float width, float height) noexcept
{
    if (!vpValid_ || vpW_ != width || vpH_ != height)
    {
        D3D11_VIEWPORT vp{0.0f, 0.0f, width, height, 0.0f, 1.0f};
        ctx->RSSetViewports(1u, &vp);
        vpW_ = width;
        vpH_ = height;
        vpValid_ = true;
    }
}

void GSDx11ParamDedup::SetScissorRect(ID3D11DeviceContext *ctx,
                                      int32_t left,
                                      int32_t top,
                                      int32_t right,
                                      int32_t bottom) noexcept
{
    if (!scValid_ || scL_ != left || scT_ != top || scR_ != right || scB_ != bottom)
    {
        D3D11_RECT r{left, top, right, bottom};
        ctx->RSSetScissorRects(1u, &r);
        scL_ = left;
        scT_ = top;
        scR_ = right;
        scB_ = bottom;
        scValid_ = true;
    }
}
#endif

GSDx11BatchAccumulator::GSDx11BatchAccumulator(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch)
{
    ConfigureLimits(maxVerticesPerBatch, maxPrimsPerBatch);
    vertices_.reserve(std::min(maxVertices_, 4096u));
    primBoxes_.reserve(maxPrims_);
    uavBoxes_.reserve(maxPrims_);
}

void GSDx11BatchAccumulator::ConfigureLimits(uint32_t maxVerticesPerBatch, uint32_t maxPrimsPerBatch) noexcept
{
    // 顶点上限向下对齐到 6 的倍数（3 与 6 公倍数），防止 Sprite 在批尾被半截断
    const uint32_t alignedVerts = (maxVerticesPerBatch / 6u) * 6u;
    maxVertices_ = std::max(300u, alignedVerts);
    maxPrims_ = std::clamp(maxPrimsPerBatch, 1u, GSDx11ListGeometryLimits::kMaxIndexedSprites);
}

void GSDx11BatchAccumulator::Reset() noexcept
{
    active_ = false;
    indexedSpriteMode_ = false;
    primCount_ = 0u;
    batchBox_ = GSDx11ClippedBox{};
    primBoxes_.clear();
    vertices_.clear();
    uavBoxes_.clear();
}

uint32_t GSDx11BatchAccumulator::ExpandedVertexCount(const GSPrimitiveBatch &batch, bool allowIndexedSprite) noexcept
{
    if (batch.state.prim.type == GS_PRIM_SPRITE)
    {
        return allowIndexedSprite
                   ? GSDx11ListGeometryLimits::kSpriteIndexedVertexCount
                   : GSDx11ListGeometryLimits::kSpriteListVertexCount;
    }
    return GSDx11ListGeometryLimits::kTriangleVertexCount;
}

GSDx11ClippedBox GSDx11BatchAccumulator::ComputeClippedBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11ClippedBox out{};
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const uint8_t reqCount = isSprite ? 2u : 3u;
    if (batch.vertexCount < reqCount)
    {
        return out;
    }

    float minX = batch.vertices[0].x;
    float maxX = batch.vertices[0].x;
    float minY = batch.vertices[0].y;
    float maxY = batch.vertices[0].y;
    for (uint8_t i = 1u; i < reqCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x);
        maxX = std::max(maxX, batch.vertices[i].x);
        minY = std::min(minY, batch.vertices[i].y);
        maxY = std::max(maxY, batch.vertices[i].y);
    }

    const GSScissorReg &sc = batch.state.context.scissor;
    const int32_t bx0 = std::max<int32_t>(sc.x0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max<int32_t>(sc.y0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min<int32_t>(sc.x1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min<int32_t>(sc.y1, static_cast<int32_t>(std::ceil(maxY)));
    if (bx1 < bx0 || by1 < by0)
    {
        return out;
    }

    out.valid = true;
    out.minX = bx0;
    out.minY = by0;
    out.maxX = bx1;
    out.maxY = by1;
    return out;
}

GSDx11BatchKey GSDx11BatchAccumulator::BuildBatchKey(const GSPrimitiveBatch &batch,
                                                     uint8_t alphaKind,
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
    k.fbw = std::max(1u, ctx.frame.fbw);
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
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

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
    k.dimx = st.dimx;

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
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k)) << 8u);
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}

bool GSDx11BatchAccumulator::HasUavBoxConflict(const GSDx11ClippedBox &newBox) const noexcept
{
    // Union AABB O(1) 快速放行；仅相交时遍历 primBoxes_ 全对精确检测，避免漏拆 A-C 跨接并消除假阳性
    if (!batchBox_.Overlaps(newBox))
    {
        return false;
    }
    for (const GSDx11ClippedBox &existing : primBoxes_)
    {
        if (existing.Overlaps(newBox))
        {
            return true;
        }
    }
    return false;
}

bool GSDx11BatchAccumulator::CanMerge(const GSDx11BatchKey &newKey,
                                      const GSDx11ClippedBox &newBox,
                                      bool isSprite,
                                      bool allowIndexedSprite,
                                      GSDx11RasterPath path) const noexcept
{
    if (!active_)
    {
        return true;
    }
    if (key_ != newKey || primCount_ >= maxPrims_)
    {
        return false;
    }

    const bool wantIndexed = (allowIndexedSprite && isSprite);
    if (indexedSpriteMode_ != wantIndexed)
    {
        return false;
    }
    if (indexedSpriteMode_ && primCount_ >= GSDx11ListGeometryLimits::kMaxIndexedSprites)
    {
        return false;
    }

    const uint32_t expandedVertCount =
        isSprite ? (indexedSpriteMode_ ? GSDx11ListGeometryLimits::kSpriteIndexedVertexCount
                                       : GSDx11ListGeometryLimits::kSpriteListVertexCount)
                 : GSDx11ListGeometryLimits::kTriangleVertexCount;
    if (vertices_.size() + expandedVertCount > maxVertices_)
    {
        return false;
    }

    if (path == GSDx11RasterPath::UavSoft && HasUavBoxConflict(newBox))
    {
        return false;
    }
    return true;
}

bool GSDx11BatchAccumulator::AppendPrimitive(const GSPrimitiveBatch &batch,
                                             const GSDx11BatchKey &newKey,
                                             const GSDx11ClippedBox &newBox,
                                             GSDx11RasterPath path,
                                             bool allowIndexedSprite,
                                             bool recordDiagnostics)
{
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    if (!CanMerge(newKey, newBox, isSprite, allowIndexedSprite, path))
    {
        return false;
    }

    if (!active_)
    {
        active_ = true;
        indexedSpriteMode_ = (allowIndexedSprite && isSprite);
        key_ = newKey;
        batchBox_ = newBox;
        primCount_ = 0u;
    }
    else
    {
        batchBox_.Expand(newBox);
    }

    const GSDrawState &st = batch.state;
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        GSDx11BatchVertex tl = PackVertex(v0, st, v1);
        GSDx11BatchVertex br = PackVertex(v1, st, v1);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSDx11BatchVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSDx11BatchVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        if (indexedSpriteMode_)
        {
            vertices_.push_back(tl);
            vertices_.push_back(tr);
            vertices_.push_back(br);
            vertices_.push_back(bl);
        }
        else
        {
            vertices_.push_back(tl);
            vertices_.push_back(tr);
            vertices_.push_back(br);
            vertices_.push_back(tl);
            vertices_.push_back(br);
            vertices_.push_back(bl);
        }
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        vertices_.push_back(PackVertex(batch.vertices[0], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[1], st, prov));
        vertices_.push_back(PackVertex(batch.vertices[2], st, prov));
    }

    if (path == GSDx11RasterPath::UavSoft)
    {
        primBoxes_.push_back(newBox);
        GSDx11UavInstanceBox inst{};
        inst.minX = static_cast<float>(newBox.minX);
        inst.minY = static_cast<float>(newBox.minY);
        inst.maxX = static_cast<float>(newBox.maxX);
        inst.maxY = static_cast<float>(newBox.maxY);
        uavBoxes_.push_back(inst);
    }

    ++primCount_;
    if (recordDiagnostics)
    {
        ++stats_.primsMerged;
    }
    return true;
}

void GSDx11BatchAccumulator::RecordFlushedBatch(bool hadOverflow, bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    ++stats_.batchesSubmitted;
    if (indexedSpriteMode_)
    {
        ++stats_.indexedSpriteBatches;
        stats_.indicesSubmitted += DrawIndexCount();
    }
    stats_.verticesSubmitted += vertices_.size();
    if (hadOverflow)
    {
        ++stats_.ringOverflows;
        ++stats_.spillDraws;
    }
}

void GSDx11BatchAccumulator::RecordCulledPrimitive(bool recordDiagnostics) noexcept
{
    if (recordDiagnostics)
    {
        ++stats_.culledByScissor;
    }
}

void GSDx11BatchAccumulator::RecordSplitReason(bool stateChanged,
                                               bool uavOverlap,
                                               bool recordDiagnostics) noexcept
{
    if (!recordDiagnostics)
    {
        return;
    }
    if (stateChanged)
    {
        ++stats_.stateChangeFlushes;
    }
    else if (uavOverlap)
    {
        ++stats_.uavOverlapSplits;
    }
}
```
=== END FILE ===

---

### 二、与现有 `FlushPending / BindAndDrawGroup` 的共存合入补丁

#### 1. 配置开关定义与关系

- **落点**：`include/runtime/gs/dx11/gs_dx11_config.h`（`GSDx11Config` 末尾追加）与 `src/lib/gs/dx11/gs_dx11_config.cpp`（`LoadGSDx11ConfigFromEnv()` 末尾追加）：

```cpp
// include/runtime/gs/dx11/gs_dx11_config.h（struct GSDx11Config 末尾）
    // Q3 batcherV2 共存开关：默认 OFF 走现有 FlushPending / BindAndDrawGroup
    bool useBatcherV2 = false;          // PS2X_DX11_BATCHER_V2: 0..1
    bool useBatcherV2SpriteIb = false;  // PS2X_DX11_BATCHER_V2_SPRITE_IB: 0..1（仅纯 Sprite 批启用静态 IB）
    bool useBatcherV2UavInst = false;   // PS2X_DX11_BATCHER_V2_UAV_INST: 0..1（UAV 盒 DrawIndexedInstanced(6, n)）

// src/lib/gs/dx11/gs_dx11_config.cpp（LoadGSDx11ConfigFromEnv 末尾）
    cfg.useBatcherV2 = ReadEnvBool("PS2X_DX11_BATCHER_V2", cfg.useBatcherV2);
    cfg.useBatcherV2SpriteIb = ReadEnvBool("PS2X_DX11_BATCHER_V2_SPRITE_IB", cfg.useBatcherV2SpriteIb);
    cfg.useBatcherV2UavInst = ReadEnvBool("PS2X_DX11_BATCHER_V2_UAV_INST", cfg.useBatcherV2UavInst);
```

- **与现有开关的关系**：
  - `useBatcherV2=false`（默认）：完全走旧路径，`enableBatching` / `sameStateBatching` / `enableHwRt` 行为零变化。
  - `useBatcherV2=true`：仅当 `batcherV2Ready_ == true` 时生效（否则自动降级回旧 `FlushPending`）；`enableHwRt` 决定 `activeRasterPath_`（`HwRt` vs `UavSoft`）；`enableBatching == false && sameStateBatching == false` 时强制 `v2MaxPrims = 1u` 保持逐图元保序。

#### 2. `GSDx11Backend` 成员与函数级补丁

**落点 A**：`include/runtime/gs/dx11/gs_dx11_backend.h`（`private:` 成员区追加）：

```h
    // Q3 batcherV2 共存成员（与 pending_ 严格互斥；pendingV2Source_ 用于 DeviceLost 保序回退 CPU）
    bool batcherV2Ready_ = false;
    uint64_t texCacheEpoch_ = 0u;
    GSDx11RasterPath activeRasterPath_ = GSDx11RasterPath::UavSoft;
    GSDx11BatchAccumulator batcherV2_;
    GSDx11BatchVertexRing batchRingV2_;
    GSDx11ParamDedup paramDedupV2_;
    std::vector<PendingBatch> pendingV2Source_;

    bool IsBatcherV2Active() const noexcept { return config_.useBatcherV2 && batcherV2Ready_; }
    void EnqueueBatcherV2Locked(const GSPrimitiveBatch &batch,
                                const GSDx11BlendMapping &bm,
                                const GSDx11Bbox &box) noexcept;
    void FlushBatcherV2Locked() noexcept;
```

**落点 B**：`src/lib/gs/dx11/gs_dx11_backend.cpp`（初始化、`Submit`、`EnqueueBatcherV2Locked`、`FlushBatcherV2Locked`、`FlushPending`、`Reset` / `TextureFlush` / `OnDeviceLost` / `MaybeLogStats`）：

```cpp
// [B1] TryInitializeDevice() 末尾（return true; 前插入）
    batcherV2Ready_ = false;
    activeRasterPath_ = config_.enableHwRt ? GSDx11RasterPath::HwRt : GSDx11RasterPath::UavSoft;
    if (config_.useBatcherV2)
    {
        const uint32_t v2MaxPrims =
            (config_.enableBatching || config_.sameStateBatching)
                ? std::clamp(config_.batchMaxPrims, 1u, GSDx11ListGeometryLimits::kDefaultMaxPrims)
                : 1u;
        batcherV2_.ConfigureLimits(GSDx11ListGeometryLimits::kDefaultMaxVertices, v2MaxPrims);
        const uint32_t ringCap = std::clamp(config_.ringBytes / 4u, 256u * 1024u, 8u * 1024u * 1024u);
        if (batchRingV2_.Initialize(device_->Device(), ringCap))
        {
            paramDedupV2_.InvalidateAll();
            batcherV2Ready_ = true;
        }
    }
    return true;
```

```cpp
// [B2] Submit() 完整替换
void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    if (!IsBatcherV2Active() && !config_.enableBatching && !config_.sameStateBatching && !pending_.empty())
    {
        FlushPending();
    }

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending(); // 按激活路径排空后再回退 CPU，保证与挂起图元严格保序
        if (vram_) vram_->PullGpu();
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        return;
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);

    if (IsBatcherV2Active())
    {
        EnqueueBatcherV2Locked(batch, bm, box);
    }
    else
    {
        pending_.push_back(PendingBatch{batch, bm, box});
    }

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(batch.state.context.frame.fbp, batch.state.context.frame.fbw,
                                       batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(batch.state.context.zbuf.zbp, batch.state.context.frame.fbw,
                                       batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // 仓库 ZMSK 极性：zmask=1 允许深度写入，随 zmask 跟踪深度页
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}
```

```cpp
// [B3] EnqueueBatcherV2Locked() 与 FlushBatcherV2Locked()（插入在 FlushPending() 之前）
void GSDx11Backend::EnqueueBatcherV2Locked(const GSPrimitiveBatch &batch,
                                           const GSDx11BlendMapping &bm,
                                           const GSDx11Bbox &box) noexcept
{
    const bool recordDiag = config_.statsLogging || config_.enableFrameDiag;
    const GSDx11ClippedBox clipped = GSDx11BatchAccumulator::ComputeClippedBbox(batch);
    if (!clipped.valid)
    {
        batcherV2_.RecordCulledPrimitive(recordDiag);
        return;
    }

    const uint8_t alphaKind = static_cast<uint8_t>(bm.kind);
    const GSDx11BatchKey key =
        GSDx11BatchAccumulator::BuildBatchKey(batch, alphaKind, clutMemoEpoch_, texCacheEpoch_);
    const bool isSprite = (batch.state.prim.type == GS_PRIM_SPRITE);
    const bool allowSpriteIb = config_.useBatcherV2SpriteIb && (batchRingV2_.StaticSpriteIndexBuffer() != nullptr);

    if (!batcherV2_.CanMerge(key, clipped, isSprite, allowSpriteIb, activeRasterPath_))
    {
        const bool stateChanged = (!batcherV2_.Empty() && batcherV2_.Key() != key);
        const bool uavOverlap = (!stateChanged && activeRasterPath_ == GSDx11RasterPath::UavSoft);
        batcherV2_.RecordSplitReason(stateChanged, uavOverlap, recordDiag);
        FlushBatcherV2Locked();
        if (deviceLost_)
        {
            if (cpu_) cpu_->Submit(batch); // 已进入粘性 DeviceLost，新图元按序直落 CPU
            return;
        }
    }

    if (batcherV2_.AppendPrimitive(batch, key, clipped, activeRasterPath_, allowSpriteIb, recordDiag))
    {
        pendingV2Source_.push_back(PendingBatch{batch, bm, box});
    }
}

void GSDx11Backend::FlushBatcherV2Locked() noexcept
{
    if (batcherV2_.Empty())
    {
        pendingV2Source_.clear();
        return;
    }

    // 失败保序回退：先按原始顺序重放当前批已累积的全部图元给 CPU，再清空 V2 状态
    auto fallbackSourceToCpu = [&]() {
        for (const PendingBatch &src : pendingV2Source_)
        {
            if (cpu_) cpu_->Submit(src.batch);
        }
        pendingV2Source_.clear();
        batcherV2_.Reset();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
    };

    if (!dxReady_ || deviceLost_ || !device_ || !device_->Ready() ||
        !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
    {
        fallbackSourceToCpu();
        return;
    }

    ID3D11Device *dev = device_->Device();
    ID3D11DeviceContext *ctx = device_->Context();
    const GSDx11BatchKey &k = batcherV2_.Key();
    const PendingBatch &firstSrc = pendingV2Source_.front();
    const bool recordDiag = config_.statsLogging || config_.enableFrameDiag;

    if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
    vram_->PushGpu();
    vram_->CopyTextureMirror();
    vram_->UnbindUav();

    GSDx11BatchConstants cb{};
    cb.rtWidth = static_cast<float>(k.fbw * 64u);
    cb.rtHeight = static_cast<float>(std::max<uint32_t>(256u, static_cast<uint32_t>(k.scissorY1) + 1u));
    cb.xyOffsetX = static_cast<float>(k.xyOffX) * (1.0f / 16.0f);
    cb.xyOffsetY = static_cast<float>(k.xyOffY) * (1.0f / 16.0f);
    cb.fst = k.fst;
    cb.tme = k.tme;
    cb.tfx = k.tfx;
    cb.tcc = k.tcc;
    cb.ate = k.ate;
    cb.atst = k.atst;
    cb.aref = k.aref;
    cb.afail = k.afail;
    cb.fge = k.fge;
    cb.colclamp = (k.colclamp != 0ull) ? 1u : 0u;
    cb.alphaKind = k.alphaKind;
    cb.alphaFix = k.alphaFix;
    cb.fogR = static_cast<float>(k.fogR) * (1.0f / 255.0f);
    cb.fogG = static_cast<float>(k.fogG) * (1.0f / 255.0f);
    cb.fogB = static_cast<float>(k.fogB) * (1.0f / 255.0f);
    cb.zScale = 1.0f / 16777215.0f;

    if (!batchRingV2_.UploadBatchConstants(ctx, cb))
    {
        OnDeviceLost("batchRingV2 UploadBatchConstants failed");
        fallbackSourceToCpu();
        return;
    }

    const auto &verts = batcherV2_.Vertices();
    const uint32_t totalBytes = static_cast<uint32_t>(verts.size() * sizeof(GSDx11BatchVertex));
    ID3D11Buffer *vbPtr = nullptr;
    uint32_t vbOffset = 0u;
    bool hadOverflow = false;

    GSDx11RingStatus st = batchRingV2_.Upload(
        dev, ctx, verts.data(), totalBytes, GSDx11BatchVertexRing::kMinAlignment, vbPtr, vbOffset);
    if (st == GSDx11RingStatus::Overflow)
    {
        hadOverflow = true;
        st = batchRingV2_.UploadSpill(dev, ctx, verts.data(), totalBytes, vbPtr, vbOffset);
    }
    if (st != GSDx11RingStatus::Ok)
    {
        OnDeviceLost("batchRingV2 vertex upload failed");
        fallbackSourceToCpu();
        return;
    }

    // 统一绑定 TRIANGLELIST（HW_RT 与 UAV 软路径均禁止 TRIANGLESTRIP）
    paramDedupV2_.SetShaders(ctx, shaders_->Vs(), shaders_->Ps());
    paramDedupV2_.SetInputLayoutAndTopology(ctx, shaders_->Layout(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    paramDedupV2_.SetConstantBuffer0(ctx, batchRingV2_.ConstantBuffer());
    paramDedupV2_.SetVertexBuffer0(ctx, vbPtr, static_cast<uint32_t>(sizeof(GSDx11BatchVertex)), vbOffset);
    paramDedupV2_.SetViewport(ctx, 2048.0f, 2048.0f);
    paramDedupV2_.SetScissorRect(ctx,
                                 static_cast<int32_t>(k.scissorX0),
                                 static_cast<int32_t>(k.scissorY0),
                                 static_cast<int32_t>(k.scissorX1) + 1,
                                 static_cast<int32_t>(k.scissorY1) + 1);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *nullSrv = nullptr;
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    if (config_.enableTextureSampling && vram_->TexSrv() != nullptr)
    {
        ID3D11ShaderResourceView *texSrv = vram_->TexSrv();
        ctx->PSSetShaderResources(1u, 1u, &texSrv);
    }

    if (ID3D11BlendState *bs = shaders_->GetBlendState(firstSrc.blend); bs != nullptr)
    {
        const float bf[4] = {firstSrc.blend.blendFactor, firstSrc.blend.blendFactor,
                             firstSrc.blend.blendFactor, firstSrc.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(firstSrc.batch.state.context.test);
    if (ID3D11DepthStencilState *ds =
            shaders_->GetDepthState(mapDepthFunc(test.ztst), !firstSrc.batch.state.context.zbuf.zmask);
        ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    // 三路 LIST 发射分流：UAV 实例化盒 DrawIndexedInstanced / 纯 Sprite DrawIndexed / 通用 Draw
    if (activeRasterPath_ == GSDx11RasterPath::UavSoft && config_.useBatcherV2UavInst &&
        !batcherV2_.UavBoxes().empty() && batchRingV2_.StaticUavQuadIndexBuffer() != nullptr)
    {
        ID3D11Buffer *instBuf = nullptr;
        uint32_t instOff = 0u;
        bool instSpill = false;
        const uint32_t instCount = static_cast<uint32_t>(batcherV2_.UavBoxes().size());
        const GSDx11RingStatus ist = batchRingV2_.UploadUavInstances(
            dev, ctx, batcherV2_.UavBoxes().data(), instCount, instBuf, instOff, instSpill);
        if (ist != GSDx11RingStatus::Ok)
        {
            vram_->UnbindUav();
            ctx->PSSetShaderResources(0u, 4u, &nullSrv);
            OnDeviceLost("batchRingV2 UAV instance upload failed");
            fallbackSourceToCpu();
            return;
        }
        hadOverflow = hadOverflow || instSpill;
        const UINT instStride = static_cast<UINT>(sizeof(GSDx11UavInstanceBox));
        const UINT instByteOff = instOff;
        ctx->IASetVertexBuffers(1u, 1u, &instBuf, &instStride, &instByteOff);
        paramDedupV2_.SetIndexBuffer(ctx, batchRingV2_.StaticUavQuadIndexBuffer(), DXGI_FORMAT_R16_UINT, 0u);
        ctx->DrawIndexedInstanced(GSDx11ListGeometryLimits::kUavQuadListVertexCount, instCount, 0u, 0, 0u);
    }
    else if (batcherV2_.IsIndexedSpriteBatch() && batchRingV2_.StaticSpriteIndexBuffer() != nullptr)
    {
        paramDedupV2_.SetIndexBuffer(ctx, batchRingV2_.StaticSpriteIndexBuffer(), DXGI_FORMAT_R16_UINT, 0u);
        ctx->DrawIndexed(batcherV2_.DrawIndexCount(), 0u, 0);
    }
    else
    {
        ctx->Draw(batcherV2_.DrawVertexCount(), 0u);
    }

    vram_->UnbindUav();
    ctx->PSSetShaderResources(0u, 4u, &nullSrv);
    vram_->GpuColorPages().orWith(batchColorPages_);
    vram_->GpuZPages().orWith(batchZPages_);
    gpuWroteSinceSync_ = true;

    batcherV2_.RecordFlushedBatch(hadOverflow, recordDiag);
    batcherV2_.Reset();
    pendingV2Source_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}
```

```cpp
// [B4] FlushPending() / Reset() / TextureFlush() / OnDeviceLost() / MaybeLogStats() 边界接线
// --- FlushPending() 函数第一行插入（Sync / Present / BeginTransfer / LoadClut 均经此统一排空） ---
    if (!batcherV2_.Empty())
    {
        FlushBatcherV2Locked();
    }
    if (pending_.empty()) return;

// --- Reset() 中 pending_.clear(); 之后插入 ---
    batcherV2_.Reset();
    pendingV2Source_.clear();
    paramDedupV2_.InvalidateAll();
    ++texCacheEpoch_;

// --- TextureFlush() 中 clutMemoValid_ = false; 之后插入 ---
    ++texCacheEpoch_;

// --- OnDeviceLost() 中 vertexRing_->Shutdown(); 之后插入 ---
    batchRingV2_.Shutdown();
    paramDedupV2_.InvalidateAll();
    batcherV2Ready_ = false;

// --- MaybeLogStats() 末尾追加 V2 统计归并 ---
    if (config_.useBatcherV2)
    {
        const GSDx11BatchStats &s = batcherV2_.Stats();
        std::fprintf(stderr,
                     "  [batcherV2] batches=%llu indexedSpr=%llu prims=%llu verts=%llu idx=%llu "
                     "culled=%llu stateSplit=%llu uavSplit=%llu spill=%llu\n",
                     static_cast<unsigned long long>(s.batchesSubmitted),
                     static_cast<unsigned long long>(s.indexedSpriteBatches),
                     static_cast<unsigned long long>(s.primsMerged),
                     static_cast<unsigned long long>(s.verticesSubmitted),
                     static_cast<unsigned long long>(s.indicesSubmitted),
                     static_cast<unsigned long long>(s.culledByScissor),
                     static_cast<unsigned long long>(s.stateChangeFlushes),
                     static_cast<unsigned long long>(s.uavOverlapSplits),
                     static_cast<unsigned long long>(s.spillDraws));
    }
```

---

### 三、保序口径复核结论

- **UAV 软路径（`UavSoft`）**：改 `TRIANGLELIST` 仅消除跨图元拓扑桥接，UAV 像素写仍无硬件 ROP 序列化保证，因此**全对 bbox 相交拆批必须保留且继续成立**（采用 Union AABB $O(1)$ 快筛 + `primBoxes_` 全对精确检测，既防止 A-C 跨接漏拆，又消除对角图元的假阳性拆批）。Sprite 展开为共对角线的两三角形受 DX11 top-left fill rule 约束不重复覆盖像素，按单图元裁剪 bbox 判冲突严格成立。
- **HW_RT 路径（`HwRt`）**：跨重叠图元不拆批依赖三条前提：① 绑定真实硬件 RTV（及启用深度时的 DSV），由固定功能 OM/ROP 按顶点流顺序严格提交；② 帧内 RT→纹理自采样反馈仍由页集冲突在 `hwEvaluate` / `Flush` 边界提前排空；③ 严格遵守仓库 ZMSK 极性与反深度红线（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），反深度归一化未完成前不放行 `GEQUAL/GREATER`。
WebChannel 会话已建立并关闭 (SID=pd5rkg...ULfA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d8560f8d22d1c323 requestId=r_7501b1ec1ef110cb responseId=rc_aa2eefb374ba3d47
生成遥测: 出 10.8K tok · 解码 135.2 t/s (峰值 1912) · 端到端 107.0 t/s · 首字 19.6s · 总 101.2s
----- END FILE -----


----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.h -----
// [落点 A] 替换 kDx11ClutMaxEntries 并新增配置结构体与 env 加载函数
// PS2 1 KiB CLUT 缓存：CT32 占 256 项，CT16/CT16S 满容量占 512 项（CSA 0..31 * 16）
static constexpr uint32_t kDx11ClutMaxEntries = 512u;

// 纹理路径能力与回退开关（未验证路径默认 OFF，自动回退 CPU）
// 环境变量 kill-switch：
//   PS2X_DX11_TEX=0/1          -> enableTextures（默认 false）
//   PS2X_DX11_TEX_SWIZZLE=0/1  -> enableSwizzleAddressing（默认 true）
//   PS2X_DX11_TEX_PALETTED=0/1 -> enablePalettedTextures（默认 false）
//   PS2X_DX11_TEX_CSM2=0/1     -> enableCsm2Clut（默认 false）
//   PS2X_DX11_TEX_Z=0/1        -> enableDepthAsTexture（默认 false）
struct GSDx11TexConfig
{
    bool enableTextures = false;
    bool enableSwizzleAddressing = true;
    bool enablePalettedTextures = false;
    bool enableCsm2Clut = false;
    bool enableDepthAsTexture = false;
};

GSDx11TexConfig LoadDx11TexConfigFromEnv(const GSDx11TexConfig &base = GSDx11TexConfig{}) noexcept;

// [落点 B] 替换 GSDx11TexRejectCode ~ GSDx11ClutCache 声明块
enum class GSDx11TexRejectCode : uint8_t
{
    Accepted = 0,
    FeatureDisabled,
    PalettedDisabled,
    DepthAsTextureDisabled,
    UnsupportedTexPsm,
    UnsupportedClutPsm,
    UnsupportedClutStorageMode,
    UnsupportedClampMode,
    MipmapUnsupported,
    OverlapsFramebuffer,
    OverlapsDepthBuffer,
    OverlapsHwOwnedOrActiveBatch,
    ClutOverlapsWriteTarget,
    InvalidTexDimensions,
};

struct GSDx11TexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t tcc = 0u;
    uint8_t tfx = 0u;
    uint8_t fst = 0u;
    uint8_t linearFilter = 0u;
    uint32_t cbp = 0u;
    uint8_t cpsm = 0u;
    uint8_t csm = 0u;
    uint8_t csa = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;
    uint8_t useSwizzle = 1u;
    uint64_t clamp = 0ull;
    uint64_t clutGen = 0ull;

    bool operator==(const GSDx11TexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               tcc == o.tcc && tfx == o.tfx && fst == o.fst && linearFilter == o.linearFilter &&
               cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem && useSwizzle == o.useSwizzle &&
               clamp == o.clamp && clutGen == o.clutGen;
    }

    bool operator!=(const GSDx11TexKey &o) const noexcept
    {
        return !(*this == o);
    }
};

struct GSDx11TexEvalInput
{
    bool enableTextures = false; // 兼容旧调用点；与 config.enableTextures 取或
    GSDx11TexConfig config{};
    GSDrawState state{};
    GSTexClutReg texclut{};
    GSDx11PageMask targetPages{};
    GSDx11PageMask zPages{};
    GSDx11PageMask hwOwnedPages{};
    GSDx11PageMask batchColorPages{};
    GSDx11PageMask batchZPages{};
    uint64_t clutGen = 0ull;
};

struct GSDx11TexEvalResult
{
    bool accepted = false;
    GSDx11TexRejectCode rejectCode = GSDx11TexRejectCode::FeatureDisabled;
    bool isPaletted = false;
    GSDx11PageMask texPages{};
    GSDx11PageMask clutPages{};
    GSDx11TexKey key{};
};

struct alignas(16) GSDx11TexSampleConstants
{
    uint32_t tbp0Blocks = 0u;
    uint32_t tbwBlocks = 0u; // 原始 tex0.tbw，不做 max(1) 篡改
    uint32_t texPsm = 0u;
    // bit0:tme, bit1:tcc, bit2:fst, bit3:linear, bit4:aem, bit5:isPaletted, bit6:clutIs16Bit, bit7:useSwizzle
    uint32_t texFlags = 0u;

    uint32_t texWidth = 1u;
    uint32_t texHeight = 1u;
    uint32_t tfx = 0u;
    uint32_t clampMode = 0u;

    uint32_t csaOffset = 0u;
    uint32_t ta0 = 0u;
    uint32_t ta1 = 128u;
    uint32_t clutMask = 0xFFu; // CT32=0xFF, CT16/CT16S=0x1FF
};

bool IsDx11PalettedPsm(uint8_t psm) noexcept;
bool IsDx11DepthTexPsm(uint8_t psm) noexcept;
bool IsDx11SupportedTexPsm(uint8_t psm) noexcept;
bool IsDx11SupportedClutPsm(uint8_t cpsm) noexcept;

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept;
GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept;

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept;
GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state,
                                                     bool useSwizzle = true) noexcept;

class GSDx11ClutCache
{
public:
    void Reset() noexcept;
    void LoadFromHostVram(const uint8_t *hostVram,
                          uint32_t vramSize,
                          const GSTex0Reg &tex0,
                          const GSTexClutReg &texclut) noexcept;
    void InvalidateIfPagesOverlap(const GSDx11PageMask &writtenPages) noexcept;

    uint64_t Generation() const noexcept { return clutGen_; }
    const std::array<uint32_t, kDx11ClutMaxEntries> &EntriesRaw() const noexcept { return entriesRaw_; }
    bool IsGpuUploadDirty() const noexcept { return gpuDirty_; }
    void ClearGpuUploadDirty() noexcept { gpuDirty_ = false; }

private:
    std::array<uint32_t, kDx11ClutMaxEntries> entriesRaw_{};
    GSDx11PageMask lastClutPages_{};
    uint32_t cbp0_ = 0u;
    uint32_t cbp1_ = 0u;
    uint64_t clutGen_ = 1ull;
    bool hasLoaded_ = false;
    bool gpuDirty_ = true;
};

// [落点 C] 在 GSDx11TexReadMirror::MarkPagesDirty 下方插入以下 3 个失效入口声明：
// void OnHostVramWrite(const GSDx11PageMask &writtenPages) noexcept { sampleMirrorDirty_.UnionWith(writtenPages); }
// void OnRtPagesWritten(const GSDx11PageMask &writtenPages) noexcept { sampleMirrorDirty_.UnionWith(writtenPages); }
// void OnTextureFlush(const GSDx11PageMask &pendingWrittenPages) noexcept;
```

---

### 3. C++ 实现补丁（`gs_dx11_tex_state.cpp`）

- **落点**：
  1. 头部补充 `#include "runtime/gs/ps2_gs_memory.h"`；
  2. 匿名命名空间内替换旧线性 CLUT 辅助函数（`UnpackRgba16ToRgba8`、`ReadHostVramU32/U16`、`Csm1ClutEntryByteOffset32/16`）为下方 `GSMem` swizzle 读取辅助函数；
  3. 替换 `IsDx11SupportedTexPsm`、`ComputeDx11TexPages`、`ComputeDx11ClutPages`、`EvaluateDx11TextureSupport`、`BuildDx11TexSampleConstants`、`GSDx11ClutCache::Reset/LoadFromHostVram`、`GSDx11TexReadMirror::Initialize`（仅 CLUT 创建段改为 `DXGI_FORMAT_R32_UINT`）、`OnTextureFlush`、`SyncPagesFromWritableVram`、`UploadClutIfDirty`。
----- END FILE -----


----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.cpp -----
// [落点 1] 头部 include 增加：
#include "runtime/gs/ps2_gs_memory.h"

// [落点 2] 匿名命名空间内新增/替换辅助函数
namespace
{

inline bool ReadEnvBool(const char *name, bool fallback) noexcept
{
    char buf[16]{};
    const DWORD len = ::GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (len == 0u || len >= sizeof(buf))
        return fallback;
    if (buf[0] == '1' || buf[0] == 't' || buf[0] == 'T' || buf[0] == 'y' || buf[0] == 'Y')
        return true;
    if (buf[0] == '0' || buf[0] == 'f' || buf[0] == 'F' || buf[0] == 'n' || buf[0] == 'N')
        return false;
    return fallback;
}

template <typename T>
inline uint32_t ExtractTex0Cld(const T &tex0) noexcept
{
    // 若仓库 GSTex0Reg 包含 cld 字段则按 3-bit 硬件语义门控，否则默认 1=无条件加载
    if constexpr (requires { tex0.cld; })
        return static_cast<uint32_t>(tex0.cld) & 7u;
    else
        return 1u;
}

// 通过仓库 GSMem::PixelStorageTraits 读取 swizzled host VRAM（const-safe，依赖 InitLookupTables）
inline uint32_t ReadClutPixelSwizzled(const uint8_t *hostVram,
                                      uint8_t cpsm,
                                      uint32_t cbp,
                                      uint32_t cbw,
                                      uint32_t x,
                                      uint32_t y) noexcept
{
    switch (cpsm)
    {
    case GS_PSM_CT32:
        return GSMem::PixelStorageTraits<GSMem::C32>::Read(GSMem::PageTableC32, hostVram, cbp, cbw, x, y);
    case GS_PSM_CT16:
        return GSMem::PixelStorageTraits<GSMem::C16>::Read(GSMem::PageTableC16, hostVram, cbp, cbw, x, y);
    case GS_PSM_CT16S:
        return GSMem::PixelStorageTraits<GSMem::C16S>::Read(GSMem::PageTableC16S, hostVram, cbp, cbw, x, y);
    default:
        return 0u;
    }
}

// 精确计算 CLUT 像素在 4 MiB VRAM 中的字节偏移，供 ComputeDx11ClutPages 逐项标页
inline uint32_t ComputeClutPixelByteOffset(uint8_t cpsm,
                                           uint32_t cbp,
                                           uint32_t cbw,
                                           uint32_t x,
                                           uint32_t y) noexcept
{
    switch (cpsm)
    {
    case GS_PSM_CT32:
        return GSMem::TargetOffset<GSMem::C32>(cbp, cbw, x, y);
    case GS_PSM_CT16:
        return GSMem::TargetOffset<GSMem::C16>(cbp, cbw, x, y);
    case GS_PSM_CT16S:
        return GSMem::TargetOffset<GSMem::C16S>(cbp, cbw, x, y);
    default:
        return 0u;
    }
}

// PS2 CSM1 T8 (256 项) 块交换：每 32 项内交换 [8..15] 与 [16..23]
inline uint32_t SwizzleCsm1T8Index(uint32_t index) noexcept
{
    return (index & 0xE7u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
}

} // namespace

// [落点 3] 替换配置加载、PSM 判定、页计算、准入评估与常量构建
GSDx11TexConfig LoadDx11TexConfigFromEnv(const GSDx11TexConfig &base) noexcept
{
    GSDx11TexConfig cfg = base;
    cfg.enableTextures = ReadEnvBool("PS2X_DX11_TEX", cfg.enableTextures);
    cfg.enableSwizzleAddressing = ReadEnvBool("PS2X_DX11_TEX_SWIZZLE", cfg.enableSwizzleAddressing);
    cfg.enablePalettedTextures = ReadEnvBool("PS2X_DX11_TEX_PALETTED", cfg.enablePalettedTextures);
    cfg.enableCsm2Clut = ReadEnvBool("PS2X_DX11_TEX_CSM2", cfg.enableCsm2Clut);
    cfg.enableDepthAsTexture = ReadEnvBool("PS2X_DX11_TEX_Z", cfg.enableDepthAsTexture);
    return cfg;
}

bool IsDx11DepthTexPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsDx11SupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_T8:
    case GS_PSM_T4:
    case GS_PSM_Z32:
    case GS_PSM_Z24:
        return true;
    default:
        return false; // T8H, T4HL, T4HH, Z16, Z16S 保守回退 CPU
    }
}

GSDx11PageMask ComputeDx11TexPages(const GSTex0Reg &tex0, uint16_t width, uint16_t height) noexcept
{
    GSDx11PageMask mask{};
    const uint32_t w = (width > 0u) ? static_cast<uint32_t>(width) : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (height > 0u) ? static_cast<uint32_t>(height) : (1u << ClampU32(tex0.th, 0u, 10u));

    const uint32_t pageW = PageDimsW(tex0.psm);
    const uint32_t pageH = PageDimsH(tex0.psm);

    // 与 GSMem::PixelStorageTraits::PageId 的 (bw * 64) / pageW 严格对齐
    const uint32_t stridePages = (static_cast<uint32_t>(tex0.tbw) * 64u) / pageW;
    const uint32_t pagesX = std::max<uint32_t>(1u, (w + pageW - 1u) / pageW);
    const uint32_t pagesY = std::max<uint32_t>(1u, (h + pageH - 1u) / pageH);

    // 非页对齐块偏移：(tbp0 & 31) + BlockId(<=31) 最多进位 +1 页
    const uint32_t basePage = (tex0.tbp0 >> 5u) & (kDx11PageCount - 1u);
    const bool hasBlockCarry = (tex0.tbp0 & 31u) != 0u;

    for (uint32_t py = 0u; py < pagesY; ++py)
    {
        const uint32_t rowBase = basePage + py * stridePages;
        for (uint32_t px = 0u; px < pagesX; ++px)
        {
            const uint32_t p = (rowBase + px) & (kDx11PageCount - 1u);
            mask.Set(p);
            if (hasBlockCarry)
                mask.Set((p + 1u) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11PageMask ComputeDx11ClutPages(const GSTex0Reg &tex0, const GSTexClutReg &texclut) noexcept
{
    GSDx11PageMask mask{};
    if (!IsDx11PalettedPsm(tex0.psm) || !IsDx11SupportedClutPsm(tex0.cpsm))
        return mask;

    const uint32_t count = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    if (tex0.csm == 0u) // CSM1（仓库与硬件口径：0=CSM1, 1=CSM2）
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t s = (tex0.psm == GS_PSM_T8) ? SwizzleCsm1T8Index(i) : i;
            const uint32_t x = (tex0.psm == GS_PSM_T8) ? (s & 15u) : (i & 7u);
            const uint32_t y = (tex0.psm == GS_PSM_T8) ? (s >> 4u) : (i >> 3u);
            const uint32_t byteAddr = ComputeClutPixelByteOffset(tex0.cpsm, tex0.cbp, 1u, x, y);
            mask.Set((byteAddr / kDx11PageSizeBytes) & (kDx11PageCount - 1u));
        }
    }
    else // CSM2：线性 (cou*16 + i, cov)，遍历全部项防止漏掉中间页
    {
        const uint32_t x0 = static_cast<uint32_t>(texclut.cou) * 16u;
        const uint32_t y0 = static_cast<uint32_t>(texclut.cov);
        const uint32_t cbw = static_cast<uint32_t>(texclut.cbw);
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t byteAddr = ComputeClutPixelByteOffset(tex0.cpsm, tex0.cbp, cbw, x0 + i, y0);
            mask.Set((byteAddr / kDx11PageSizeBytes) & (kDx11PageCount - 1u));
        }
    }
    return mask;
}

GSDx11TexEvalResult EvaluateDx11TextureSupport(const GSDx11TexEvalInput &in) noexcept
{
    GSDx11TexEvalResult res{};
    if (!(in.enableTextures || in.config.enableTextures))
    {
        res.rejectCode = GSDx11TexRejectCode::FeatureDisabled;
        return res;
    }

    const GSTex0Reg &tex0 = in.state.context.tex0;
    if (!IsDx11SupportedTexPsm(tex0.psm))
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedTexPsm;
        return res;
    }
    if (IsDx11DepthTexPsm(tex0.psm) && !in.config.enableDepthAsTexture)
    {
        res.rejectCode = GSDx11TexRejectCode::DepthAsTextureDisabled;
        return res;
    }

    const uint32_t w = (in.state.textureWidth > 0u) ? in.state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    const uint32_t h = (in.state.textureHeight > 0u) ? in.state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    if (w == 0u || h == 0u || w > 1024u || h > 1024u)
    {
        res.rejectCode = GSDx11TexRejectCode::InvalidTexDimensions;
        return res;
    }

    if (static_cast<uint32_t>((in.state.context.tex1 >> 2u) & 0x7ull) != 0u)
    {
        res.rejectCode = GSDx11TexRejectCode::MipmapUnsupported;
        return res;
    }

    const uint32_t wms = static_cast<uint32_t>(in.state.context.clamp & 0x3ull);
    const uint32_t wmt = static_cast<uint32_t>((in.state.context.clamp >> 2u) & 0x3ull);
    if (wms > 1u || wmt > 1u)
    {
        res.rejectCode = GSDx11TexRejectCode::UnsupportedClampMode;
        return res;
    }

    res.isPaletted = IsDx11PalettedPsm(tex0.psm);
    if (res.isPaletted)
    {
        if (!in.config.enablePalettedTextures)
        {
            res.rejectCode = GSDx11TexRejectCode::PalettedDisabled;
            return res;
        }
        if (tex0.csm != 0u && !in.config.enableCsm2Clut)
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutStorageMode;
            return res;
        }
        if (!IsDx11SupportedClutPsm(tex0.cpsm))
        {
            res.rejectCode = GSDx11TexRejectCode::UnsupportedClutPsm;
            return res;
        }
    }

    res.texPages = ComputeDx11TexPages(tex0, static_cast<uint16_t>(w), static_cast<uint16_t>(h));
    if (res.texPages.Intersects(in.targetPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsFramebuffer;
        return res;
    }
    if (res.texPages.Intersects(in.zPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsDepthBuffer;
        return res;
    }
    if (res.texPages.Intersects(in.hwOwnedPages) ||
        res.texPages.Intersects(in.batchColorPages) ||
        res.texPages.Intersects(in.batchZPages))
    {
        res.rejectCode = GSDx11TexRejectCode::OverlapsHwOwnedOrActiveBatch;
        return res;
    }

    if (res.isPaletted)
    {
        res.clutPages = ComputeDx11ClutPages(tex0, in.texclut);
        if (res.clutPages.Intersects(in.targetPages) ||
            res.clutPages.Intersects(in.zPages) ||
            res.clutPages.Intersects(in.hwOwnedPages) ||
            res.clutPages.Intersects(in.batchColorPages) ||
            res.clutPages.Intersects(in.batchZPages))
        {
            res.rejectCode = GSDx11TexRejectCode::ClutOverlapsWriteTarget;
            return res;
        }
    }

    res.key.tbp0 = tex0.tbp0;
    res.key.tbw = tex0.tbw;
    res.key.psm = tex0.psm;
    res.key.tw = tex0.tw;
    res.key.th = tex0.th;
    res.key.tcc = tex0.tcc;
    res.key.tfx = tex0.tfx;
    res.key.fst = in.state.prim.fst ? 1u : 0u;
    res.key.linearFilter = in.state.linearFilter ? 1u : 0u;
    res.key.cbp = res.isPaletted ? tex0.cbp : 0u;
    res.key.cpsm = res.isPaletted ? tex0.cpsm : 0u;
    res.key.csm = res.isPaletted ? tex0.csm : 0u;
    res.key.csa = res.isPaletted ? tex0.csa : 0u;
    res.key.ta0 = in.state.texa.ta0;
    res.key.ta1 = in.state.texa.ta1;
    res.key.aem = in.state.texa.aem ? 1u : 0u;
    res.key.useSwizzle = in.config.enableSwizzleAddressing ? 1u : 0u;
    res.key.clamp = in.state.context.clamp & 0xFull;
    res.key.clutGen = res.isPaletted ? in.clutGen : 0ull;

    res.accepted = true;
    res.rejectCode = GSDx11TexRejectCode::Accepted;
    return res;
}

GSDx11TexSampleConstants BuildDx11TexSampleConstants(const GSDrawState &state, bool useSwizzle) noexcept
{
    const GSTex0Reg &tex0 = state.context.tex0;
    const bool isPaletted = IsDx11PalettedPsm(tex0.psm);
    const bool clutIs16Bit = isPaletted && (tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S);

    GSDx11TexSampleConstants cb{};
    cb.tbp0Blocks = tex0.tbp0;
    cb.tbwBlocks = static_cast<uint32_t>(tex0.tbw); // 去掉 max(1)，严格对齐 GSMem::PageId
    cb.texPsm = tex0.psm;
    cb.texFlags = (state.prim.tme ? 1u : 0u) |
                  ((tex0.tcc & 1u) << 1u) |
                  (state.prim.fst ? (1u << 2u) : 0u) |
                  (state.linearFilter ? (1u << 3u) : 0u) |
                  (state.texa.aem ? (1u << 4u) : 0u) |
                  (isPaletted ? (1u << 5u) : 0u) |
                  (clutIs16Bit ? (1u << 6u) : 0u) |
                  (useSwizzle ? (1u << 7u) : 0u);
    cb.texWidth = (state.textureWidth > 0u) ? state.textureWidth : (1u << ClampU32(tex0.tw, 0u, 10u));
    cb.texHeight = (state.textureHeight > 0u) ? state.textureHeight : (1u << ClampU32(tex0.th, 0u, 10u));
    cb.tfx = tex0.tfx & 3u;
    cb.clampMode = static_cast<uint32_t>(state.context.clamp & 0xFull);

    if (isPaletted)
    {
        const uint32_t csaSlots = clutIs16Bit ? (static_cast<uint32_t>(tex0.csa) & 0x1Fu)
                                              : (static_cast<uint32_t>(tex0.csa) & 0x0Fu);
        cb.csaOffset = (tex0.psm == GS_PSM_T4 || clutIs16Bit) ? (csaSlots * 16u) : 0u;
        cb.clutMask = clutIs16Bit ? 0x1FFu : 0xFFu;
    }
    else
    {
        cb.csaOffset = 0u;
        cb.clutMask = 0xFFu;
    }

    cb.ta0 = state.texa.ta0;
    cb.ta1 = state.texa.ta1;
    return cb;
}

// [落点 4] 替换 GSDx11ClutCache::Reset 与 LoadFromHostVram
void GSDx11ClutCache::Reset() noexcept
{
    entriesRaw_.fill(0u);
    lastClutPages_.Clear();
    cbp0_ = 0u;
    cbp1_ = 0u;
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
    hasLoaded_ = false;
    gpuDirty_ = true;
}

void GSDx11ClutCache::LoadFromHostVram(const uint8_t *hostVram,
                                       uint32_t vramSize,
                                       const GSTex0Reg &tex0,
                                       const GSTexClutReg &texclut) noexcept
{
    if (!hostVram || vramSize < kDx11VramSizeBytes || !IsDx11PalettedPsm(tex0.psm) ||
        !IsDx11SupportedClutPsm(tex0.cpsm))
        return;

    switch (ExtractTex0Cld(tex0))
    {
    case 0u: return;
    case 1u: break;
    case 2u: cbp0_ = tex0.cbp; break;
    case 3u: cbp1_ = tex0.cbp; break;
    case 4u:
        if (hasLoaded_ && tex0.cbp == cbp0_) return;
        cbp0_ = tex0.cbp;
        break;
    case 5u:
        if (hasLoaded_ && tex0.cbp == cbp1_) return;
        cbp1_ = tex0.cbp;
        break;
    default: return;
    }

    const bool clutIs16Bit = (tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S);
    const uint32_t count = (tex0.psm == GS_PSM_T8) ? 256u : 16u;
    const uint32_t mask = clutIs16Bit ? 0x1FFu : 0xFFu;
    const uint32_t csaSlots = clutIs16Bit ? (static_cast<uint32_t>(tex0.csa) & 0x1Fu)
                                          : (static_cast<uint32_t>(tex0.csa) & 0x0Fu);
    const uint32_t dstOffset = (tex0.psm == GS_PSM_T4 || clutIs16Bit) ? (csaSlots * 16u) : 0u;

    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t x = 0u, y = 0u, cbw = 1u;
        if (tex0.csm == 0u) // CSM1
        {
            cbw = 1u;
            if (tex0.psm == GS_PSM_T8)
            {
                const uint32_t s = SwizzleCsm1T8Index(i);
                x = s & 15u;
                y = s >> 4u;
            }
            else
            {
                x = i & 7u;
                y = i >> 3u;
            }
        }
        else // CSM2
        {
            cbw = static_cast<uint32_t>(texclut.cbw);
            x = static_cast<uint32_t>(texclut.cou) * 16u + i;
            y = static_cast<uint32_t>(texclut.cov);
        }

        const uint32_t dstIdx = (dstOffset + i) & mask;
        // 存原始 32/16-bit 值，不硬编码 TEXA，由 HLSL 结合实时 ta0/ta1/aem 解包
        entriesRaw_[dstIdx] = ReadClutPixelSwizzled(hostVram, tex0.cpsm, tex0.cbp, cbw, x, y);
    }

    lastClutPages_ = ComputeDx11ClutPages(tex0, texclut);
    hasLoaded_ = true;
    gpuDirty_ = true;
    ++clutGen_;
    if (clutGen_ == 0ull)
        clutGen_ = 1ull;
}

// [落点 5] GSDx11TexReadMirror::Initialize 中将 CLUT 纹理与 SRV 格式改为 DXGI_FORMAT_R32_UINT（宽度 kDx11ClutMaxEntries=512）
//   ctd.Format  = DXGI_FORMAT_R32_UINT;
//   csrv.Format = DXGI_FORMAT_R32_UINT;

// [落点 6] 新增 OnTextureFlush 并替换 SyncPagesFromWritableVram / UploadClutIfDirty
void GSDx11TexReadMirror::OnTextureFlush(const GSDx11PageMask &pendingWrittenPages) noexcept
{
    // TextureFlush 绝不 no-op：并入自上次同步以来写入的 RT/VRAM 页并强制下一批重写常量
    if (pendingWrittenPages.Any())
        sampleMirrorDirty_.UnionWith(pendingWrittenPages);
    hasLastTexConstants_ = false;
}

uint32_t GSDx11TexReadMirror::SyncPagesFromWritableVram(ID3D11DeviceContext *ctx,
                                                        ID3D11Buffer *writableVramBuf,
                                                        const GSDx11PageMask &neededPages) noexcept
{
    if (!ctx || !writableVramBuf || !vramReadBuf_)
        return 0u;

    // 仅同步「脏页 ∩ 本批纹理需要页」，合并连续 8 KiB 页区间，避免整块 4 MiB CopyResource
    const GSDx11PageMask toCopy = sampleMirrorDirty_.Intersect(neededPages);
    if (!toCopy.Any())
        return 0u;

    uint32_t copyCalls = 0u;
    uint32_t p = 0u;
    while (p < kDx11PageCount)
    {
        if (!toCopy.Test(p))
        {
            ++p;
            continue;
        }
        const uint32_t runStart = p;
        while (p < kDx11PageCount && toCopy.Test(p))
            ++p;
        const uint32_t runEnd = p;

        const uint32_t byteStart = runStart * kDx11PageSizeBytes;
        const uint32_t byteEnd = std::min<uint32_t>(runEnd * kDx11PageSizeBytes, vramSizeBytes_);
        if (byteStart < byteEnd)
        {
            D3D11_BOX srcBox{byteStart, 0u, 0u, byteEnd, 1u, 1u};
            ctx->CopySubresourceRegion(vramReadBuf_.Get(), 0u, byteStart, 0u, 0u, writableVramBuf, 0u, &srcBox);
            ++copyCalls;
        }
    }

    // 仅清除本次实际拷贝的页，其余脏页保留待后续按需同步
    sampleMirrorDirty_.Subtract(toCopy);
    return copyCalls;
}

bool GSDx11TexReadMirror::UploadClutIfDirty(ID3D11DeviceContext *ctx, GSDx11ClutCache &clutCache) noexcept
{
    if (!ctx || !clutTex_)
        return false;
    if (!clutCache.IsGpuUploadDirty())
        return true;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(clutTex_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &mapped)))
        return false;

    std::memcpy(mapped.pData, clutCache.EntriesRaw().data(), kDx11ClutMaxEntries * sizeof(uint32_t));
    ctx->Unmap(clutTex_.Get(), 0u);
    clutCache.ClearGpuUploadDirty();
    return true;
}
```

**四类失效口径调用落点**：
- `UploadImage` / `WriteVram`：`texMirror_.OnHostVramWrite(writtenPages); clutCache_.InvalidateIfPagesOverlap(writtenPages);`
- RT 写回完成、后续复用为纹理：`texMirror_.OnRtPagesWritten(rtPages); clutCache_.InvalidateIfPagesOverlap(rtPages);`
- `TextureFlush()`：`texMirror_.OnTextureFlush(pendingWrittenPages);`
- `LoadClut()`：`clutCache_.LoadFromHostVram(hostVram_, vramSize_, tex0, texclut);`（仅置 `gpuDirty_` 并递增 `clutGen_`，不触发 VRAM 纹理重传）。

---

### 4. 逐像素自检边界清单（Host `GSMem` vs HLSL）

用确定性 LCG 填充 4 MiB `hostVram` 后，对以下全部维度组合逐像素比对 `GSMem::ReadTexture` 与 `FetchTexelRaw`（要求 RGBA 误差 = 0）：

| 检查维度 | 覆盖参数 / 坐标清单 | 验证目标 |
| :--- | :--- | :--- |
| **块内柱（Column）边界** | CT32/Z32: `(0,0),(1,0),(0,1),(7,7)`；CT16/16S: `(7,0),(8,0),(15,7)`；T8: `(3,2),(4,2),(7,4),(8,6),(15,15)`；T4: `(0,0),(1,0),(4,2),(5,2),(16,4),(31,15)` | 柱内交错、T8/T4 奇偶行 `x2^y1^y2` 翻转、T4 高低半字节偏移 |
| **跨块 / 跨页边界** | CT32/Z32: `(63,31),(64,0),(0,32),(64,32)`；CT16/16S: `(63,63),(64,0),(0,64),(64,64)`；T8: `(127,63),(128,0),(0,64),(128,64)`；T4: `(127,127),(128,0),(0,128),(128,128)` | `PageExtent` 与 `BlockTable` 跨页衔接 |
| **非页对齐进位与回绕** | `bp ∈ {0, 1, 17, 31, 32, 497, 16383}`；`tbw ∈ {0, 1, 2, 4, 8}` | `(bp & 31) + BlockId >= 32` 跨页进位、`tbw=0/1` 对齐 `PageId`、`4 MiB` 末尾回绕 |
| **CLUT 与 `TEXA` 边界** | CSM1 T8 索引 `{7,8,15,16,23,24,255}`；CSM1 T4 `csa ∈ {0,1,15,16,31}`；CSM2 `cbw=4, cou=3, cov=5`；同一 CT16 CLUT 切换 `(ta0,ta1,aem) = (0,128,0) → (255,64,1)` | CSM1 块交换、CT32(256) vs CT16(512) 槽位、`ComputeDx11ClutPages` 零漏页、`TEXA` 实时解包 |
WebChannel 会话已建立并关闭 (SID=JzY7A9...UuCA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_3ed0aeba61407775 requestId=r_aec36480539061c5 responseId=rc_1c460bc55d0dcc66
生成遥测: 出 8.8K tok · 解码 41.1 t/s (峰值 391) · 端到端 36.4 t/s · 首字 21.3s · 总 236.1s
----- END FILE -----


----- FILE: r4code/ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl -----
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
----- END FILE -----


### 补充现状文件

----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，4 Neon）
// 接口签名已按真实 gs_backend.h 核对（Present->PresentationFrame / ClearFramebuffer->bool /
// Consume->uint32_t / ReadVram 5 参 / WriteVram 6 参）。
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/dx11/gs_dx11_eval.h"
#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/gs_backend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

struct GSRegisters;
class GSCpuBackend;
class GSDx11Device;
class GSDx11Vram;
class GSDx11Shaders;
class GSDx11RingBuffer;
class GSDx11ClutState;

class GSDx11Backend final : public GSRasterBackend
{
public:
    explicit GSDx11Backend(const GSDx11Config &config = LoadGSDx11ConfigFromEnv()) noexcept;
    ~GSDx11Backend() override;

    GSDx11Backend(const GSDx11Backend &) = delete;
    GSDx11Backend &operator=(const GSDx11Backend &) = delete;
    GSDx11Backend(GSDx11Backend &&) = delete;
    GSDx11Backend &operator=(GSDx11Backend &&) = delete;

    // 非虚辅助扩展（不改动 GSRasterBackend 16 个纯虚 + 虚析构签名）
    void SetDisplayRegisters(const GSRegisters *regs) noexcept;
    void SetCpuRasterThreads(uint32_t participants) noexcept;
    bool IsDxReady() const noexcept { return dxReady_ && !deviceLost_; }
    bool IsDeviceLost() const noexcept { return deviceLost_; }
    const char *LastError() const noexcept { return lastError_; }

    // 16 个纯虚方法（与 gs_backend.h 逐字一致）
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;
    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;
    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;
    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;
    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;
    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // R2-6：可观测性计数（只读快照，供面板/周期日志使用；默认不打印）
    uint64_t AcceptedCount() const noexcept { return acceptedCount_; }
    uint64_t FallbackCount() const noexcept { return fallbackCount_; }
    uint64_t ClutSkipCount() const noexcept { return clutSkipCount_; }
    uint64_t RejectCount(uint32_t reason) const noexcept
    {
        return reason < rejectCounts_.size() ? rejectCounts_[reason] : 0ull;
    }

private:
    struct PendingBatch
    {
        GSPrimitiveBatch batch{};
        GSDx11BlendMapping blend{};
        GSDx11Bbox bbox{};
        uint32_t clutSlot = 0u;  // 锁定提交时刻的 CLUT 槽号，禁止跨 CLUT 合批
        uint32_t clutEpoch = 0u; // 锁定提交时刻的 CLUT 失效序号
    };

    bool TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept;
    void FlushPending() noexcept;
    void PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept;
    bool BindAndDrawBatch(const PendingBatch &item) noexcept;
    // R2-3：把同一状态签名的连续图元合批进一次 Draw(4*count)。失败返回 false，
    // 调用方回退逐图元 Draw。
    bool BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept;
    void OnDeviceLost(const char *reason) noexcept;
    void MaybeLogStats() noexcept;

    GSDx11Config config_{};
    const GSRegisters *displayRegs_ = nullptr;
    std::unique_ptr<GSCpuBackend> cpu_;
    std::unique_ptr<GSDx11Device> device_;
    std::unique_ptr<GSDx11Vram> vram_;
    std::unique_ptr<GSDx11Shaders> shaders_;
    std::unique_ptr<GSDx11RingBuffer> vertexRing_;
    std::unique_ptr<GSDx11RingBuffer> constRing_;
    std::unique_ptr<GSDx11ClutState> clutState_;

    std::vector<PendingBatch> pending_;
    GSDx11PageSet batchColorPages_{};
    GSDx11PageSet batchZPages_{};
    mutable std::recursive_mutex mtx_;

    bool dxReady_ = false;
    bool deviceLost_ = false;
    bool clutMemoValid_ = false;
    GSTex0Reg lastClutTex0_{};
    GSTexClutReg lastClutReg_{};
    uint64_t vramWriteEpoch_ = 0ull;
    uint64_t clutMemoEpoch_ = 0ull;
    uint32_t clutSlotCursor_ = 0u;
    uint32_t clutEpoch_ = 1u;

    uint64_t acceptedCount_ = 0ull;
    uint64_t fallbackCount_ = 0ull;
    uint64_t clutSkipCount_ = 0ull;
    std::array<uint64_t, 32> rejectCounts_{};
    // R2-5：自上次回拷以来是否有 GPU 写入；无脏页时 Present 跳过 PullGpu。
    mutable bool gpuWroteSinceSync_ = false;
    char lastError_[256]{};
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);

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
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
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
    uint fbAddr = AddrLinearBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbBpp);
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


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h -----
#ifndef PS2_GS_PSMT8_H
#define PS2_GS_PSMT8_H

#include <cstdint>

namespace GSPSMT8
{

    static constexpr uint8_t blockTable8[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };

    static constexpr uint8_t columnTable8[16][16] = {
        {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
        {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
        {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
        {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31},
        {96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86},
        {104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94},
        {65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119},
        {73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127},
        {128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182},
        {136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190},
        {161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151},
        {169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159},
        {224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214},
        {232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222},
        {193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247},
        {201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255},
    };

    inline uint32_t addrPSMT8(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = ((width >> 1u) != 0u) ? (width >> 1u) : 1u;
        const uint32_t page = (block >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable8[(y >> 4) & 3u][(x >> 4) & 7u];
        const uint32_t pageOffset = (blockId >> 5u) << 13u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 13u) + pageOffset + localBlock * 256u + columnTable8[y & 0x0Fu][x & 0x0Fu];
    }

}

#endif

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h -----
#ifndef PS2_GS_PSMT4_H
#define PS2_GS_PSMT4_H

#include <cstdint>

namespace GSPSMT4
{

    static constexpr uint8_t blockTable4[8][4] = {
        {0, 2, 8, 10},
        {1, 3, 9, 11},
        {4, 6, 12, 14},
        {5, 7, 13, 15},
        {16, 18, 24, 26},
        {17, 19, 25, 27},
        {20, 22, 28, 30},
        {21, 23, 29, 31},
    };

    static const uint16_t columnTable4[16][32] = {
        {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
        {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
        {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
        {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63},
        {192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174},
        {208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190},
        {129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239},
        {145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255},
        {256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366},
        {272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382},
        {321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303},
        {337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319},
        {448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430},
        {464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446},
        {385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495},
        {401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511},
    };

    inline uint32_t addrPSMT4(uint32_t block, uint32_t width, uint32_t x, uint32_t y)
    {
        const uint32_t pagesPerRow = ((width >> 1u) != 0u) ? (width >> 1u) : 1u;
        const uint32_t page = (block >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
        const uint32_t blockId = (block & 0x1Fu) + blockTable4[(y >> 4u) & 7u][(x >> 5u) & 3u];
        const uint32_t pageOffset = (blockId >> 5u) << 14u;
        const uint32_t localBlock = blockId & 0x1Fu;
        return (page << 14u) + pageOffset + localBlock * 512u + columnTable4[y & 0x0Fu][x & 0x1Fu];
    }

}

#endif

----- END FILE -----


----- FILE: ps2xRuntime/CMakeLists.txt -----
cmake_minimum_required(VERSION 3.20)

project(PS2Runtime VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PS2X_ENABLE_RUNNER_UNITY_BUILD "Build ps2EntryRunner with CMake unity build" ON)
set(PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE 32 CACHE STRING "Unity build batch size for ps2EntryRunner")
option(PS2X_ENABLE_RUNNER_PCH "Precompile the heavy runtime headers for ps2EntryRunner" ON)
option(PS2X_ENABLE_SCCACHE "Use sccache as compiler launcher when available" ON)

option(PS2X_ENABLE_RUNTIME_LOGS "Enable PS2 runtime logs" ON)
option(PS2X_ENABLE_AGRESSIVE_LOGS "Enable very verbose/agressive PS2 runtime logs" ON)
option(PS2X_ENABLE_IOP_RPC_TRACE "Log unhandled IOP/SIF RPC trace suggestions" ON)
option(PS2X_STRICT_RETURN_DIAGNOSTICS "Route generated JR $ra returns through runtime branch diagnostics" OFF)
option(PS2X_SHOW_WINDOWS_CONSOLE "Show a console window for ps2EntryRunner on Windows release builds" ON)
option(PS2X_ENABLE_DEBUG_UI "Build the desktop runtime debug UI" ON)

if(PS2X_ENABLE_SCCACHE)
    find_program(PS2X_SCCACHE_PROGRAM sccache)

    if(PS2X_SCCACHE_PROGRAM)
        if(CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")
        endif()

        set(CMAKE_CXX_COMPILER_LAUNCHER "${PS2X_SCCACHE_PROGRAM}")
        message(STATUS "Using sccache: ${PS2X_SCCACHE_PROGRAM}")
    else()
        message(STATUS "sccache not found; continuing without compiler launcher")
    endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ReleaseMode.cmake")

set(PS2X_IS_VITA OFF)

if((CMAKE_C_COMPILER MATCHES "arm-vita-eabi") OR
    (CMAKE_CXX_COMPILER MATCHES "arm-vita-eabi"))
    set(PS2X_IS_VITA ON)
endif()

set(PS2X_IS_ANDROID OFF)

if(ANDROID)
    set(PS2X_IS_ANDROID ON)
endif()

option(PS2X_VITA_CREATE_PACKAGE "Create Vita eboot/vpk targets" ON)
set(PS2X_VITA_APP_NAME "PS2 Retro X" CACHE STRING "Display name for the Vita bubble")
set(PS2X_VITA_TITLEID "RANJ00001" CACHE STRING "9-character Vita title id")
set(PS2X_VITA_VERSION "01.00" CACHE STRING "Vita app version")
set(PS2X_DEFAULT_BOOT_ELF "" CACHE STRING "Guest ELF path passed directly to main() when argv is unavailable")

if(PS2X_IS_VITA)
    if(NOT DEFINED ENV{VITASDK})
        message(FATAL_ERROR "VITASDK is not defined. Configure inside the VitaSDK environment or pass the Vita toolchain file.")
    endif()

    set(PS2X_VITASDK "$ENV{VITASDK}")

    if(NOT EXISTS "${PS2X_VITASDK}/share/vita.cmake")
        message(FATAL_ERROR "Could not find vita.cmake under ${PS2X_VITASDK}/share.")
    endif()

    include("${PS2X_VITASDK}/share/vita.cmake" REQUIRED)
else()
    include(FetchContent)
    set(FETCHCONTENT_QUIET FALSE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)

    if(PS2X_IS_ANDROID)
        set(PLATFORM "Android" CACHE STRING "" FORCE)
    endif()

    FetchContent_Declare(
        raylib
        GIT_REPOSITORY "https://github.com/raysan5/raylib.git"
        GIT_TAG "5.5" # we will migrate to 4.2.0 later, trust me it will be better
        GIT_PROGRESS TRUE
    )
    FetchContent_MakeAvailable(raylib)

    if(PS2X_ENABLE_DEBUG_UI AND NOT PS2X_IS_ANDROID)
        FetchContent_Declare(
            imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            GIT_TAG "v1.92.7-docking"
            GIT_SHALLOW TRUE
        )
        FetchContent_GetProperties(imgui)

        if(NOT imgui_POPULATED)
            FetchContent_Populate(imgui)
        endif()

        set(PS2X_IMGUI_SOURCE_DIR "${imgui_SOURCE_DIR}")

        add_library(imgui STATIC
            "${PS2X_IMGUI_SOURCE_DIR}/imgui.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_draw.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_tables.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_widgets.cpp"
            "${PS2X_IMGUI_SOURCE_DIR}/imgui_demo.cpp"
        )
        target_include_directories(imgui PUBLIC "${PS2X_IMGUI_SOURCE_DIR}")

        FetchContent_Declare(
            rlImGui
            GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git
            GIT_TAG "Raylib_5_5"
            GIT_SHALLOW TRUE
        )
        FetchContent_GetProperties(rlImGui)

        if(NOT rlimgui_POPULATED)
            FetchContent_Populate(rlImGui)
        endif()

        set(PS2X_RLIMGUI_SOURCE_DIR "${rlimgui_SOURCE_DIR}")

        add_library(rlImGui STATIC
            "${PS2X_RLIMGUI_SOURCE_DIR}/rlImGui.cpp"
        )
        target_include_directories(rlImGui PUBLIC "${PS2X_RLIMGUI_SOURCE_DIR}")
        target_link_libraries(rlImGui PUBLIC raylib imgui)
    endif()
endif()

add_library(ps2_host_backend INTERFACE)

set(PS2X_DEFAULT_BOOT_ELF_DEFINE "")

if(PS2X_DEFAULT_BOOT_ELF)
    set(PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF}")
    string(REPLACE "\\" "\\\\" PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF_DEFINE}")
    string(REPLACE "\"" "\\\"" PS2X_DEFAULT_BOOT_ELF_DEFINE "${PS2X_DEFAULT_BOOT_ELF_DEFINE}")
endif()

if(PS2X_IS_VITA)
    set(PS2X_VITA_PREFIX "${PS2X_VITASDK}/arm-vita-eabi")
    set(PS2X_VITA_EXTRA_INCLUDE_DIRS "" CACHE STRING "Extra include directories for Vita host dependencies")
    set(PS2X_VITA_LIBRARY_DIR "${PS2X_VITA_PREFIX}/lib")
    set(PS2X_VITA_REQUIRED_LIBRARY_NAMES
        raylib
        SDL2
        OpenSLES
        taihen_stub
        SceAppMgr_stub
        SceCtrl_stub
        SceGxm_stub
        SceCommonDialog_stub
        SceLibKernel_stub
        SceAudio_stub
        SceTouch_stub
        SceHid_stub
        SceMotion_stub
        SceSysmodule_stub
        SceIofilemgr_stub
        SceNetCtl_stub
        SceNet_stub
        SceDisplay_stub
        SceAppUtil_stub
        SceAudioIn_stub
        ScePower_stub
        SceProcessmgr_stub
        SceIme_stub
        libIMGEGL_stub_weak
        libgpu_es4_ext_stub_weak
        libGLESv2_stub_weak
        libGL_stub_weak
        libGLESv1_CM_stub_weak
    )

    set(PS2X_VITA_INCLUDE_DIRS
        "${PS2X_VITA_PREFIX}/include"
    )

    foreach(PS2X_VITA_OPTIONAL_INCLUDE_DIR IN ITEMS
        "${PS2X_VITA_PREFIX}/include/raylib"
        "${PS2X_VITA_PREFIX}/include/SDL2")
        if(EXISTS "${PS2X_VITA_OPTIONAL_INCLUDE_DIR}")
            list(APPEND PS2X_VITA_INCLUDE_DIRS "${PS2X_VITA_OPTIONAL_INCLUDE_DIR}")
        endif()
    endforeach()

    if(PS2X_VITA_EXTRA_INCLUDE_DIRS)
        list(APPEND PS2X_VITA_INCLUDE_DIRS ${PS2X_VITA_EXTRA_INCLUDE_DIRS})
    endif()

    if(NOT EXISTS "${PS2X_VITA_PREFIX}/include/SDL2/SDL.h")
        message(FATAL_ERROR
            "Missing SDL2 headers under ${PS2X_VITA_PREFIX}/include/SDL2. "
            "Quenom/raylib-5.5-vita requires SDL2 with PVR support installed into VitaSDK.")
    endif()

    if(NOT EXISTS "${PS2X_VITA_LIBRARY_DIR}")
        message(FATAL_ERROR "Missing Vita library directory: ${PS2X_VITA_LIBRARY_DIR}")
    endif()

    function(ps2x_find_vita_library out_var library_name)
        string(MAKE_C_IDENTIFIER "${library_name}" library_id)
        set(cache_var "PS2X_VITA_LIB_${library_id}")

        find_library(${cache_var}
            NAMES "${library_name}" "${library_name}.a" "lib${library_name}.a"
            PATHS "${PS2X_VITA_LIBRARY_DIR}"
            NO_DEFAULT_PATH
        )

        if(NOT ${cache_var})
            message(FATAL_ERROR
                "Could not find Vita library '${library_name}' under ${PS2X_VITA_LIBRARY_DIR}. "
                "Install Quenom/raylib-5.5-vita and its SDL2/PVR dependencies into VitaSDK first.")
        endif()

        set(${out_var} "${${cache_var}}" PARENT_SCOPE)
    endfunction()

    set(PS2X_VITA_RESOLVED_LIBRARIES "")

    foreach(PS2X_VITA_LIBRARY_NAME IN LISTS PS2X_VITA_REQUIRED_LIBRARY_NAMES)
        ps2x_find_vita_library(PS2X_VITA_LIBRARY_PATH "${PS2X_VITA_LIBRARY_NAME}")
        list(APPEND PS2X_VITA_RESOLVED_LIBRARIES "${PS2X_VITA_LIBRARY_PATH}")
    endforeach()

    target_compile_definitions(ps2_host_backend INTERFACE PLATFORM_VITA)
    target_include_directories(ps2_host_backend INTERFACE ${PS2X_VITA_INCLUDE_DIRS})
    target_link_libraries(ps2_host_backend INTERFACE
        ${PS2X_VITA_RESOLVED_LIBRARIES}
        m
        c
        pthread
    )
else()
    target_link_libraries(ps2_host_backend INTERFACE raylib)

    if(PS2X_IS_ANDROID)
        target_link_libraries(ps2_host_backend INTERFACE log android)
    endif()
endif()

if(PS2X_IS_ANDROID)
    set(PS2X_ENABLE_FFMPEG_DEFAULT OFF)
else()
    set(PS2X_ENABLE_FFMPEG_DEFAULT ON)
endif()

option(PS2X_ENABLE_FFMPEG "Enable FFmpeg-backed MPEG video decoding" ${PS2X_ENABLE_FFMPEG_DEFAULT})

if(NOT PS2X_ENABLE_FFMPEG)
    message(STATUS "FFmpeg disabled; MPEG video decode falls back to stub frames")
    add_library(ffmpeg INTERFACE)
elseif(WIN32)
    include(ExternalProject)

    set(FFMPEG_PREBUILT_TAG "n7.1-241205")
    set(FFMPEG_PREBUILT_URL
        "https://github.com/System233/ffmpeg-msvc-prebuilt/releases/download/${FFMPEG_PREBUILT_TAG}/ffmpeg-${FFMPEG_PREBUILT_TAG}-lgpl-amd64-shared.zip")

    set(FFMPEG_PREFIX_DIR "${CMAKE_BINARY_DIR}/ThirdParty/ffmpeg-prefix")
    set(FFMPEG_SOURCE_DIR "${FFMPEG_PREFIX_DIR}/src/ffmpeg_external")
    set(FFMPEG_INCLUDE_DIR "${FFMPEG_SOURCE_DIR}/include")
    set(FFMPEG_LIB_DIR "${FFMPEG_SOURCE_DIR}/bin")
    set(FFMPEG_BIN_DIR "${FFMPEG_SOURCE_DIR}/bin")

    ExternalProject_Add(ffmpeg_external
        URL "${FFMPEG_PREBUILT_URL}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${FFMPEG_PREFIX_DIR}"
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND ""
        BUILD_BYPRODUCTS
        "${FFMPEG_LIB_DIR}/avcodec.lib"
        "${FFMPEG_LIB_DIR}/avformat.lib"
        "${FFMPEG_LIB_DIR}/avutil.lib"
        "${FFMPEG_LIB_DIR}/swresample.lib"
        "${FFMPEG_LIB_DIR}/swscale.lib"
    )

    # Link against the import libraries shipped with the Windows DLLs.
    add_library(ffmpeg_avcodec STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avcodec PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avcodec.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avcodec ffmpeg_external)

    add_library(ffmpeg_avformat STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avformat PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avformat.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avformat ffmpeg_external)

    add_library(ffmpeg_avutil STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_avutil PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/avutil.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_avutil ffmpeg_external)

    add_library(ffmpeg_swresample STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_swresample PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/swresample.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_swresample ffmpeg_external)

    add_library(ffmpeg_swscale STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg_swscale PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_LIB_DIR}/swscale.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}"
    )
    add_dependencies(ffmpeg_swscale ffmpeg_external)

    add_library(ffmpeg INTERFACE)
    target_link_libraries(ffmpeg INTERFACE
        ffmpeg_avcodec
        ffmpeg_avformat
        ffmpeg_avutil
        ffmpeg_swresample
        ffmpeg_swscale
        bcrypt
        secur32
        ws2_32
        user32
        advapi32
        ole32
        shell32
    )

    set(PS2X_FFMPEG_BIN_DIR "${FFMPEG_BIN_DIR}" CACHE INTERNAL "Directory containing FFmpeg runtime DLLs")
    set(PS2X_COPY_FFMPEG_DLLS_SCRIPT
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyFfmpegDlls.cmake"
        CACHE INTERNAL
        "Script used to stage FFmpeg runtime DLLs beside executables")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET GLOBAL
        libavcodec
        libavformat
        libavutil
        libswresample
        libswscale
    )

    add_library(ffmpeg INTERFACE)
    target_link_libraries(ffmpeg INTERFACE PkgConfig::FFMPEG)
endif()

function(ps2x_stage_ffmpeg_runtime_dlls target_name)
    if(NOT WIN32)
        return()
    endif()

    if(NOT PS2X_FFMPEG_BIN_DIR OR NOT PS2X_COPY_FFMPEG_DLLS_SCRIPT)
        return()
    endif()

    if(TARGET ffmpeg_external)
        add_dependencies(${target_name} ffmpeg_external)
    endif()

    add_custom_command(
        TARGET ${target_name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
        "-Dsource_dir=${PS2X_FFMPEG_BIN_DIR}"
        "-Ddest_dir=$<TARGET_FILE_DIR:${target_name}>"
        -P "${PS2X_COPY_FFMPEG_DLLS_SCRIPT}"
        VERBATIM
    )
endfunction()

add_library(ps2_runtime STATIC
    src/lib/game_overrides.cpp
    src/lib/gs/ps2_gif_arbiter.cpp
    src/lib/ps2_audio.cpp
    src/lib/ps2_audio_vag.cpp
    src/lib/ps2_audio_stream.cpp
    src/lib/gs/ps2_gs_memory.cpp
    src/lib/gs/gs_frontend.cpp
    src/lib/gs/gs_cpu_backend.cpp
    src/lib/ps2_iop_host.cpp
    src/lib/ps2_memory.cpp
    src/lib/ps2_ipu.cpp
    src/lib/ps2_pad.cpp
    src/lib/ps2_rom_device.cpp
    src/lib/ps2_vfs.cpp
    src/lib/ps2_runtime.cpp
    src/lib/ps2_vif1_interpreter.cpp
    src/lib/vu/ps2_vu1_core.cpp
    src/lib/vu/ps2_vu1_upper.cpp
    src/lib/vu/ps2_vu1_lower.cpp
    src/lib/games_database.cpp
)

# Experimental DX11 GS raster backend. Code is compiled only on WIN32; at runtime the
# backend still defaults to GSCpuBackend unless PS2X_GS_BACKEND=dx11 (or the
# PS2X_GS_DX11 / PS2X_DX11 aliases) are set in the environment. Any device / shader /
# init failure falls back to the bundled CPU backend automatically.
option(PS2X_ENABLE_DX11 "Build the experimental DX11 GS raster backend" ON)

if(NOT WIN32)
    set(PS2X_ENABLE_DX11 OFF CACHE BOOL "DX11 backend is Windows-only" FORCE)
endif()

if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_backend.cpp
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
    )
    # HLSL files are staged beside the executable via a POST_BUILD hook on ps2EntryRunner
    # (added later in this file), matching GSDx11Shaders::LocateShaderDir() lookup order.
endif()

if(MSVC)
    # DX11 sources ship UTF-8 (no BOM) headers; parse them as UTF-8 on the GBK (936)
    # default code page to avoid preprocessor corruption and C4819 noise.
    target_compile_options(ps2_runtime PRIVATE /utf-8)
endif()

# Experimental OpenGL GS raster backend (round2). Default OFF; at runtime still falls back
# to GSCpuBackend unless PS2X_GS_BACKEND=gl (or PS2X_GS_GL=1). WGL context + own HGLRC on
# WIN32; non-WIN32 context stubs report unavailable and delegate to CPU.
option(PS2X_ENABLE_OPENGL "Build the experimental OpenGL GS raster backend" OFF)
if(PS2X_ENABLE_OPENGL)
    target_sources(ps2_runtime PRIVATE
        # round2 自有骨架（保留可编译；非 env=gl 选中路径）
        src/lib/gs/gl/gs_gl_backend.cpp
        src/lib/gs/gl/gs_gl_context.cpp
        # agx GL 完整后端（glhw；PS2X_GS_BACKEND=gl 选中，初始化失败粘性回退 CPU）
        src/lib/gs/glhw/gs_gl_hw_backend.cpp
        src/lib/gs/glhw/gs_gl_config.cpp
        src/lib/gs/glhw/gs_gl_device.cpp
        src/lib/gs/glhw/gs_gl_vram.cpp
        src/lib/gs/glhw/gs_gl_ring.cpp
        src/lib/gs/glhw/gs_gl_state.cpp
        src/lib/gs/glhw/gs_gl_shaders.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/gl
                ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/glhw
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_OPENGL=1)
    if(WIN32)
        target_link_libraries(ps2_runtime PRIVATE opengl32)
    endif()
endif()

if(PS2X_ENABLE_RUNTIME_LOGS)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2_RUNTIME_LOGS=1
    )
endif()

if(PS2X_ENABLE_AGRESSIVE_LOGS)
    target_compile_definitions(ps2_runtime PUBLIC
        AGRESSIVE_LOGS=1
        PS2_FUNCTION_LOG_TRACKER=1
    )
endif()

if(PS2X_ENABLE_IOP_RPC_TRACE)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_ENABLE_IOP_RPC_TRACE=1
    )
else()
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_ENABLE_IOP_RPC_TRACE=0
    )
endif()

if(PS2X_STRICT_RETURN_DIAGNOSTICS)
    target_compile_definitions(ps2_runtime PUBLIC
        PS2X_STRICT_RETURN_DIAGNOSTICS=1
    )
endif()

target_compile_definitions(ps2_runtime PRIVATE
    PS2X_HAS_FFMPEG=$<BOOL:${PS2X_ENABLE_FFMPEG}>
)

file(GLOB_RECURSE KERNEL_SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/Kernel/*.cpp"
)

target_sources(ps2_runtime PRIVATE
    ${KERNEL_SRC_FILES}
)

file(GLOB RUNNER_SRC_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/runner/*.cpp"
)

set(RUNNER_MAIN_CPP "${CMAKE_CURRENT_SOURCE_DIR}/src/runner/main.cpp")
set(ROOT_MAIN_CPP "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

if(EXISTS "${RUNNER_MAIN_CPP}")
    list(APPEND RUNNER_SRC_FILES "${RUNNER_MAIN_CPP}")
elseif(EXISTS "${ROOT_MAIN_CPP}")
    list(APPEND RUNNER_SRC_FILES "${ROOT_MAIN_CPP}")
endif()

if(PS2X_IS_ANDROID)
    add_library(ps2EntryRunner SHARED
        ${RUNNER_SRC_FILES}
    )

    target_link_options(ps2EntryRunner PRIVATE "-Wl,--undefined=ANativeActivity_onCreate")
else()
    add_executable(ps2EntryRunner
        ${RUNNER_SRC_FILES}
    )
endif()

if(PS2X_ENABLE_RUNNER_UNITY_BUILD)
    set_target_properties(ps2EntryRunner PROPERTIES
        UNITY_BUILD ON
        UNITY_BUILD_BATCH_SIZE "${PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE}"
    )
endif()

if(PS2X_ENABLE_RUNNER_PCH)
    set(PS2X_RUNNER_PCH_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_runtime_macros.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_runtime.h"
    )

    foreach(PS2X_RUNNER_GENERATED_HEADER IN ITEMS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_recompiled_functions.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_recompiled_stubs.h")
        if(EXISTS "${PS2X_RUNNER_GENERATED_HEADER}")
            list(APPEND PS2X_RUNNER_PCH_HEADERS "${PS2X_RUNNER_GENERATED_HEADER}")
        endif()
    endforeach()

    list(APPEND PS2X_RUNNER_PCH_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_syscalls.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/ps2_stubs.h"
    )

    target_precompile_headers(ps2EntryRunner PRIVATE ${PS2X_RUNNER_PCH_HEADERS})
endif()

if(PS2X_DEFAULT_BOOT_ELF_DEFINE)
    target_compile_definitions(ps2EntryRunner PRIVATE
        PS2X_DEFAULT_BOOT_ELF="${PS2X_DEFAULT_BOOT_ELF_DEFINE}"
    )
endif()

if(MSVC)
    target_compile_options(ps2EntryRunner PRIVATE /FS)
endif()

target_include_directories(ps2_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/Kernel
)

target_link_libraries(ps2_runtime PUBLIC ps2_host_backend ffmpeg ps2_iop)
target_link_libraries(ps2EntryRunner
    PRIVATE
    ps2_runtime
)

if(PS2X_ENABLE_DEBUG_UI AND NOT PS2X_IS_VITA AND NOT PS2X_IS_ANDROID)
    target_sources(ps2EntryRunner PRIVATE
        src/lib/ps2_debug_panel.cpp
    )
    target_link_libraries(ps2EntryRunner PRIVATE rlImGui imgui)
    target_compile_definitions(ps2EntryRunner PRIVATE PS2X_ENABLE_DEBUG_UI=1)
endif()

ps2x_stage_ffmpeg_runtime_dlls(ps2EntryRunner)

if(WIN32 AND PS2X_ENABLE_DX11)
    add_custom_command(TARGET ps2EntryRunner POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ps2EntryRunner>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PS2X_DX11_SHADERS} "$<TARGET_FILE_DIR:ps2EntryRunner>/shaders"
        VERBATIM)
endif()

if(PS2X_IS_VITA)
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d PARENTAL_LEVEL=1") 
    set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

    if(PS2X_VITA_CREATE_PACKAGE)
        set(PS2X_VITA_VPK_FILES "")

        foreach(PS2X_VITA_MODULE IN ITEMS
            libgpu_es4_ext.suprx
            libIMGEGL.suprx
            libGLESv2.suprx
            libpvrPSP2_WSEGL.suprx
            libGL.suprx)
            set(PS2X_VITA_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/vita/module/${PS2X_VITA_MODULE}")

            if(EXISTS "${PS2X_VITA_MODULE_PATH}")
                list(APPEND PS2X_VITA_VPK_FILES FILE "${PS2X_VITA_MODULE_PATH}" "module/${PS2X_VITA_MODULE}")
            else()
                message(WARNING
                    "Missing ${PS2X_VITA_MODULE_PATH}; the vpk will rely on ur0:data/external/ for it")
            endif()
        endforeach()

        vita_create_self(eboot.bin ps2EntryRunner UNSAFE)
        vita_create_vpk(ps2EntryRunner.vpk ${PS2X_VITA_TITLEID} eboot.bin
            VERSION ${PS2X_VITA_VERSION}
            NAME ${PS2X_VITA_APP_NAME}
            ${PS2X_VITA_VPK_FILES}
        )
    endif()
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    EnableFastReleaseMode(ps2_runtime)
    EnableFastReleaseMode(ps2EntryRunner)

    if(WIN32 AND NOT PS2X_SHOW_WINDOWS_CONSOLE)
        if(MSVC)
            target_link_options(ps2EntryRunner PRIVATE
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/SUBSYSTEM:WINDOWS>
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:/ENTRY:mainCRTStartup>
            )
        elseif(MINGW)
            target_link_options(ps2EntryRunner PRIVATE
                $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>>:-mwindows>
            )
        endif()
    endif()
endif()

# Work around WinAPI vs raylib symbol clash for CloseWindow on x64
if(MSVC)
    target_link_options(ps2EntryRunner PRIVATE "/FORCE:MULTIPLE")
endif()

# Vita: Work around for GCC 10's LTO plugin
if(PS2X_IS_VITA)
    target_link_options(ps2EntryRunner PRIVATE "-Wl,--allow-multiple-definition")
    target_sources(ps2EntryRunner PRIVATE src/lib/ps2_vita_runtime.cpp)
    set_source_files_properties(src/lib/ps2_vita_runtime.cpp PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION TRUE
        COMPILE_OPTIONS "-fno-lto"
    )
endif()

if(PS2X_IS_ANDROID)
    target_sources(ps2EntryRunner PRIVATE src/lib/ps2_android_runtime.cpp)
endif()

install(TARGETS ps2_runtime ps2EntryRunner
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
)

if(WIN32 AND PS2X_ENABLE_FFMPEG)
    install(DIRECTORY "${FFMPEG_BIN_DIR}/"
        DESTINATION bin
        FILES_MATCHING
        PATTERN "*.dll"
    )
endif()

install(DIRECTORY include/
    DESTINATION include
)

----- END FILE -----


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


# Q6 · round6 遗留补齐（按需）：V2 batcher 离屏对照自检 / UploadFrame 抽取 / 冷构建+sccache 采样 / LTO 迭代口径

## 背景与现状（HEAD 工作树；参考件贴入，不照抄）

目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。新路径默认关，保留基线回退；禁止游戏名/特定地址/图元/纹理尺寸特化。

## 要回答的问题（先结论后完整补丁/方案）

### ① Q6 V2 batcher 三条绘制路径离屏真机对照自检
- 现状：`gs_dx11_batcher.{h,cpp}`（BATCHER_V2、sameStateBatching、batchMaxPrims），三条绘制路径（直绘 / V2 合批 / 回退）需在无窗口离屏条件下做对照。
- 给可编译自检方案：用 `dx11_compare` 或新 smoke 入口（不需窗口），合成图元序列（solid/textured/ABE/不同 FBP/CLUT/纹理状态），同帧分别走基线 batcher 与 V2 batcher，比对颜色/顶点/合批计数/回退计数；列出必须覆盖的状态组合与断言判据（diff=0/65536 口径、合批边界、split/溢出回退）。
- 给出自检脚手架所需最小后端/设备桩接口与数据构造方式。

### ② Q7 D9 UploadFrame / present helper 补充抽取
- 定位 DX11 帧上传与 present helper（UploadFrame/回拷/呈现缓冲路径）；核对现有抽取是否缺 helper 函数；给完整函数体补丁或抽取清单（函数签名、落点、被谁调用、回退边界）。
- 说明哪些路径走 staging/回拷、哪些直接呈现，避免重复拷贝。

### ③ 独立目录冷构建 + sccache T0–T3 采样脚本与验收口径
- 现有 `dev_build_ninja.ps1`（独立 `ninja_build` 目录、sccache launcher、LTO/PCH/Unity 开关）；给补全/核对：冷 configure（无缓存）→ T0 全量编译 → T1 改单 cpp → T2 改 runner 头 → T3 再改单 cpp 的 sccache 命中率/重编译耗时采样口径（`--show-stats` 读回、命中/未命中/重编译目标数、Stopwatch 秒数）。
- 给可落盘脚本片段（pwsh 7，含 -ZeroStats/-DisableSccache kill-switch、Jobs 建议 4/内存紧 3）与通过/失败判据（命中率、相对基线的迭代编译耗时）；不删已有缓存。

### ④ ReleaseMode.cmake /GL+/LTCG 迭代口径（`PS2X_FAST_ITER`）
- 现状：`PS2X_ENABLE_LTO=ON` 默认，Release 带 `/GL`/`/LTCG`；迭代构建希望关 LTO 提速。
- 给 `PS2X_FAST_ITER=ON` 开关口径：ON 时关 LTO/IPO（去掉 `/GL`/`/LTCG`/INTERPROCEDURAL_OPTIMIZATION），保留 `/O2`/`/Ob2` 等非 LTO 优化；默认 OFF，发布基线不受影响；说明 `/fp:precise` 位精确保留、不改 CPU 基线。给 CMake 补丁（完整函数/段）与 env/option 读取落点。

### ⑤ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 dx11_work 路径> ===` 围栏；函数级补丁标明落点，给完整函数体/完整替换片段，不省略 include/成员/常量/注释。
- 不预设加速比；收益/风险分别标注。

## 现状源码（贴入供核对，禁止照抄）
### ps2xRuntime/cmake/ReleaseMode.cmake
``cmake
include(CheckIPOSupported)

option(PS2X_ENABLE_LTO "Link Release targets with interprocedural optimization" ON)

# Fast math: OFF keeps /fp:precise so VU1/EE FP results stay bit-exact (FMA fusion can
# diverge after ~80 boots). ON switches to /fp:fast for graphics-friendly but less precise math.
# NOTE: MSVC /fp:precise already disables cross-expression FMA contraction; if the Release build
# is ever switched to clang-cl, append `-ffp-contract=off` to keep the same precision guarantee.
option(PS2X_FAST_MATH "Enable /fp:fast in Release builds (may break VU1 bit-exact FP)" OFF)

# CPU baseline:
#   sse2  -> 不传 /arch，保持 x64 默认 SSE2 基线（最老机器可跑，无 AVX 要求）
#   avx   -> /arch:AVX（AVX1；不含 AVX2，Sandy Bridge/AVX1 机器可跑）
#   avx2  -> /arch:AVX2（x86-64-v3，Haswell 及以后；老 CPU 会 SIGILL）
# PS2X_AVX2=ON 是历史兼容开关，等价于 PS2X_CPU_BASELINE=avx2。
option(PS2X_AVX2 "Enable /arch:AVX2 (x86-64-v3) in Release builds" OFF)
set(PS2X_CPU_BASELINE "avx" CACHE STRING "Release CPU baseline: sse2 | avx | avx2")
set_property(CACHE PS2X_CPU_BASELINE PROPERTY STRINGS sse2 avx avx2)

check_ipo_supported(RESULT IPO_SUPPORTED OUTPUT IPO_ERROR)

function(EnableFastReleaseMode TargetName)
    message("> Enabling optimization for: ${TargetName}")
    if(MSVC)
        if(PS2X_FAST_MATH)
            set(_ps2x_fp_flag "/fp:fast")
        else()
            set(_ps2x_fp_flag "/fp:precise")
        endif()

        if(PS2X_AVX2 OR PS2X_CPU_BASELINE STREQUAL "avx2")
            set(_ps2x_arch_flag "/arch:AVX2")
        elseif(PS2X_CPU_BASELINE STREQUAL "avx")
            set(_ps2x_arch_flag "/arch:AVX")
        else()
            set(_ps2x_arch_flag "")
        endif()

        set(_ps2x_rel_opts
            /O2 # speed
            /Ob2 # inline aggressively
            /Oi # intrinsics
            /GL # whole program opt
            /Gy # function-level linking
            /Gw # global data in COMDAT
            /GF # string pooling
            /Zc:inline # remove unreferenced inline
            /DNDEBUG
            /GS- # Disable Buffer Security Check (faster)
            ${_ps2x_fp_flag}
        )
        if(NOT _ps2x_arch_flag STREQUAL "")
            list(APPEND _ps2x_rel_opts ${_ps2x_arch_flag})
        endif()
        if(MSVC)
            list(APPEND _ps2x_rel_opts /Qspectre-) # Disable Spectre mitigations (faster), cl.exe only
        endif()

        target_compile_options(${TargetName} PRIVATE
            $<$<CONFIG:Release>:${_ps2x_rel_opts}>
        )

        if(TARGET ${TargetName})
            target_link_options(${TargetName} PRIVATE
                $<$<CONFIG:Release>:
                    /LTCG # link-time code generation
                    /OPT:REF # remove unreferenced
                    /OPT:ICF # fold identical COMDAT
                >
            )
        endif()
    endif()

    # ThinLTO over thousands of generated functions needs many GB per link; iteration builds turn it off.
    if(NOT PS2X_ENABLE_LTO)
        return()
    endif()

    if(IPO_SUPPORTED)
        set_property(TARGET ${TargetName} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    else()
        message(WARNING "Interprocedural optimization not supported: ${ipo_error}")
    endif()
endfunction()
``

### dx11_work/03_impl/dev_build_ninja.ps1
``ps1
# 建议落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 日常迭代构建脚本（方案 A：独立 ninja_build 目录 + sccache，不改动 baseline_build，不删除任何缓存文件）
# 来源：round6 Q3 回执 reply_03_03r.md ②6；仅做落盘，未在本轮执行冷 configure。
param(
    [switch]$Reconfigure,          # 强制重新执行 cmake configure
    [switch]$ZeroStats,            # 构建前仅清零 sccache 内存统计计数器（不删磁盘缓存）
    [switch]$ReleaseLto,           # 默认迭代关闭 LTO(/GL+/LTCG)；加此开关按发布基线开启 LTO
    [switch]$KeepPch,              # 默认 sccache 迭代关闭 runner PCH 以消除 /Fp Non-cacheable；加此开关保留 PCH
    [switch]$DisableUnity,         # 频繁改 src/runner/*.cpp 时关闭 Unity Build 细化缓存粒度
    [int]$UnityBatchSize = 32,     # Unity 批大小（默认 32；改 runner 时可传 4）
    [switch]$DisableSccache,       # Kill-switch：置为 true 时不挂 launcher，直连 cl.exe
    [string]$Dx11        = "ON",   # PS2X_ENABLE_DX11
    [string]$OpenGL      = "ON",   # PS2X_ENABLE_OPENGL
    [int]$Jobs           = 4       # 2C4T(i3-4170) 建议 4；内存吃紧或开 LTO 时可降为 3
)

$ErrorActionPreference = "Stop"

$root   = "C:\Users\nb\Desktop\ps2recomp"
$build  = "$root\dx11_work\ninja_build"
$logDir = "$root\dx11_work\03_impl"
$ts     = Get-Date -Format "yyyyMMdd_HHmmss"
$log    = "$logDir\dev_ninja_build_$ts.log"

# 1) 导入 VS2022 x64 编译环境（保证 cl.exe / link.exe / Windows SDK 在当前进程 PATH）
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found at $vswhere"
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) {
    throw "Visual Studio 2022 x64 C++ toolset not found."
}
$vsDevCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
cmd /c "`"$vsDevCmd`" -arch=amd64 -host_arch=amd64 && set" | ForEach-Object {
    if ($_ -match "^([^=]+)=(.*)$") {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

# 2) 探测 Ninja 与 sccache.exe（按 -DisableSccache 决定是否启用 launcher）
$ninjaCmd   = Get-Command ninja.exe -ErrorAction Stop
$sccacheCmd = Get-Command sccache.exe -ErrorAction SilentlyContinue
$useSccache = (-not $DisableSccache) -and ($null -ne $sccacheCmd)

# 延长 sccache 守护进程空闲超时至 1 小时，避免两次构建间隔 >10 分钟导致 --show-stats 归零
if ($useSccache) {
    $env:SCCACHE_IDLE_TIMEOUT = "3600"
}

"=== dev_build_ninja ($ts) useSccache=$useSccache DX11=$Dx11 OPENGL=$OpenGL LTO=$($ReleaseLto.IsPresent) Jobs=$Jobs ===" |
    Tee-Object -FilePath $log -Append

# 可选：构建前仅清零统计计数器（不触碰本地磁盘缓存目录）
if ($useSccache -and $ZeroStats) {
    & $sccacheCmd.Source --zero-stats 2>&1 | Tee-Object -FilePath $log -Append
}

# 3) 首次或显式 -Reconfigure 时在独立 ninja_build 目录执行 CMake Configure
if ($Reconfigure -or -not (Test-Path "$build\build.ninja")) {
    $ltoFlag   = if ($ReleaseLto)   { "ON" }  else { "OFF" }
    $pchFlag   = if ($useSccache -and -not $KeepPch) { "OFF" } else { "ON" }
    $unityFlag = if ($DisableUnity) { "OFF" } else { "ON" }
    $scFlag    = if ($useSccache)   { "ON" }  else { "OFF" }

    $cfgArgs = @(
        "-S", $root,
        "-B", $build,
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$($ninjaCmd.Source)",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=cl.exe",
        "-DCMAKE_CXX_COMPILER=cl.exe",
        "-DCMAKE_POLICY_DEFAULT_CMP0141=NEW",
        "-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded",
        "-DPS2X_ENABLE_SCCACHE=$scFlag",
        "-DPS2X_ENABLE_LTO=$ltoFlag",
        "-DPS2X_ENABLE_RUNNER_PCH=$pchFlag",
        "-DPS2X_ENABLE_RUNNER_UNITY_BUILD=$unityFlag",
        "-DPS2X_RUNNER_UNITY_BUILD_BATCH_SIZE=$UnityBatchSize",
        "-DPS2X_ENABLE_DX11=$Dx11",
        "-DPS2X_ENABLE_OPENGL=$OpenGL",
        # 日常迭代仅构建运行时与执行器，跳过无关子工程以缩短配置与依赖图开销
        "-DPS2X_BUILD_RECOMP=OFF",
        "-DPS2X_BUILD_ANALYZER=OFF",
        "-DPS2X_BUILD_TEST=OFF",
        "-DPS2X_BUILD_STUDIO=OFF"
    )

    if ($useSccache) {
        # 显式传入全局 launcher，覆盖 ps2xIOP / raylib / ps2_runtime / ps2EntryRunner 全目标
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=$($sccacheCmd.Source)",
            "-DCMAKE_CXX_COMPILER_LAUNCHER=$($sccacheCmd.Source)"
        )
    } else {
        # kill-switch：清空已有缓存变量，确保切回 cl.exe 直连
        $cfgArgs += @(
            "-DCMAKE_C_COMPILER_LAUNCHER=",
            "-DCMAKE_CXX_COMPILER_LAUNCHER="
        )
    }

    "--- cmake configure ---" | Tee-Object -FilePath $log -Append
    & cmake @cfgArgs 2>&1 | Tee-Object -FilePath $log -Append
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }
}

# 4) 只构建目标 ps2EntryRunner，按与 build_four_r5_fix.ps1 一致的 Stopwatch 口径计时
"--- cmake build --target ps2EntryRunner -j $Jobs ---" | Tee-Object -FilePath $log -Append
$sw = [System.Diagnostics.Stopwatch]::StartNew()
& cmake --build $build --target ps2EntryRunner -j $Jobs 2>&1 | Tee-Object -FilePath $log -Append
$buildExit = $LASTEXITCODE
$sw.Stop()

"RESULT EXIT=$buildExit ELAPSED_SEC={0:N2} BUILD_DIR=$build LOG=$log" -f $sw.Elapsed.TotalSeconds |
    Tee-Object -FilePath $log -Append

# 5) 采样 sccache 统计（只读 --show-stats，不删缓存）
if ($useSccache) {
    "--- sccache --show-stats ---" | Tee-Object -FilePath $log -Append
    & $sccacheCmd.Source --show-stats 2>&1 | Tee-Object -FilePath $log -Append
}

exit $buildExit
``

### ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h
``cpp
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
``

### ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp
``cpp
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
    supportsInstancing_ = (device.Caps().featureLevel >= D3D_FEATURE_LEVEL_10_0);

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
    else if (ptype == GS_PRIM_TRISTRIP && batch.vertexCount >= 3u)
    {
        for (uint32_t k = 0u; k + 2u < batch.vertexCount; ++k)
        {
            const GSVertex &prov = batch.vertices[k + 2u];
            const uint32_t flatCol = PackColorRgba(prov.r, prov.g, prov.b, prov.a);
            if ((k & 1u) == 0u) emitTri(batch.vertices[k], batch.vertices[k + 1u], prov, flatCol, flat);
            else emitTri(batch.vertices[k + 1u], batch.vertices[k], prov, flatCol, flat);
        }
    }
    else if (ptype == GS_PRIM_TRIFAN && batch.vertexCount >= 3u)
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
``


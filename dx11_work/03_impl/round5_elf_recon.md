# round5 ELF / 真机启动 侦察报告（只读，未修改参考目录）

> 阶段 A 侦察结论。本报告只做只读查阅：`C:\Users\nb\Desktop\ApeEscape3_Recomp` 全程未改、未删；
> 本地 `ps2xRuntime\` 源码未改、未 commit；未操作 `baseline_build` 做构建/清理。
> 侦察时间：2026-12-22。

## 1. 结论摘要

- **可用 ELF**：`C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44`（亚洲版 Ape Escape 3，`SCAJ_201.44`），32-bit MIPS LE EXEC，entry `0x00100134`，6,157,436 字节。ELF 头校验通过，本地 `ps2EntryRunner.exe` 的 `loadELF()` 接受该格式（magic / class / endian / machine / type 全部匹配）。
- **我们的 runner 直接接收 ELF 路径作为 argv[1]**：本地 `main.cpp` 无 `--help`/`--iso` 等参数解析；`argv[1]` 非空即当作 guest ELF 路径（打印 `Using argv boot path`），随后 `runtime.loadELF(path)`。
- **不能直接照搬参考仓库的启动方式**：参考 exe 是同一上游分叉的**重度补丁静态重编译构建**（链接 23k+ 生成函数、内置 IsoDisc 光盘层、config.toml 桩表注册、PS2X_FRONTEND/SDL/RD 开关等）；我们的 baseline runner 是本地上游树构建，**没有 ISO 光盘层、没有 config.toml 桩表注册**，直接跑零售 ELF 能否启动存在阻断风险（见 §6）。
- **三后端现状**（当前 baseline_build 缓存：`PS2X_ENABLE_DX11=OFF`、`PS2X_ENABLE_OPENGL=ON`）：CPU 默认可用；GL 已编入可经 env 选用；DX11 **未编入当前 exe**，env 打开也不会走 DX11，需先 `PS2X_ENABLE_DX11=ON` 重编。
- ISO 根目录内确有同名 ELF（`SCAJ_201.44;1`，LSN 271，6,157,436 字节），与磁盘文件大小一致；**磁盘 ELF 已是提取好的副本，无需再从 ISO 解包**。

## 2. 可用 ELF 与 ELF 头解析

### 2.1 磁盘文件

| 项 | 值 |
|---|---|
| 绝对路径 | `C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44` |
| 大小 | 6,157,436 字节 |
| 头 16 字节 | `7F 45 4C 46 01 01 01 00 00 00 00 00 00 00 00 00` |
| EI_CLASS | `01` = 32-bit（ELFCLASS32） |
| EI_DATA | `01` = 小端（ELFDATA2LSB） |
| EI_VERSION | `01` |
| e_type | `0x0002` = ET_EXEC（可执行文件） |
| e_machine | `0x0008` = EM_MIPS（R5900/EE 属 MIPS 族） |
| e_entry | `0x00100134` |
| e_phoff | 52；e_shoff 6,156,596 |

本地 `ps2_runtime.cpp::loadELF()` 的校验顺序（`ps2xRuntime/src/lib/ps2_runtime.cpp` 877–926 行）：
magic == `\x7FELF` → `elf_class==1`（32-bit）→ `endianness==1`（LE）→ `machine==EM_MIPS` → `type==ET_EXEC`。本文件逐项通过；段表范围校验也在代码内。

### 2.2 ISO 内对应条目（参考日志证据，未解包）

来自 `logs/run_20261221_040805.log`（IsoDisc 打开 ISO 后列出的根目录）：

```
[IsoDisc] Successfully opened ISO: C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso
[IsoDisc] Disc size: 2207350784 bytes (1077808 sectors), Root directory at LSN 261 (size 336 bytes)
  [IsoDisc] Entry: '.' LSN=261 Size=336 Flags=0x02
  [IsoDisc] Entry: '..' LSN=261 Size=336 Flags=0x02
  [IsoDisc] Entry: 'SYSTEM.CNF;1' LSN=270 Size=57 Flags=0x00
  [IsoDisc] Entry: 'SCAJ_201.44;1' LSN=271 Size=6157436 Flags=0x00
  [IsoDisc] Entry: 'IOPRP300.IMG;1' LSN=3278 Size=275345 Flags=0x00
  [IsoDisc] Entry: 'DATA.BIN;1' LSN=3413 Size=2179360768 Flags=0x00
```

- 磁盘 ELF 大小 6,157,436 == ISO 条目 Size 6157436，互为印证。
- 参考仓库 `scripts/extract_iso_elf.py` 提供只读 ISO9660 根目录文件提取（`python scripts/extract_iso_elf.py <iso> <name> <out>`）；本轮未使用，磁盘 ELF 已在。
- 备用 ISO：`C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso`（2,207,350,784 字节，只读参考，未改动）。

## 3. 我们的 runner：启动方式、参数、依赖文件

### 3.1 二进制位置与现状

| 项 | 值 |
|---|---|
| 我们的 runner | `C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe` |
| 大小 / 构建时间 | 2,593,280 B / 2026-12-22 01:30:49 |
| 同目录运行时 DLL | 33 个文件（ffmpeg-61 系列、SDL2.dll、raylib/imgui 依赖等），DLL 与 exe 同目录 |
| 源码入口 | `ps2xRuntime/src/main.cpp`（`int main(int argc, char *argv[])`） |

### 3.2 命令行参数解析（代码确认）

`main.cpp` 143–164、167–249 行：

- 无 `--help`、`--iso`、`--backend` 等开关解析；`argv[1]` 只要非空即作为 guest ELF 路径：
  - `argc >= 2 && argv[1][0] != '\0'` → 打印 `Using argv boot path`，返回 `argv[1]`。
  - 无 argv[1] 时才走编译期 `PS2X_DEFAULT_BOOT_ELF`（当前缓存为空字符串）；都没有则抛 `Unable to determine executable path...`。
- 流程：`runtime.initialize(title)`（raylib 开窗 + 音频设备）→ `runtime.loadELF(filePathStr)`（失败打印 `Failed to load ELF file: <path>`，返回 1）→ `runtime.run()`。
- 注意：`--help` 不会被识别为帮助参数，会被当成 ELF 文件名，随后在 `loadELF` 打开阶段失败（`Failed to open ELF file: --help` / 无效 magic）。

### 3.3 启动命令（阶段 B 待试）

工作目录建议为 exe 所在目录（DLL 与 IO 相对路径依赖）；IO 路径由 ELF 所在目录推导（`configureIoPathsFromElf`：`hostRoot/cdRoot = ELF 目录`，`mcRoot = ELF 目录/mc0`）。

```powershell
$exe = 'C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe'
& $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
```

后端对照试跑（CPU / GL；DX11 见 §4）：

```powershell
# CPU（默认）
& $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
# GL
$env:PS2X_GS_BACKEND='gl'; & $exe 'C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44'
```

### 3.4 必需 / 可选文件与 env（本地源码口径）

- **ps2x.ini**：本地运行时**不解析**任何 ini/config 文件（`ps2xRuntime` 全树 grep 无 `ps2x.ini`/`PS2X_NO_CONFIG`/config.toml 读取点）；不需要在 exe 旁放 `ps2x.ini`。参考仓库的 `ps2x.ini`（renderer/aspect/msaa/window/vsync 等）是补丁版运行时才读。
- **config.toml**：本地无桩表注册机制（无 `registerConfigStubs`/toml 加载点）；参考仓库是运行时从 `config_scaj201.toml`（202 桩）/`config.toml`（589 桩）注册函数表。
- **ISO / PS2X_ISO**：本地 `CD.cpp` 是计时桩，源码内无 `getenv("PS2X_ISO")`、无 IsoDisc/光盘打开；env `PS2X_ISO`、CLI `--iso` 在本地均无效。
- **数据目录**：记忆卡目录 `mc0/` 按 ELF 目录推导；本地仓库根已有 `mc0/`、`mc1/`。
- **raylib 窗口**：启动即 `InitWindow`（`HOST_WINDOW_WIDTH/HEIGHT`），随后 `InitAudioDevice`；运行期 F1 调试面板（`PS2X_ENABLE_DEBUG_UI=ON` 已编入）。

## 4. 三后端（CPU / DX11 / GL）可行性与 env

### 4.1 当前 baseline_build 编译开关（CMakeCache 实测）

| 开关 | 值 | 说明 |
|---|---|---|
| `PS2X_ENABLE_DX11` | **OFF** | DX11 后端源码未编入当前 exe |
| `PS2X_ENABLE_OPENGL` | **ON** | GL 后端（旧 `gs/gl/` + 新 `gs/glhw/`）已编入 |
| `PS2X_ENABLE_FFMPEG` | ON | MPEG 视频解码 |
| `PS2X_ENABLE_AGRESSIVE_LOGS` | ON | 详细日志 |
| `PS2X_ENABLE_DEBUG_UI` | ON | rlImGui 调试面板 |
| `PS2X_ENABLE_SCCACHE` | ON（但 `PS2X_SCCACHE_PROGRAM=NOTFOUND`） | 本轮 A1 已装 sccache，阶段 B 注入 launcher |

### 4.2 后端选择 env（本地源码实测）

工厂入口：`gs_frontend.cpp::CreateDefaultRasterBackend`；CPU 为兜底默认。

| 后端 | 选用 env（等价别名） | 当前 exe 是否可用 | 代码位置 |
|---|---|---|---|
| CPU | 无 env（默认 `GSCpuBackend`）；`PS2X_GS_BACKEND=cpu` | ✅ 可用 | `gs/gs_cpu_backend.cpp` |
| GL | `PS2X_GS_BACKEND=gl`（或 `opengl`）；别名 `PS2X_GS_GL=1` / `PS2X_GL=1` | ✅ 已编入，可试 | `gs/gl/gs_gl_backend.cpp`、`gs/glhw/gs_gl_hw_backend.cpp` |
| DX11 | `PS2X_GS_BACKEND=dx11`；别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1` | ❌ 当前未编入；即使设 env 也不会走 DX11 | `gs/dx11/gs_dx11_backend.cpp`（需 `PS2X_ENABLE_DX11=ON` 重编） |

后端解析证据：
- `gs/glhw/gs_gl_hw_backend.cpp:1497` `ShouldSelectGSGlHwBackendFromEnv()`：`PS2X_GS_BACKEND∈{gl,opengl}` 或 `PS2X_GS_GL/PS2X_GL=1/true/on`。
- `gs/dx11/gs_dx11_config.cpp:74`：`PS2X_GS_BACKEND=dx11|cpu`；`PS2X_GS_DX11/PS2X_DX11` 别名在 104 行附近。
- 参考文档 `docs/DX11_OLDPC.md` §3：设备/着色器/初始化失败自动回退 CPU 后端，不直接崩溃。

### 4.3 对照相关 env（本地源码，按用途分组）

- **后端对比**：`PS2X_GS_COMPARE=1`（CPU 与 GPU 后端画面比对）；`PS2X_GS_COMPARE_TOLERANCE=<0..255>`。
- **DX11 调参**：`PS2X_GS_DX11_HW_RT`、`PS2X_GS_DX11_BATCH`、`PS2X_GS_DX11_RING_REUSE`、`PS2X_GS_DX11_D1D2`、`PS2X_GS_DX11_GPU_TIMING`、`PS2X_GS_DX11_CLUT_SLOTS`、`PS2X_GS_DX11_PERF_PROBE`、`PS2X_GS_DX11_DIAG_INTERVAL`、`PS2X_GS_DX11_ERR_CHECK_BUDGET`、`PS2X_GS_DX11_PERF_LADDER`、`PS2X_GS_DX11_TARGET_FPS`、`PS2X_GS_DX11_CPU_ASYNC`、`PS2X_GS_DX11_WARP`；故障注入 `PS2X_GS_FAIL_TEST=context|shaders`。
- **GL 调参**：`PS2X_GL_GPU_RASTER`、`PS2X_GL_DUAL_SUBMIT`、`PS2X_GL_DEBUG`、`PS2X_GL_FORCE_GLSL330`、`PS2X_GL_TOPO_EXPAND`、`PS2X_GL_PATH`、`PS2X_GL_RING_MB`、`PS2X_GL_MAX_BATCH_VERTS`、`PS2X_GL_PBO_READBACK`、`PS2X_GL_PBO_NONBLOCK`、`PS2X_GL_PERSISTENT_RING`、`PS2X_GL_ENABLE_DEPTH`、`PS2X_GL_DIAG`、`PS2X_GL_REUSE_CURRENT_CTX`、`PS2X_GL_SHADER_DIR`、`PS2X_GL_FAIL_TEST`。
- **运行 / 性能**：`PS2X_GS_ASYNC`、`PS2X_PERF_LOG`、`PS2X_UPLOAD_OPTIMIZE`、`PS2X_AUDIO_CAPTURE`、`PS2X_GS_STATS`、`PS2X_GS_THREADS`、`PS2X_CPU_FAST_QUEUE`、`PS2X_CPU_AVX2`、`PS2X_GS_RASTER_THREADS`、`PS2X_CPU_DIRTY_PRESENT`；VU1：`PS2X_VU1_NATIVE`、`PS2X_VU1_FORCE_FALLBACK_REPLAY`、`PS2X_VU1_UNDO_CHECK`。

## 5. 我们的 runner 与参考 exe 是否同一代码库 / 是否直接可用

### 5.1 二进制对照

| 项 | 我们的 baseline runner | 参考 exe（ApeEscape3_Recomp） |
|---|---|---|
| 路径 | `…\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe` | `…\build\PS2Recomp\ps2xRuntime\ps2EntryRunner.exe` |
| 大小 | 2,593,280 B | 2,097,152 B |
| 链接库 | `ps2_runtime.lib` 33.1 MB，无生成代码 | `ps2_runtime.lib` 382.2 MB + 静态链接 recomp_source（23,351 个生成 .cpp） |
| 上游关系 | 本地 `ps2recomp` 树（PS2Recomp 分叉） | 同一上游分叉的**补丁 fork**（子模块 `PS2Recomp/` 镜像本地目录结构） |

### 5.2 参考 fork 相对本地多出的补丁（源码 diff 要点）

参考 `PS2Recomp/ps2xRuntime/src/main.cpp` 与本地 `main.cpp` 对比：

1. **ISO 光盘层**：`#include "Stubs/IsoDisc.h"`；解析 `--iso <path>` 与尾随 `.iso` 参数 → `IsoDisc::instance().open(...)`；本地 `main.cpp` 无此项。`Stubs/IsoDisc.cpp/.h` 为参考新增（本地 Stubs 目录无此文件）。
2. **静态重编译函数表**：main 启动即打印 `g_ps2RecompiledFunctionTableBase/End/SlotCount` 与表指针；参考 exe 链接 23k+ 生成函数。本地运行时保留同名表变量，但无生成代码链接时表槽为空。
3. **前端 / 渲染开关**：`PS2X_FRONTEND=sdl`、`PS2X_SDL_RD=1` 及 `PS2X_RD_VIEW/TAKEOVER/FBTEX/SNAP/2DLATE/FORCECLASSIC`、`PS2X_NO_CONFIG` 等 env 处理；本地无。
4. **配置 / 桩表**：参考运行时读 `ps2x.ini`；运行时从 `config.toml`/`config_scaj201.toml` 注册桩函数表（日志见下）；本地无。
5. **游戏覆盖钩子门控**：参考 `ps2_runtime.cpp` 内美版专属补丁经 `ps2x_guest::guestIsUS()` 门控（Asia 不套美版钩子）；本地无该版本判定层。

### 5.3 参考运行日志证据（`logs/run_20261221_040805.log`）

```
[lb2] ON
[cfg] ps2x.ini: renderer=classic aspect=4:3 aspect_max=21:9 msaa=(unset) window=(unset) fullscreen=0 vsync=fifo render_scale=100 hud_anchor=edge enhanced=(unset)
[sdl] rd env: VIEW=(unset) TAKEOVER=(unset) FBTEX=(unset) SNAP=(unset) 2DLATE=(unset) FORCECLASSIC=(unset)
[boot] runner started
[boot] tableBase=0x100000 tableEnd=0x61af28 slotCount=1338314 table[0]=00007FF775679AA0 table[77]=00007FF77567B060
[IsoDisc] Successfully opened ISO: C:\Users\nb\Desktop\ApeEscape3_Recomp\Zhuo Hou La 3 (Asia).iso
Using argv boot path
INFO: Initializing raylib 5.5
INFO: Platform backend: DESKTOP (GLFW)
...
ELF file loaded successfully. Entry point: 0x100134Starting execution at address 0x100134
[config-stubs] Registered 202 stubs from C:\Users\nb\Desktop\ApeEscape3_Recomp\build\PS2Recomp\ps2xRuntime\..\..\..\config_scaj201.toml into function table (388 stubs unmatched in runtime)
[decomp] skipped US-specific overrides for guest Asia
...
[fps] FPS: 4 (GS frames/sec), kicks=1, vsyncTick=18
[prof] fps=4 ee_ms=0.00 gs_ms=0.00 xfer_ms=0.00 present_ms=11.84 prims=0 pixels=0
```

要点：参考 exe 启动时依赖静态函数表 + 光盘层 + toml 桩表三件套；raylib 同为 5.5（GLFW/OpenGL present 路径）。

### 5.4 是否直接可用

- **不能直接等同参考 exe 跑游戏**：我们的 runner 是通用上游运行时 + EE 调度器，把原始 ELF 载入后由本地解释/调度路径执行；参考 exe 跑的是预先重编译好的本机代码。两者兼容画像不同。
- **可做的直接尝试**：阶段 B 用 §3.3 命令行把磁盘 ELF 喂给我们的 runner，观察能否过 ELF 加载、进入 EE 执行、输出早期 vblank/统计；这是验证本地运行时覆盖度的最小闭环。
- **同代码库判定**：目录结构、`ps2xRuntime/CMakeLists.txt`、`main.cpp` 骨架、EE 调度器/GS/VU/VIF 子系统命名一致，属同一 PS2Recomp 分叉；参考 fork 在其上做了光盘层、桩表、前端开关与游戏钩子补丁。

## 6. 阻断点预判（阶段 B 真机验证项）

1. **无 ISO 光盘层**：本地 `CD.cpp` 无光盘文件读取，游戏经 IOP/RPC 流式读取 `DATA.BIN`（2.18 GB）时拿不到数据；参考日志可见大量 `CID1:Getstat/ReadPath` 与 `[dvd]` 读盘记录，本地运行时对应桩很可能返回空/零数据，启动早期即可能卡死或空转。
2. **缺 toml 桩表与扩展 HLE RPC**：参考构建额外注册 202 个 Asia 桩（388 桩未匹配）；本地内置 Stubs/*.cpp 覆盖有限，零售游戏的 IOP SIF/RPC/文件/记忆卡/手柄/音频服务可能落到 `Unimplemented` 桩。
3. **EE 解释/调度覆盖度未知**：本地运行时依赖 `m_eeScheduler->run()` 执行 guest 代码；R5900 指令/异常/协处理器覆盖度未在本轮核实，零售 ELF 能否跑到标题画面无把握。
4. **DX11 后端未编入**：当前 exe 只能 CPU/GL 对照；要做三后端对比需先 `cmake -DPS2X_ENABLE_DX11=ON` 重编（阶段 B 由主控安排，不在本轮动作范围）。
5. **参考启动脚本口径**：`scripts/run.ps1` 传参为 `<ELF> --iso <ISO>`；README 给出的 env 组合 `PS2X_FRONTEND=sdl`、`PS2X_SDL_RD=1`、`PS2X_GS_VULKAN=1`、`PS2X_GS_ASYNC=1`、`PS2X_VIF1_ASYNC=1`、`PS2X_EEDC=1` 均属参考 fork/SDL3-Vulkan 路径，本地 baseline 不支持这些 env，照搬无效。

## 7. 本轮产出文件（阶段 A，未执行构建）

- `dx11_work/03_impl/enable_sccache.ps1`：保留式 configure 注入 sccache launcher（脚本已写，未执行）。
- `dx11_work/03_impl/measure_sccache.ps1`：no-op / touch / 重复 touch 三趟增量构建计时 + sccache 命中率统计（脚本已写，未执行）。
- 本报告：`dx11_work/03_impl/round5_elf_recon.md`。

> 阶段 B 待主控指令：在 baseline_build 启用 sccache 并计时；跑 ELF 三后端（CPU/GL；DX11 视重编安排）对照，真实输出写 `round5_elf_compare_*.txt`；若跑不起来，记录阻断点、已尝试命令与输出。

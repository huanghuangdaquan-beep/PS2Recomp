# 「重新编译慢」专项静态证据与优化方向（round6_rebuild_slow_directions）

- 基线：HEAD `0681ef2`，Windows / MSVC（VS17 2022 生成器），目标机口径 i3-4170（2C4T）+ HD4400 核显，UMA。
- 口径：本轮只做静态统计与 CMake 审计，**未跑编译计时**；收益/影响均为静态推断，标“待实测”。历史实测数字引自 `dx11_work/03_impl/round5_sccache_report.md` 与 `round5_*_timing.txt`。
- 统计范围：`ps2xRuntime/src` 下 `*.cpp/*.c/*.cc`；模块汇总含 `ps2xRecomp/ps2xIOP/ps2xAnalyzer/ps2xTest/ps2xStudio/src`。

## 一、翻译单元（TU）与体积统计

### 1.1 模块汇总（静态枚举，2026-12-22）

| 模块 | TU 数 | 源码体积 | 备注 |
|---|---:|---:|---|
| `ps2xRuntime/src` | 70 | 1911.6 KB | 运行时主静态库 `ps2_runtime` + runner 入口；含 Kernel stub/调度/VU1/GS/音频/内存 |
| `ps2xRecomp/src` | 22 | 504.0 KB | `ps2_recomp_lib` |
| `ps2xIOP/src` | 27 | 322.8 KB | `ps2_iop`（IOP 测试 TU 默认不编，见 `ps2xIOP/CMakeLists.txt:5,49-74`） |
| `ps2xAnalyzer/src` | 7 | 126.5 KB | `ps2_analyzer_lib` |
| `ps2xTest/src` | 20 | 1180.8 KB | `ps2_test_lib`，**默认随全量构建编译**（顶层 `CMakeLists.txt:19`） |
| `ps2xStudio/src` | 3 | 45.2 KB | GUI |
| 默认构建合计（静态枚举） | ~149 | ~4090 KB | 未计第三方 `_deps` 与 Vita 预编译 `.suprx` |

### 1.2 ps2xRuntime/src Top15（按字节；行数 / 包含数为静态扫描）

| # | 文件（相对 `ps2xRuntime/src/`） | KB | 行数 | `#include` 数 |
|---:|---|---:|---:|---:|
| 1 | `lib/gs/gs_cpu_backend.cpp` | 177.6 | 4425 | 26 |
| 2 | `lib/Kernel/Stubs/MPEG.cpp` | 99.7 | 2573 | 10 |
| 3 | `lib/ps2_memory.cpp` | 99.7 | 2913 | 11 |
| 4 | `lib/ps2_debug_panel.cpp` | 93.1 | 2310 | 26 |
| 5 | `lib/ps2_runtime.cpp` | 88.4 | 2624 | 31 |
| 6 | `lib/Kernel/EeScheduler.cpp` | 66.4 | 2183 | 9 |
| 7 | `lib/Kernel/Stubs/GS.cpp` | 63.7 | 1556 | 6 |
| 8 | `lib/vu/ps2_vu1_core.cpp` | 61.7 | 1909 | 15 |
| 9 | `lib/gs/gs_frontend.cpp` | 59.3 | 1782 | 14 |
| 10 | `lib/Kernel/Stubs/MemoryCard.cpp` | 54.2 | 1532 | 2 |
| 11 | `lib/gs/dx11/gs_dx11_backend.cpp` | 55.4 | 1270 | 14 |
| 12 | `lib/gs/glhw/gs_gl_hw_backend.cpp` | 50.2 | 1524 | 13 |
| 13 | `lib/gs/glhw/gs_gl_vram.cpp` | 48.8 | 1367 | 4 |
| 14 | `lib/games_database.cpp` | 46.7 | 804 | — |
| 15 | `lib/Kernel/Stubs/LibC.cpp` | 45.3 | 1238 | 3 |

> 注：`ps2_debug_panel.cpp`（93.1KB）属调试面板，进默认运行时编译；`MPEG.cpp`（99.7KB）在 FFmpeg 关闭时走 stub 帧（`CMakeLists.txt:251-254`），仍整 TU 编译。

### 1.3 头文件包含热点（ps2xRuntime/src 内被包含次数 Top）

| 头文件 | 被包含 TU 数 |
|---|---:|
| `<cstring>` | 33 |
| `<algorithm>` | 29 |
| `Common.h` | 27 |
| `<cstdio>` | 19 |
| `<cstdlib>` | 13 |
| `ps2_log.h` | 13 |
| `runtime/ps2_memory.h` | 12 |
| `<limits>` | 10 |
| `runtime/ee_scheduler.h` | 10 |
| `<cmath>` | 9 |
| `<iostream>` | 8 |
| `ps2_runtime.h` | 7 |
| `runtime/gs/gs_cpu_backend.h` | 6 |
| `runtime/ps2_gs_memory.h` | 6 |

最大自带头（`ps2xRuntime/include`）：`ps2_runtime_macros.h` 46.7KB、`ps2_call_list.h` 31.4KB、`ps2_runtime.h` 21.6KB、`gs_cpu_backend.h` 18.5KB、`ps2_memory.h` 17.4KB、`ps2_gs_memory.h` 16.6KB、`ee_scheduler.h` 14.5KB、`ps2_vu1.h` 9.7KB。

## 二、构建选项审计（自有 CMake，剔除 `baseline_build/_deps`）

### 2.1 现状逐项

| 项 | 现状 | 证据 |
|---|---|---|
| 编译器并行 `/MP` | **全仓未设置** | 自有 CMake 仅 `ps2EntryRunner` 有 `/FS`（`ps2xRuntime/CMakeLists.txt:575`）；无 `/MP` 命中 |
| Unity build | **仅 runner 开** | `CMakeLists.txt:8-9,539-543`：`UNITY_BUILD ON`，batch 32；`ps2_runtime` / recomp / iop / analyzer / test / studio 均无 unity |
| 预编译头 PCH | **仅 runner 开** | `CMakeLists.txt:546-565`：runner PCH 头 `ps2_runtime_macros.h/ps2_runtime.h/ps2_syscalls.h/ps2_stubs.h`（存在的生成头追加）；`ps2_runtime` 无 PCH |
| 编译缓存 launcher | **已配置但 VS 生成器未生效** | `CMakeLists.txt:21-29` `find_program(sccache)` → `CMAKE_C/CXX_COMPILER_LAUNCHER`；实测见 §三 |
| LTO / IPO | **Release 默认 ON** | `cmake/ReleaseMode.cmake:3` `PS2X_ENABLE_LTO=ON`；`:79-81` `INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE`；编译 `/GL`（`:43`）、链接 `/LTCG`（`:66`） |
| 应用 LTO 的目标 | `ps2_runtime`、`ps2EntryRunner`（`CMakeLists.txt:639-640`）、`ps2_recomp_lib/ps2_recomp`（`ps2xRecomp/CMakeLists.txt:136-137`）、`ps2_analyzer_*`（`ps2xAnalyzer/CMakeLists.txt:56-57`）、`ps2_test_lib/ps2x_tests`（`ps2xTest/CMakeLists.txt:110-111`）、studio 三库（`ps2xStudio/CMakeLists.txt:149-152`）；**`ps2_iop` 未接 ReleaseMode**（`ps2xIOP/CMakeLists.txt` 无命中） |
| 测试目标默认编入 | **是** | 顶层 `CMakeLists.txt:19` `PS2X_BUILD_TEST=ON`；`ps2xTest/CMakeLists.txt:23-42` 19 个测试 TU 进 `ps2_test_lib` |
| 后端条件编译 | DX11：`CMakeLists.txt:405,411-421`；GL：`:447-461`，均 option 控制，未选后端不编对应 TU | 已具备按后端裁剪 TU 的开关 |
| 源文件 glob | Kernel：`CMakeLists.txt:506-512` `GLOB_RECURSE ... CONFIGURE_DEPENDS`；runner：`:514-516`；recomp：`ps2xRecomp/CMakeLists.txt:76,112` | `CONFIGURE_DEPENDS` 每次 configure 重扫文件 |
| 生成/大文件 | `ps2xRuntime/module/` 当前为空（AOT 产物未落树）；`ps2xTest` 内含 318KB `ps2_gs_tests.cpp`、169KB `ps2_memory_tests.cpp`、117KB `ps2_recompiler_tests.cpp` | 见 §1.1/1.2 |

### 2.2 历史实测（round5 凭据，待本轮复测确认）

- 来源：`round5_sccache_report.md:41,45,55,194,200,210`；计时：`round5_fix_timing.txt`、`round5_impl_timing.txt`、`round5_sccache_timing2.txt`、`quick_rebuild_timing.txt`。
- sccache 0.18.0（winget）已装，CMake configure 打印 `Using sccache`，但 VS17 2022 生成器**不把 launcher 写进 vcxproj**：`--show-stats` `Compile requests 0 / executed 0 / hits 0 / misses 0`；所有编译仍是 cl.exe 直连。
- MSBuild `CLToolExe/CLToolPath` 包装路线失败：`cannot find binary path`（丢 cl.exe token），见 report `:172-188`。
- 恢复/no-op：普通 restore1 **10.29s**（1 TU 重编 + 链接），真 no-op **4.08s**（report `:210`）。
- 四配置全量（round5-fix）：A 237.61s / B 242.49s / C 270.14s / D 218.73s（`round5_fix_timing.txt:3-9`）；round5-impl：283.44 / 321.01 / 291.82 / 232.41s（`round5_final_summary.md:58`）。
- 增量复编参考：`quick_rebuild_timing.txt:13` no-op 31.43s；`:26` config.h 改默认值后增量复编 277.29s；PCH 首编 263.86s（`:2`）。
- round6 进行中单次增量：`round6_rebuild_timing.txt:1` **33.64s EXIT=0**（`round6_build_ps2EntryRunner.log:16-25,31`，重编 9 个 GS/GL/前端 TU + 链接）。

## 三、静态归因（推断，待实测验证）

1. **项目内 cl 不并行**：无 `/MP`，MSBuild 仅按项目并行（命令行 `/m:4`），单项目内 70 个 runtime TU 顺序编译；i3-4170 仅 2C4T，冷编/全量串行放大明显。
2. **`ps2_runtime` 无 PCH/unity**：27 个 TU 含 `Common.h`、13 个含 `ps2_log.h`、12 个含 `ps2_memory.h`，重头（46.7KB/31.4KB/21.6KB）在每个 TU 重复解析；runner 已有 PCH/unity 但主库没有。
3. **编译缓存未生效**：增量复编无可复用缓存，改头/改公共 cpp 后重复全量编译与 LTCG 链接。
4. **Release LTO/IPO 默认开**：`/GL + /LTCG` 把优化推迟到链接期，增量复编的链接阶段偏重；`ps2_test_lib` 等测试目标也套了 LTO。
5. **测试 TU 默认入构建**：19 个测试 TU（约 1.18MB）每次全量编译，与运行时迭代无关。
6. **超大 TU 集中**：`gs_cpu_backend.cpp` 4425 行/177.6KB，单点改动触发整 TU 重编；`ps2_memory.cpp`、`ps2_runtime.cpp`、`MPEG.cpp`、`ps2_debug_panel.cpp` 均近百 KB。
7. **目标机约束**：UMA 核显、内存带宽/核数有限；并行度方案（/MP、缓存）需按 2C4T 调进程数，避免内存/编译峰值抖动。

## 四、可落地优化方向（R1–R8）

> 每条含：做法 / 涉及文件 / 预期收益 / 风险 / 默认开关与回退口径 / 是否需子代理2 向 agx 确认。收益数字待实测，不给拍脑袋秒数。

### R1. 给主库开 cl `/MP`（多进程编译）
- **做法**：对 `ps2_runtime`（及 `ps2_recomp_lib/ps2_iop/ps2_analyzer_lib`）`target_compile_options(... PRIVATE /MP)`；进程数可让 MSVC 自调，目标机 2C4T 下观察峰值。
- **涉及文件**：`ps2xRuntime/CMakeLists.txt:438-442`（`/utf-8` 旁）；`ps2xRecomp/CMakeLists.txt:85`；`ps2xIOP/CMakeLists.txt:7`；`ps2xAnalyzer/CMakeLists.txt`。
- **预期收益**：项目内 TU 并行，冷编/全量墙钟下降；与现有 runner `/FS`（`:575`）共存需实测无冲突。
- **风险**：编译内存峰值随进程数上升；个别诊断/预编译行为差异。
- **默认/回退**：新 option `PS2X_ENABLE_MP`，**默认 ON**；出问题置 OFF 即回到串行 cl。
- **agx 确认**：否（纯构建配置）。

### R2. `ps2_runtime` 引入预编译头（PCH）
- **做法**：参照 runner 既有实现（`CMakeLists.txt:546-565`），为 `ps2_runtime` 选稳定重头入 PCH：`ps2_runtime_macros.h`、`ps2_runtime.h`、`ps2_log.h`、`runtime/ps2_memory.h`、`runtime/ee_scheduler.h`、`runtime/gs/gs_cpu_backend.h`；先在分支构建验证头文件自足性。
- **涉及文件**：`ps2xRuntime/CMakeLists.txt`（新增 `target_precompile_headers(ps2_runtime ...)`）；`include/` 上述头。
- **预期收益**：重头重复解析下降，尤其 `Common.h/ps2_log.h/ps2_memory.h` 高频包含路径；增量复编头依赖部分提速。
- **风险**：PCH 绑定头一旦改动触发大范围重建；头内隐藏依赖/宏污染可能暴露编译错误。
- **默认/回退**：新 option `PS2X_ENABLE_RUNTIME_PCH`，**默认 OFF 先测**；对照开/关两组计时与自检结果后再定默认。
- **agx 确认**：否。

### R3. 修复编译缓存（sccache）生效路径
- **做法（二选一或并行验证）**：
  - a. 切 **Ninja 生成器**新建构建目录：`CMAKE_<LANG>_COMPILER_LAUNCHER` 对 Makefile/Ninja 生成器生效（report `:200,204`）；
  - b. 保留 VS 生成器：提供 shim 脚本 `launch-cl.cmd`，内部显式 `sccache cl.exe %*`，经 `CLToolExe/CLToolPath` 接入；修正 round5 路线 a 丢 cl.exe token 的问题。
- **涉及文件**：`ps2xRuntime/CMakeLists.txt:21-29`；新增 shim（如 `dx11_work/03_impl/` 或 cmake 旁）；构建脚本 `measure_sccache.ps1`。
- **预期收益**：增量/复编命中缓存后跳过重复 cl 编译；no-op 与小改链接之外的编译部分复用。
- **风险**：冷编不加速；缓存键跨配置（DX11/GL/FFmpeg/Log 开关）污染或误命中；sccache 对 MSVC `/GL`/PCH 支持需验证。
- **默认/回退**：复用 `PS2X_ENABLE_SCCACHE`；失效时 `CMAKE_*_COMPILER_LAUNCHER` 置空回退直连 cl。
- **agx 确认**：**是**——缓存键口径（宏/开关/头文件哈希）与跨配置命中安全性需 agx 复核，避免错误缓存污染运行时产物。

### R4. 默认不构建 `ps2xTest`，开发/CI 显式开启
- **做法**：顶层 `PS2X_BUILD_TEST` 默认改 `OFF`；需要跑测试的配置显式 `-DPS2X_BUILD_TEST=ON`。
- **涉及文件**：`CMakeLists.txt:19,102-104`；`ps2xTest/CMakeLists.txt:23-42,107-112`。
- **预期收益**：全量构建少 19 个测试 TU、约 1.18MB 测试代码（含 318KB/169KB/117KB 大测试 TU），冷编与增量复编都减负。
- **风险**：本地漏跑测试；CI 脚本需补显式开关。
- **默认/回退**：cache option 直接控制；CI/自测时打开即恢复。
- **agx 确认**：否。

### R5. 迭代/开发配置关闭 LTO/IPO，发布配置再开
- **做法**：新增开发/RelWithDebInfo 口径下 `PS2X_ENABLE_LTO=OFF`，跳过 `/GL` 编译与 `/LTCG` 链接；发布 Release 保留 LTO。
- **涉及文件**：`ps2xRuntime/cmake/ReleaseMode.cmake:3,39-51,63-71,75-81`；各 `EnableFastReleaseMode` 调用点（§2.1）。
- **预期收益**：增量复编链接期 LTCG 重活下降；重编译单 TU 的链接回写加快。
- **风险**：关掉 LTO 后少量内联/跨 TU 优化损失，运行时性能与体积略变；recomp 生成代码对 LTO 敏感。
- **默认/回退**：`PS2X_ENABLE_LTO` 保留现有 ON 默认（发布口径不变）；开发构建显式 OFF。
- **agx 确认**：**是**——需确认 LTO 关闭对 EE/VU1/recomp 热路径性能的影响面，避免迭代便利换回归。

### R6. 拆分超大 TU（首推 `gs_cpu_backend.cpp`）
- **做法**：按职责把 4425 行 CPU 后端拆为 raster / RMW / dirty-present / probe-opt 等多个 TU，公共声明收进头文件；先拆不改变行为。
- **涉及文件**：`lib/gs/gs_cpu_backend.cpp`（及 `gs_cpu_backend.h`、`gs_cpu_opt_helpers.h`）；其次候选 `ps2_memory.cpp`、`ps2_runtime.cpp`、`MPEG.cpp`、`ps2_debug_panel.cpp`。
- **预期收益**：单点改动编译范围缩小；配合 R1 /MP 提升并行度；增量复编墙钟下降。
- **风险**：匿名命名空间 / `static` 符号可见性、跨 TU 友元/静态状态搬迁；回归面大，需分步合入并跑既有自检。
- **默认/回退**：分步拆分，每步独立可回退；无运行时开关，回退即还原单 TU。
- **agx 确认**：**是**——拆分边界、符号归属与头文件暴露范围需 agx 复核，避免破坏后端封装与线程状态。

### R7. （备选）把 unity build 谨慎扩到 `ps2_runtime`
- **做法**：参照 runner `UNITY_BUILD`（`CMakeLists.txt:539-543`），给主库开 unity，batch size 取小（如 8–16）；先在分支构建跑全量自检。
- **涉及文件**：`ps2xRuntime/CMakeLists.txt`；`ps2_runtime` 目标属性。
- **预期收益**：合并编译单元，减少重复头解析；与 R2 PCH 二选一或叠加验证。
- **风险**：跨 TU `static`/同名符号冲突、头文件宏污染；unity 生成物调试体验变差。
- **默认/回退**：新 option `PS2X_ENABLE_RUNTIME_UNITY`，**默认 OFF**；冲突时关闭即还原。
- **agx 确认**：否。

### R8. 构建配置卫生：glob 扫描、生成头入 PCH、未用后端裁剪
- **做法**：① 复核 `CONFIGURE_DEPENDS` glob（`CMakeLists.txt:506-516`、recomp `:76,112`）在 configure 阶段的重扫成本；② 存在的 `ps2_recompiled_functions.h/ps2_recompiled_stubs.h` 纳入 PCH 列表（runner 逻辑 `:552-558` 已示范）；③ 保持 DX11/GL 后端 option 裁剪，未选后端不编对应 TU（`:405,411-421,447-461`）。
- **涉及文件**：`ps2xRuntime/CMakeLists.txt`；`ps2xRecomp/CMakeLists.txt:76,112`。
- **预期收益**：configure 扫描与头触发重建减少；生成头解析复用。
- **风险**：低；glob 改显式清单需维护文件列表。
- **默认/回退**：不改变现有后端默认开关；改动可逐项回退。
- **agx 确认**：否。

## 五、Top 3 优先方向（本轮静态判断）

1. **R3 修复 sccache 生效**——增量复编最直接的缓存复用；当前 Compile requests 0，等于每次全量重编。需 agx 复核缓存键口径。
2. **R1 开 `/MP`**——改动最小、收益直接（项目内并行）；目标机 2C4T 下实测进程数与内存峰值。
3. **R4 测试 TU 默认移出构建**——1.18MB 测试代码不参与运行时迭代编译，全量/增量双减负；CI 显式开启即可。

## 六、待实测清单（下一轮补齐数字）

- 基线复测：冷编全量、改 1 个公共头、改 1 个后端 cpp、真 no-op 四种场景的墙钟 / cl.exe 进程数 / CPU 峰值 / 链接时长；对照 round5：全量 218–270s、restore1 10.29s、noop2 4.08s。
- R1：`/MP` 开关前后编译墙钟与内存峰值；R2：PCH 前后头解析时间；R3：sccache hit/miss/requests 与跨配置缓存正确性；R5：LTO 关/开的链接时长与运行时性能抽样；R6：拆分后单 TU 重编范围。
- 所有收益数字在实测前不得写入对外结论。

# round6 代码全量盘点（round6_codeinventory）

- 基线：`feat/dx11-gs-backend`，HEAD `0681ef2`；盘点时间 2026-12-22。
- 盘点方式：脚本枚举（`round6_work/code_inventory.py`），逐文件统计字节数、行数、SHA256 前 12 位；机器可读全表见 `round6_work/inventory.json`。
- 排除目录：`.git`、`dx11_work`、`baseline_build`、`mc0`、`mc1`、`out`、`build`、`CMakeFiles`、`.idea`、`.vscode`。
- 收录文件：**350** 个；合计 **20,857,666** 字节、**161,438** 行。

## 一、分组统计

| 分组 | 文件数 | 字节 | 行数 |
|---|---:|---:|---:|
| .github | 1 | 2,097 | 80 |
| CMakeLists.txt | 1 | 3,677 | 108 |
| android | 6 | 3,377 | 117 |
| ps2xAnalyzer | 15 | 12,218,977 | 5,582 |
| ps2xIOP | 64 | 558,174 | 14,300 |
| ps2xRecomp | 46 | 650,278 | 15,685 |
| ps2xRuntime | 1 | 24,003 | 691 |
| ps2xRuntime/CopyFfmpegDlls.cmake | 1 | 878 | 24 |
| ps2xRuntime/ReleaseMode.cmake | 1 | 3,385 | 84 |
| ps2xRuntime/ThreadNaming.h | 1 | 1,413 | 53 |
| ps2xRuntime/game_overrides.h | 1 | 2,523 | 55 |
| ps2xRuntime/games_database.h | 1 | 86 | 4 |
| ps2xRuntime/lib | 124 | 2,262,465 | 60,946 |
| ps2xRuntime/main.cpp | 1 | 8,251 | 250 |
| ps2xRuntime/module | 5 | 3,476,825 | 27,024 |
| ps2xRuntime/ps2_call_list.h | 1 | 32,204 | 704 |
| ps2xRuntime/ps2_debug_panel.h | 1 | 592 | 25 |
| ps2xRuntime/ps2_host_backend.h | 1 | 37 | 3 |
| ps2xRuntime/ps2_log.h | 1 | 7,608 | 227 |
| ps2xRuntime/ps2_runtime.h | 1 | 22,121 | 557 |
| ps2xRuntime/ps2_runtime_calls.h | 1 | 2,389 | 86 |
| ps2xRuntime/ps2_runtime_macros.h | 1 | 47,809 | 1,114 |
| ps2xRuntime/ps2_stubs.h | 1 | 394 | 18 |
| ps2xRuntime/ps2_syscalls.h | 1 | 1,454 | 35 |
| ps2xRuntime/runner | 1 | 444 | 7 |
| ps2xRuntime/runtime | 33 | 185,972 | 5,228 |
| ps2xRuntime/types.h | 1 | 813 | 33 |
| ps2xStudio | 7 | 71,663 | 1,855 |
| ps2xTest | 28 | 1,259,292 | 26,346 |
| vita | 2 | 8,465 | 197 |

## 二、热路径 Top 20（DX11 / GS / GL / CPU 光栅 / 构建）

职责描述为按文件用途归纳；本轮未逐行通读，具体函数以源码为准。

| # | 文件 | 字节 | 行数 | SHA12 | 职责 |
|---:|---|---:|---:|---|---|
| 1 | `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` | 181,878 | 4,425 | `c734fabbc0af` | CPU 逐像素光栅后端（主回退路径）；脏行记账、AVX2 探针与 Present 组装。 |
| 2 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` | 53,941 | 1,212 | `9f44fd04ab12` | DX11 后端主提交路径；状态绑定、批次发射、跨路径解绑与回退衔接。 |
| 3 | `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 51,454 | 1,524 | `adfc2796edae` | GL 硬件光栅后端；FBO/blit 路径与双 PBO + FenceSync 异步读回。 |
| 4 | `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` | 49,957 | 1,367 | `000a88038118` | GL 侧 VRAM 页集、颜色/深度纹理跟踪与 resolve。 |
| 5 | `ps2xRuntime/src/lib/gs/gs_frontend.cpp` | 60,739 | 1,782 | `f046885e7e0f` | GS 前端；图元收集、状态合并、批次分段与提交编排。 |
| 6 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp` | 20,684 | 594 | `37d9e074a484` | DX11 VRAM 双镜像页集维护；pushGpu/pullGpu 上传下载与脏页交集判定。 |
| 7 | `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` | 27,181 | 767 | `1379d858d2a1` | GL 管线状态绑定；混合/深度/裁剪/纹理状态切换与去重。 |
| 8 | `ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp` | 36,048 | 1,049 | `78f289dd12e2` | WGL/EGL 上下文创建、函数指针加载与 RAII 上下文绑定守卫。 |
| 9 | `ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` | 22,816 | 682 | `84042fde263a` | GLSL 着色器编译链接；FBO blit 与 ImageStore 程序装配。 |
| 10 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp` | 14,441 | 299 | `6c05719f64e7` | GPU 准入漏斗；按图元/PSM/深度/混合/纹理配置判定放行或回退 CPU。 |
| 11 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp` | 16,624 | 487 | `db7ba0e2ac38` | CLUT 状态跟踪；CPSM/CSM2 合法性校验与索引采样准备。 |
| 12 | `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp` | 24,537 | 579 | `e9237592577f` | GS 4MB VRAM 内存访问与各 PSM 读写辅助。 |
| 13 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` | 7,690 | 160 | `1fd3151d5d52` | DX11 后端环境开关与默认值（合批/纹理采样/CLUT/混合/异步拉取）。 |
| 14 | `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl` | 9,434 | 256 | `2481b8673d0b` | UAV 软路径共享函数库；含 CT32 地址 swizzle 与读色辅助。 |
| 15 | `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl` | 10,682 | 258 | `0751a6639138` | UAV 软路径片元着色；逐像素颜色/CLUT/混合写入 UAV。 |
| 16 | `ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h` | 13,450 | 421 | `8cbb7ca84832` | CPU Present 脏行/脏像素缓存；写侧记账已在，读侧复用待接。 |
| 17 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp` | 7,163 | 225 | `e876e501a98d` | DX11 环形顶点/实例上传缓冲与槽位分配。 |
| 18 | `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp` | 11,660 | 330 | `8926292ed8d2` | D3D11 设备/交换链/上下文创建与设备移除检测。 |
| 19 | `CMakeLists.txt` | 3,677 | 108 | `70ac2c6c39a1` | 顶层 CMake 工程；子目录与目标开关入口。 |
| 20 | `ps2xRuntime/CMakeLists.txt` | 24,003 | 691 | `aa3cd39cdc51` | 运行时目标定义、源文件分组、sccache launcher 与编译选项。 |

## 三、全量文件清单（按目录分组）

| 路径 | 字节 | 行数 | SHA256前12 |
|---|---:|---:|---|
| **.github** | | | |
| `.github/workflows/build.yml` | 2,097 | 80 | `1ec3d823ce47` |
| **CMakeLists.txt** | | | |
| `CMakeLists.txt` | 3,677 | 108 | `70ac2c6c39a1` |
| **android** | | | |
| `android/app/build.gradle` | 1,647 | 59 | `2f4e3f16091d` |
| `android/app/src/main/AndroidManifest.xml` | 980 | 27 | `65b9f0afaad3` |
| `android/build.gradle` | 76 | 3 | `6413d9a9ff2c` |
| `android/gradle.properties` | 137 | 4 | `0dbe4e6584ec` |
| `android/gradle/wrapper/gradle-wrapper.properties` | 257 | 7 | `d5c23e3dcdf3` |
| `android/settings.gradle` | 280 | 17 | `81c4ebd3374d` |
| **ps2xAnalyzer** | | | |
| `ps2xAnalyzer/CMakeLists.txt` | 1,471 | 58 | `e705619e5f10` |
| `ps2xAnalyzer/include/ps2recomp/analysis_passes.h` | 1,227 | 33 | `2ac7b3794877` |
| `ps2xAnalyzer/include/ps2recomp/elf_analysis_context.h` | 994 | 33 | `f11905a84b61` |
| `ps2xAnalyzer/include/ps2recomp/elf_analyzer.h` | 6,311 | 154 | `72c8d5fa51d6` |
| `ps2xAnalyzer/include/ps2recomp/function_classifier.h` | 938 | 31 | `0aaf5b921762` |
| `ps2xAnalyzer/include/ps2recomp/sce_symbol_database_data.h` | 12,076,420 | 1,484 | `d15c87068269` |
| `ps2xAnalyzer/include/ps2recomp/sce_symbol_scanner.h` | 865 | 39 | `772eecf58eee` |
| `ps2xAnalyzer/include/ps2recomp/toml_generator.h` | 1,169 | 39 | `440d48b92cb3` |
| `ps2xAnalyzer/src/analysis_passes.cpp` | 13,997 | 446 | `ee7dc3f63c6c` |
| `ps2xAnalyzer/src/analyzer_main.cpp` | 2,246 | 73 | `9abe7cfc84b7` |
| `ps2xAnalyzer/src/elf_analysis_context.cpp` | 2,447 | 83 | `57201177d696` |
| `ps2xAnalyzer/src/elf_analyzer.cpp` | 66,615 | 1,861 | `0ad3a5dd341a` |
| `ps2xAnalyzer/src/function_classifier.cpp` | 7,692 | 218 | `7866df560411` |
| `ps2xAnalyzer/src/sce_symbol_scanner.cpp` | 28,088 | 793 | `c43f9c379a09` |
| `ps2xAnalyzer/src/toml_generator.cpp` | 8,497 | 237 | `6b10a2ae5915` |
| **ps2xIOP** | | | |
| `ps2xIOP/CMakeLists.txt` | 3,115 | 84 | `21292009f4b1` |
| `ps2xIOP/include/ps2x/iop/iop_host.h` | 4,661 | 142 | `ce5b74359ae0` |
| `ps2xIOP/include/ps2x/iop/iop_subsystem.h` | 2,193 | 52 | `8ebce8bca5a7` |
| `ps2xIOP/include/ps2x/iop/iop_types.h` | 3,581 | 155 | `82347943f99c` |
| `ps2xIOP/include/ps2x/iop/ps2_path.h` | 837 | 35 | `e22aee8d89ee` |
| `ps2xIOP/src/emulator/core/iop_cpu.cpp` | 18,053 | 503 | `d2281f3416d5` |
| `ps2xIOP/src/emulator/core/iop_cpu.h` | 1,235 | 42 | `4b1b6a1dc99c` |
| `ps2xIOP/src/emulator/core/iop_kernel.cpp` | 28,222 | 804 | `4559dae9166a` |
| `ps2xIOP/src/emulator/core/iop_kernel.h` | 4,743 | 125 | `e730b49dd8be` |
| `ps2xIOP/src/emulator/core/iop_memory.cpp` | 18,656 | 499 | `81747459ffc3` |
| `ps2xIOP/src/emulator/core/iop_memory.h` | 7,564 | 176 | `8b48d9e7959f` |
| `ps2xIOP/src/emulator/core/iop_sio2.cpp` | 20,666 | 625 | `fcc358293a68` |
| `ps2xIOP/src/emulator/core/iop_sio2.h` | 4,593 | 125 | `3f51a5550578` |
| `ps2xIOP/src/emulator/core/iop_spu2.cpp` | 25,412 | 669 | `fb4c33e9a508` |
| `ps2xIOP/src/emulator/core/iop_spu2.h` | 5,848 | 149 | `1b90c7912793` |
| `ps2xIOP/src/emulator/imports/iop_cdvd.cpp` | 29,690 | 782 | `69b25d537443` |
| `ps2xIOP/src/emulator/imports/iop_cdvd.h` | 919 | 43 | `ad99f69cdc69` |
| `ps2xIOP/src/emulator/imports/iop_dmacman.cpp` | 5,547 | 164 | `f5c92cdc626e` |
| `ps2xIOP/src/emulator/imports/iop_dmacman.h` | 910 | 29 | `b8b309ad3ce7` |
| `ps2xIOP/src/emulator/imports/iop_format.cpp` | 4,058 | 108 | `0e2d3a50058a` |
| `ps2xIOP/src/emulator/imports/iop_format.h` | 570 | 16 | `fc8d52e2f044` |
| `ps2xIOP/src/emulator/imports/iop_heaplib.cpp` | 1,428 | 54 | `263ec598efc8` |
| `ps2xIOP/src/emulator/imports/iop_heaplib.h` | 358 | 20 | `290c91e1f2e6` |
| `ps2xIOP/src/emulator/imports/iop_imports.cpp` | 8,315 | 228 | `4468cc454258` |
| `ps2xIOP/src/emulator/imports/iop_imports.h` | 2,160 | 63 | `4f33b25b945d` |
| `ps2xIOP/src/emulator/imports/iop_intrman.cpp` | 3,659 | 113 | `f5b156face89` |
| `ps2xIOP/src/emulator/imports/iop_intrman.h` | 782 | 33 | `54b08ea657fa` |
| `ps2xIOP/src/emulator/imports/iop_ioman.cpp` | 2,772 | 91 | `9edf6470865a` |
| `ps2xIOP/src/emulator/imports/iop_ioman.h` | 658 | 32 | `78cfb6dfa869` |
| `ps2xIOP/src/emulator/imports/iop_loadcore.cpp` | 1,892 | 65 | `b9a6729827aa` |
| `ps2xIOP/src/emulator/imports/iop_loadcore.h` | 448 | 22 | `1c664e079cc9` |
| `ps2xIOP/src/emulator/imports/iop_stdio.cpp` | 3,371 | 94 | `ec4a14135d1c` |
| `ps2xIOP/src/emulator/imports/iop_stdio.h` | 435 | 26 | `0976150d5e53` |
| `ps2xIOP/src/emulator/imports/iop_sysclib.cpp` | 13,795 | 384 | `3a57cbd3b66f` |
| `ps2xIOP/src/emulator/imports/iop_sysclib.h` | 358 | 20 | `f302652fb24e` |
| `ps2xIOP/src/emulator/imports/iop_sysmem.cpp` | 2,206 | 72 | `2af338f863ed` |
| `ps2xIOP/src/emulator/imports/iop_sysmem.h` | 437 | 26 | `fb0da5cc5813` |
| `ps2xIOP/src/emulator/imports/iop_timrman.cpp` | 17,733 | 481 | `cceb457454a9` |
| `ps2xIOP/src/emulator/imports/iop_timrman.h` | 2,256 | 67 | `969b7f4456da` |
| `ps2xIOP/src/emulator/imports/iop_vblank.cpp` | 1,342 | 42 | `d67a8fa97ea3` |
| `ps2xIOP/src/emulator/imports/iop_vblank.h` | 379 | 20 | `6a750b439a86` |
| `ps2xIOP/src/emulator/iop_emulator.cpp` | 40,564 | 1,019 | `7d02c5f7cde5` |
| `ps2xIOP/src/emulator/iop_emulator.h` | 2,029 | 50 | `62c915f5c9dd` |
| `ps2xIOP/src/emulator/iop_emulator_const.h` | 763 | 15 | `bcc15f306586` |
| `ps2xIOP/src/emulator/services/iop_module_loader.cpp` | 26,583 | 622 | `5777ece2e7bf` |
| `ps2xIOP/src/emulator/services/iop_module_loader.h` | 2,086 | 56 | `fccdf6e16b33` |
| `ps2xIOP/src/emulator/services/iop_rpc.cpp` | 14,227 | 372 | `8641dee8c64f` |
| `ps2xIOP/src/emulator/services/iop_rpc.h` | 3,033 | 81 | `0e1e410fe1fa` |
| `ps2xIOP/src/iop_module_manager.cpp` | 5,404 | 180 | `a3a7cf522233` |
| `ps2xIOP/src/iop_module_manager.h` | 1,473 | 49 | `0b7b60a4f4be` |
| `ps2xIOP/src/iop_service.h` | 1,295 | 48 | `18e6f4d3c8d5` |
| `ps2xIOP/src/iop_subsystem.cpp` | 9,465 | 282 | `6505ff17e4dd` |
| `ps2xIOP/src/module_factories.h` | 285 | 10 | `4ff2fe27889f` |
| `ps2xIOP/src/modules/dbcman.cpp` | 5,115 | 138 | `d71196de1ca9` |
| `ps2xIOP/src/modules/libsd.cpp` | 1,879 | 69 | `50aab8745014` |
| `ps2xIOP/src/modules/mcserv.cpp` | 16,293 | 404 | `a19c4d789e52` |
| `ps2xIOP/src/ps2_path.cpp` | 4,151 | 123 | `a08c10844509` |
| `ps2xIOP/src/rpc_reply.h` | 702 | 22 | `653e21136d7e` |
| `ps2xIOP/tests/iop_compat_test_support.h` | 8,741 | 239 | `2bc2d0051433` |
| `ps2xIOP/tests/iop_compatibility_tests.cpp` | 15,051 | 315 | `355ce0234d42` |
| `ps2xIOP/tests/iop_emulator_tests.cpp` | 74,725 | 1,501 | `3973307bcd9d` |
| `ps2xIOP/tests/iop_import_tests.cpp` | 47,005 | 969 | `78be15a502a4` |
| `ps2xIOP/tests/iop_import_version_tests.cpp` | 9,121 | 196 | `5eaef0892304` |
| `ps2xIOP/tests/iop_spu2_tests.cpp` | 12,327 | 260 | `1a63d960d977` |
| **ps2xRecomp** | | | |
| `ps2xRecomp/CMakeLists.txt` | 3,334 | 138 | `d4dc481dfb22` |
| `ps2xRecomp/include/ps2recomp/Emitters/control_flow_emitter.h` | 3,320 | 86 | `e39e4f6d02a2` |
| `ps2xRecomp/include/ps2recomp/Emitters/function_emitter.h` | 557 | 25 | `82b771f27d18` |
| `ps2xRecomp/include/ps2recomp/Emitters/function_table_emitter.h` | 593 | 26 | `5d617cb9f803` |
| `ps2xRecomp/include/ps2recomp/Translators/cop0_translator.h` | 450 | 22 | `93ff1a409597` |
| `ps2xRecomp/include/ps2recomp/Translators/fpu_translator.h` | 445 | 22 | `ae62b339dde6` |
| `ps2xRecomp/include/ps2recomp/Translators/instruction_translator.h` | 1,280 | 35 | `996481647bc7` |
| `ps2xRecomp/include/ps2recomp/Translators/mmi_translator.h` | 445 | 22 | `37f2c2f7afcb` |
| `ps2xRecomp/include/ps2recomp/Translators/regimm_translator.h` | 460 | 22 | `9710d3d27366` |
| `ps2xRecomp/include/ps2recomp/Translators/special_translator.h` | 465 | 22 | `24cc59b55338` |
| `ps2xRecomp/include/ps2recomp/Translators/vu_translator.h` | 440 | 22 | `ad75bf481566` |
| `ps2xRecomp/include/ps2recomp/code_generator.h` | 11,573 | 208 | `80c39350a903` |
| `ps2xRecomp/include/ps2recomp/codegen_helpers.h` | 1,031 | 37 | `22c783742224` |
| `ps2xRecomp/include/ps2recomp/config_manager.h` | 640 | 28 | `d0e17951de9b` |
| `ps2xRecomp/include/ps2recomp/control_flow_analyzer.h` | 1,517 | 43 | `eb65e55c19e4` |
| `ps2xRecomp/include/ps2recomp/control_flow_utils.h` | 990 | 35 | `ea735834de83` |
| `ps2xRecomp/include/ps2recomp/elf_parser.h` | 2,395 | 66 | `1a44d56a26f1` |
| `ps2xRecomp/include/ps2recomp/gif_dma_kick_analyzer.h` | 2,185 | 62 | `f827a8c22424` |
| `ps2xRecomp/include/ps2recomp/instructions.h` | 33,106 | 804 | `6586fcef980f` |
| `ps2xRecomp/include/ps2recomp/ps2_recompiler.h` | 4,342 | 101 | `0c55c249d20d` |
| `ps2xRecomp/include/ps2recomp/r5900_decoder.h` | 2,121 | 59 | `b1b84dd06f40` |
| `ps2xRecomp/include/ps2recomp/recompiler_reporter.h` | 3,640 | 97 | `af761979e054` |
| `ps2xRecomp/include/ps2recomp/types.h` | 6,238 | 197 | `f33027cc08de` |
| `ps2xRecomp/src/lib/code_generator.cpp` | 10,542 | 308 | `974cf3866fae` |
| `ps2xRecomp/src/lib/config_manager.cpp` | 15,846 | 370 | `1ed558343210` |
| `ps2xRecomp/src/lib/control_flow_analyzer.cpp` | 21,863 | 500 | `5ef35edd5ea6` |
| `ps2xRecomp/src/lib/control_flow_emitter.cpp` | 21,141 | 582 | `81a51e13b331` |
| `ps2xRecomp/src/lib/cop0_translator.cpp` | 8,771 | 167 | `b88a07211b02` |
| `ps2xRecomp/src/lib/elf_parser.cpp` | 110,255 | 2,895 | `978d440612ad` |
| `ps2xRecomp/src/lib/fpu_translator.cpp` | 9,166 | 148 | `ac5b9b162b5f` |
| `ps2xRecomp/src/lib/function_emitter.cpp` | 9,409 | 239 | `a1e3267a8f81` |
| `ps2xRecomp/src/lib/function_table_emitter.cpp` | 6,251 | 176 | `f6b1dc7129e3` |
| `ps2xRecomp/src/lib/gif_dma_kick_analyzer.cpp` | 12,196 | 374 | `86b1ad431498` |
| `ps2xRecomp/src/lib/instruction_translator.cpp` | 19,746 | 359 | `324ab2311da3` |
| `ps2xRecomp/src/lib/jump_table_switch_emitter.cpp` | 1,333 | 46 | `031fb924331e` |
| `ps2xRecomp/src/lib/mmi_translation_helpers.cpp` | 32,043 | 608 | `28d5d4cb2501` |
| `ps2xRecomp/src/lib/mmi_translator.cpp` | 10,039 | 140 | `7ad11e44b206` |
| `ps2xRecomp/src/lib/ps2_recompiler.cpp` | 100,683 | 2,560 | `3f6f60614003` |
| `ps2xRecomp/src/lib/r5900_decoder.cpp` | 34,247 | 1,066 | `f212f588cc68` |
| `ps2xRecomp/src/lib/recompiler_reporter.cpp` | 9,445 | 243 | `4386e5289412` |
| `ps2xRecomp/src/lib/regimm_translator.cpp` | 2,671 | 57 | `15c42883c27b` |
| `ps2xRecomp/src/lib/special_translator.cpp` | 12,026 | 189 | `58fea838ce23` |
| `ps2xRecomp/src/lib/vu_translation_helpers.cpp` | 47,870 | 887 | `5968e7323f8d` |
| `ps2xRecomp/src/lib/vu_translator.cpp` | 19,290 | 399 | `cc037e7e0fe3` |
| `ps2xRecomp/src/runner/main.cpp` | 1,229 | 53 | `f0083149f6ab` |
| `ps2xRecomp/tools/ghidra/ExportPS2Functions.java` | 52,649 | 1,140 | `fca0bcea321b` |
| **ps2xRuntime** | | | |
| `ps2xRuntime/CMakeLists.txt` | 24,003 | 691 | `aa3cd39cdc51` |
| `ps2xRuntime/cmake/CopyFfmpegDlls.cmake` | 878 | 24 | `79a58b76f079` |
| `ps2xRuntime/cmake/ReleaseMode.cmake` | 3,385 | 84 | `8cf40a835da5` |
| `ps2xRuntime/include/ThreadNaming.h` | 1,413 | 53 | `03b3fe6fc198` |
| `ps2xRuntime/include/game_overrides.h` | 2,523 | 55 | `8b75c01a68da` |
| `ps2xRuntime/include/games_database.h` | 86 | 4 | `e74e2a085839` |
| `ps2xRuntime/include/ps2_call_list.h` | 32,204 | 704 | `8a683e6a08ab` |
| `ps2xRuntime/include/ps2_debug_panel.h` | 592 | 25 | `1e9e9cc98c5f` |
| `ps2xRuntime/include/ps2_host_backend.h` | 37 | 3 | `34649f37d19d` |
| `ps2xRuntime/include/ps2_log.h` | 7,608 | 227 | `623c44cb6079` |
| `ps2xRuntime/include/ps2_runtime.h` | 22,121 | 557 | `e0aa422865db` |
| `ps2xRuntime/include/ps2_runtime_calls.h` | 2,389 | 86 | `e1c0e222ef0e` |
| `ps2xRuntime/include/ps2_runtime_macros.h` | 47,809 | 1,114 | `136e835f482b` |
| `ps2xRuntime/include/ps2_stubs.h` | 394 | 18 | `22b99cbe1fe4` |
| `ps2xRuntime/include/ps2_syscalls.h` | 1,454 | 35 | `ec805e36188e` |
| `ps2xRuntime/include/runtime/ee_scheduler.h` | 14,879 | 464 | `083e1feeb5d7` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h` | 5,507 | 126 | `caeb83ea26bc` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h` | 6,756 | 108 | `2982d2bbb4cc` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h` | 4,925 | 149 | `bcbc06d0d597` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h` | 3,668 | 111 | `eb500cdfb9db` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages_estimate.h` | 5,329 | 130 | `553378434165` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h` | 6,364 | 174 | `26ea20f93f5d` |
| `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h` | 4,352 | 105 | `dd78b44a0333` |
| `ps2xRuntime/include/runtime/gs/gl/gs_gl_backend.h` | 5,013 | 132 | `d555f2f56891` |
| `ps2xRuntime/include/runtime/gs/gl/gs_gl_context.h` | 1,669 | 50 | `7b12e2cf058f` |
| `ps2xRuntime/include/runtime/gs/gl/gs_gl_functions.h` | 5,271 | 93 | `341741e732ad` |
| `ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h` | 2,049 | 57 | `1ad6e6363fe2` |
| `ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h` | 7,396 | 156 | `cac5867c0085` |
| `ps2xRuntime/include/runtime/gs/gs_backend.h` | 1,300 | 34 | `5888541cb2f5` |
| `ps2xRuntime/include/runtime/gs/gs_cpu_backend.h` | 18,988 | 426 | `da6b66aae0b5` |
| `ps2xRuntime/include/runtime/gs/gs_frontend.h` | 8,502 | 247 | `f3a232f18e2b` |
| `ps2xRuntime/include/runtime/gs/gs_texture_page_cache.h` | 7,945 | 216 | `82d51a004960` |
| `ps2xRuntime/include/runtime/gs/gs_types.h` | 6,330 | 316 | `a3b73d0212f8` |
| `ps2xRuntime/include/runtime/gs/ps2_gif_arbiter.h` | 1,043 | 46 | `9d6c88d088b1` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_common.h` | 1,178 | 62 | `6c214bbae93c` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_memory.h` | 16,954 | 633 | `34c43cb5d45d` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h` | 2,974 | 96 | `6c5bd39ca88b` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h` | 1,350 | 40 | `debe0974ebdb` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h` | 3,647 | 51 | `da50d5cafde2` |
| `ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h` | 2,324 | 47 | `2be9ef3f11c9` |
| `ps2xRuntime/include/runtime/ps2_address.h` | 2,249 | 63 | `08e2d3886a0a` |
| `ps2xRuntime/include/runtime/ps2_audio.h` | 1,486 | 49 | `6e715433dd32` |
| `ps2xRuntime/include/runtime/ps2_ipu.h` | 4,806 | 125 | `335b7592cb99` |
| `ps2xRuntime/include/runtime/ps2_memory.h` | 17,859 | 482 | `6435de365833` |
| `ps2xRuntime/include/runtime/ps2_pad.h` | 262 | 16 | `3ee7ebe45356` |
| `ps2xRuntime/include/runtime/ps2_rom_device.h` | 1,372 | 43 | `6681260afb0c` |
| `ps2xRuntime/include/runtime/ps2_vfs.h` | 2,274 | 82 | `e230ae325e61` |
| `ps2xRuntime/include/runtime/ps2_vu1.h` | 9,951 | 299 | `8580fb1c0f97` |
| `ps2xRuntime/include/types.h` | 813 | 33 | `a26e0ddccabd` |
| `ps2xRuntime/src/lib/Kernel/EeScheduler.cpp` | 67,970 | 2,183 | `3b0f728ec509` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp` | 24,492 | 657 | `c1e6d6fb56ab` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Audio.h` | 8,794 | 101 | `f50326f1fe81` |
| `ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` | 38,382 | 1,012 | `6f586d92bfe0` |
| `ps2xRuntime/src/lib/Kernel/Stubs/CD.h` | 4,440 | 85 | `0f12eeaebe45` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Common.h` | 606 | 30 | `cc772bfe3efd` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Compatibility.cpp` | 5,273 | 159 | `e5c3cf931c05` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Compatibility.h` | 1,149 | 21 | `4410d1cbef35` |
| `ps2xRuntime/src/lib/Kernel/Stubs/DMA.cpp` | 7,601 | 236 | `f6f8fa35e4d0` |
| `ps2xRuntime/src/lib/Kernel/Stubs/DMA.h` | 1,744 | 28 | `b03f93f8304c` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Deci2.cpp` | 1,483 | 50 | `7b89f07fe0b6` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Deci2.h` | 808 | 16 | `d9ab8b6b60f4` |
| `ps2xRuntime/src/lib/Kernel/Stubs/FileIO.cpp` | 4,342 | 151 | `8d476d8f86a2` |
| `ps2xRuntime/src/lib/Kernel/Stubs/FileIO.h` | 1,669 | 28 | `b939c07a5c21` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Font.cpp` | 29,839 | 667 | `37db0f6cdc5a` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Font.h` | 908 | 17 | `e7bfb2bfbd32` |
| `ps2xRuntime/src/lib/Kernel/Stubs/GS.cpp` | 65,257 | 1,556 | `fc0382fad339` |
| `ps2xRuntime/src/lib/Kernel/Stubs/GS.h` | 4,010 | 54 | `fe9382801d5d` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Helpers/Support.h` | 66,876 | 2,040 | `8f0659393816` |
| `ps2xRuntime/src/lib/Kernel/Stubs/IPU.cpp` | 3,589 | 108 | `15d8b55835ac` |
| `ps2xRuntime/src/lib/Kernel/Stubs/IPU.h` | 390 | 11 | `1085258151ee` |
| `ps2xRuntime/src/lib/Kernel/Stubs/LibC.cpp` | 46,393 | 1,238 | `ff6fc6419df4` |
| `ps2xRuntime/src/lib/Kernel/Stubs/LibC.h` | 4,219 | 63 | `97a5a2c323dd` |
| `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` | 102,109 | 2,573 | `f200ed12087c` |
| `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.h` | 2,516 | 37 | `abfb7ce7c2a4` |
| `ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp` | 55,525 | 1,532 | `08b528206ed8` |
| `ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.h` | 6,345 | 104 | `4346bb7a6209` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp` | 39,117 | 1,043 | `4e926e831821` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Pad.h` | 4,765 | 90 | `08a46bbe30fa` |
| `ps2xRuntime/src/lib/Kernel/Stubs/RPC.cpp` | 551 | 20 | `765190eb48cd` |
| `ps2xRuntime/src/lib/Kernel/Stubs/RPC.h` | 322 | 10 | `58052613e9c9` |
| `ps2xRuntime/src/lib/Kernel/Stubs/SIF.cpp` | 30,033 | 855 | `fca911da8271` |
| `ps2xRuntime/src/lib/Kernel/Stubs/SIF.h` | 4,444 | 59 | `628e65a764e3` |
| `ps2xRuntime/src/lib/Kernel/Stubs/System.cpp` | 1,490 | 61 | `f9506430aceb` |
| `ps2xRuntime/src/lib/Kernel/Stubs/System.h` | 774 | 16 | `48031b941a29` |
| `ps2xRuntime/src/lib/Kernel/Stubs/TTY.cpp` | 1,978 | 59 | `538eb282c16f` |
| `ps2xRuntime/src/lib/Kernel/Stubs/TTY.h` | 545 | 13 | `59fbe65f41b3` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Unimplemented.cpp` | 1,868 | 49 | `0adfcd68f460` |
| `ps2xRuntime/src/lib/Kernel/Stubs/Unimplemented.h` | 237 | 9 | `a08d973d3cdc` |
| `ps2xRuntime/src/lib/Kernel/Stubs/VU.cpp` | 41,695 | 1,112 | `6c2df553b898` |
| `ps2xRuntime/src/lib/Kernel/Stubs/VU.h` | 3,732 | 50 | `41783e8357be` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Common.h` | 2,243 | 86 | `94225d4c49cc` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Deci2.cpp` | 7,527 | 235 | `09baf6698472` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.cpp` | 11,734 | 334 | `a393f7083a12` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.h` | 189 | 8 | `dd679da9bb66` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/FileIO.cpp` | 14,698 | 416 | `a40bf9dcd07f` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/FileIO.h` | 836 | 17 | `beeb1765b1f3` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Loader.h` | 15,009 | 468 | `c273921ab87d` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Path.h` | 2,927 | 99 | `4729b32885f2` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/Runtime.h` | 12,804 | 400 | `8b06d504e30d` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Helpers/State.h` | 10,437 | 354 | `7e7fd92c0b45` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Interrupt.cpp` | 6,395 | 187 | `62d8574a0d17` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Interrupt.h` | 1,876 | 29 | `ef5ff458a709` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/RPC.cpp` | 37,747 | 1,008 | `38aa2006a524` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/RPC.h` | 1,128 | 20 | `60ca272ed4b0` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Sync.cpp` | 12,779 | 374 | `597e8049a395` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Sync.h` | 2,326 | 35 | `18a92e53695b` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/System.cpp` | 35,890 | 1,007 | `6c8a46af92f7` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/System.h` | 2,694 | 39 | `8e0c87b33f74` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Thread.cpp` | 16,347 | 459 | `62da405e5803` |
| `ps2xRuntime/src/lib/Kernel/Syscalls/Thread.h` | 2,462 | 36 | `a561a69f36f8` |
| `ps2xRuntime/src/lib/game_overrides.cpp` | 5,385 | 183 | `26e2da90e38d` |
| `ps2xRuntime/src/lib/games_database.cpp` | 47,790 | 804 | `c760d999f08c` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp` | 53,941 | 1,212 | `9f44fd04ab12` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp` | 16,624 | 487 | `db7ba0e2ac38` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h` | 5,658 | 141 | `f01045515ac3` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` | 7,690 | 160 | `1fd3151d5d52` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.cpp` | 11,660 | 330 | `8926292ed8d2` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h` | 3,730 | 99 | `6987b3afaf63` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp` | 14,441 | 299 | `6c05719f64e7` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.cpp` | 7,163 | 225 | `e876e501a98d` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h` | 2,655 | 78 | `2e115699802b` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.cpp` | 11,148 | 281 | `0091d722a8bd` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_shaders.h` | 2,790 | 68 | `802513bf3dc8` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp` | 20,684 | 594 | `37d9e074a484` |
| `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h` | 5,875 | 143 | `45490d738d3f` |
| `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl` | 9,434 | 256 | `2481b8673d0b` |
| `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl` | 10,682 | 258 | `0751a6639138` |
| `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl` | 1,176 | 28 | `1b7b3995ee37` |
| `ps2xRuntime/src/lib/gs/gl/gs_gl_backend.cpp` | 18,771 | 560 | `10b0919f22c0` |
| `ps2xRuntime/src/lib/gs/gl/gs_gl_context.cpp` | 9,725 | 290 | `f3b63036f060` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp` | 3,851 | 150 | `8fe12a31a852` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp` | 36,048 | 1,049 | `78f289dd12e2` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h` | 18,913 | 365 | `0582e88f1faf` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | 51,454 | 1,524 | `adfc2796edae` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_pages.h` | 4,742 | 179 | `f8735dd1f796` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.cpp` | 16,886 | 484 | `f31664306dba` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_ring.h` | 5,108 | 149 | `1e6e27974d33` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp` | 22,816 | 682 | `84042fde263a` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.h` | 4,368 | 116 | `35c579f70f6b` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp` | 27,181 | 767 | `1379d858d2a1` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h` | 9,323 | 310 | `0f8713a79b2a` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp` | 49,957 | 1,367 | `000a88038118` |
| `ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h` | 11,659 | 322 | `015ff362422e` |
| `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` | 181,878 | 4,425 | `c734fabbc0af` |
| `ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h` | 13,450 | 421 | `8cbb7ca84832` |
| `ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h` | 6,507 | 193 | `637e556048e4` |
| `ps2xRuntime/src/lib/gs/gs_frontend.cpp` | 60,739 | 1,782 | `f046885e7e0f` |
| `ps2xRuntime/src/lib/gs/ps2_gif_arbiter.cpp` | 2,269 | 69 | `2335fe61b3c5` |
| `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp` | 24,537 | 579 | `e9237592577f` |
| `ps2xRuntime/src/lib/ps2_android_runtime.cpp` | 102 | 3 | `d3c388d01481` |
| `ps2xRuntime/src/lib/ps2_audio.cpp` | 9,531 | 328 | `00bae38d5dea` |
| `ps2xRuntime/src/lib/ps2_audio_stream.cpp` | 9,874 | 289 | `d413f11dfcf4` |
| `ps2xRuntime/src/lib/ps2_audio_stream.h` | 2,849 | 68 | `ff97ad381893` |
| `ps2xRuntime/src/lib/ps2_audio_vag.cpp` | 4,177 | 114 | `a188bf05c06a` |
| `ps2xRuntime/src/lib/ps2_debug_panel.cpp` | 95,374 | 2,310 | `581c83785db2` |
| `ps2xRuntime/src/lib/ps2_iop_host.cpp` | 15,783 | 537 | `ecfa5f0334ae` |
| `ps2xRuntime/src/lib/ps2_iop_host.h` | 4,210 | 111 | `af294b819dd0` |
| `ps2xRuntime/src/lib/ps2_iop_transport.h` | 1,340 | 54 | `2ed1df9e0c11` |
| `ps2xRuntime/src/lib/ps2_ipu.cpp` | 41,853 | 1,140 | `48a0a3874b6e` |
| `ps2xRuntime/src/lib/ps2_memory.cpp` | 102,112 | 2,913 | `eff3fbfedf1d` |
| `ps2xRuntime/src/lib/ps2_pad.cpp` | 4,970 | 125 | `36d4244c3173` |
| `ps2xRuntime/src/lib/ps2_rom_device.cpp` | 5,071 | 178 | `384254a1bf68` |
| `ps2xRuntime/src/lib/ps2_runtime.cpp` | 90,547 | 2,624 | `fb443ad4b29f` |
| `ps2xRuntime/src/lib/ps2_runtime_arbiter_guard.h` | 3,428 | 124 | `c14722e8523c` |
| `ps2xRuntime/src/lib/ps2_vfs.cpp` | 10,716 | 312 | `2374e36ccaaa` |
| `ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp` | 32,650 | 837 | `9b0bfcdaaf8c` |
| `ps2xRuntime/src/lib/ps2_vif1_path2_guard.h` | 3,614 | 118 | `05a17d5492b3` |
| `ps2xRuntime/src/lib/ps2_vita_runtime.cpp` | 1,437 | 64 | `bcb7da56999b` |
| `ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp` | 63,143 | 1,909 | `b18016a0cb22` |
| `ps2xRuntime/src/lib/vu/ps2_vu1_detail.h` | 1,329 | 29 | `046d2f2faf5e` |
| `ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp` | 29,273 | 792 | `bea1235785d4` |
| `ps2xRuntime/src/lib/vu/ps2_vu1_safety_guards.h` | 7,686 | 218 | `712fc86ddb3d` |
| `ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp` | 16,360 | 506 | `3ad655745c8b` |
| `ps2xRuntime/src/main.cpp` | 8,251 | 250 | `c527b649c09b` |
| `ps2xRuntime/src/runner/register_functions.cpp` | 444 | 7 | `dbbfb7503cb8` |
| `ps2xRuntime/vita/module/libGL.suprx` | 1,325,945 | 15,125 | `3d62433c5402` |
| `ps2xRuntime/vita/module/libGLESv2.suprx` | 1,995,561 | 11,523 | `bd987c769ead` |
| `ps2xRuntime/vita/module/libIMGEGL.suprx` | 97,629 | 250 | `14e7dbb5cb60` |
| `ps2xRuntime/vita/module/libgpu_es4_ext.suprx` | 39,821 | 94 | `5006e74c20d7` |
| `ps2xRuntime/vita/module/libpvrPSP2_WSEGL.suprx` | 17,869 | 32 | `313a70eb749a` |
| **ps2xStudio** | | | |
| `ps2xStudio/CMakeLists.txt` | 4,352 | 153 | `dd7c41a6a091` |
| `ps2xStudio/include/GUI.hpp` | 471 | 16 | `637a4ffe9936` |
| `ps2xStudio/include/StudioState.hpp` | 20,263 | 570 | `9ba0d24a91b8` |
| `ps2xStudio/include/ui/StyleManager.hpp` | 308 | 11 | `18053f409d85` |
| `ps2xStudio/src/GUI.cpp` | 31,273 | 742 | `f7966eb00779` |
| `ps2xStudio/src/main.cpp` | 5,011 | 159 | `12b6b3694e49` |
| `ps2xStudio/src/ui/StyleManager.cpp` | 9,985 | 204 | `8bad9b06448c` |
| **ps2xTest** | | | |
| `ps2xTest/CMakeLists.txt` | 3,286 | 112 | `3af00c74ca4a` |
| `ps2xTest/gs_cache/CMakeLists.txt` | 3,166 | 59 | `d22a9572faaa` |
| `ps2xTest/gs_cache/gs_clut_cache_tests.cpp` | 9,837 | 283 | `deaff914e440` |
| `ps2xTest/gs_cache/gs_memory_cache_tests.cpp` | 4,684 | 99 | `48328b57d213` |
| `ps2xTest/gs_cache/gs_test_support.h` | 6,813 | 190 | `26fea520e8be` |
| `ps2xTest/gs_cache/gs_texture_cache_tests.cpp` | 7,489 | 177 | `14e5ac4a9e10` |
| `ps2xTest/include/MiniTest.h` | 5,489 | 211 | `d7883eca5f35` |
| `ps2xTest/src/code_generator_tests.cpp` | 112,558 | 2,394 | `ec655ce20d71` |
| `ps2xTest/src/elf_analyzer_tests.cpp` | 13,304 | 240 | `e64a029d0f40` |
| `ps2xTest/src/main.cpp` | 1,627 | 51 | `8e929e6b9be0` |
| `ps2xTest/src/pad_input_tests.cpp` | 30,115 | 593 | `e8e07cecd12e` |
| `ps2xTest/src/ps2_audio_stream_tests.cpp` | 5,204 | 106 | `0b42a99f7151` |
| `ps2xTest/src/ps2_float_hw_vectors.inc` | 9,387 | 177 | `b2b86294787e` |
| `ps2xTest/src/ps2_float_semantics_tests.cpp` | 12,641 | 254 | `79fbd02ba886` |
| `ps2xTest/src/ps2_gs_tests.cpp` | 318,764 | 6,366 | `923913970d9b` |
| `ps2xTest/src/ps2_iop_tests.cpp` | 3,911 | 75 | `8b4fba6a567c` |
| `ps2xTest/src/ps2_memory_tests.cpp` | 169,447 | 3,380 | `07b4608ca370` |
| `ps2xTest/src/ps2_recompiler_tests.cpp` | 117,157 | 2,333 | `b519fc49c26e` |
| `ps2xTest/src/ps2_runtime_expansion_tests.cpp` | 78,711 | 1,645 | `ac576cf27285` |
| `ps2xTest/src/ps2_runtime_interrupt_tests.cpp` | 31,475 | 751 | `f1e203be08ce` |
| `ps2xTest/src/ps2_runtime_io_tests.cpp` | 38,054 | 830 | `939d44f17533` |
| `ps2xTest/src/ps2_runtime_kernel_tests.cpp` | 84,927 | 1,733 | `f62d9dae9d6c` |
| `ps2xTest/src/ps2_sif_dma_tests.cpp` | 21,016 | 487 | `674773fbf343` |
| `ps2xTest/src/ps2_sif_rpc_tests.cpp` | 30,273 | 654 | `098f37f0a182` |
| `ps2xTest/src/ps2_vu1_tests.cpp` | 78,209 | 1,749 | `b8d4aab53891` |
| `ps2xTest/src/ps2_vu_tests.cpp` | 50,273 | 1,159 | `506dea4290dc` |
| `ps2xTest/src/r5900_decoder_tests.cpp` | 10,728 | 220 | `23ec5643f546` |
| `ps2xTest/src/test_function_table.cpp` | 747 | 18 | `ba1f0010d1e7` |
| **vita** | | | |
| `vita/build.sh` | 3,969 | 100 | `51c35e3f60c2` |
| `vita/setup.sh` | 4,496 | 97 | `1b6fe4e6bf7d` |

## 四、覆盖率与阅读边界（如实说明）

### 4.1 脚本枚举覆盖
- 上表 350 个文件全部经过脚本枚举与哈希统计，无遗漏目录；新增/删除文件可由 `code_inventory.py` 复跑核对。
- 本轮对源码做的是**清单枚举 + 定向核对**：按方向报告需要，直接读过以下文件的指定区段：
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`（全文件 299 行）；
  - `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（`:1865-1880`、`:4280-4324`）；
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（开关默认值区段）、`ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp`（全文件）；
  - `ps2xRuntime/src/lib/ps2_runtime.cpp`（`:380-494`）；
  - DX11/GL 目录经 Grep 核对符号、开关与文件存在性。
- **未逐行通读**：其余运行时/重编译器/测试/分析器源码；VU1、DMA、调度器、内存、stub 层的内部正确性不在本轮盘点结论内。

### 4.2 生成产物 / 预编译二进制（不计入可编辑源码评估）
- `ps2xAnalyzer/include/ps2recomp/sce_symbol_database_data.h`（约 12.08MB，1,484 行）：符号数据库生成头文件。
- `ps2xRuntime/module/*`（5 个，约 3.48MB / 27,024 行）：模块/ AOT 生成产物。
- `ps2xRuntime/vita/module/*.suprx`（libGL/libGLESv2/libIMGEGL，约 3.32MB）：Vita 平台预编译 stub 二进制，非手工源码。
- `ps2xTest/**`（28 个，约 1.26MB / 26,346 行）：测试用例，不计入热路径。

### 4.3 口径限制
- 字节/行数以磁盘当前文件为准；SHA256 前 12 位仅用于本轮去重与改动核对，不作为完整性校验基准。
- 报告中“已落地 / 未落地”的判断仅针对 HEAD 0681ef2 工作区；历史轮次结论见 `dx11_work/01_experience/` 凭据文件。
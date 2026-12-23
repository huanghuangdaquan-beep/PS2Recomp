# Q3（R6-D11）重新编译慢：让 sccache 在本工程真正生效（工具链侧，纯构建项，不改运行时行为）

## 背景与实测证据（HEAD 工作树现状，逐字以贴入源码为准）

- 工程：根 `C:\Users\nb\Desktop\ps2recomp\CMakeLists.txt` → `add_subdirectory(ps2xRuntime)`；运行时静态库 `ps2_runtime` + 可执行 `ps2EntryRunner`（unity build 批大小 32、PCH 开启、Release `/GL`/LTCG）。
- 本机环境：Windows，VS 17 2022（x64），CMake 4.4.4；sccache 0.18.0 已装（`C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe`）；Ninja 可执行文件也已在 PATH（winget Ninja-build.Ninja）。
- 已核对事实（`dx11_work/03_impl/round5_sccache_report.md` §2.2、§7.2）：
  1. `ps2xRuntime/CMakeLists.txt:20-33` 已 `find_program(PS2X_SCCACHE_PROGRAM sccache)`，找到后设置 `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER` 并打印 `-- Using sccache: ...`；CMakeCache.txt 中两个 launcher 变量确有 sccache 绝对路径。
  2. **VS 2022 生成器下 launcher 没落进任何 vcxproj**：`baseline_build` 全树检索 `CLToolExe|CLToolPath|COMPILER_LAUNCHER|RULE_LAUNCH_COMPILE` 0 命中；编译仍是 cl.exe 直连。
  3. 三趟构建后 `sccache --show-stats`：Compile requests 0 / executed 0 / hits 0 / misses 0；即 sccache 一次都没被调用。
  4. 事实依据：`CMAKE_<LANG>_COMPILER_LAUNCHER` 与 `RULE_LAUNCH_COMPILE` 仅对 Makefile/Ninja 生成器生效；VS（及 Xcode）生成器忽略。
  5. 已失败路线：MSBuild `/p:CLToolExe=sccache.exe /p:CLToolPath=<dir>` 把编译器名整体替换成 sccache.exe，命令行丢失 `cl.exe` token，sccache 报 `cannot find binary path`（`round5_sccache_build_measure2_20261221_194401.log`），exit 1。
  6. 普通（未走 sccache）增量计时：restore1（1 TU 重编 + 链接）**10.29 s** exit 0；真 no-op **4.08 s** exit 0（`round5_sccache_timing2.txt`）。冷/热缓存命中率本轮无法测得，因为 launcher 未生效。
- 既有构建口径：`build_four_r5_fix.ps1` 用 `-S <root> -B baseline_build`，`cmake --build <b> --config Release --target ps2EntryRunner -- /m:4`；运行时选项还有 `PS2X_ENABLE_RUNNER_UNITY_BUILD=ON`（批 32）、`PS2X_ENABLE_RUNNER_PCH=ON`、`PS2X_ENABLE_SCCACHE=ON`、`PS2X_ENABLE_LTO=ON`（/GL + LTCG）。
- 目标硬件口径不影响本项（构建机是 i3-4170 同级 2C4T 弱机）；但所有结论必须考虑：unity 批编译、共享 PDB、/GL/LTCG 链接、PCH 这些现有配置对 sccache 可缓存性的影响。

## 要回答的问题（逐条先给结论，再给完整 CMake/脚本片段）

### ① 三方案取舍与完整片段
对本工程（MSVC、VS 生成器现状、Ninja 已在 PATH、sccache 0.18.0）给出三种让 sccache 真正挂到 cl.exe 编译命令上的方案，逐一说明：改动面、对现有 VS 工程/调试配置/Unity build/PCH/LTCG 的影响、已知坑、回退方式：
- **方案 A：切 Ninja 生成器**（新建独立 build 目录重新 configure，不改 VS 工程）。给出完整 configure 命令行（`-G Ninja -DCMAKE_BUILD_TYPE=Release` 或对应 `CMAKE_C_COMPILER`/工具链探测口径）、CMake 侧 `CMAKE_C/CXX_COMPILER_LAUNCHER` 写法、Ninja 下 `COMPILE_LAUNCHER` 如何落到 `sccache cl ...`；说明 Ninja 与现有 `/m:4`、Release 选项、raylib/FFmpeg ExternalProject/FetchContent、`/FS`、PCH、LTCG 是否有已知不兼容；给出从 VS 目录切回时的清理/隔离做法（不删缓存文件）。
- **方案 B：保留 VS 生成器，target 级显式 `COMPILE_LAUNCHER` 属性**。说明在 `ps2_runtime` / `ps2EntryRunner`（以及 INTERFACE/子目标）上 `set_target_properties(... COMPILE_LAUNCHER ...)` 与目录级 `set(CMAKE_CXX_COMPILER_LAUNCHER ...)` 在 VS 生成器下是否同样被忽略；若 VS 生成器确实不支持该属性，明确裁决"方案 B 在 VS 下不通"，不要给伪可行片段；如 CMake 4.x 有可作用于 VS 的等价手段（如 `RULE_LAUNCH_COMPILE`、自定义 toolchain），给出证据与片段。
- **方案 C：cl shim 脚本路线**（VS 生成器保留）。给出完整 shim（如 `launch-cl.cmd`：`@echo off` 内显式 `sccache cl.exe %*`，或经 `call` 保留退出码），以及在 CMake/MSBuild 层把 `CLToolExe` 指到 shim、`CLToolPath` 指到脚本目录的写法（CMake target 属性或命令行 `-p:CLToolExe=`）；指出必须补上 `cl.exe` 编译器 token（对照 §5 失败原因），shim 的工作目录、环境变量、退出码/PDB 路径处理；给出 `/p:CLToolExe=launch-cl.cmd /p:CLToolPath=<dir>` 与 CMake 持久化两种落法。
- 三方案排序推荐：在本机"改动最小 + 最可能一次跑通"的是哪条；给出选择判据（是否愿意重建缓存目录、是否需要保留 VS 调试工程）。

### ② 增量重编提速的配套做法（不依赖 sccache 也应落地）
- 只构建目标 exe：`cmake --build ... --target ps2EntryRunner` 的完整命令；说明 `ps2_runtime` 静态库改动如何只重编受影响 TU，避免全量。
- PCH：现状 `PS2X_ENABLE_RUNNER_PCH=ON` 的口径；sccache 下 MSVC 预编译头/共享 PDB（/Zi `/FS`）哪些产物不可缓存、是否需要把调试信息改成 `/Z7` 或在迭代构建关 PCH；给选项开关与默认口径。
- 并行：Ninja `-j` 与 MSBuild `/m:4` 在 2C4T 上的取值建议；Unity build 批大小 32 对 sccache 请求粒度（一个 unity TU 一个缓存项）的影响，是否需要为迭代构建关 Unity 或调小批。
- LTO/`/GL`/LTCG：对缓存命中率与链接耗时的影响；迭代构建期建议的临时关闭口径（env/CMake option），不改动发布基线。
- 给出一份"日常迭代脚本"草案（伪脚本即可，落点建议放 `dx11_work/03_impl/`，不要改 03_impl 现有文件；片段标注为建议落盘路径）：configure（Ninja 或 VS）→ build target → `sccache --show-stats` 取样 → 可选 `--zero-stats` 口径。

### ③ 量化验收口径
- 怎样确认 sccache 真的被调用：`sccache --show-stats` 的 Compile requests / executed / hits / misses / hits rate / Non-cacheable 计数应出现非零值；给出验收步骤（clean TU 触碰 → 首编 miss → 再触同文件应 hit 的预期计数变化）。
- 计时口径：no-op（0 TU）、单 TU touch 重编+链接、两趟连续同 TU 的对照；与现有 10.29s/4.08s 基线同口径记录（Stopwatch、exit code、日志路径）。
- 缓存失效键可靠性：MSVC 头文件路径、编译器版本、`/D` 宏、`/arch`、unity 批内容变化时 sccache 如何哈希；Non-cacheable 计数升高时怎么定位（宏/时间戳/绝对路径）。
- 风险与回退：`PS2X_ENABLE_SCCACHE=OFF` 即不挂 launcher；列出 sccache 缓存损坏/命中率异常时的处置（只清计数器 `--zero-stats`，不删缓存文件的口径）。

## 交付格式

- 先结论（三方案哪条可行、哪条不通），再代码；CMake 片段标注 `cmake`，脚本片段标注 `c`/`ps1`。
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；改动片段标明落点（文件、target、插入/替换位置），给完整片段不省略注释。
- 新配置项给字段定义、env/CMake option 名、默认值与读取落点；sccache 接入默认口径保持可关（`PS2X_ENABLE_SCCACHE=OFF` 即回退 cl.exe 直连）。
- 禁止游戏名/特定地址特化；所有建议围绕本仓库现有 target 结构与既有选项。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/CMakeLists.txt>>>
<<<FILE:CMakeLists.txt>>>
<<<FILE:ps2xRuntime/cmake/ReleaseMode.cmake>>>
<<<FILE:dx11_work/03_impl/build_four_r5_fix.ps1>>>

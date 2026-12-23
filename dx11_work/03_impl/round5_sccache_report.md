# round5 sccache 启用 / 计时报告

> 阶段 B 工具链部分。全程未删除/清空既有文件、缓存、日志、构建产物；未改 `ps2xRuntime\` 源码、未 commit；`ApeEscape3_Recomp` 只读未动。
> 执行时间：2026-12-22（UTC+8）。

## 1. 安装结果

| 项 | 值 |
|---|---|
| 工具 | Mozilla.sccache（官方上游 mozilla/sccache） |
| 版本 | **0.18.0**（`sccache --version` 实测） |
| 可执行文件 | `C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe` |
| 安装方式 | `winget install --id Mozilla.sccache --accept-source-agreements --accept-package-agreements --silent`（本机原先无 sccache；未卸载任何旧版） |
| PATH | 安装目录已写入用户 PATH（新 shell 可直接 `sccache`）；脚本内用绝对路径兜底 |
| 本地磁盘缓存 | `C:\Users\nb\AppData\Local\Mozilla\sccache\cache`（Max cache size 10 GiB） |
| 缓存现状 | 目录内 17,616 个文件、约 2.61 GB（历史累积，本轮未清理、未删除） |

`--show-stats` 子命令可用；`--zero-stats` 仅清零计数器，不删缓存文件。

## 2. CMake 接入情况

### 2.1 configure 原文行（`round5_build_self_configure.log` / enable 脚本输出）

项目 `ps2xRuntime/CMakeLists.txt` 20–33 行：`find_program(PS2X_SCCACHE_PROGRAM sccache)`，找到后设置 `CMAKE_C/CXX_COMPILER_LAUNCHER` 并打印：

```
-- Using sccache: C:/Users/nb/AppData/Local/Microsoft/WinGet/Packages/Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe/sccache-v0.18.0-x86_64-pc-windows-msvc/sccache.exe
```

缓存变量（`CMakeCache.txt` 实测）：

```
CMAKE_C_COMPILER_LAUNCHER:UNINITIALIZED=C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe
CMAKE_CXX_COMPILER_LAUNCHER:UNINITIALIZED=C:\Users\nb\AppData\Local\Microsoft\WinGet\Packages\Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe\sccache-v0.18.0-x86_64-pc-windows-msvc\sccache.exe
PS2X_ENABLE_SCCACHE:BOOL=ON
PS2X_SCCACHE_PROGRAM:FILEPATH=C:/Users/nb/AppData/Local/Microsoft/WinGet/Packages/Mozilla.sccache_Microsoft.Winget.Source_8wekyb3d8bbwe/sccache-v0.18.0-x86_64-pc-windows-msvc/sccache.exe
```

### 2.2 实测判定：本轮编译**未走 sccache launcher**

- 生成器：Visual Studio 17 2022（x64）。检查 `ps2_runtime.vcxproj`：**没有** `CLToolExe`/`CLToolPath`/sccache 任何引用；整个 `baseline_build` 树内 sccache 字符串只出现在 `CMakeCache.txt` 与 configure 日志，未进入任何工程文件或编译命令。
- 三趟构建结束后 `sccache --show-stats`：

```
Compile requests                      0
Compile requests executed             0
Cache hits                            0
Cache misses                          0
Cache hits rate                       -
Compilations                          0
Compilation failures                  0
Non-cacheable compilations            0
```

- 结论：launcher 已在缓存层配置，但 VS 2022 生成器没有把它落到 cl.exe 编译命令上；本轮所有编译仍是 cl.exe 直连，**sccache 未被调用、无命中率可测**。建议复测方向：改用 Ninja 生成器，或在 target 上显式设置 `COMPILE_LAUNCHER` 属性后重新 configure 验证。

## 3. 增量构建计时（`round5_sccache_timing.txt`）

目标：`ps2EntryRunner`，配置 Release，`/m:4`；touch 只更新文件时间戳、不改内容、不改源码语义。

| 步骤 | 动作 | 耗时 | 退出码 | 构建日志 |
|---|---|---|---|---|
| 1 no-op | 未改动，增量构建 | **16.97 s** | 1（阻断） | `round5_sccache_build_1_noop_20261221_185944.log` |
| 2 touch | 触碰 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` | **17.19 s** | 1（阻断） | `round5_sccache_build_2_touch_20261221_185944.log` |
| 3 repeat | 再次触碰同一文件 | **15.07 s** | 1（阻断） | `round5_sccache_build_3_repeat_20261221_185944.log` |

说明：
- 三趟均在 DX11 源码编译错误处中断，**未完成链接**；上述耗时是「触发编译 → 撞 DX11 错误退出」的耗时，不是完整构建/缓存命中耗时。
- 由于 launcher 未生效，冷/热缓存对比本轮无法得出有效数字；第 2、3 趟 GL 后端 TU 虽被触发重编，但产物未经过 sccache。
- 另有一轮手工 no-op 日志：`round5_sccache_build_1_noop_20261221_185750.log`（同批阻断）。

## 4. 阻断清单：DX11 后端源码编译错误（HEAD `df47836`）

重配 `-DPS2X_ENABLE_DX11=ON -DPS2X_ENABLE_OPENGL=ON` 后构建 `ps2EntryRunner` 失败；错误全部集中在 DX11 后端 3 个文件，GL/CPU 后端 TU 未报错。

### 4.1 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（C2662，const 限定符丢失）

| 位置 | 错误 | 说明 |
|---|---|---|
| 728,43 | C2662 `OnDeviceLost(const char*) noexcept`：不能将 `this` 从 `const GSDx11Backend` 转换为 `GSDx11Backend&` | 非 const 方法在 const 实例/const 方法内被调用 |
| 763,43 | 同上 | 同上 |

头文件声明：`include/runtime/gs/dx11/gs_dx11_backend.h:88` `void OnDeviceLost(const char *reason) noexcept;`（非 const）。

### 4.2 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp`（C2664，const 指针丢弃）

`ReadCT32/ReadCT24/ReadCT16/ReadCT16S/ReadP8/ReadP4/ReadP8H/ReadP4HL/ReadP4HH` 形参 1 要求 `u8*`，调用方传入 `const uint8_t*const`：

| 位置 | 读取函数 |
|---|---|
| 173,23 | `ReadCT32` |
| 175,23 | `ReadCT24` |
| 177,39 | `ReadCT16` |
| 179,39 | `ReadCT16S` |
| 192,57 | `ReadP8` |
| 193,57 | `ReadP4` |
| 194,57 | `ReadP8H` |
| 195,57 | `ReadP4HL` |
| 196,57 | `ReadP4HH` |

被调方声明：`include/runtime/gs/ps2_gs_memory.h:611/614/620/621/625/628/626/629/630`。

### 4.3 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`（未声明标识符）

| 位置 | 错误 |
|---|---|
| 328,86 | C2065 `D3D11_ASYNC_GETDATA_DONOTWAIT`：未声明的标识符 |
| 328,23 | C2737 `qhr`：必须初始化 const 对象（连带错误） |

注：本机 SDK `C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0\um\d3d11.h` 中检索不到 `DONOTWAIT` 常量（疑似与 D3D12 的 `D3D12_ASYNC_GETDATA_DONOTWAIT` 混淆，或依赖缺失的头文件）。

> 以上为源码层阻断；按分工本轮未修改 `ps2xRuntime\` 源码。参考仓库 `ApeEscape3_Recomp` 的 DX11 后端曾成功静态编译（`ps2_runtime.lib` 382 MB），可作为对照修复来源。

## 5. ELF 三后端对照结论（交叉引用）

原始输出：`dx11_work/03_impl/round5_elf_compare_{cpu,gl,dx11}.txt`（对应 `*_stderr.txt`）。

- **CPU**：ELF 加载成功，`Entry point: 0x100134`；随即卡在入口。stderr 反复报 `[guest-branch:missing-target] kind=DirectJump source=0x100134 target=0x100134 pc=0x100134 ra=0x0 sp=0x1fffff0 gp=0x0`；75.11 s 超时被杀，**未出帧**，未见 ISO/CD 文件读取。
- **GL**：本次运行的 exe 是棒 3 配置（DX11=OFF/OPENGL=OFF）构建产物，GL 后端**未编入**；`PS2X_GS_BACKEND=gl` 未生效，回落 CPU 路径，同样卡在入口（60.09 s 超时）。
- **DX11**：exe 编译时 DX11=OFF，未编入；本次重编又撞 §4 源码错误，无法生成 DX11 后端（60.10 s 超时）。
- `PS2X_GS_COMPARE=1` 对照轮**未执行**：三个后端都没有产出可比帧。

## 6. 本轮产出文件清单

| 文件 | 内容 |
|---|---|
| `round5_sccache_timing.txt` | 三趟增量构建耗时 + 最终 sccache 统计 |
| `round5_sccache_report.md` | 本报告 |
| `round5_build_self_configure.log` | 三后端 reconfigure 日志 |
| `round5_build_self_build.log` | 首次三后端构建日志（DX11 错误） |
| `round5_sccache_build_1_noop_*.log` / `_2_touch_*.log` / `_3_repeat_*.log` | sccache 测量三趟构建日志 |
| `round5_elf_compare_cpu.txt` / `_gl.txt` / `_dx11.txt`（及 `*_stderr.txt`） | ELF 三后端真机原始输出 |
| `enable_sccache.ps1` / `measure_sccache.ps1` / `run_round5_compare.ps1` | 阶段 B 脚本（已执行） |

---

## 7. 阶段 C 复测（HEAD `d582a97`，四配置增量编译全部 exit 0）

> 本节为追加复测内容；§1–§6 阶段 B 记录保持原样未覆写。本轮未删文件、未清缓存、未 reconfigure、未改源码、未 commit。

### 7.1 ELF 三后端复测（新 exe）

- 被测 exe：`C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\ps2xRuntime\Release\ps2EntryRunner.exe`，复测前 2,770,432 B / mtime 2026-12-22 3:31:54（棒 3 三后端编入版本）；恢复构建后链接时间 3:45:17，大小不变。
- 被测 ELF：`C:\Users\nb\Desktop\ApeEscape3_Recomp\SCAJ_201.44`（只读参考目录，全程未改动）。
- 三后端各 70s 超时，全部 exit=-1（超时被杀）；结束后无残留 `ps2EntryRunner` 进程。

证据文件（新前缀 `compare2`，未覆盖阶段 B 的 `round5_elf_compare_*`）：

| 后端 | stdout | stderr |
|---|---|---|
| cpu（默认） | `round5_elf_compare2_cpu.txt` | `round5_elf_compare2_cpu_stderr.txt` |
| gl（`PS2X_GS_BACKEND=gl`） | `round5_elf_compare2_gl.txt` | `round5_elf_compare2_gl_stderr.txt` |
| dx11（`PS2X_GS_BACKEND=dx11`） | `round5_elf_compare2_dx11.txt` | `round5_elf_compare2_dx11_stderr.txt` |

**共同卡点（三端输出一致）**：

- stdout 顺序：`Using argv boot path` → `Registered code region: 100000 - 6db9d0` → `ELF file loaded successfully. Entry point: 0x100134` → `Starting execution at address 0x100134`；随后 tick=120 直到 tick=3480+，一直 `pc=0x100134`。
- stderr 反复报：

```
[guest-branch:missing-target] kind=DirectJump op=EE scheduler source=0x100134 target=0x100134 pc=0x100134 ra=0x0 sp=0x1fffff0 gp=0x0 a0=0x0 ... codeRegion=yes policy=1 trace=(empty)
```

**判定**：入口 `0x100134` 的 DirectJump 在本地函数表中找不到目标函数。本地运行时无 ISO/光盘层、无 `config.toml` 桩表注册（见阶段 A 侦察 `round5_elf_recon.md`）；该阻断与光盘层无关。三端均未出帧、未见 ISO/CD 文件读取；`PS2X_GS_COMPARE=1` 对照轮未执行（无可比帧）。

**后端激活度 caveat**：启动日志没有后端选择 banner，guest 在 GS 提交前就卡死，因此 gl/dx11 后端是否真正激活，本轮无法从日志正向确认。代码路径与"未出现回落 CPU 消息"仅为间接证据：`gs_frontend.cpp:119` 工厂按 env 选择后端；GL env `PS2X_GS_BACKEND=gl|opengl`（别名 `PS2X_GS_GL/PS2X_GL=1`）；DX11 env `PS2X_GS_BACKEND=dx11`（别名 `PS2X_GS_DX11/PS2X_DX11=1`）。若需正向确认，GL 可加 `PS2X_GL_DEBUG=1` 观察 `[GS-GL] Created offscreen WGL Core context` 消息；DX11 设备/初始化错误仅记录在内部 `lastError_`/`g_lastDeviceError`，不向 stderr 打选择行。

**换参考 exe / 移植桩表可行性（一句话）**：本地 runner 缺的是桩函数表（参考 fork 从 `config_scaj201.toml` 注册 202 桩 + 内置 IsoDisc）；直接跑参考 exe 可绕过本地函数表缺失，但参考 exe 是静态重编译产物、不是通用 runner；把 IsoDisc/桩表移植到本地运行时是下一轮正路，成本集中在 toml 解析与桩函数签名对齐，ELF 本身无需改动。

### 7.2 sccache 复测

#### 路线 a：MSBuild `CLToolExe/CLToolPath` 包装

命令：

```
cmake --build baseline_build --config Release --target ps2EntryRunner -- /m:4 `
      /p:CLToolExe=sccache.exe /p:CLToolPath="<sccache dir>"
```

结果：**exit 1，编译未真正开始即失败**。原始报错（逐行，摘自 `round5_sccache_build_measure2_20261221_194401.log`）：

```
适用于 .NET Framework MSBuild 版本 17.14.60+43b635718
Checking File Globs
1>Checking Build System
Building Custom Rule C:/Users/nb/Desktop/ps2recomp/ps2xRuntime/CMakeLists.txt
sccache : error : failed to execute compile [C:\Users\nb\Desktop\ps2recomp\dx11_work\baseline_build\_deps\raylib-build\raylib\external\glfw\src\glfw.vcxproj]
  sccache: caused by: cannot find binary path
```

原因判定：MSBuild 把编译器可执行名整体替换为 `sccache.exe`，命令行里丢失了 `cl.exe` 这个编译器 token；sccache 启动后无法定位后端编译器，报 `cannot find binary path`。**纯二进制替换路线在 VS 生成器下不通**，必须由显式 shim 脚本补上编译器名（`sccache cl.exe %*`）。

最终 `sccache --show-stats`：Compile requests 0 / executed 0 / hits 0 / misses 0；本轮编译仍是 cl.exe 直连，无命中率可测。

#### 路线 b：只读核查（未修改 `CMakeLists.txt`）

- CMake 版本 **4.4.4**；生成器 VS 17 2022 x64。
- `ps2xRuntime/CMakeLists.txt` 20–33 行：`find_program(PS2X_SCCACHE_PROGRAM sccache)` 找到后设置 `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER` 并打印 `-- Using sccache: ...`。缓存中两个 launcher 变量已落 sccache 绝对路径；但全 `baseline_build` 树 `*.vcxproj` 检索 `CLToolExe|CLToolPath|COMPILER_LAUNCHER|RULE_LAUNCH` **0 命中**，launcher 未进入任何工程文件或编译命令。
- CMake 事实依据：`CMAKE_<LANG>_COMPILER_LAUNCHER` 与 `RULE_LAUNCH_COMPILE` 仅对 Makefile / Ninja 生成器生效；VS（及 Xcode）生成器忽略。`RULE_LAUNCH_COMPILE` 原为 ctest 内部设计，官方不建议项目直接使用。

**下一轮最小改动建议（按推荐度）**：

1. **切 Ninja 生成器**（需新建构建目录/重建缓存；本轮受约束未执行 reconfigure 与删缓存）：launcher 由 CMake 直接前缀到编译命令，sccache 原生生效，是改动最小的正路。
2. **保留 VS 生成器**：提供一个 MSBuild shim 脚本（如 `launch-cl.cmd`），内部显式 `sccache cl.exe %*`，构建时 `/p:CLToolExe=launch-cl.cmd`；脚本必须补上编译器 token，直接把 `CLToolExe` 指到 `sccache.exe` 会复现本轮 `cannot find binary path` 报错。
3. 注意事项：本工程 `PS2X_ENABLE_RUNNER_UNITY_BUILD=ON`（unity 批大小 32），sccache 请求数会按 unity TU 合并；MSVC `/Zi` 共享 PDB 产物不可缓存，若再提速需核对调试信息选项与 PCH 策略。

#### 恢复确认

路线 a 失败后已重跑普通 `cmake --build ... -- /m:4`（restore1，10.29s，exit 0）与一次真 no-op（noop2，4.08s，exit 0）。exe 仍在：2,770,432 B / mtime 2026-12-22 3:45:17，可用；无残留 runner 进程。

### 7.3 阶段 C 新增产物

| 文件 | 内容 |
|---|---|
| `round5_elf_compare2_{cpu,gl,dx11}.txt`（及 `*_stderr.txt`） | 新 exe 三后端复测原始输出 |
| `round5_sccache_timing2.txt` | 路线 a 报错原文、恢复/no-op 计时、最终 stats |
| `round5_sccache_build_measure2_20261221_194401.log` | 包装构建失败原始日志 |
| `round5_sccache_build_restore1_20261221_194508.log` | 普通恢复构建（1 TU 重编 + 链接） |
| `round5_sccache_build_noop2_20261221_194525.log` | 普通 no-op 构建 |

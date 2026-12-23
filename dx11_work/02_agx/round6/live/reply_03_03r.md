生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 补充剩余内容
模型输出:
直接从断点续齐：补全 **②5 配置项清单遗漏项**、完整输出 **②6 `dev_build_ninja.ps1`**，以及整节 **③ 量化验收口径**。

---

### ②5 配置项清单补齐（与上一条合并即完整）

上一条已列出 `PS2X_ENABLE_SCCACHE`、`PS2X_ENABLE_LTO`、`PS2X_ENABLE_RUNNER_PCH`、`PS2X_ENABLE_RUNNER_UNITY_BUILD`、`PS2X_ENABLE_VS_SCCACHE_SHIM`、`PS2X_DISABLE_SCCACHE`；以下为补齐的其余 Ninja / Unity / 调试格式 / sccache 环境变量口径：

| 配置项 / 环境变量 | 类型 | 默认值 | 读取落点 | 作用与回退口径 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_RUNNER_UNITY_BUILD_BATCH_SIZE` | CMake CACHE STRING | `32` | `ps2xRuntime/CMakeLists.txt:9,335` | 控制 `ps2EntryRunner` 单批合并 TU 数；改 `runner/` 迭代时可传 `4` 或直接关 Unity，不改发布基线 |
| `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT` | CMake CACHE STRING | 未设（默认 `/Zi`） | `ps2xRuntime/CMakeLists.txt`（配合 `CMP0141=NEW`） | 设为 `Embedded`（`/Z7`）以兼容 sccache；`PS2X_ENABLE_SCCACHE=OFF` 时不覆盖，回退 CMake 默认 |
| `PS2X_CPU_BASELINE` / `PS2X_AVX2` | CMake CACHE / option | `avx` / `OFF` | `ps2xRuntime/cmake/ReleaseMode.cmake:16-17` | 决定 `/arch:AVX` 或 `/arch:AVX2`；变更会进入 sccache 哈希键，自动区分不同指令集缓存项 |
| `SCCACHE_IDLE_TIMEOUT` | 环境变量 | `600`（秒） | sccache 守护进程 | 默认 10 分钟空闲自停并清零会话统计；迭代脚本设为 `3600` 防验收期间计数归零 |
| `SCCACHE_BASEDIRS_GIT_ROOT` | 环境变量 | `false` | sccache 客户端 | 跨 worktree / 多 build 目录共享命中时可设为 `true`（默认关闭，保持原路径键） |
| `SCCACHE_DIR` | 环境变量 | `%LOCALAPPDATA%\Mozilla\sccache\cache` | sccache 守护进程 | 异常排查时临时切隔离目录复现，不动默认本地缓存目录 |

---

### ②6 日常迭代脚本完整版（建议落盘：`dx11_work/03_impl/dev_build_ninja.ps1`）

> 说明：新建于 `dx11_work/03_impl/dev_build_ninja.ps1`（不修改 `03_impl` 既有文件），使用独立 `dx11_work\ninja_build` 目录，不触碰 `baseline_build` 与 sccache 本地磁盘缓存。

```ps1
# 建议落盘路径：dx11_work/03_impl/dev_build_ninja.ps1
# 日常迭代构建脚本（方案 A：独立 ninja_build 目录 + sccache，不改动 baseline_build，不删除任何缓存文件）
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
```

---

## ③ 量化验收口径

### 1. 确认 sccache 真正被调用的判据与三步验收序列

**静态预检（Configure 后立即核对）**：
在 `dx11_work\ninja_build\build.ninja` 中检索 `sccache.exe`：
```ps1
Select-String -Path "C:\Users\nb\Desktop\ps2recomp\dx11_work\ninja_build\build.ninja" -Pattern "sccache\.exe" | Select-Object -First 5
```
必须看到 `command = ... sccache.exe cl.exe /nologo /TP ...`（对照此前 VS 生成器下 0 命中）。

**动态三步计数验收（`sccache --show-stats`）**：
选取 `ps2_runtime` 内任意单个小型非 PCH 源文件（如 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`），执行以下闭环：

| 步骤 | 操作 | 预期 `sccache --show-stats` 计数变化 | 通过判据 |
| :--- | :--- | :--- | :--- |
| **Step 0（归零基线）** | `sccache --zero-stats` | `Compile requests = 0`，`executed = 0`，`hits = 0`，`misses = 0` | 仅清零统计，磁盘缓存保留 |
| **Step 1（冷 miss 首编）** | 在 `gs_dx11_config.cpp` 末尾追加一行**全新注释**（保证此前无缓存项），运行 `dev_build_ninja.ps1` | `Compile requests` **+1**；`Compile requests executed` **+1**；`Cache misses` **+1**；`Cache hits` **+0**；`Non-cacheable calls` **+0** | `executed >= 1` 且 `Non-cacheable = 0`，证明 sccache 真正拦截并缓存了该 TU |
| **Step 2（同内容热 hit 二编）** | 删除该 TU 对应的单个 `.obj`（位于 `ninja_build\ps2xRuntime\CMakeFiles\ps2_runtime.dir\...\gs_dx11_config.cpp.obj`，**不删 sccache 缓存**），不改源码再次运行 `dev_build_ninja.ps1` | `Compile requests` 再 **+1**；`Cache hits` **+1**；`Cache misses` **不变**；`Cache hits rate` 升至 **50%（本轮增量 100%）** | `Cache hits` 严格 +1 且未调用真实 `cl.exe` |
| **Step 3（还原清理）** | `git checkout -- ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp` 后再编一次 | 若此前主线版本已编过：`Cache hits` 再 **+1**、`misses` 不变 | 验证分支/修改来回切换时跨版本命中 |

> **关键注意事项**：若两次命令间隔超过 `SCCACHE_IDLE_TIMEOUT`（默认 600 秒），sccache 守护进程会自动退出，下次 `--show-stats` 会拉起新进程并把会话计数显示为全 0；验收全过程务必保持 `SCCACHE_IDLE_TIMEOUT=3600`（脚本已内置）。

---

### 2. 计时口径（与现有 10.29s / 4.08s 基线同口径对照）

沿用 `build_four_r5_fix.ps1` 的计时与留痕口径：`[System.Diagnostics.Stopwatch]::StartNew()` 包裹 `cmake --build`，统一输出 `CASE=... EXIT=<int> ELAPSED_SEC=<0.00>`，日志文件与汇总表写至 `dx11_work/03_impl/`（例如 `round6_sccache_ninja_timing.txt`）。

必测 4 组对照（均以 `--target ps2EntryRunner` 为准）：

| 对照项 | 触发方式 | 对比基线 | 验收关注点 |
| :--- | :--- | :--- | :--- |
| **T0：真 no-op（0 TU）** | 连续两次无改动构建 | VS 基线 **4.08 s** | Ninja 依赖图扫描耗时（预期显著低于 VS MSBuild） |
| **T1：单 TU 冷 miss（LTO=ON）** | 改单文件新注释，开 `-ReleaseLto` | VS 基线 **10.29 s** | 同优化口径下验证 Ninja+sccache 首编无明显回归 |
| **T2：单 TU 冷 miss（LTO=OFF）** | 改单文件新注释，默认迭代口径（关 `/GL`+`/LTCG`） | VS 基线 **10.29 s** | 量化关闭 `/GL`+`/LTCG` 对单 TU 重编+链接的直接加速 |
| **T3：单 TU 热 hit（同内容二编）** | 删单 `.obj` 后同内容重建（分别测 LTO=OFF 与 LTO=ON） | 对比 T1 / T2 | 量化 `Cache hits +1` 省下的 `cl.exe` 编译时间，并与链接耗时拆开观察 |

**一键验收采样片段（PowerShell，可直接追加或独立运行）**：
```ps1
# 建议仅作验收命令参考；不删任何既有缓存目录
$root   = "C:\Users\nb\Desktop\ps2recomp"
$script = "$root\dx11_work\03_impl\dev_build_ninja.ps1"
$timing = "$root\dx11_work\03_impl\round6_sccache_ninja_timing.txt"
$targetCpp = "$root\ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp"
$targetObj = "$root\dx11_work\ninja_build\ps2xRuntime\CMakeFiles\ps2_runtime.dir\src\lib\gs\dx11\gs_dx11_config.cpp.obj"

function Measure-Step([string]$Name, [scriptblock]$Action) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & $Action
    $rc = $LASTEXITCODE
    $sw.Stop()
    "CASE=$Name EXIT=$rc ELAPSED_SEC={0:N2}" -f $sw.Elapsed.TotalSeconds |
        Tee-Object -FilePath $timing -Append
}

# T0: 真 no-op（前提：已完成一次预热构建）
Measure-Step "T0_NOOP" { & $script }

# T2: 单 TU 冷 miss（先归零统计，追加唯一时间戳注释）
sccache --zero-stats
Add-Content -Path $targetCpp -Value "`n// sccache_probe_$(Get-Date -Format yyyyMMddHHmmss)"
Measure-Step "T2_SINGLE_TU_COLD_MISS_LTO_OFF" { & $script }

# T3: 同内容热 hit（仅删该 TU 的 .obj，不动源码也不删 sccache 缓存）
if (Test-Path $targetObj) { Remove-Item $targetObj -Force }
Measure-Step "T3_SINGLE_TU_WARM_HIT_LTO_OFF" { & $script }

# 还原探测文件
git -C $root checkout -- "ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp"
```

---

### 3. 缓存失效键可靠性与 `Non-cacheable` 排障

- **sccache 对 MSVC 的哈希组成**：
  1. **编译器指纹**：真实 `cl.exe` 可执行文件的版本与二进制内容哈希（升级 VS 小版本后自动失效，不混用旧 `.obj`）。
  2. **预处理展开内容**：对源文件执行预处理（或命中内置预处理缓存）后，把所有 `#include` 展开后的完整头文件内容纳入哈希；任意头文件改动（包括 `ps2xRuntime/include/` 与第三方头）必然改变缓存键。
  3. **编译参数**：所有 `/D` 宏定义（如 `PS2X_ENABLE_DX11=1`、`PS2X_ENABLE_OPENGL=1`、`PS2_RUNTIME_LOGS=1`）、指令集 `/arch:AVX` / `/arch:AVX2`、浮点模式 `/fp:precise` / `/fp:fast`、优化级 `/O2`、`/GL`、`/utf-8` 均参与哈希；因此四配置切换（`DX11`/`OPENGL` 组合）各自独立建键，互不污染且切回即命中。
  4. **Unity Build 批内容**：CMake 生成的 `unity_N_cxx.cxx` 以合并后的完整文本与展开头文件哈希；批内任意 1 个 `.cpp` 增删改都会导致该批键失效并重编，不会误命中旧批产物。
- **`Non-cacheable` 计数升高时的定位流程**：
  1. 首先查看 `sccache --show-stats` 底部的 **`Non-cacheable reasons`** 明细表，它会按原因聚合计数：
     - 出现 `/Fp`、`/Yc`、`/Yu`：说明命中了 `PS2X_ENABLE_RUNNER_PCH=ON`，迭代构建传 `-DPS2X_ENABLE_RUNNER_PCH=OFF`（或仅忽略 `ps2EntryRunner` 的少量 PCH TU，保留 `ps2_runtime` 全量命中）。
     - 出现 `/Zi` 或 `/ZI`：说明在 `Debug`/`RelWithDebInfo` 下未生效 `CMP0141=NEW` + `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded`（`/Z7`）。
     - 出现 `multiple input files` 或未知标志：检查 CMake 是否传入了 sccache 未识别的 MSVC 参数。
  2. 若 `Non-cacheable` 原因是源码触发（如 `__DATE__`、`__TIME__`、`__TIMESTAMP__` 时间宏，或绝对路径宏 `__FILE__` 导致跨目录未命中），开启服务端 Debug 日志精准抓取 `CannotCache(...)`：
     ```ps1
     sccache --stop-server
     $env:SCCACHE_LOG = "debug"
     $env:SCCACHE_ERROR_LOG = "C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\sccache_debug.log"
     sccache --start-server
     # 运行一次构建后检索：
     Select-String -Path $env:SCCACHE_ERROR_LOG -Pattern "CannotCache|non-cacheable"
     ```
  3. 若需跨不同目录（如多分支 worktree）共享命中且受绝对路径影响，可设置 `$env:SCCACHE_BASEDIRS_GIT_ROOT = "true"` 将源码绝对路径归一化为相对仓库根路径。

---

### 4. 风险与回退口径

- **CMake / 脚本级一键回退（`cl.exe` 直连）**：
  - 方案 A：传 `-DPS2X_ENABLE_SCCACHE=OFF`（或在 `dev_build_ninja.ps1` 中加 `-Reconfigure -DisableSccache`），立即清空 `CMAKE_C/CXX_COMPILER_LAUNCHER` 回到 `cl.exe` 直连；或直接切回未改动的 `dx11_work\baseline_build`（VS 工程）。
  - 方案 C：设置 `$env:PS2X_DISABLE_SCCACHE = "1"`，或去掉 MSBuild `/p:CLToolExe=...` 参数。
- **缓存异常 / 命中率骤降处置（严格遵守不删本地缓存文件）**：
  1. **只清统计计数器**：执行 `sccache --zero-stats` 重新开始采样，不删除本地缓存目录。
  2. **守护进程无响应或卡死**：执行 `sccache --stop-server; sccache --start-server` 重启后台服务，已有磁盘缓存完好保留。
  3. **怀疑某条缓存项异常需要隔离验证**：不删除原缓存目录，而是临时设置 `$env:SCCACHE_DIR = "$env:TEMP\sccache_probe"` + 重启服务，在干净隔离目录复现对比；定位完毕后清除该环境变量并重启服务即可无缝回到主缓存目录。
WebChannel 会话已建立并关闭 (SID=J8qaU7...v4qw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_9594d48085e4692a requestId=r_7aa26283e891a931 responseId=rc_109aa45eda0cd56e
生成遥测: 出 4.8K tok · 解码 122.5 t/s (峰值 210) · 端到端 81.8 t/s · 首字 12.2s · 总 58.2s

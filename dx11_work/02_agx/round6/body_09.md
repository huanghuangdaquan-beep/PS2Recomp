# Q9（R6-D12）真机移植：IsoDisc 光盘层对接 CD stub + config 桩表注册

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 阻断现状（`dx11_work/03_impl/round5_sccache_report.md` §7.1、`round5_elf_recon.md`）：三后端各 70s 超时，卡入口 `DirectJump 0x100134→0x100134`（`[guest-branch:missing-target]`，本地无静态重编译函数表 + 无 IsoDisc 光盘层），未出帧、无 ISO 读盘。参考 fork 从 `config_scaj201.toml` 注册 202 桩 + 内置 IsoDisc；本地 clean 树未见 `.toml` 桩表文件，也未见 `PS2X_VM_CONFIG_PATH`/`PS2X_STUB_CONFIG` 环境变量引用。
- 光盘层现状：`ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp` 实现 `sceCdRead` 等桩查表/时序状态（`tryRead` 按 a0/a1/a2 等参数组合回退）；`CD.h` 列出现有 CD 桩签名（`sceCdRead/Seek/Status/StRead/Stream/SearchFile/GetToc/...`）。**未见 IsoDisc 镜像读取层**（ISO9660 目录解析、LBN→文件偏移、扇区读）。
- 桩分发：数值 syscall 经 `ps2_syscalls::dispatchNumericSyscall`（`Syscalls/Dispatcher.cpp`）；RE 跳转目标缺失在 EE 调度/重编译函数表侧报 missing-target。
- 目标：先在模拟器路径验证桩表解析与光盘读，再上真机；不追求特定游戏可启动，禁止游戏名/特定地址特化。

## 要回答的问题（逐条先结论后完整代码/片段）

### ① IsoDisc 层在现有 CD stub 接口上的补齐面
- 现有 CD 桩（`CD.h` 全集）哪些需要接真实镜像读：read/seek/stat/目录搜索/TOC/流读/异步回调与时序；哪些保持桩时序即可。
- 设计一个最小 IsoDisc 读取层（新文件建议 `ps2xRuntime/src/lib/Kernel/Stubs/iso_disc.{h,cpp}`）：ISO9660 根目录/路径解析、LBN 与扇区大小、文件大小、读扇区到 RDRAM 的拷贝路径；与现有 `CdDebugSnapshot`（cdRoot/cdImage/leafIndexRoot/loosePathIndex）的关系；镜像来源（单文件 ISO 或 loose 目录）选择口径；失败/未挂载时回退现状桩行为。
- 异步读/seek 时序与 EE 线程同步：CD 回调/中断在现有桩模型里如何挂接，避免卡死；给出状态机与回退判据。

### ② config 桩表注册格式与既有范例
- 仓库内既有桩注册/查表范例（Dispatcher、Support.h、各 Stubs 表）的注册格式；新增 config 桩表（桩名 → 函数地址/实现/参数口径）应挂在哪一层；toml/配置文件解析在本仓库有无既有依赖可复用；env/路径开关（如 `PS2X_VM_CONFIG_PATH`）字段定义、默认值、读取落点。
- 桩表缺失条目（missing-target）的兜底：现状报 missing-target 跳过的路径，在桩表注册后如何对照；给出桩表条目结构（名/地址/签名/备注）与注册顺序。
- 真机/光盘路径不默认开：不设对应环境变量即回退现状桩；回滚方式说明。

### ③ 模拟器侧探针与验收
- 定位 missing-target 与读盘阻塞需要哪些日志/探针：分支目标查表命中/未命中、CD 命令参数与返回、扇区读 LBN/长度/错误码；探针开关默认关。
- 最小验收用例：挂载镜像→TOC/目录搜索命中→读首文件扇区→RDRAM 校验；桩表解析后 missing-target 计数变化口径；未出帧时的分层排查顺序（ELF 加载→函数表→CD 初始化→首帧）。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧桩行为零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留失败回退。

## 现状源码与侦察报告 FILE 块

<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/CD.h>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/Syscalls/Dispatcher.cpp>>>
<<<FILE:dx11_work/03_impl/round5_elf_recon.md>>>

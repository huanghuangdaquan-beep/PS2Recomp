# 续问（Q3）：上一条回复在"②6 日常迭代脚本草案 `dev_build_ninja.ps1`"处中断于 `$useSccache = (-`（脚本未完），且 ③ 量化验收口径整节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给结论与片段（不要重复）：
- 方案 A 切 Ninja（独立 `ninja_build` 目录，推荐 #1）；方案 B VS 生成器 target 级 `COMPILE_LAUNCHER` 裁决不通；方案 C VS 保留 + cl shim（次选 #2，`launch-cl.cmd` 必须补 `cl.exe` token）；三方案排序与选型判据已给。
- ②1 只构建目标 exe；②2 PCH/`/Zi`/`/FS`/`/Z7` 口径；②3 并行度与 Unity 批大小；②4 LTO/`/GL`/LTCG 门控；②5 配置项清单已起头。

请补齐以下内容，不要省略注释与完整片段：

1. **续完 ②6 `dev_build_ninja.ps1` 草案**：从被中断的 `$useSccache = ...` 继续，给完整脚本——导入 VS2022 x64 工具链环境、定位 sccache.exe、独立 build 目录 configure（`-G Ninja`、`PS2X_ENABLE_DX11/OPENGL` 口径、launcher 传入）、`cmake --build ... --target ps2EntryRunner -j4`、结束后 `sccache --show-stats` 取样；脚本标注建议落盘 `dx11_work/03_impl/dev_build_ninja.ps1`（不改现有 03_impl 文件）；不删任何既有缓存/工程。
2. **③ 量化验收口径（整节，上一条未输出）**：
   - 确认 sccache 真被调用的判据：`sccache --show-stats` 的 Compile requests / executed / hits / misses / hits rate / Non-cacheable 应出现非零值；给验收步骤（clean TU 触碰 → 首编 miss → 再触同文件应 hit 的预期计数变化）。
   - 计时口径：no-op（0 TU）、单 TU touch 重编+链接、两趟连续同 TU 对照；与现有基线 restore1 10.29s / no-op 4.08s 同口径记录（Stopwatch、exit code、日志路径）。
   - 缓存失效键可靠性：MSVC 头文件路径、编译器版本、`/D` 宏、`/arch`、Unity 批内容变化时 sccache 如何哈希；Non-cacheable 升高时怎么定位（宏/时间戳/绝对路径）。
   - 风险与回退：`PS2X_ENABLE_SCCACHE=OFF` 即不挂 launcher；缓存损坏/命中率异常时只 `--zero-stats` 清计数器、不删缓存文件的处置口径。
3. 若 ②5 配置项清单有遗漏（Ninja/Unity/PCH/LTO/sccache 相关 option 的字段定义、默认值、读取落点），一并补齐。

交付格式不变：CMake 片段标 `cmake`，脚本标 `ps1`/`c`；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点与完整片段；所有新构建开关可关（`PS2X_ENABLE_SCCACHE=OFF` 回退 cl.exe 直连）；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。

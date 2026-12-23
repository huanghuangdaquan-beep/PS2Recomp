# Q12（用户新增方向 B）EE 调度 / 翻译 / 执行热路径性能问题与修复

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 运行时调度：`ps2xRuntime/include/runtime/ee_scheduler.h`、`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`（EE 线程调度、指令发射循环、syscall/中断/异常/线程切换路径）。
- 重编译侧 R5900 翻译/发射：`ps2xRecomp/src/lib/` 下 `special_translator.cpp`（special/分支/跳转）、`mmi_translator.cpp`（MMI 整数/移位/位操作）、`fpu_translator.cpp`（COP1/FPU）、`cop0_translator.cpp`（COP0/系统控制）、`mmi_translation_helpers.cpp`（位域/常量 helper）、`function_table_emitter.cpp` / `function_emitter.cpp`（函数表与原生发射）、`instruction_translator.cpp` / `r5900_decoder.cpp`。
- 已知现状：本地 clean 树跑零售 ELF 卡 `missing-target`（无静态重编译函数表 + 无 IsoDisc）；EE 性能基线尚未在 i3-4170 存档；本问只做热路径性能与可落地优化，不追求特定游戏可启动。
- 目标硬件：i3-4170（2C4T）+ HD4400；新优化路径默认关，保留解释器/精确回退；禁止按游戏名/特定地址/特定函数表特化。

## 要回答的问题（逐条先结论后可落地补丁）

### ① EE 调度热路径
- 指出 EeScheduler 内最热路径：指令/函数分发循环、上下文保存恢复、syscall/中断/异常检查、线程切换、定时器/调度唤醒；哪些分支每指令/每函数重复检查，哪些可缓存/惰性处理。
- 给出可落地优化：循环内热点移出、分支预测友好布局、上下文延迟保存恢复、中断检查降频口径；每条标收益口径（i3-4170 采样，不预设数字）与风险（时序/中断漏判）。

### ② R5900 翻译/发射热路径
- 各 translator（special/mmi/fpu/cop0）与 emitter 内重复计算：解码字段提取、常量构造、寄存器分配、调试/校验插入；哪些可在编译期/翻译期固化，哪些发射冗余。
- 函数表/发射路径：miss 目标回填、重翻译判定、缓存键；指出可优化点与补丁落点。
- 翻译质量：分支延迟槽、链接寄存器、寄存器绕道、溢出恢复的处理是否有性能损耗或正确性隐患（列出存疑项与回退判据）。

### ③ 开关、验收与回退
- 新优化开关：env/配置字段名、默认 0、读取落点（recomp 侧/runtime 侧分别标注）；与既有调试/校验开关关系。
- 验收：优化前后指令/函数级耗时采样；行为一致性（寄存器/标志/异常路径）对照；回退到解释器/未优化翻译的判据。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 或 ps2xRecomp/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧路径零改动。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留能力探测与解释器/CPU 回退。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/include/runtime/ee_scheduler.h>>>
<<<FILE:ps2xRuntime/src/lib/Kernel/EeScheduler.cpp>>>
<<<FILE:ps2xRecomp/src/lib/special_translator.cpp>>>
<<<FILE:ps2xRecomp/src/lib/mmi_translator.cpp>>>
<<<FILE:ps2xRecomp/src/lib/fpu_translator.cpp>>>
<<<FILE:ps2xRecomp/src/lib/cop0_translator.cpp>>>
<<<FILE:ps2xRecomp/src/lib/function_table_emitter.cpp>>>

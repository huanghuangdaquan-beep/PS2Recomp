# Q3 续问（承接 c_00eb6640c677d8e6）：补全未闭合的接口与实现

上一轮回复章节①–⑤与 5 组代码补丁已覆盖，请只补全以下缺口，不要重写已有结论；新代码仍用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁，新开关默认 0，保留回退，禁止游戏名/特定地址特化。

1. **头文件与实现一致性核对**：列出 `feedback` 核心头文件（配置结构、`FeedbackEngine`/`HotBlockEntry`/`FrameTelemetrySample`/动作枚举/PGO 记录）中**已声明但尚未在核心 `.cpp` 给出实现**的方法；对每个缺口给出完整函数体实现（含 include、成员读取、错误/回退分支）。重点核对：帧采样与窗口聚合 `RecordFrameAndTick`、热点 `RecordBlockHit/RecordBlockFallback`、后台提升线程启动/停止与安全点提交、PGO 二进制 `Save/Load` 与符号排序导出、自适应动作 `ApplyAction` 与退化回退 `RevertAction`、CRC32。
2. **接线补丁补全字段/枚举**：第 5 节四处接线补丁（`ps2_runtime.cpp`、`EeScheduler.cpp`、`ps2_vu1_core.cpp`、GS DX11 `Present`）引用到的 `BlockDomain`、`FallbackReason`、`HotState` 字段（`sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget`）、`FrameTelemetrySample` 字段，逐一给出在头文件中的完整定义（类型、默认值、env 读取落点），保证补丁可直接编译。
3. **后台线程与内存上限收口**：给出后台单线程提升循环的完整骨架（唤醒条件、队列、单写者/只读共享交接、退出与 join、条目与产物内存上限常量），以及主线程安全点提交的原子指针交换口径；说明关闭开关时后台线程不启动。
4. **离线 harness 入口与断言**：给出 selfcheck harness 的可编译入口函数签名、合成 trace 数据构造（帧时间序列/热点命中序列/退化帧/损坏 PGO 字节）、四条链路的断言判据（开销 <200us、回退次数、白名单/重启项拒绝、CRC 拒绝回退）；不依赖真机或特定游戏。
5. 若上一轮已有部分实现，请在回复中明确标注「已实现，无需改动」，避免重复；末尾给一段完整的开关/env 清单（名称、默认值、读取落点、回退动作）。

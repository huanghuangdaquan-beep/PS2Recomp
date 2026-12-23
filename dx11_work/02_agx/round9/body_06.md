# Q6 · Q2 留档补丁分阶段合入 + 其他残留

## 背景与约束

目标机 i3-4170（2C4T）+ HD4400 + 12GB UMA；每阶段独立默认 0 开关；关时与现状逐项一致；失败可回退；禁止游戏名/特定地址/图元/纹理尺寸特化。

参考件（可读，不要修改）：
- round8 `dx11_work/02_agx/round8/code_q4/`（S1 地基 / S2 EE 快分派 / S3 VU1 块级 native + headless 脚手架）；
- round7 `dx11_work/02_agx/round7/code_q2/patches/q_01..q_08`（function_emitter 去逐指令 PC 回写、EeScheduler 安全点/闭合循环、VU1 core native 槽接线、selfcheck 熔断）；
- round8 `dx11_work/02_agx/round8/code_q6/`（batcher 离屏对照夹具、present helper、冷构建+sccache 采样、`PS2X_FAST_ITER` cmake）。

## 要交付的内容

### ① S1 → S2 → S3 精确合入步骤

按依赖最少的独立阶段拆分，每阶段给：改动 file:line / 完整函数体补丁 / 单独默认 0 开关名 / 关时与现状逐项一致的保证 / 必须通过的 VU 位级快照·EE 调度自检断言 / 失败回退动作。
- **S1 地基**：配置/安全点控制/全局自检与熔断骨架；无执行路径变更；先落自检断言再谈快路径。
- **S2 EE 快分派**：去直线 PC 回写 + 安全点 + 闭合循环；调度检查点非指令中间；中断/异常/COP0 变更/SMC 脏标记/强制回退立即退出交还调度器。
- **S3 VU1 块级 native**：O1→O2/O4 + 精确 UndoLog 闭环；守卫覆盖活跃管线/XGKICK/分支/E-bit/停机延迟槽；FMAC sticky/红旗/CLIP 24-bit/上下校碰撞/vi 回绕须显式复现；块描述按 VU1 下校存储真实编码计算 16KB qword 索引。
- 特别说明 S1 自检熔断地基所需最小接线；`function_emitter.cpp`（离线工具链）在本机如何单独编译验证（不依赖运行时 lib 的最小构建方式）。

### ② 残留补齐

- **V2 batcher 离屏对照夹具对接**：按现有 `gs_dx11_batcher.h` 实际类名/接口，把 round8 夹具接到真实 batcher 三绘制路径；合成序列对照基线，比对颜色/顶点/合批/回退计数；无窗口可跑。
- **D9 present helper 落地**：`gs_dx11_present_helper.{h,cpp}` 与 `GSDx11Backend::Present` 接入落点；呈现路径分流与防重复拷贝口径（staging/回拷/直传；整帧 alpha==0xFF 才直传；宽度收缩清残余列；尾部清行）。
- **release `PS2X_FAST_ITER`**：已落 round8；核对是否需增量实测补充（关 LTO/IPO、保留 /O2 /Ob2 /fp:precise、默认 OFF 不影响发布基线）；给冷构建 + sccache T0–T3 采样口径与通过/失败判据。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/include/runtime/ee_recomp_config.h>>>
<<<FILE:ps2xRuntime/include/runtime/ee_native_state.h>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_fastpath_proto.h>>>
<<<FILE:ps2xRuntime/include/runtime/recomp_selfcheck.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h>>>
<<<FILE:ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp>>>
<<<FILE:ps2xRuntime/cmake/ReleaseMode.cmake>>>
<<<FILE:dx11_work/03_impl/dev_build_ninja.ps1>>>

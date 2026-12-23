# Q6 续跑（截断续写，STREAMING 未 COMPLETED）

上一条 Neon High 回复在 S3 `ApplyVu1FmacStickyFlags` 函数中段截断（围栏 13 奇数、正文停在 `0x0F00u) !=`）。请从断点继续，**不要重发已给的核心裁决、S1 地基 FILE、S2 EE 快分派结论**。

## 续写顺序（完整函数体，围栏闭合）

1. **补完 S3 VU1 块级 Native**：接着 `ApplyVu1FmacStickyFlags` 写完 sticky/红旗位更新；`ps2_vu1_native_blocks.h` 与对应 `.cpp` 的 O1→O2/O4 快路径、精确 UndoLog 闭环、真实下校编码修复；守卫与回退口径（未覆盖指令/冲突/副作用回滚交精确解释器）。
2. **② 残留补齐**：
   - **V2 Batcher 离屏对照夹具**：`=== FILE: tests/gs_dx11_batcher_v2_offscreen_test.cpp ===` 完整文件，无窗口直连 `GSDx11BatcherV2` 三路径（直传/CLUT/UAV Instanced），验证三铁律：不跨 CLUT 合批、缺字段 key 强制保守拆批、UAV BBox 重叠拆批。
   - **D9 Present Helper**：`gs_dx11_present_helper.h/.cpp` 完整文件——防重复拷贝、`alpha==0xFF` 直传、残余列/尾行清理。
   - **FAST_ITER + Ninja/sccache 核对**：`ReleaseMode.cmake` 中 `PS2X_FAST_ITER` 默认 OFF 口径；冷构建/noop/touch/noop T0–T3 采样口径说明（实测数字已在 impl_report，本轮只给脚本/开关接线，不编加速比）。
3. **S1→S2→S3 合入顺序表**：每阶段前置条件、可回退点、自检/熔断骨架落点、禁改红线（不改精确解释器基线、新路径默认 0 开关）。

## 约束

- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；保留 CPU/手写/精确解释器回退；禁止游戏名/特定地址/图元/纹理尺寸特化；不预设加速比。
- FILE 头用 `=== FILE: <相对仓库路径> ===`；代码围栏必须成对闭合。

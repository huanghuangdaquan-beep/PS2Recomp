# Q4 · GL 余留 FAIL 修复（harness 哨兵 + PBO fbp 溯源 + 双源混合）

## 现状（round9 实跑日志见嵌入 txt，HEAD 后端为 glhw 目录）

B4 RuntimeLossNoUaf PASS；FAIL 用例：
- **B1_B2**：`diff=0xFFFFFFFF`，`readvram=(0xFFE04020 vs 0xFF112233)`（GL 侧 ReadVram 已部分回拷生效，但 Present 帧尺寸/内容不匹配，`CompareFrames` 在宽高/pixels.size 不一致时直接返回哨兵 0xFFFFFFFF）。
- **B3 MixedRtPartialHostSync**：`diff=0xFFFFFFFF`，`redPx=0x80282800`（期望红三角中心蓝/红像素未命中）。
- **B6 FlatStrip4**：`diff=0xFFFFFFFF`。
- **B5_B8 BlendAlpha**：`diff=2500 dstAlpha=0x40 fixR=200 fallback=1`；FIX>128 已走 CPU 回退，仍有 2500 像素差。
- **B7 PboFbpSwitch**：`f2_fbp=0 期望16`，`f4_fbp=0`，`hwActive=1`；跨源 fbp 源标记未命中。

## 诊断要点（先给结论，再给代码；不要臆造 PASS 数字）

1. 逐条判定：`diff=0xFFFFFFFF` 究竟是 (a) selfcheck 未等 Present 完成、(b) 读回前页未同步、(c) 读到哨兵/空帧、还是 (d) 后端 Present 帧几何/尺寸与 CPU 侧不一致。对照 HEAD `Present`/`PresentLocked`/`ReadPixels`/`ReadVram`、PBO 双槽与 `sourceFbp` 记录路径，给出每条的根因落点 file:line。
2. B7 `f2_fbp=0 期望16`：区分是 PBO 槽 fbp 没记录、还是回读错槽；按 HEAD 双槽/PBO 轮换与 sourceFbp 写入时机定位。

## 交付要求

### ① `gl_b1_b8_selfcheck.cpp` 修正版（不降断言强度）
给 `=== FILE: ps2xRuntime/tests/gl_b1_b8_selfcheck.cpp ===` 完整落位版（include 按 HEAD PRIVATE 目录 `runtime/gs/glhw/...`）：
- 修正 selfcheck 调用顺序：Submit 后显式 Flush/同步（沿用后端现有同步口径，不新增阻塞自旋），Present 前确保 GPU 写完成；ReadVram 前确保 host 回拷完成；对比前核对帧宽高与像素缓冲长度。
- 不允许把 diff==0 放宽成容差；B5/B8 保留 CPU 回退计数断言；B7 保留 sourceFbp 断言。
- 每条用例的断言口径写明（期望 diff=0；ReadVram 期望值；fallback 计数下限）。

### ② 后端局部补丁（逐条 B1/B2/B3/B6/B7）
按 HEAD `gs_gl_hw_backend.cpp`/`gs_gl_vram.cpp`/`gs_gl_state.cpp` 给完整函数体或完整替换片段：
- Present 帧几何/内容与 host VRAM 对齐；同步点补齐；PBO 双槽 fbp 溯源与回读选槽修正；Host 脏页→RT、GPU 脏页→host 的双向同步顺序修正。
- 新路径默认 0 开关（env 名+配置字段+默认值+读取落点齐全）；探测失败/能力不足回退 CPU 路径；保留手写/CPU 回退。

### ③ 双源混合在 HD4400 的支持判定
`PS2X_GL_DUAL_SRC_BLEND=1` 下：HD4400（GL 4.3，驱动 20.19.15.4531）对 `GL_ARB_blend_func_extended` / 双源混合同名是否支持？给运行时探针（扩展串 + `glGetString(GL_EXTENSIONS)` 或兼容后缀）、预期结果；不支持或着色器编译失败时判定回退 CPU 的路径与断言。说明 B5_B8 残余 2500 像素差在双源开关下是否可消除；若不能，给出保留 CPU 回退的保守口径。

### ④ 默认开条件判定
逐项说明修复后哪些具备默认开条件、哪些仍必须默认 0；开关策略与 round9 保守口径一致（新行为默认关，真机复核通过后再议默认开）。

## 嵌入源码（核对用，禁止照抄旧 ABI）

<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp>>>
<<<FILE:dx11_work/03_impl/round9q6_selfcheck_gl_b1_b8_selfcheck.txt>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>

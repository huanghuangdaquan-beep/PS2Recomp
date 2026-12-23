# Round11 Q1 · GL B1_B2 + B3：Host 读回/CLUT/CSA 与帧几何修复（增量）

## 任务事实（最新实测，勿改断言强度）

当前 `dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp`：
- **B1_B2**：`diff=65536`；ReadVram `0xFFE04020` vs 期望 `0xFF112233`（改写纹理/CLUT 后 host 回拷或 swizzle 未生效）。
- **B3**：`diff=65536`；中心红像素 `redPx=0x802828FF`（R/A 对，G/B 被错误折叠/混合）。
- 开关：`PS2X_GL_DUAL_SRC_BLEND` 等新路径默认 0；本轮目标是在默认关与显式开启两种口径下都给增量修复/归因，**不得放宽 compare 阈值或把期望值改成实测值**。

## 必须回答

1. 结合 HEAD `gs_gl_vram.cpp` 的 `ResolveRenderTargetToHost`（或同名 RT→host 解析/读回契约）、CLUT swizzle（CBP/CPSM/CSA/CSM）、CSA 偏移、host dirty 与 GPU 回读顺序，定位 B1_B2 根因（区分：未 flush/sync、ReadVram 选错槽/页、CLUT 未上传或 swizzle 错、颜色格式/通道偏移、帧尺寸不一致的 65536 哨兵）。给精确 file:line、调用时序和最小修复。
2. B3 定位：`COLCLAMP`/整数 clamp、色彩空间/alpha、blend 或 host 写覆盖顺序；说明 `0x802828FF` 中 R=255、G=B=40、A=255 的语义，是 CLAMP 折叠、错误 blend、还是 RT 未 resolve。
3. 只做**增量**：优先函数级完整替换块/精确 diff；若必须动头文件成员，给完整成员声明与初始化/重置落点；不重构无关模块，不删 round6–10 已落地逻辑。
4. 新开关/字段默认 0 时，必须与现有 CPU/旧 GL 路径逐项等价；失败回退 CPU，不触发设备丢失。若某修复属于严格修正（不依赖开关），说明为何可默认开及风险。
5. 给可直接落盘的 `tests/gl_b1_b8_selfcheck.cpp` 增量（只改调用顺序/期望相关的**真实缺陷**，不能为了 PASS 改期望值）、编译/运行命令、预期输出字段与判定；无法在当前静态材料确认的数值标「待真机实测」，不得编造 PASS 日志。

## 前情（round10 已给过的结论，需按当前工作区源码复核；若 HEAD 已变化以源码为准）

round10 曾判定：B1_B2/B3/B6 主要为 Present 显示矩形/帧尺寸不一致（`ResolvePresentationRect`、`MakePresentReq` dispfb1 口径），B1_B2 另缺 `TextureFlush()`，B3 曾怀疑 `COLCLAMP=0` 的 WRAP 折叠；B7 为跨源 PBO 弃槽/Path B fence 清理。本轮新实测仍为 65536，说明上述修复可能未合入、未生效或另有根因；请明确区分「补丁未落地/编译目标未更新」与「代码仍错」，并给落地验证步骤。

## 子代理1 审计补充（最新）

- **CPU Present 强制 alpha=255**：`gs_cpu_backend.cpp:4669-4673`（片段见嵌入 `ref_cpu_present_alpha_4640_4700.txt`）在 Present 输出前做 alpha 归一化；GL 直读 PBO/读回路径若缺少等价归一化，会产生大量像素差。请核对 GL 输出帧的 alpha 契约：是应在 Present 合成/拷贝时统一强制 255，还是按 PS2 显示模式保留 alpha；不得只在自检里把 alpha 阈值放宽。
- **B1_B2 额外嫌疑**：除 CLUT/CSA/纹理 epoch 与读回同步外，检查非零 FBP（framebuffer base page）/显示矩形/行 stride 与纹理 UV 偏移；确认测试构造的 TEX0/FBP/FBW/PSM 与 CPU 基准一致，且改写后的纹理 epoch/CLUT 上传确实失效旧缓存。
- **B3 像素语义**：`0x802828FF` 的 R=255、A=255 是正确通道值，G/B=40 是待查颜色/混合结果，**不是 R 与 B 通道错位的直接证据**；修复归因应围绕 blend/CLAMP/format 转换/host 覆盖，而非交换 RGBA 字节序。

## 嵌入源码

<<<FILE:dx11_work/02_agx/round11/ref_cpu_present_alpha_4640_4700.txt>>>

<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:dx11_work/02_agx/round10/live/reply_04_04r.md>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_05_2_3_gs_gl_vram_cpp_B7_跨源弃槽与选槽_B1_B3_.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_06_2_3_gs_gl_vram_cpp_B7_跨源弃槽与选槽_B1_B3_.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_07_2_4_gs_gl_hw_backend_cpp_ResolvePres.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q4/patches/q_08_2_5_gs_gl_shaders_cpp_B3_COLCLAMP_0_.glsl>>>

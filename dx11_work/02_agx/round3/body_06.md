# 本轮交付：GL 着色器（GLSL 430 VS/PS）与采样/混合/深度/日期路径（文件级完整代码）

承接缓冲环与状态分组。本轮产出着色器编译/缓存与 GLSL 源码（建议 `ps2xRuntime/src/lib/gs/gl/gs_gl_shaders.cpp/.h`，GLSL 内嵌为字符串；如走文件拷贝，给出 CMake 侧安排，细节在第 09 轮）。

## 必须覆盖

1. **着色器版本**：GLSL 430（GL 4.3 core 基线）；4.6/4.5 上下文向下兼容；imageStore 路径与 FBO+blit 路径分别给 PS 实现；`glTextureBarrierNV` 为可选。
2. **顶点着色器**：位置变换（PS2 坐标/XY offset）、透视校正/齐次除法口径（注意 D3D11 侧曾遗留 VS 丢弃 `invW(Q)` 的问题，GL 侧要写清 w 处理）、顶点属性布局与环缓冲绑定；深度输出口径（不得在 `DepthEnable=TRUE` 时用常数 z=0 冒充深度测试，第 E.13）。
3. **片元着色器采样**：CT32/CT24/CT16/CT16S/T8/T4 + CLUT 查表；t0/t1 绑定；直接色/调色板/RT 采样/reinterpret 四条路径；texelFetch 口径；纹理过滤（linear/nearest）。
4. **混合/Alpha/日期**：alpha 混合映射（PS2 abe 与 kind 口径）、DATE（读 RT alpha 判定）、FBMSK、FBA、PABE、DHE、COLCLAMP、FOG 的放行/回退口径；双源混合能力探测（不可用回退安全路径）；不支持的状态整批回退，不在着色器里硬凑。
5. **深度/测试**：ztst/zmask/ate/atst/afail 映射；ATE1/ATST0/AFAIL1 走深度写掩码 ZERO 一类的合理放行；未证明安全的组合保序回退。
6. **着色器编译与缓存**：编译日志、失败判粘性回退；同一状态复用 program；GLSL 保留字注意（`linear`/`pass` 类）；全局 `const` 用 `static const`；cbuffer/uniform 布局 VS/PS 一致；SM5 无 fp64 的深度插值用 double-single 口径（对照 R2-75）。
7. 被证伪项不要重做（第 E.9）：不要用 std140 UBO 替代约 35 个 glUniform 当优化；不要跨 CLUT 合批。

## 约束复述

- C++20；GLSL 内嵌字符串；不引入 glad/GLEW；不发明纯虚接口；新后端默认 OFF。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；未验证项单列「未验证 / 风险」，不编造实测结果。

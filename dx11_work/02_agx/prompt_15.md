# 取码阶段 · 批次 6 续 2：VS + PS 着色器源码

上一轮 `gs_uav_common.hlsl` 已完整（cbuffer `GsDrawCB`、`GsvIn`、ds 辅助、寻址、PSM 通道、`WriteVram16Atomic`、资源 u0/t0/t1/s0/s1 绑定）。请继续交付以下两个 HLSL 文件，代码块标注落点路径。

## 1. `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl`

- 入口 `GsvVs vsMain( VsInput vin )`（语义与 common.hlsl 中 `VsInput` 一致）；输出 `GsvIn`。
- 按 `SV_VertexID` 把图元展开为 bbox 四边形（TRIANGLESTRIP 4 顶点）：用 common 中 `g_bbox`（minX/minY/maxX/maxY）或三顶点 XY 求 bbox；NDC 映射 `1 - y/1024`；Z/颜色/纹理坐标按图元重心在 VS 阶段不做插值裁剪（交 PS 处理）。
- 若顶点走 cbuffer 数组（`g_vPos/g_vCol/g_vTex/g_vZBits[3]`），在注释里标明并与 `VsInput` 路径二选一；保持与 common.hlsl 字段名一致。
- 双单精度 Z 原样透传 `zDs`；q/s/t、uv、fog 透传。

## 2. `ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl`

- 入口 `GsvPs psMain( GsvIn pin )`；`SV_Position` 读当前像素坐标。
- 流程：
  1. scissor 裁剪（`g_scissor` x0/y0/x1/y1，越界丢弃）；
  2. 纹理取样：按 `g_texInfo.z`（纹理 PSM）与 `g_texClut`（CLUT 槽）从 `g_clutTex`/`g_texTex` 取色；4bit/8bit/16bit/24bit/32bit 解码；线性过滤仅 `mmin` 非 min 档，`FLAG_LINEAR` 选 `g_sampLinear` 否则 `g_sampPoint`；地址走 `ClampWrap`；
  3. 颜色合成：顶点色 × 纹理色；fog 按 `fogR/G/B` 与雾插值（待实测标注）；
  4. 混合：按 `g_alphaState`（A/B/C/D/FIX）与 `FLAG_ABE` 做可映射组合（Cs/Cd/0/FIX；SRC_ALPHA/INV_SRC_ALPHA/ONE/BlendFactor）；不支持组合已在 C++ 准入层回退，PS 内保留保守默认；
  5. 写回 VRAM：按帧缓冲 PSM 选 `PackPsmColor`/`UnpackPsmColor`；32-bit 直接写 `g_vram`，16-bit 走 `WriteVram16Atomic`；帧缓冲 FBMSK/ZMSK 已在准入层拦截，PS 内注释；
  6. 注释待实测风险：INV_SRC_ALPHA 偏差、ZTST 反深度、TEX1 mmin、HIGHLIGHT(tfx≥2) 归一化、深度管线缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z）。
- 不处理 DATE/ATE/AFAIL/PABE/FBA/FGE/DTHE/COLCLAMP=MASK/线/点/精灵（准入层回退）。

## 硬性约束

- SM5.0；无 fp64；无 interlock；`static const uint`；保留字不做变量名；数组 16B 步长；不要省略号/伪代码。
- 入口函数具名；资源绑定与 common.hlsl 一致；注释中文。
- 若本轮截断，结尾标注「未完成文件: <路径>」，下一轮 `-r` 续问补齐。

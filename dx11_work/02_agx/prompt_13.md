# 取码阶段 · 批次 6：HLSL 着色器源码（SM5.0，M1 UAV 路径）

请产出 DX11 后端使用的 **HLSL 着色器源码**（SM5.0，无 fp64、无 fragment interlock），代码块标注落点路径。本轮先出 HLSL；C++ 编译/管线包装下一轮追要。

## 真实 PS2 顶点/状态（来自 gs_types.h，逐字）

- `GSVertex{ float x,y; double z; uint8_t r,g,b,a; float q,s,t; uint16_t u,v; uint8_t fog; }`。
- `GSDrawState{ GSContext context; GSPrimReg prim; GSTexaReg texa; GSTexClutReg texclut; bool pabe; uint64_t scanmsk,dimx,dthe,colclamp; uint8_t fogR/G/B; uint16_t textureWidth/Height; bool linearFilter; }`。
- 后端 C++ 侧已把 `GSDrawState` 解码进 cbuffer；HLSL 只消费 cbuffer/SRV/UAV，不引用 C++ 类型。

## 必须遵守的 HLSL 移植约束（前几轮定稿，逐条落实）

1. 目标 `D3D_SHADER_MODEL_5_0`；**禁用 fp64**（Haswell FL11.0 无 DoublePrecisionFloatShaderOps）；**禁用 fragment shader interlock**（DX11 无等价物）。
2. 无 interlock 的替代：每次 `Draw(4,1)` 只画一个图元（bbox 四边形 TRIANGLESTRIP），单图元光栅化每像素至多一个 fragment，普通 32-bit 读改写天然无竞争；16-bit PSM(CT16/CT16S/Z16/Z16S) 继续 `InterlockedAnd/InterlockedOr` 原子半字 RMW（带 out 原值参数）；跨 Draw 顺序由 D3D11 单队列串行语义保证。
3. VRAM 绑定：`RWStructuredBuffer<uint> g_vram : register(u0);`；纹理 CLUT 用 SRV `register(t0)`；纹理页 SRV `register(t1)`。
4. 坐标：`gl_FragCoord` 等价 `SV_Position.xy`；`gl_VertexIndex` 等价 `SV_VertexID`；NDC = `1 - y/1024`（D3D11 视口 y 向下）；VS 输出 bbox 四边形，PS 内按 scissor/图元裁剪。
5. 浮点 Z 插值移植为 double-single（双 float，48-bit 尾数）：给出 `dsFromDoubleBits` 风格的两个 float 表示、Knuth two-sum / Dekker two-product 辅助；`zd = z0 + (z1-z0)*w1 + (z2-z0)*w2`；`zv = uint(float(zd + 0.5))`。标注【待实测】：VS 是否需齐次除法、整数 Z 比较口径、深度管线缺口（上游 VS z=0.0 / PS 不写 SV_Depth / DepthEnable=FALSE/ALWAYS）。
6. cbuffer 对齐：数组元素按 16B 步长；禁止 `uint g_mask[16]` 这类非 16B 布局，改 `uint4 g_mask[4]`。
7. 保留字：`linear`、`pass` 不得做变量名；全局 `const uint` 必须 `static const uint`；不要写构造式数组初始化；字符串字面量不要超过 24KB。
8. 未支持的状态（DATE/ATE/AFAIL 非 KEEP/PABE/FBA/FGE/DTHE/COLCLAMP=MASK/FBMSK/ZMSK=0/双源能力缺失/线/点/精灵）已在 C++ 准入谓词层回退 CPU，HLSL 内不需要再处理这些组合；注释标明。

## 交付文件（建议落点 `ps2xRuntime/src/lib/gs/dx11/shaders/`）

1. **`gs_uav_common.hlsl`**：cbuffer（帧缓冲/深度/ scissor / 纹理 / 混合/测试解码后的标量与 `uint4` 掩码）、共享结构体 `GsvIn`（VS→PS：裁剪后位置、颜色 RGBA、纹理坐标 uv/st/q、雾值、双单精度 Z）、共享辅助函数（ds 加减、clamp/wrap 地址、PSM 位读写）。
2. **`gs_uav_vs.hlsl`**：VS 接收后端环缓冲的逐顶点输入（位置 float2、颜色 float4、纹理坐标 float2、q/s/t、16-bit uv、雾、双单精度 Z 两个 float），按 bbox 四边形展开 `SV_VertexID`，输出 `GsvIn`。
3. **`gs_uav_ps.hlsl`**：PS 完成 scissor 裁剪、纹理取样（CLUT/4bit/8bit/16bit/24bit/32bit 按 PSM 解码；线性过滤仅 mmin 非 min 档）、混合（可映射的 Cs/Cd/0/FIX 组合）、帧缓冲与 16-bit 原子 RMW 写回 `g_vram`；按帧缓冲 PSM 选 32-bit/16-bit 通道布局；注释待实测风险（INV_SRC_ALPHA 偏差、ZTST 反深度、TEX1 mmin、HIGHLIGHT 归一化、深度管线缺口）。
4. 另给一个 `README` 注释块：每个文件入口函数名、target profile、资源绑定表（u0/t0/t1/b0）、C++ 侧输入布局必须匹配的语义与格式。

## 硬性约束

- 完整 HLSL，不要省略号/伪代码；入口函数具名；注释中文说明。
- 不引用本项目不存在的上游符号；不改 `GSRasterBackend` 签名。
- 若本轮截断，结尾标注「未完成文件: <路径>」，下一轮 `-r` 续问补齐。

# 取码阶段 · 批次 6 续 1：只补完 `gs_uav_common.hlsl`

上一轮 HLSL 在 `GsDrawCB` cbuffer 开头截断。本轮**只交付 `gs_uav_common.hlsl` 一个文件**的完整内容（不要先写 README、不要先写 VS/PS），按下面顺序写满，便于拼接。

## 必须包含

1. 已给的 PSM 常量（保留）：`PSM_CT32/CT24/CT16/CT16S/T8/T4/Z32/Z24/Z16/Z16S`。
2. `cbuffer GsDrawCB : register(b0)`，字段按 16B 对齐，覆盖：
   - `uint4 g_fbInfo`（x=fbp 块号、y=fbw、z=fbPsm、w=fbmsk）；
   - `uint4 g_zInfo`（x=zbp、y=zPsm、z=ztst 0..3、w=zmask）；
   - `uint4 g_scissor`（x0,y0,x1,y1）；
   - `uint4 g_texInfo`（x=tbp0 字节、y=tex0.tbw、z=tex0.psm、w=tex0.tfx；另 `uint4 g_texSize`：textureWidth/Height/tex0.tw/tex0.th；`uint4 g_texClut`：cbp/cpsm/cou/csa）；
   - `uint4 g_alphaState`（A/B/C/D 选择子、FIX；`uint4 g_flags`：abe/iip/tme/fge/aem/linearFilter 等打包位）；
   - 掩码数组用 `uint4 g_mask[4]`（16B 步长，禁止 `uint g_mask[16]`）。
3. 共享结构 `GsvIn`：`float4 position; float4 color; float2 tex; float q; float2 uv; float fog; float2 zDs;`（双单精度 Z 拆两个 float）。
4. double-single 辅助：`dsAdd`/`dsSub`/`dsMul`（Knuth two-sum、Dekker two-product 双 float 表示）；`dsFromDoubles` 风格入口；注释 48-bit 尾数与待实测风险。
5. 地址辅助：`ClampWrap`（wms/wmt 0 REPEAT/1 CLAMP/2 REGION_CLAMP/3 REGION_REPEAT，MINU/MAXU/MINV/MAXV）；PSM 通道布局辅助（32-bit/16-bit 选择、R/G/B/A 掩码位）。
6. 资源绑定声明：`RWStructuredBuffer<uint> g_vram : register(u0);`、`Texture2D g_clutTex : register(t0);`、`Texture2D g_texTex : register(t1);`（采样器由 C++ 侧 `D3D11_SAMPLER_DESC` 绑定，HLSL 用 `SamplerState` 显式声明线性/最近各一个）。

## 硬性约束

- SM5.0；无 fp64；无 interlock；`static const uint`；保留字 `linear/pass` 不做变量名；不写构造式数组初始化；数组 16B 步长。
- 完整 HLSL，不要省略号/伪代码；入口/辅助函数具名；注释中文。
- 若本轮截断，结尾标注「未完成: <符号>」，下一轮 `-r` 续问补齐。

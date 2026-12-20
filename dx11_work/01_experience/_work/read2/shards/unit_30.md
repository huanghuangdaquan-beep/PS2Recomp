START	unit_30	2026-12-20 18:37:08
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	182827-189271	ok	源码节 ps2_vk_shaders.inc（标题行在 182826）：区间内为元数据(182828)+cpp 围栏(182830)+顶点 SPIR-V 数组 kVertSpv[450](182832-182890)+片元数组 kFragSpv[84209] 起始(182891 起)；frag 数组在本分片区间内未闭合，收尾由下一分片承接
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/gs/vk/ps2_vk_shaders.inc	182827-189271	把 gs_draw.vert/gs_draw.frag 离线编译为 SPIR-V 并以 uint32_t 静态数组内嵌（kVertSpv[450]、kFragSpv[84209]），供 Vulkan GS 后端直接加载，禁止手改
FINDING	着色器由 gs_draw.vert/gs_draw.frag 经 glslc 离线编译为 SPIR-V（头魔数 0x07230203、版本字 0x00010500 即 SPIR-V 1.5），以 uint32_t 数组内嵌头文件；注释指向 docs/VULKAN_PLAN.md 并标注 do not edit	档案 182831-182832（ps2_vk_shaders.inc）
FINDING	顶点 SPIR-V kVertSpv[450] 仅 450 个 uint32，入口名 main，导入 GLSL.std.450 扩展(0x4c534c47/0x6474732e/0x3035342e)，OpDecorate 含 BuiltIn Position/VertexIndex 与 Location 装饰	档案 182833-182890
FINDING	片元 SPIR-V kFragSpv[84209] 体积约顶点 187 倍；模块内含多个 Fragment 入口(OpEntryPoint 0x000900fb)与多种 ExecutionMode(0x000700f5/0x000b00f5/0x001900f5/0x001d00fb)，并导入 SPV_EXT_fragment_shader_interlock 扩展(字符串解码自 182893-182894)，用于有序片元/光栅化操作	档案 182893-182894、182907-182911
FINDING	片元常量区含大批立即数：浮点 1.0(3f800000)、0.5(3f000000)、≈0.15(322bcc77)、16.0(41800000)，颜色/位掩码 ffff00ff、ff000000、0x000fffff、0x00ffffff、0x00010000 等，对应雾混合、alpha 分类、PS2 颜色格式转换与边函数逻辑	档案 182920-182958
FINDING	描述符布局由 OpDecorate DescriptorSet/Binding(0x00040048/0x00050048) 描述，片元阶段绑定采样器/纹理与 UBO；本分片区间内未出现 kFragSpv 数组的闭合 `};`	档案 182898-182911、189271
FINDING	整源元数据：10589 行 / 1069013 字节，SHA256 5f1eba91a018fc539eec3b08db31baa865716f4ae04eb982fefadfa958aaf30c；本分片区间实测 6445 行 / 643902 字节(UTF-8 含换行)，与规范口径一致	档案 182828
SUMMARY	unit_30	range=182827-189271	bytes=643902/643902	entries=8	unfinished=0	note=kFragSpv 数组跨片未闭合，收尾在下一分片

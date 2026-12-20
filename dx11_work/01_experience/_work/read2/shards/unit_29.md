START	unit_29	2026-12-20
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	182416-182826	ok	第3篇源码区单节：ps2_vk_present_shader.inc，整段为预编译 SPIR-V 二进制十六进制转储（kPresentCompSpv 数组），从 gs_present.comp 经 glslc 生成，末尾为下一源码节 ps2_vk_shaders.inc 的标题行
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/gs/vk/ps2_vk_present_shader.inc	182415-182824	内嵌 Vulkan present 计算着色器 SPIR-V 字节码静态数组 kPresentCompSpv[3205]，供 gs/vk 后端 present 阶段直接加载，注释标注 generated from gs_present.comp by glslc (PERF-PG); do not edit
FINDING	present 着色器以预编译 SPIR-V 数组形式静态内嵌，运行时不依赖驱动即时编译该 present 计算着色器；数组名 kPresentCompSpv[3205]，来源 gs_present.comp，经 glslc 编译（PERF-PG 标记），文件头注明 do not edit	zhz3项目完整技术档案.md:182419-182421
FINDING	该节元信息：404 行 / 40585 字节，SHA256 8a4300a31428a601e9927a0bf3c619f6134b32d690b0638d3b1f0280917f797d	zhz3项目完整技术档案.md:182417
FINDING	SPIR-V 头魔数 0x07230203、版本字 0x00010600、生成器 0x000d000b、bound 0x00000588，入口名 main(0x6e69616d)；着色器内出现 0x0000ffff、0x00000800、0x000fffff、0x00020000、0x00040000、0x00001000、0x003ffffe 等视口/尺寸/掩码常量	zhz3项目完整技术档案.md:182422-182465
FINDING	着色器末尾混合逻辑含不透明 alpha 常量 0xff000000 与坐标/偏移 0x00000280；多次按通道（d5/d9/de/e3/b3/57/59/f6/68/6c 等）拆分重组向量	zhz3项目完整技术档案.md:182489,182558-182581,182687-182693
FINDING	紧邻边界的下一节源码为 ps2_vk_shaders.inc：10589 行 / 1069013 字节，SHA256 5f1eba91a018fc539eec3b08db31baa865716f4ae04eb982fefadfa958aaf30c，属于同目录 gs/vk 的着色器总集合文件	zhz3项目完整技术档案.md:182826-182828
SUMMARY	unit_29	40385/40385	1

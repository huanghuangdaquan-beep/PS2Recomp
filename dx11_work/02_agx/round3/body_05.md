# 本轮交付：GL 合批顶点/常量环与状态分组（文件级完整代码）

承接 VRAM 子系统。本轮产出合批缓冲环与状态键子系统完整源码（建议 `ps2xRuntime/src/lib/gs/gl/gs_gl_ring.cpp/.h`、`gs_gl_state.cpp/.h`）。

## 必须覆盖

1. **缓冲累积方式**：顶点与常量累积进一块可增长 VBO；优先 `glBufferStorage` + persistent coherent map（GL4.4，探测不可用退回 `BufferSubData`/`MapBufferRange` 回绕 orphan）；环规格与安全边界（对照 R2-32 / 第 E.7）：buffer 范围、对齐（对齐量为 2 的幂；顶点结构 16B 对齐，不要拿 `sizeof(Vertex)=40` 当 alignment）、回绕、GPU 未完成读取覆盖、`WRITE_NO_OVERWRITE` 语义、设备丢失/失败路径。
2. **环溢出安全**：环溢出必须返回显式溢出状态，不得回绕越界（旧代码重置 offset 后拷贝越过映射末尾曾致堆损坏）；绘制路径溢出到自己的 spill VBO，shuffle 路径到 shuffle VBO。
3. **状态键完整**（第 E.2）：键内纳入 fbp/fbw/fpsm、scissor、zbp/zpsm、zte/ztst/zmask、ate/atst/afail、abe/alphaKind、csel/asel/bsel/dsel/fix、fge/colclamp/dthe/fbmsk/date/pabe/fba、纹理配置（含 CLUT slot/失效序号）；任一变化先 flush 再开新批；不支持就整批回退安全路径，不在一个 Draw 里塞两套 OM 状态。
4. **合批粒度**：硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批（第 E.3）；仅软路径保留冲突拆批；连续同态段合并为批量顶点/实例化 Draw；bbox 覆盖像素按 scissor 掩码正确剔除。目标 avgBatch 1.044 → 15~50+（设计目标，不写实测数字）。
5. **状态去重只做参数级**（第 E.8）：UseProgram/BindVAO/BindBuffer 与 prelude（Viewport/Scissor/CULL）参数没变才跳过重复调用；不要做"整条管线状态缓存 + 跳过 setter"。
6. **批次边界触发**：状态切换、VRAM 影响（FBP/ZBP/CLUT/纹理）、环将满、flush 命令、Present 边界；边界处的排空与上传顺序要写清。
7. 诊断计数（默认关）：批次数、合并图元数、溢出次数、回退批次数；热路径只读 bool。

## 约束复述

- C++20；不引入 glad/GLEW；不发明纯虚接口；新后端默认 OFF；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；未验证项单列「未验证 / 风险」，不编造实测结果。

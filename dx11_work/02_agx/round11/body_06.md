# Round11b Q6 · GL 残留四项精确修复（真实数字已附，不改断言）

## 最新实测（`round11_impl_report.md` §11.2；`PS2X_GL_PRESENT_KEEP_ALPHA=0` 默认归一化）

- **B1_B2**：65536→**10560**；`readvram=0xFFE04020 vs 期望 0xFF112233`；首个 RGB 差异 `(128,0) CPU(33,22,11) GL(0,0,0)`。怀疑非零 FBP/UV 页地址、纹理/CLUT epoch 失效、host VRAM 写回/读回时序（PBO 槽、fence、脏页、CLUT 上传）。
- **B3**：65536→**82**；`redPx=0x802828FF` 已正确（R=255、A=255）；残差多为边缘 **1 LSB**，如 `(151,141) CPU FE / GL FF`。怀疑局部 host 同步、RT 解析、UNORM/整数舍入或边缘 coverage。
- **B6**：98304→**1830**；首差 `(79,20) CPU(FF,0,0) GL(0,FF,0)`，呈 R/G 通道或 UV/页偏移、平条带 4 几何/RT 初始化/行 stride 差异；不是纯 alpha。
- **B5_B8**：仍 **2500 且 fallback=1**；`dstAlpha=0x40 fixR=200`。能力确认：`GL_MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`，`PS2X_GL_DUAL_SRC_BLEND=1` 也仍走 CPU 兜底。必须在 GL 后端/混合 shader/状态与 CPU 整数 ABE 参考之间对齐：负差值符号、整数右移/舍入/截断、饱和、Alpha 通道保留、`dstAlpha` 与 `fixR` 计算；若硬件定点不可精确表达，要明确可验证的 CPU 定点回退条件，但不得把“能力在”误当成“公式已实现”。

## 交付要求（可直接落盘的精确补丁）

1. 每个失败项先给**根因假设的证据等级**（已由日志/源码证实、待逐像素 dump 证实），再给改动；禁止只给泛化重构。
2. 优先函数级完整替换体或 unified diff；新增成员/枚举/配置字段必须给声明、初始化、env 读取、重置/失效和日志字段。默认开关与现有 `PS2X_GL_PRESENT_KEEP_ALPHA`、`PS2X_GL_DUAL_SRC_BLEND` 保持兼容；新行为默认 0 时必须与当前已落地行为一致，失败/不支持时 CPU 回退且不触发设备丢失。
3. B1_B2 需覆盖：非零 FBP 与 TEX0/TBW/CSM/CSA/CLUT 偏移、纹理/CLUT epoch 与 host dirty 失效、ReadVram/PBO 同步和页面选择；若需要新增 dump 开关，给默认关的逐像素诊断代码和输出格式（首差坐标、CPU/GL 原值、fbp/uv/epoch/fence）。
4. B3 需区分：边缘 coverage/AA、整数舍入（`(x+?)/255` 类）、颜色 clamp、RT resolve 与 host 写覆盖；不得通过放宽容差或改期望值消除 82 个差异。
5. B6 需核对 flat strip 4 顶点顺序/provoking vertex、scissor/viewport、FBH/FBP/RT 高度、PBO stride、UV 与页地址；`(79,20)` 的 R→G 错位要给出具体矩阵/偏移公式或证明它不是通道错位。
6. B5_B8 需给可验证的开关矩阵：默认、`PS2X_GL_DUAL_SRC_BLEND=1`、扩展/编译失败、定点 CPU 兜底；明确什么日志/计数才算 `fallback=0` 或允许的 `fallbackPrims>=1`。若 fixture 数值无法唯一反推公式，明确需要的最小 dump，不臆造 PASS。
7. 给自检增量（仅修真实同步/读取/几何，不改断言阈值）、编译命令、运行命令、预期数字与“待真机/逐像素复测”清单。

## 前情与当前工作区

`round11_impl_report.md` §11.2–11.3 是首轮落地实测；round11 已抽取的 `code_q1`/`code_q2` 包含 alpha、FBP、跨源 PBO、双源探针、shader 等补丁，但报告说明部分函数级补丁可能因行号漂移或未盲抄而未合入。请以当前 HEAD 嵌入源码为准，逐个标注“可直接应用/需调整/已存在/不可用”，避免重复整段重写。

## 嵌入源码

<<<FILE:dx11_work/03_impl/round11_impl_report.md>>>
<<<FILE:dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_hw_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp>>>
<<<FILE:dx11_work/02_agx/round11/code_q1/manifest_extract.txt>>>
<<<FILE:dx11_work/02_agx/round11/code_q2/manifest_extract.txt>>>

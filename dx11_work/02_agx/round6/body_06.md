# Q6（R6-D6）Batcher V2：先建对齐 48B/80B 新着色器，再按状态键修 batcher

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 本工程**未见独立 batcher 文件**（`src/lib/gs/dx11/` 下无 `*batcher*`）；合批逻辑在 `gs_dx11_backend.cpp` / `gs_dx11_eval.cpp` 内。现状 RING 顶点结构 40B（`sizeof(GsHwVertex)=40`，对齐量改 16B，见 `gs_dx11_ring.h`）。
- round5 Q4 定稿裁决（参考回执 `reply_04_04b.md`）：V2 不可原样合入，硬冲突包括——
  1. VB 48B / CB 80B 与现有着色器 56B `VsInputCpu` + 416B `GsDrawCbCpu` 失配（InputLayout 错位/全黑/崩溃）；
  2. 状态键漏 `clutSlot`、用 `clutMemoEpoch_` 代 `drawClutEpoch`，违反禁跨 CLUT 合批；
  3. 槽位冲突：现状 t0=CLUT/t1=Tex/t2=IdxTex，V2 tex_sample 用 t0=vramRead/t1=CLUT/b1=TexSampleCB，须着色器层隔离；
  4. `nullSrv` 单指针 + NumViews=4 栈越界；
  5. HLSL `tbw<2` 寻址未对齐 `pagesPerRow=max(1,...)`；
  6. 现有 UAV 软路径：STRIP/FAN/SPRITE→LIST 展开；独立三角 VB `Draw(3*N)`；实例化盒静态 IB + `DrawIndexedInstanced`。
- 合批目标（R2-29）：`avgBatch 1.044 → 15~50+`，Draw 33k → 1,000–2,000；HW_RT 路径由 ROP/Early-Z 保序，不必按 bbox 拆批。
- 状态键完整性（R2-30）：fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子/tex 配置；本轮核对当前 eval 上下文哪些能取到。
- 目标硬件：HD4400（FL11_1）；实例化 `DrawInstanced` + StartInstanceLocation 在该级 GPU/驱动的可用性与已知坑要明确。
- 依赖前提：R6-D1/D2 覆盖与颜色正确先达标；本补丁所有新路径默认关，旧 `FlushPending`/现有提交路径零改动。

## 要回答的问题（逐条先结论后完整代码，补丁可对照现有签名落地）

### ① 48B / 80B 对齐布局设计
- 两种对齐布局分别容纳哪些顶点/实例字段？与现有 40B `GsHwVertex`、56B `VsInputCpu`、416B `GsDrawCbCpu` 如何映射？给出字段表（类型/偏移/对齐/用途）。
- 新建 v2 VS/PS（HLSL 完整文件）：顶点输入布局、常量缓冲布局、SRV/UAV 槽位分配（与现状 t0/t1/t2 隔离，避免 R2-34 槽位冲突）；v2 着色器与现有着色器共存，按开关分派。
- 若 48B/80B 在 FL11_1 上有布局限制，说明退回复用现状 56B/416B 布局的判据与做法。

### ② 状态键（BatchKey）全集与取值落点
- 按 R2-30 列全状态键清单：fbp/fbw/psm/scissor(xyoffset)/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子(ta0/ta1/aem)/tex 配置(tbp0/tbw/psm/tw/th/tcc/tfx/clut 槽位/clutEpoch)；逐项标注在当前 eval/backend 结构里的取值来源与类型。
- 给出 BatchKey 结构（位打包/比较哈希）、相等判定、哈希函数完整实现；`clutSlot`/`drawClutEpoch` 必须入键，杜绝跨 CLUT 误合批；key 缺字段时保守拆批。
- 同态批拆分：状态变化、CLUT 切换、纹理页切换、bbox 冲突时的拆批规则；tile 位图或现状全对 bbox 的取舍。

### ③ batcher 槽位分配与提交路径
- V2 后端成员挂载点（`gs_dx11_backend.h/.cpp`）：batcher 对象、VB/IB/CB、实例化静态 IB；开关 `useBatcherV2` / `useBatcherV2SpriteIb` / `useBatcherV2UavInst` 默认 0。
- UAV 软路径三条提交方式的完整落点：STRIP/FAN/SPRITE→LIST 展开、独立三角 VB `Draw(3*N)`、实例化盒静态 IB + `DrawIndexedInstanced`（StartInstanceLocation 用法）；冲突拆批兜底。
- FL11_1/HD4400 实例化可用性核对：`DrawInstanced`/`DrawIndexedInstanced`/`StartInstanceLocation` 是否支持；不支持时回退到非实例化路径的判据。

### ④ 与既有修复的兼容（不得回退）
- 显式保留并接入：R6-1 单位换算、Q1 设备丢失处理、Q2 CLUT 校验与 `InvalidateVramCache`、`nullSrvs[4]={}` 栈越界修复、`tbw<2` 页宽对齐。
- 新 config 字段定义、env 名、默认值、读取落点（`gs_dx11_config.cpp`/`.h`）；开关=0 走旧提交路径，旧行为零改动。

### ⑤ 验收与风险
- 验收口径：avgBatch/Draw 次数目标区间（15~50+、1k–2k）为待实测，不预设数字；跨 CLUT 不误合批、状态键不全时拆批、HD4400 无 TDR/DeviceLost；WARP + HD4400 双端退出码 0。
- 风险：布局/槽位错位致 SLOTID 恒 0；状态键不全致整批颜色/混合串扰；实例化在弱驱动回退。列出回退判据。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`hlsl`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关。
- 禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化；保留能力探测与旧路径回退。

## 现状源码与参考回执 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_ring.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:dx11_work/02_agx/round5/live/reply_04_04b.md>>>

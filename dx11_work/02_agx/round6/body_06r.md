# 续问（Q6）：上一条回复在"① 新建 V2 着色器完整文件"的 `gs_v2_common.hlsl` 内 `V2Addr32Swizzle(...)` 函数签名处中断（HLSL 未完），②③④⑤ 节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- 总裁决；① 48B 顶点布局 `GSDx11BatchVertexV2`、80B 批常量 `GSDx11BatchCbV2` + 64B 纹理常量 `GSDx11TexSampleCbV2`、SRV/UAV 槽位隔离表、FL11_1/HD4400 布局限制与退回 56B/416B 判据；V2 着色器 `gs_v2_common.hlsl` 起头（线性占位地址函数已给，32 位 swizzle 函数未完）。

请补齐以下内容，不省略 include/成员/常量/注释：

1. **续完 V2 着色器**：从 `V2Addr32Swizzle` 继续，给完整 `gs_v2_common.hlsl`，并补齐 V2 VS / PS 完整文件（`=== FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_v2_vs.hlsl ===`、`gs_v2_ps.hlsl` 或标明落点）；顶点输入布局、CB 绑定、槽位分配与 ① 隔离表一致；与现有着色器共存，按开关分派。
2. **② 状态键 BatchKey 全集**：按 R2-30 列全（fbp/fbw/psm/scissor/zbp/zpsm/ztst/zmask/ate/atst/abe/alpha 选择子 ta0/ta1/aem/tex 配置 tbp0/tbw/psm/tw/th/tcc/tfx/clutSlot/drawClutEpoch）；逐项标注当前 eval/backend 取值来源与类型；BatchKey 结构（位打包/哈希/相等判定）完整实现；`clutSlot`/`drawClutEpoch` 必须入键，杜绝跨 CLUT 误合批；key 缺字段保守拆批；同态批拆分规则（状态/CLUT/纹理页/bbox 冲突）。
3. **③ batcher 槽位分配与提交路径**：V2 后端成员挂载点（`gs_dx11_backend.h/.cpp`）；VB/IB/CB、实例化静态 IB；开关 `useBatcherV2`/`useBatcherV2SpriteIb`/`useBatcherV2UavInst` 默认 0；UAV 软路径三条提交（STRIP/FAN/SPRITE→LIST 展开、独立三角 VB `Draw(3*N)`、实例化盒静态 IB + `DrawIndexedInstanced` 含 StartInstanceLocation）；冲突拆批兜底；FL11_1/HD4400 实例化可用性核对与不支持时回退判据。
4. **④ 既有修复兼容**：显式保留接入 R6-1 单位换算、Q1 设备丢失、Q2 CLUT 校验与 `InvalidateVramCache`、`nullSrvs[4]={}` 栈越界修复、`tbw<2` 页宽对齐；新 config 字段定义、env 名、默认值、读取落点（`gs_dx11_config.cpp`/`.h`）；开关=0 走旧提交路径，旧行为零改动。
5. **⑤ 验收与风险**：avgBatch/Draw 次数目标区间为待实测不预设数字；跨 CLUT 不误合批、状态键不全拆批、HD4400 无 TDR/DeviceLost；WARP+HD4400 双端退出码 0；布局/槽位错位致 SLOTID 恒 0、状态键不全串扰、实例化弱驱动回退等风险与回退判据。

交付格式不变：完整文件 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`hlsl`）；函数级补丁标明落点与完整函数体；新路径默认关；禁止游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化。请一次性输出到结束，不要中途停止。

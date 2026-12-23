# Q2 续问（承接 c_540d0cbbe02e8b2e）：补全 CT32 槽位与 Z32 深度写完整补丁

上一轮已给出裁决（独立 `GSDx11NonIndexedTex` 类、t1 槽位互斥、键/容量口径、HD4400 深度格式可行性），但在深度槽类头文件处被截断，围栏未闭合。请按裁决把剩余补丁全部补全，不要重写已给结论；新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁（标明落点文件/函数/插入替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。

1. **`GSDx11NonIndexedTex` 完整实现**：类声明（键/条目/comptr 纹理+SRV/allocW/allocH/lastUseSeq/coveredPages/uploadedEpoch/scratchRgba8_/容量与字节上限）+ 完整方法体（Initialize/Shutdown/Reset、`EnsureNonIndexedSrv` 解码上传、尺寸变化/失效/淘汰、RTT 别名相交先 Pull、槽满 LRU 淘汰、失败粘性回退）；解码复用 `GSMem::ReadCT32/ReadCT24/ReadCT16/ReadCT16S`。
2. **后端绑定接线**：`BindAndDrawBatch`/`BindAndDrawGroup`/`FlushBatcherV2Locked` 在 `enableTexMirrorLayout=1` 非索引路径绑 t1（t0/t2=nullptr），索引路径绑 t0+t2（t1=nullptr）互斥；关开关时不创建/不上传/不绑定，与基线逐项一致。
3. **HLSL 核对**：`gs_uav_common.hlsl`/`gs_uav_ps.hlsl` 的 t1 `Texture2D` R8G8B8A8 Load 与 Alpha 实时展开（ta0/ta1/aem），给出需要的完整着色器段或确认现状无需改。
4. **I_Z32/Z24 DX 深度写最小路径**：深度槽类完整声明与实现（按 ZBP 归属、格式探测 R32/R24G8 TYPELESS、DSV/SRV 创建绑定、zte/ztst/zmask/date/datm 映射、MarkSlotDirty/ClearSlot/ReadbackAllDirtyToHostVram/InvalidateAll、回拷经 GSMem::WriteZ24/WriteZ32）；与现有 `GetDepthState`/`OMSetDepthStencilState` 接线；能力不足/失败粘性回退 CPU。
5. **开关与验收**：`PS2X_DX11_TEX_MIRROR_LAYOUT`/`PS2X_DX11_Z32_DEPTH`（默认 0）字段定义、env 名、读取落点；离屏 compare 用例：开时 B_Textured_CT32 `colorDiff→0`（diff=0/65536），关时与基线一致；深度用例（Z 写/Z 测通过/拒绝/zmask 关写/回拷一致）。
6. 若上一轮已有部分实现，标注「已实现，无需改动」避免重复；末尾给完整开关/env 清单（名称、默认值、读取落点、回退动作）。

约束不变：目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定地址/图元/纹理尺寸特化；保留 CPU/基线回退与能力探测。

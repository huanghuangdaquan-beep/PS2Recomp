# Q5 · R6-D2 CT32/CT24/CT16 非索引解码槽位 + I_Z32 DX 深度写（按 HEAD 现有接口适配）

## 背景与约束

目标机 i3-4170（2C4T）+ HD4400 + 12GB UMA；新路径默认关；能力不足粘性回退 CPU；保留 CPU/手写回退；禁止游戏名/特定地址/图元/纹理尺寸特化。

**明确不用 HEAD 不存在的类型**：不引入 `GSDx11PageSet` / `gs_dx11_pages.h`。按 HEAD 现有 `gs_dx11_clut_state`（或 `gs_dx11_vram` 页/epoch/`GSDx11TexCache` 等实际类型）设计最小自包含解码 Texture2D+SRV 槽位。参考件（可读，不要修改）：round8 `dx11_work/02_agx/round8/code_q2/`（`gs_dx11_non_indexed_tex.{h,cpp}`、`gs_dx11_depth_target.{h,cpp}`、eval/后端接线/离屏 compare 用例）。

## 要交付的内容

### ① 非索引纹理解码槽位（CT32/CT24/CT16/CT16S）

- 独立最小自包含类（不复用 CLUT 槽）：hostVram 经对应解码 swizzle 为行优先 R8G8B8A8_UNORM；16 槽上限 + LRU 淘汰；尺寸变化失效；大槽复用走 `UpdateSubresource` 子矩形上传；键不含 ta0/ta1/aem/clutEpoch；资源/格式失败仅粘性关闭本模块回退基线/CPU，不触发整卡 OnDeviceLost。
- 创建/尺寸变化/失效/flush/槽满淘汰/PS 采样绑定完整函数体补丁；与现有 eval 准入、后端 SRV 解析路径接线。
- 验收：`PS2X_DX11_TEX_MIRROR_LAYOUT=1` 下 `B_Textured_CT32` colorDiff→0；默认关与基线逐项一致。

### ② I_Z32 / Z24 DX 深度写最小路径

- `enableZ32Depth` 门已落（`gs_dx11_config.h/.cpp`）：补能力探测（R24G8_TYPELESS / R32_TYPELESS）、DSV+SRV 复用、LRU 深度槽；Z24↔D24 1:1 精确映射；Z32 在 D32_FLOAT 超 24 位尾数有损时，M1 UAV 路径用精确 32 位整数 Z，DSV 路径默认仅承接 Z24（反深度归一化未完成前仅 ALWAYS）。
- `zte/ztst/zmask/date/datm` 接口对齐；失败粘性回退 CPU；给自检断言与开关。

### ③ 离屏 compare 夹具

- 无窗口可跑：构造合成图元序列（solid/textured/ABE、不同 FBP/CLUT/纹理状态），同帧走基线与新路径，比对颜色/深度/合批/回退计数；预期 diff=0/65536 口径；打印 PASS/FAIL 与 hash。

## 嵌入源码（核对用，禁止照抄）

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>

# Q2 · R6-D2 CT32 非索引纹理解码槽位 + I_Z32 深度写（DX11）

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。新路径默认关，旧基线逐项一致；禁止游戏名/特定地址/图元/纹理尺寸特化。

### 现状缺口（round6 已核对）
- **CT32 非索引纹理**：R6-D2 只落了 PS Load 分支 + CB bit8（`PS2X_DX11_TEX_MIRROR_LAYOUT`）；当 `enableTexMirrorLayout=1` 时，B_Textured_CT32 场景 `colorDiff=800`——缺 R8G8B8A8_UNORM 解码 Texture2D + SRV 槽位的完整生命周期（创建/尺寸变化/失效/flush/槽满淘汰/PS 采样绑定）。round6 补丁只给了解码函数 `DecodeNonIndexedTextureToRgba8`/`UploadDecodedNonIndexedTexture`（见参考件），未接槽位管理与后端绑定。
- **I_Z32 深度**：当前 Z32/Z24 走 CPU 回退，未走 DX 深度写；`enableSwizzleZ32` 仅影响地址 swizzle 占位口径。需要给 DX 深度写最小路径 + 开关 + 验收口径。

### 现有可复用结构
- `GSDx11ClutState`：512×clutSlots R32_UINT CLUT 纹理 + R8_UINT 索引纹理缓存（`IdxTexKey`/`IdxTexEntry`/`kIdxCacheCapacity=16`，LRU `lastUseSeq` 淘汰），可作为非索引解码槽位的参照范式。
- `GSDx11Vram`：gpuBuf/srv/uav + 只读纹理镜像 texBuf_/texSrv_；脏页/回读槽/在途页集 `InFlightPages()`；镜像失效 `InvalidateTextureMirror()`。
- 后端深度路径：`OMSetDepthStencilState(GetDepthState(mapDepthFunc(ztst), !zmask))`（backend.cpp:1033/1102/1444）；PS `gs_uav_ps.hlsl`/`gs_uav_common.hlsl`。
- 自检：`dx11_compare_selfcheck.cpp`（离屏 compare，diff=0/65536 口径）。

## 要回答的问题（先结论后完整可编译补丁）

### ① CT32/CT24/CT16/CT16S 非索引解码槽位（完整生命周期）
参照 `GSDx11ClutState` 索引缓存范式，给出非索引解码纹理槽位管理（可放新 `GSDx11NonIndexedTex` 类或并入现有类，说明取舍）：
- 槽位键：`(tbp0, tbw, psm, w, h, vramWriteEpoch, ta0/ta1/aem, clutEpoch?)`；条目 `ComPtr<ID3D11Texture2D> + ComPtr<ID3D11ShaderResourceView> + allocW/allocH + lastUseSeq + coveredPages + uploadedEpoch`；容量上限与 LRU 淘汰口径（参照 16 槽，给内存上限估算）。
- 创建/复用：解码走 `GSMem::ReadCT32/ReadCT24/ReadCT16/ReadCT16S`（与 CPU Oracle 同套页/块/列查找表）生成 R8G8B8A8_UNORM 行优先缓冲；`UpdateSubresource` 子矩形上传；尺寸变化/地址别名/CLUT 或 TEXA 变化/host 写脏/`TextureFlush` 时失效重建。
- 绑定：PS 采样 t0（非索引 RGBA8 SRV）与 t1（CLUT，索引路径才用）互斥；槽满淘汰最旧条目并释放；解码/上传失败粘性回退基线（不触发整卡 OnDeviceLost）。
- 开关：`PS2X_DX11_TEX_MIRROR_LAYOUT`（默认 0；关时与基线逐项一致，槽位不创建/不上传/不绑定）；解码缓冲复用 scratch 避免热路径分配。
- 验收：开关开时 B_Textured_CT32 `colorDiff→0`（离屏 compare diff=0/65536）；关时 diff 口径与基线一致；补 CT24/CT16/CT16S 对照用例。

### ② I_Z32 / Z24 DX 深度写最小路径
- 判断 Z32/Z24 可否在 HD4400 上用 D3D11 深度纹理（`DXGI_FORMAT_R32_TYPELESS`/`D32_FLOAT` 或 `R24G8_TYPELESS`/`D24_UNORM_S8_UINT`）承接；不可行/能力不足时回退 CPU。
- 最小路径：RT 深度槽创建/按 ZBP 绑定/`zte/ztst/zmask/date/datm` 映射；深度值在 PS 输出/RT 附着的编码口径；与现有 `GetDepthState`/`OMSetDepthStencilState` 接线；深度读回（采样 RT 深度）与回拷边界。
- 开关：`PS2X_DX11_Z32_DEPTH`（默认 0）；关时走现有 CPU 回退逐项一致；给出离屏深度对照用例（Z 写/Z 测通过/拒绝/zmask 关写）。

### ③ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值、读取落点；保留 CPU/基线回退与能力探测。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化。

## 现状源码与参考件 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_clut_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:dx11_work/02_agx/round6/code_q2/patches/backend_cpp_decode_nont_indexed_texture.cpp>>>
<<<FILE:dx11_work/02_agx/round6/code_q2/patches/config_h_fields.cpp>>>
<<<FILE:dx11_work/02_agx/round6/code_q2/patches/backend_cpp_cb_flags.cpp>>>
<<<FILE:dx11_work/02_agx/round6/code_q2/patches/vram_cpp_offset_read_write.cpp>>>
<<<FILE:dx11_work/03_impl/round7_selfcheck_compare.txt>>>

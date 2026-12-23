# Q2【DX11 CLUT 采样打通】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

- 配置：`config_.enableClutSample`（`PS2X_DX11_CLUT_SAMPLE`，默认 **0**，`gs_dx11_config.cpp:144`）；`config_.clutSlots`（槽环，默认 64）。
- 准入：`gs_dx11_eval.cpp:205-207` —— `tme && !enableClutSample && IsIndexedTexPsm(psm)` 拒绝回退 CPU；非索引纹理走只读镜像 `texBuf_/texSrv_`（`CopyTextureMirror` 整块 CopyResource）。
- `LoadClut`（`gs_dx11_backend.cpp:460-487`）：备忘录按 tbp0/tbw/psm/cbp/cpsm/csm/csa/cld/cbw/cou/cov 比较 + `vramWriteEpoch_` 判同；不同才 `FlushPending()` → `PullGpu()` → `cpu_->LoadClut`；槽环 `clutSlotCursor_` 自增；**GPU CLUT 纹理上传标注【实现待定】**。
- 状态签名：`DrawStateSig` 已含 `tex0Csa/tex0Cbp/tex0Cpsm/tex0Cou/tex0Cld/tex0Csm`（:151-154）；CB `texClut[4] = cbp,cpsm,cou,csa`，`flags[1]=clutSlotCursor`（:215,227,685,697）。
- HLSL：`gs_uav_ps.hlsl` `FetchIndexedTexel`（:18-30）从 `g_texTex` 取索引，T4 低 4 位 + `csa*16`，再 `g_clutTex.Load(idx, clutRow)`；`g_clutTex : register(t0)` 目前未上传。`g_texClut.w=csa`；`cou/cov/cld/csm` 未参与查找。
- 寄存器口径（`gs_types.h`）：`GSTex0Reg{tbp0,tbw,psm,tw,th,tcc,tfx,cbp,cpsm,csm,csa,cld}`；`GSTexClutReg{cbw,cou,cov}`。
- 前一版提议（round4 抽取，未合入）：`r4code/.../gs_dx11_tex_state.h/.cpp`、`shaders/gs_dx11_tex_sample.hlsl`。

## 请给的补丁（落到当前仓库）

1. **CLUT 上传资源**：明确 256×1 还是 512×1 `R32_UINT`（哪些 lookup 场景需要 512 项：T8 256 项 vs T4 双半字节/双通道、csm 模式、16/32bit CLUT 行内复制口径）；资源类型（Buffer SRV / Texture1D）、初始大小、按 `cbw`（CLUT 宽度 16/32/64/128）与 `cou`（行内偏移）、`cov`（列偏移）/`cld`（Dither/CLUT 加载模式）取数的寻址；数据来源 hostVram 经 GSMem `PixelStorageTraits::Read`/`TargetPixelOffset` 口径解码，不要在 HLSL 重复发明 swizzle。
2. **T8/T4 索引换算**：与仓库 CPU 后端 CLUT 查找逐 bit 对齐（索引位宽、csa 行选择、csm 1/2 通道、cou/cov 偏移、cpsm CLUT 格式 16/32bit 解码、ta0/ta1/aem  TEXA 口径若涉及）；指出 HLSL 现有 `FetchIndexedTexel` 哪里与 CPU 不一致、必须改 HLSL 还是改 C++。
3. **CLUT 失效并入状态签名/纹理缓存键**：CLUT 序号（clutSlotCursor 或 epoch）进 `DrawStateSig`，避免不同 CLUT 被同态合批；CLUT 脏（HostNewer/Host→Local 传图）时的 flush 时机（LoadClut 前/TextureFlush/BeginTransfer 方向）。
4. **开关与回退**：`PS2X_DX11_CLUT_SAMPLE` 默认仍 0；关闭时 T8/T4 继续回退 CPU；资源创建失败/格式不支持时粘性回退，不抛错黑块。
5. **最小自检用例**：`smoke/` 独立 harness 设计（同一 vram、同一组 batch：CT32 纯色、CT16、T8+CLUT、T4+CLUT），分别喂 CPU 与 DX11，逐像素比较并给差异统计；说明需要哪些前置（镜像增量拷贝/纹理采样已开）与通过门槛。

## 交付格式

- 先给裁决要点（256 vs 512、Buffer vs Texture1D、哪些位口径以 CPU 为准）。
- 完整文件或函数级补丁：backend.cpp（LoadClut/签名/CB 填充/绑定）、新增/修改的 tex_state 或 vram CLUT 资源管理、HLSL 查找段、必要的 config 字段；不省略 include/常量/注释。
- 给验证方式与未验证风险（CLUT 16bit、csm=2 双通道、T4 半字节对齐、FMV 调色板切换时序）。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h>>>
<<<FILE:ps2xRuntime/include/runtime/gs/gs_types.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl>>>
<<<FILE:ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.h>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl>>>

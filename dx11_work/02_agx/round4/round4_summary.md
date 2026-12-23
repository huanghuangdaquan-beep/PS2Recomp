# round4 总结（Q1–Q7 追问取码；Q8 未触发）

- 基线：第 3 棒收口 commit `83bb8bf`；本目录 `dx11_work/02_agx/round4/`，未覆盖 round3 任何文件；未改真实 `ps2xRuntime/` 源码；未碰 `03_impl/` 既有产物；未 git commit。
- 模型核对：全部回执 `配置 Neon (pro) / 实际 Neon High`，无 Hydrogen/Flash-Lite；会话坐标见 `conversation.md`。
- 硬件口径：i3-4170（2C4T）+ HD4400（GL4.3）+ 12GB DDR3-1333 UMA（≈20.8GB/s）；所有新路径默认 OFF、保留 CPU 回退与 env kill-switch；无游戏特化。

## 一、回执与落盘清单

| 问 | 会话 / 回执坐标 | 回执文件（行/B） | 代码落盘（code/ 相对路径；标注完整/片段） |
| --- | --- | --- | --- |
| Q1 | c_c85ef1f3c44f5147 / r_3d4e9d246e435e2b / rc_42c85003f4a28ce0 | live/reply_01.md（619 行 / 35990B） | smoke/gl_selfcheck_hw.cpp（完整 334 行）；glhw/gs_gl_hw_backend.cpp（3 片段）；glhw/gs_gl_state.cpp（1 片段） |
| Q2 | c_381e115ad69f1ca0；首段 r_60608f5af613de98/rc_78a3096b96ba4a0b（截断）；续问 r_dba591216e827469/rc_96b513065132d3df | live/reply_02.md（104 行）、reply_02_02r.md（1525 行 / 61479B） | glhw/gs_gl_state.cpp（411+47 行片段）、gs_gl_device.cpp（175+95 行片段）、gs_gl_shaders.cpp（103 行）、gs_gl_vram.cpp（179+236 行片段）、gs_gl_vram.h（15 行）、gs_gl_config.h（19 行）、gs_gl_hw_backend.cpp（29 行片段） |
| Q3 | c_d8560f8d22d1c323；03b r_500cc37efaeafd1f/rc_2c250e1ff2e89a8e（截断）；03r r_7501b1ec1ef110cb/rc_aa2eefb374ba3d47；作废 c_45ea3629a803de26 | live/reply_03.md（64 行，作废）、reply_03_03b.md（762 行）、reply_03_03r.md（1069 行 / 42450B） | dx11/gs_dx11_config.h（112 行）、gs_dx11_batcher.h（408 行）、gs_dx11_batcher.cpp（163 行 + continuation 1048 行片段） |
| Q4 | c_3ed0aeba61407775；r_66f5644c12327f3d/rc_3ff2cea160cbbb1d（prose）；r_6ca9e1615296d0aa/rc_13b31cab034fa295（截断）；r_aec36480539061c5/rc_1c460bc55d0dcc66 | live/reply_04.md（102 行）、reply_04_04r.md（313 行）、reply_04_04r2.md（794 行 / 31290B） | shaders/gs_dx11_tex_sample.hlsl（294+78 行片段）、tex_state.h（172 行）、tex_state.cpp（520 行） |
| Q5 | c_d018c81baab80d42 / r_baa3ea0a88f9f668 / rc_bf5a459e76570f2f | live/reply_05.md（355 行 / 17931B） | 无 `=== FILE:` 块；prose 落点：dx11/gs_dx11_config.h（`legacyPixelDirtyPages`）、gs_dx11_pages_estimate.h（`EstimateTargetPagesPrecise` 替换） |
| Q6 | c_8d80e91c77139907 / r_2154ac1c051da52b / rc_7e711534fd224efc | live/reply_06.md（1901 行 / 82238B） | dx11/gs_dx11_vram.h（130 行）、gs_dx11_vram.cpp（634 行）、gs_dx11_backend.cpp（1058 行） |
| Q7 | c_0a0bcd3d0dd2e87a；首段 r_50667b99314c3e46/rc_928a953e48d05ad6（截断）；续问 r_6584c78f87cdca74/rc_c32c3232394eccce | live/reply_07.md（446 行）、reply_07_07r.md（48 行 / 6425B） | vu/ps2_vu1_core.cpp（113 行片段）、gs_cpu_backend.h（17 行片段）、gs_cpu_backend.cpp（265 行片段）；VIF1/两枚守卫头无补丁（预留） |

## 二、各问关键裁决与补丁位置

### Q1 GL 闭环读回失效定位
- 主因：自检 include/实例化的是老骨架 `GSGlBackend`，env 实际选中 glhw `GSGlHwBackend`；骨架准入 ztst 位提取错误（`(test>>4)&3` 读到 AREF，正确 `(test>>17)&3`），zmask 极性也反；自检 fbw=1 装不下 x=100..140；骨架 VS 未翻 Y 而 ReadPixels 翻转读取。
- 交付：直构 `GSGlHwBackend` 的双 Case 自检（PBO 路径 + 混合 Pull 路径，ReadVram 与 GSMem::ReadCT32 交叉核对）→ `code/smoke/gl_selfcheck_hw.cpp`。
- glhw 最小修正：`ReadVram/WriteVram` 漏乘 `*32u`；Present 阻塞模式 PBO 收割失败回退前漏 `PullGpuPagesToHost`；深度门禁放 GEQUAL/GREATER；CLUT 解码走 GSMem swizzle。

### Q2 glhw 正确性/性能七项
- a) xyoffset：需修正——uniform 写死 0；补 12.4 除 16 换算（可截断对齐 CPU），扣减在 NDC 前，scissor 闭区间→GL 半开 +1 夹紧；越界回退 CPU。
- b) strip/fan/SPRITE：待真机验证，默认 OFF 开关，展开为 GL_TRIANGLES 顶点流。
- c) GLSL 分级：需修正——扩展/限额探测、430 编译失败降级 330、`PS2X_GL_FORCE_GLSL330`。
- d) 深度附件：框架/默认值正确，缺深度脏页追踪、槽复用前回写、false 显式解绑。
- e) PBO+Fence：双槽轮换、非阻塞探测+阻塞兜底、回放比对强制同步、丢设备回退顺序。
- f) 纹理增量：脏页合并 BufferSubData、脏行带增量上传、R2T 屏障、TextureFlush epoch、CLUT 局部刷。
- g) 线程安全：隐藏窗口 HGLRC + 互斥（非专属线程），补跨线程检测与 MakeCurrent 失败粘性降级。

### Q3 DX11 batcher 合入
- LIST 改造：UAV 软路径 STRIP→LIST；独立三角直接 VB `Draw(3*N)`；实例化盒静态 12B R16 IB `{0,1,2,2,1,3}` + `DrawIndexedInstanced`；纯 Sprite 可选静态 IB。
- 合入选②共存：`useBatcherV2=false`（`PS2X_DX11_BATCHER_V2`）+ `useBatcherV2SpriteIb` / `useBatcherV2UavInst`；默认走现有 `FlushPending/BindAndDrawGroup`；V2 与 `pending_` 严格互斥分流，设备丢失按原始顺序回退 CPU。
- 保序：LIST 只解几何桥接；UAV 全对 bbox 拆批保留；HW_RT 跨重叠合批前提不变。

### Q4 DX11 tex_state + HLSL swizzle 对齐
- 定位：HLSL 线性 pitch 与三级 swizzle 不符；tbw 被 `max(1,...)` 篡改；CLUT 解码绕过 swizzle 且 TEXA 硬编码；索引纹理/CSM2/深度图采样缺默认关闭开关。
- 裁决：镜像保持原生 swizzled 4MiB，按 8KiB 脏页 `CopySubresourceRegion`；HLSL 整数闭式位分解复刻 GSMem；CLUT 512×1 R32_UINT，C++ 走 `PixelStorageTraits::Read`，TEXA 不硬编码。
- 落点：`gs_dx11_tex_sample.hlsl`（各 PSM 寻址）、`tex_state.h/.cpp`（常量/CLUT/ClutPages/新开关/增量同步）。

### Q5 精确脏页快速求法
- 裁决：页号仅由 `(x>>6, y>>k, block>>5)` 决定，swizzle 只在页内重排；闭式页网格采样与逐像素法等价，只允许多标脏不漏标。
- 落点：`legacyPixelDirtyPages=false`（`PS2X_DX11_DIRTY_PAGES_LEGACY`，默认快速法）；`EstimateTargetPagesPrecise` 页步长采样替换；CT32/CT24/Z32/Z24 页高 32、CT16/CT16S 页高 64；等价性自检 LCG 特征码 + 边界坐标。

### Q6 DX11 异步读回
- 裁决：双 staging + 双 `D3D11_QUERY_EVENT` 槽轮换；Present 显示路径非阻塞收割（未就绪跳过本槽、保留旧 host 数据）；Sync/ReadVram/WriteVram/SnapshotVram/回放比对必须同步收割全部在途槽。
- 范围：只回拷 显示区∩脏页，按区间 `CopySubresourceRegion`；未回拷脏页保留标记。
- 落点：`gs_dx11_vram.h/.cpp`、`gs_dx11_backend.cpp`；异步开关默认 OFF，EVENT 不稳回退现状同步 Map。

### Q7 VU1 / CPU / VIF1 接线
- VU1 guards：纯解释器现状仅在 `run` 入口接 `ShouldDeclineNativeEntry` 门控钩子 + 配置一次解析；结构校验/lane 推测/UndoLog/按 lane 掩码抑制预留 native 路径；现状不启用 UndoLog。开关默认 OFF。
- CPU 后端：脏行缓存接 SubmitNow 标脏、Present/Capture 取脏行带；AVX2 探针 CPUID.7 EBX bit5 + OSXSAVE/AVX/XCR0，`enableAvx2SpanFill` opt-in；2C4T 默认 2 光栅参与者；新开关默认 OFF。
- VIF1 / 两枚守卫头：`ProcessVif1DirectPayloadSafe`、`ExecuteVif1FlushCommandSafe`、`ps2_vif1_path2_guard.h`、`ps2_runtime_arbiter_guard.h` 全部不接线、落树预留；无异步 worker 下 FLUSH 系列 no-op 即精确同步语义，严禁自旋；将来 `PS2X_VIF1_ASYNC=1` 按条件变量/栅栏等待接入。

## 三、待核 / 未闭环项（交第 3 棒与送审）
1. Q1：BITBLTBUF sbp/dbp 存值单位（block/页号）对照 `gs_types.h`；CLUT `cbp>>5` 页换算；`gs_gl_vram.cpp` 回写 swizzle/Y 方向待真机自检 Case1/Case2 验证。
2. Q4：CSM 极性（0=CSM1/1=CSM2）以仓库 tex0 解码源码复核；Z32/Z24 块交换异或 0x18；T8/T4 页宽页高与 `rowStridePages`（`bw>>1` vs `max(1,...)`）以 `ps2_gs_memory.h::PageId` 为准。
3. Q5：bbox 闭/半开区间口径；Z32/Z24 页几何以 `PixelStorageTraits` 为准。
4. 本轮所有补丁均未落地真实源码；合入前需编译对照、跑自检验证，再按开关灰度。

## 四、Q8 状态
- **未触发**：等第 3 棒提交后，把 `03_impl/round3_report.md` + `git diff 83bb8bf..HEAD` 要点发 agx（新会话），回执落 `03_impl/agx_review/round6_reply.md`。本轮未在 `03_impl/` 写任何新文件。

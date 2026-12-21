# round5 报告（ps2recomp / feat/dx11-gs-backend）

基线 HEAD：`dd71039`（round4 提交）。本轮目标：落地上一轮遗留 ⑬ 项（A CPU 三项、B glhw 五项、C DX11 五项），四配置增量编译 + 全量自检 + 报告 + 提交。
硬约束遵守：未删除/清空/覆盖任何既有文件/代码/产物；未 `rm/Remove-Item/del/rmdir/git clean/reset --hard`；未 `--clean-first`、未删 CMakeCache/`_deps`；报告/日志/计时用 round5 新文件；git 只 add 明确路径；未入库 build/二进制/`01_experience`/`02_agx`/`agx_review`/`*.obj`/`smoke/shaders/`。

**本轮输入状态**：第 2 棒 `dx11_work/02_agx/round5/` 仅有 `body_01.md`（Q1 DX11 staging 设计提纲）与空 `live/reply_01.md`、空 `code/`，agx 本轮补丁尚未产出；故本轮未合并外部代码，全部判定基于仓库当前源码，新行为保持保守默认（GPU/异步路径默认关或沿用旧路径）。

## 1. 逐项状态（①–⑬：已修 / 部分 / 未做 + 文件:行 + 自检证据 + 残余风险）

### A. CPU 兜底路径

#### ⑪ 脏行 Present 切生产默认 —— **未做（部分：簿记 + harness 复用已验证，生产 Present 未接线）**
- 现状（已落地，round6 R6-6 / round4）：脏行簿记 `GSCpuDirtyPresentCache`（`ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h`）在 Submit / ClearFramebuffer / UploadImage / Local→Local 写路径标脏；`BeginPresentSlot` 已计算待解码行集合并带持久 `rgba` 槽位；harness 级复用重建与整帧解码逐像素一致（`round5_selfcheck_cpu_present.txt`）。
- **卡点（未绕开）**：`GSCpuBackend::Present`（`gs_cpu_backend.cpp:4302-4304`）用 `thread_local GSCpuBackend snapshotBackend; snapshotBackend.Initialize(...)`，每帧 `ResetUnlocked → InvalidateAll` 清空脏行簿记；live 后端记录的脏行掩码不传递到 snapshot 后端，解码缓存跨帧被清空。要真正接线需：把解码像素槽与脏行掩码脱离 Initialize reset（持久状态），并在 Present 时把 live 后端脏行投影到显示帧；同时覆盖帧源切换 / 双 CRT / 隔行场（INT=1 FFMD=0 已在 `BeginPresentSlot` 保守回退全帧）。
- 结论：本轮**未**改生产 Present；`PS2X_CPU_DIRTY_PRESENT` 保持默认 **0**（旧整帧路径）。harness 实测：30 帧整帧 7,864,320 B，复用仅解码脏行 593,920 B（**7.6%**），缓存命中 7,008,256 B，整帧 Present ≈ **2.640 ms/帧**（本轮）/ 3.327 ms/帧（round4），`pixel_match=PASS`。
- 残余风险：复用路径一旦在帧源切换/别名缓冲下漏标脏行，会出残影/旧帧；未做端到端生产验证前不默认开。

#### ⑫ AVX2 FillCt32Span32 接入栅格热路径 —— **未做（部分：探针 + 标量/AVX2 守卫助手在位，热路径未接）**
- 现状：探针 `ProbeCpuAvx2Support()`（`gs_cpu_opt_helpers.h:60-103`）验 OSXSAVE + AVX + `XGETBV(0)&0x6==0x6` + CPUID.7(0) EBX bit5；`FillCt32Span32`（同文件 :172-191）在 `PS2X_COMPILED_WITH_AVX2 && enableAvx2` 时走 `_mm256` 8 元素块、尾部标量回退。本机探针结果：**supported**（Haswell i3-4170）。
- **未接原因**：栅格填充走 `WriteSpanFor`（`gs_cpu_backend.cpp:2741`）按 span 逐像素累计到 `x[]/z[]/r[]/g[]/b[]/a[]` 数组再散射写回，含 alpha 测试/混合/深度裁剪，没有一段连续 `dst[i]=rgba` 的可向量化填充循环；现成 `FillCt32Span32` 对应不上该热路径。MSVC 无 GCC 式函数级 `target` 属性，上热路径需**单独 `/arch:AVX2` 编译单元 + 运行时函数指针分派**（不能全局 `/arch:AVX2`，避免非 AVX2 机器崩）。
- 结论：未新增 AVX2 TU、未改热路径；`PS2X_CPU_AVX2` 默认 false。i3-4170 scalar vs avx2 开关实测差异：**N/A**（热路径未接）。
- 残余风险：AVX2 收益需在 span 数组 widening/散射处做 SIMD 重写，属较大重构，且要在非 AVX2 机器保证标量回退。

#### ⑬ UploadFrame 直传残影回归 —— **未做（未建独立自检；静态分析标注一处候选隐患）**
- 现状：上传编排 `UploadFrame`（`ps2_runtime.cpp:380-590`）为 raylib 静态函数，依赖 `Texture2D/UpdateTexture/GenImageColor`，无法在不链接 raylib 的 smoke 独立 harness 直测。
- 静态分析（候选隐患，未改）：`ps2_runtime.cpp:557` 分支 `if (!s_uploadOptimize || width != FB_WIDTH || !s_uploadBufferZeroed)` 才整帧清零；当 `s_uploadBufferZeroed==true` 且 `width != FB_WIDTH` 时跳过整帧清零。若上一帧是部分宽度拷贝、右列残留旧帧，下一帧再次部分宽度时只拷 `copyWidth` 列，右列可能残留。建议修复方向：部分宽度拷贝后把 `s_uploadBufferZeroed` 置 false（或拷贝前清右列/整帧）；因该路径 standalone 不可验证，本轮未改。
- 证据：无新自检；现有 `round5_selfcheck_cpu_present.txt` 仅覆盖后端 Present 解码，不覆盖 raylib UploadFrame 缓冲复用。
- 残余风险：部分宽度/高度切换时右列或尾部行残影；需在带 raylib 的 runner 实测帧序列（满帧→切尺寸→切帧源→非满帧尾部）复核。

### B. glhw（HD4400 / GL 4.30）

#### ⑥ FBO 深度附件与 host Z 同步 —— **未做**
- 现状：glhw 源码中**未使用** `GL_DEPTH_ATTACHMENT`/深度附件对象；深度页未单独追踪（`grep` 无 depth FBO 附件、无 hostZ 回写）。深度测试在 `gl_state.cpp` 按 `ZTE/ZTST/ZMSK` 准入，但 GPU 端无深度缓冲与 host Z 镜像。
- 残余风险：深度裁剪/掩码与 CPU 参考不一致；需补深度 FBO 附件、深度脏页追踪、槽复用前回写与解绑时机。

#### ⑦ 纹理增量上传 —— **未做**
- 现状：`glTexSubImage2D`/`glBufferSubData` 过程函数已解析（`gs_gl_device.cpp:800/816`）；但纹理镜像仍整块 `CopyResource`，未按脏页/脏块/脏行带增量上传，无 R2T 屏障与 epoch 按页失效并入键。
- 残余风险：每批整块纹理上传，UMA 带宽（20.8GB/s）下偏大；需脏页纹理带 + TextureFlush epoch 同步。

#### ⑧ 非阻塞 PBO 收割路径 —— **已落地（round6 R6-2，本轮回归验证通过）**
- 现状：双 PBO 槽 `presentPbos_[2]` + fence（`gs_gl_vram.cpp:316/899-1019`）；`TryHarvestPresentReadback(allowBlockingWait,...)` 按阻塞/非阻塞分流：阻塞收本帧 `^1u` 槽并释放旧槽 fence 防泄漏；非阻塞先收旧槽、空再非阻塞探新槽；未就绪不阻塞。
- 证据：`round5_selfcheck_gl3.txt` CASE1 PureGPU-PBO / CASE2 Mixed-Pull 均 `accepted=1 pbo=1 readback_match=1 → PASS`；`round5_selfcheck_hw.txt` 双 Case PASS；多轮跑无黑屏、像素一致。
- 残余/待核：显示路径 Present 传入的 `allowBlockingWait` 取值与回放/比对模式强制同步口径需在端到端 runner 复核。

#### ⑨ 独立 HGLRC + 互斥 —— **已落地（既有实现，本轮回归未回退）**
- 现状：独立隐藏窗口 + `wglCreateContextAttribsARB` 自建 HGLRC（`gs_gl_device.cpp:304/590/722`）；RAII 绑定守卫保存/恢复 raylib 当前 DC/RC（`:445-483/531`）；上下文丢失粘性判定与 `wglDeleteContext` 清理（`:1016-1020`）。
- 残余/待核：跨线程 MakeCurrent 失败粘性降级与长期句柄泄漏在长时运行 runner 复核。

#### ⑩ ABE / 透明图元走 GPU —— **未做（回退 CPU）**
- 现状：混合组合未走 GL 硬件混合；不支持组合在 `gs_gl_state.cpp:394` 判 `UnsupportedAlphaBlend` 拒绝并回退 CPU。
- 证据：`round5_selfcheck_compare.txt` Case C ABE `accepted=0 fallback=1 diff=0/65536`（回退 CPU 后像素一致，非 GPU 混合端到端证据）；`gl_selfcheck3` 未加 ABE GPU Case。
- 残余风险：透明混合 GPU 加速缺失；需补 GL 混合组合判定表（SrcAlpha/InvSrcAlpha/Add/Sub 等可精确等价组合）+ 逐像素 CPU 对比 Case 全 PASS 后再评估 GPU 路径。

### C. DX11

#### ① staging + QUERY_EVENT 异步回读 —— **未做**
- 现状：`GSDx11Vram` 单 `readStaging_`（`gs_dx11_vram.h:78`），无 `ID3D11Query` EVENT；`pullGpuInternal` 阻塞 `Map(READ,0)` 回拷（`gs_dx11_vram.cpp`）。`Sync/ReadVram/WriteVram/SnapshotVram/回放比对` 当前强制同步口径。
- 待办：双 staging + 双 EVENT 槽轮换；显示路径非阻塞收割（首帧/无就绪槽回退 CPU）；强制同步路径不带 DONOTWAIT；失败槽资源清理不留泄漏；只回拷显示区 ∩ 脏页。

#### ② CLUT 采样打通 —— **未做**
- 现状：无 256×1 CLUT 上传与 T8/T4 索引换算；CLUT 失效序号未并入缓存键/签名。`PS2X_DX11_CLUT_SAMPLE` 默认 **0**（保守关）。

#### ③ 纹理镜像增量拷贝 —— **未做**
- 现状：`CopyTextureMirror()` 整块 `CopyResource` 到 texBuf；未按脏页/box `CopySubresourceRegion`，首次全量、后续增量未做。

#### ④ batcher V2 合入 —— **未做**
- 现状：`PS2X_DX11_BATCHER_V2` 默认 **0**，沿用现有 `FlushPending/BindAndDrawGroup`；agx round4 抽取的 batcher/tex_state/HLSL swizzle 未对照合入（round5 agx 代码未到）。

#### ⑤ DX11 渲染级逐像素自检/回放 —— **未做**
- 现状：`dx11_selfcheck.exe` 仅 `D3D11CreateDevice` + VS/PS HLSL 编译（`round5_selfcheck_dx11.txt`：HARDWARE 0xb100，VS/PS COMPILED）；未实例化后端提交同组 GSBatch 与 CPU 逐像素对比。无 `dx11_compare_selfcheck.cpp`。
- 结论：`PS2X_DX11_SAME_STATE_BATCH`/`PS2X_DX11_HW_BLEND` 无证据前保持关。

### D. 收尾（本轮完成）

#### 四配置保留式增量编译（`build_four_r5.ps1`，日志 `round5_build_four.log`，计时 `round5_rebuild_timing.txt`）

| 配置 | DX11 | OpenGL | EXIT | 耗时(s) |
|------|------|--------|------|---------|
| A_DX11_ON_GL_OFF | ON | OFF | 0 | 227.24 |
| B_DX11_OFF_GL_ON | OFF | ON | 0 | 369.36 |
| C_DX11_ON_GL_ON | ON | ON | 0 | 409.91 |
| D_BOTH_OFF | OFF | OFF | 0 | 329.99 |

C 级新增警告/错误 = **0**（日志 `warning C####/error C####/error LNK` 计数=0；仅既有上游 CMake deprecated 与 raylib LNK 链接提示）。

#### 全量自检（本轮 `round5_selfcheck_*.txt`，全部 exit 0 / PASS）

| 自检 | 结果 |
|------|------|
| gl_selfcheck3（5 Case） | PASS：CASE1 PBO / CASE2 Mixed / CASE3 NonZero-Base / CASE4 Strip-4v / CASE5 Sprite-2v |
| gl_selfcheck_hw（双 Case） | PASS |
| gl_selfcheck2（GL1 路径） | exit 0，HD4400 GL 4.30 ready |
| gs_pages（4000 轮） | PASS：Fast 漏标=0，precise 23426，extra 8113（+34.6%），Precise 100.40ms / Fast 1.42ms |
| vu1_guards | PASS（failures=0） |
| gs_compare（CPU vs glhw，256×256） | PASS：A Solid 0/65536、B Textured 0/65536、C ABE 回退 0/65536、D xyOffset 0/65536 |
| cpu_present | PASS：AVX2 supported，复用解码占 7.6%，pixel_match PASS |
| dx11_selfcheck | HARDWARE 0xb100，VS/PS COMPILED |

## 2. 开关表（默认值，本轮无默认值变化）

| 开关 | 作用 | 默认 | 本轮状态 |
|------|------|------|----------|
| `PS2X_CPU_DIRTY_PRESENT` | CPU 脏行 Present 行级复用 | **0**（旧整帧） | 未改；生产接线未做（⑪） |
| `PS2X_CPU_AVX2` | AVX2 span 填充 | false | 未改；热路径未接（⑫） |
| `PS2X_CPU_FAST_QUEUE` | 页位集快队列 | false | 沿用 |
| `PS2X_DX11_ASYNC_PULL` | DX11 异步回读 | 未定义/关 | ① 未做 |
| `PS2X_DX11_CLUT_SAMPLE` | DX11 CLUT 采样 | **0** | ② 未做 |
| `PS2X_DX11_BATCHER_V2` | DX11 batcher V2 | **0** | ④ 未做 |
| `PS2X_DX11_SAME_STATE_BATCH` / `PS2X_DX11_HW_BLEND` | DX11 同态合批 / 硬件混合 | 关 | ⑤ 无证据保持关 |
| `PS2X_GL_TOPO_EXPAND` | glhw strip/fan/SPRITE 展开 | 开 | 沿用 round4，CASE4/5 回归 PASS |
| `PS2X_GL_FORCE_GLSL330` / `PS2X_GL_FAIL_TEST` | GLSL 降级 / 故障注入 | 关 | 沿用 |
| `PS2X_VU1_NATIVE` | VU1 原生路径 | 关 | 沿用 |

## 3. 已验证 / 未验证

**已验证（本机 i3-4170 + HD4400，GL 4.30 / GLSL 4.30）**
- 四配置干净增量编译 exit 0、0 新增 C 警告；既有 8 项自检全部 PASS。
- 纯色 / CT32 纹理 / 非零 xyoffset 三场景 glhw 与 CPU 逐像素一致；strip/sprite 拓扑展开 GPU 接受且像素正确。
- 脏行复用在 harness 层逐像素一致（7.6% 解码字节）；AVX2 探针 supported。
- DX11 设备 + UAV VS/PS 着色器编译通过。

**未验证 / 未覆盖**
- CPU 生产 Present 脏行复用真实帧间收益与帧源切换/别名缓冲正确性。
- AVX2 热路径实测加速比；span 数组 SIMD 重写。
- raylib UploadFrame 部分宽度/高度切换残影（standalone 不可测）。
- glhw 深度附件/host Z 同步、纹理增量上传、ABE GPU 混合。
- DX11 异步双 staging/EVENT、CLUT 采样、镜像增量、batcher V2、CPU↔DX11 逐像素对比。
- 长时运行下独立 HGLRC 跨线程 MakeCurrent 与句柄泄漏。

## 4. 通用性 / 硬件中立
- 探针按 CPUID/XCR0 运行时判定，不假设 AVX2；未加入全局 `-march=native`/`/arch:AVX2`；非 AVX2 走标量。
- 未硬编码游戏名/固定地址/图元序列/纹理尺寸；能力探测与 CPU 回退保留。
- 编译/自检在 i3-4170 + HD4400 + DDR3-1333 UMA 上执行，结论不特化该硬件。

## 5. 删除审计
- 本轮 `git diff --diff-filter=D` 为空：**删除文件 = 0**；未覆盖/重命名既有产物。本轮无受跟踪生产源码改动。

## 6. 下一轮遗留（按优先级）
1. A⑪ 持久化解码缓存 + 脏行掩码跨帧传递，生产 Present 行级复用（先 harness 端到端像素一致，再评估默认开）。
2. A⑫ 独立 `/arch:AVX2` 编译单元 + 运行时分派，span 填充 SIMD；非 AVX2 标量回退。
3. C① 双 staging + 双 EVENT 异步回读（agx round5 Q1 补丁落地后对照合入）。
4. B⑥ 深度附件 + host Z 同步；B⑦ 纹理增量；B⑩ ABE GPU 混合判定表 + 对比 Case。
5. C② CLUT 采样 / C③ 镜像增量 / C④ batcher V2 / C⑤ DX11 逐像素对比自检。
6. A⑬ UploadFrame 残影：带 raylib runner 帧序列实测并修部分宽度清零隐患。

## 7. 给第 4 棒（sccache / ELF 侦察）的环境说明
- 本轮四配置编译结束后，`baseline_build` 缓存停在 **D 配置（DX11=OFF / OpenGL=OFF）**；本轮未改任何受跟踪源码，无悬空编译状态。
- 可启用 sccache 计时；如需重新进入某配置，按 `build_four_r5.ps1` 顺序复跑即可（保留式增量，不清缓存）。

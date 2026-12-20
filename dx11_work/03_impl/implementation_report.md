# 第 3 棒落地实现报告（DX11 GS 光栅后端 + 老电脑优化 + 全游戏适配回退）

## 1. 采用方案与理由
**方案 B：落盘 agx code_v2 包**（23 个源码/头文件 + 3 个补丁接线）。

理由：
- 本项目 `gs_backend.h` 为 16 个纯虚接口，**无** SubmitRun/GSRunPrim；上游 8 千行 `ps2_dx11_gs_backend.cpp` 面向 17 虚接口（含 SubmitRun），耦合 VK/SDL present 与上游 CPU 内部状态，移植到本接口在本轮成本不可控（经验 C4：不可整段拷贝）。
- agx v2 包按本项目真实 16 虚接口生成，未验证路径默认 OFF，设备/着色器/初始化失败自动回退内置 `GSCpuBackend`，编译闭环可控。
- 方案 A（移植上游）未采用，列为二期可选。

## 2. 新增 / 修改文件清单（路径 + 行数）

### 新增头文件（`ps2xRuntime/include/runtime/gs/dx11/`）
| 文件 | 行数 |
| --- | --- |
| gs_dx11_backend.h | 106 |
| gs_dx11_config.h | 83 |
| gs_dx11_eval.h | 145 |
| gs_dx11_pages.h | 104 |
| gs_dx11_perf_ladder.h | 174 |
| gs_dx11_regs.h | 105 |

### 新增源码（`ps2xRuntime/src/lib/gs/dx11/`）
| 文件 | 行数 |
| --- | --- |
| gs_dx11_backend.cpp | 606 |
| gs_dx11_config.cpp | 145 |
| gs_dx11_device.cpp | 330 |
| gs_dx11_device.h | 99 |
| gs_dx11_eval.cpp | 260 |
| gs_dx11_ring.cpp | 225 |
| gs_dx11_ring.h | 78 |
| gs_dx11_shaders.cpp | 281 |
| gs_dx11_shaders.h | 68 |
| gs_dx11_vram.cpp | 297 |
| gs_dx11_vram.h | 82 |

### 新增着色器（`ps2xRuntime/src/lib/gs/dx11/shaders/`）
| 文件 | 行数 |
| --- | --- |
| gs_uav_common.hlsl | 210 |
| gs_uav_vs.hlsl | 28 |
| gs_uav_ps.hlsl | 200 |

### 修改的既有文件
| 文件 | 说明 |
| --- | --- |
| `ps2xRuntime/CMakeLists.txt` | DX11 option/源文件/库链接/HLSL 拷贝/`/utf-8` |
| `ps2xRuntime/cmake/ReleaseMode.cmake` | FAST_MATH / AVX2 / CPU_BASELINE 选项 |
| `ps2xRuntime/src/lib/gs/gs_frontend.cpp` | 工厂接线（不改 `setRasterBackend` 原逻辑） |

## 3. 关键设计落点
- **env 开关**：`PS2X_GS_BACKEND=cpu|dx11`；别名 `PS2X_GS_DX11=1` / `PS2X_DX11=1` 同义启用 DX11；其余诊断/性能开关均走 `PS2X_GS_DX11_*` / `PS2X_DX11_*` env，默认全 OFF。
- **默认行为**：env 未设时 `LoadGSDx11ConfigFromEnv().backend == Cpu`，工厂直接构造 `GSCpuBackend`，零回归。
- **回退链**：`GSDx11Backend` 内部持有一个 `cpu_`（GSCpuBackend）；设备/着色器/VRAM/ring 初始化失败 → `dxReady_=false`，16 个虚方法全部委托 `cpu_`；设备丢失粘性置位 `deviceLost_`，永久回退 CPU，不做下游资源重建。Present 仍由 CPU 后端出帧交 raylib，未接独立交换链。
- **线程/锁红线**：后端加 `mutable std::recursive_mutex mtx_`，覆盖 16 个虚方法与 `SetDisplayRegisters/SetCpuRasterThreads`；锁序单向 `GS::m_stateMutex → backend mtx_ → GSCpuBackend 内部锁`，无反向加锁。GPU 路径 PushGpu 前 `cpu_->Flush() + cpu_->Sync(Finish)` 排干异步 GS 线程。
- **未验证路径**：HW-RT、合批、ring 复用、D1/D2、GPU 时序、纹理缓存 t0/t1、CLUT 纹理上传等默认 OFF，保持 CPU 权威。
- **Windows-only**：DX11 源文件仅在 `WIN32 AND PS2X_ENABLE_DX11` 下加入构建；非 WIN32 强制 OFF。

## 4. 构建结果（如实记录）
复用 `dx11_work/baseline_build`（VS2022 x64，未删 `_deps`），编译并发 `/m:4`。

### 配置 A：`PS2X_ENABLE_DX11=ON` Release
- 命令：`cmake -S . -B dx11_work\baseline_build -DPS2X_ENABLE_DX11=ON`；`cmake --build dx11_work\baseline_build --config Release --target ps2EntryRunner -- /m:4`
- 结果：**成功**，0 编译警告，0 错误。
- 链接警告 3 个（基线既有，非本次引入）：LNK4006×2（raylib/USER32 `CloseWindow`/`ShowCursor` 重复定义）+ LNK4088（`/FORCE:MULTIPLE` 映像提示）。
- 日志：`dx11_work/03_impl/build_dx11.log`（绝对路径：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\build_dx11.log`）。

### 配置 B：`PS2X_ENABLE_DX11=OFF` Release
- 命令：`cmake -S . -B dx11_work\baseline_build -DPS2X_ENABLE_DX11=OFF`；同上 build。
- 结果：**成功**，0 编译警告，0 错误；同样 3 个基线链接警告。
- 日志：`dx11_work/03_impl/build_nodx11.log`（绝对路径：`C:\Users\nb\Desktop\ps2recomp\dx11_work\03_impl\build_nodx11.log`）。

## 5. 冒烟 / 自检结果
- **runner 冒烟**（已验证）：`ps2EntryRunner.exe` 无参数 / `--help` 均正常退出（退出码 1，main 捕获“ELF 缺失”异常打印提示，无 0xC0000005 崩溃/挂起）。未挂游戏，未出帧。
- **DX11 环境自检**（已验证）：独立小 exe（源码 `dx11_work/03_impl/smoke/dx11_selfcheck.cpp`，不进运行时构建）：
  - `D3D11CreateDevice` 成功：HARDWARE，feature level 0xb100（11.1）；
  - `D3DCompileFromFile` 编译 `vsMain`/`psMain`（入口 `vsMain`/`psMain`）VS/PS 两个 shader 均 **COMPILED**；退出码 0。
  - 自检 exe/obj 未提交（二进制不入库）。

## 6. agx 审查轮次表
会话：`c_3f8e1cee3bcf9228`；模型均核对为 **4 Neon (pro)**（回执“实际响应模型: Neon”）。

| 轮 | requestId | responseId | 模型 | 采纳/处置 |
| --- | --- | --- | --- | --- |
| 1 | r_8d22a9b904cc02fc | rc_7fd3ef94a9da2243 | 4 Neon | 修复：ring 复用判定改 `IsDxReady()`；补 `/utf-8`；链接补 `dxguid`；sizeof 收窄消除 C4267。 |
| 2 | r_8e61e618d86a7944 | rc_a5cc48cab71a17b8 | 4 Neon | 修复：cbuffer 对齐静态断言；设备丢失永久回退；CPU 异步排干；ClearFramebuffer 时序；UAV/SRV 解绑；CPU_BASELINE 选项；SnapshotVram 改走 host 快照。 |
| 3 | r_95b88f33fd98bb32 | rc_3d03e0cabe43d706 | 4 Neon | 封板确认：两处 P0 闭环，无剩余必须修复项，可封板一期。 |

- 第 3 轮前两次尝试遇 SSL/TLS 握手失败（schannel 35），等待后第三次重试成功；prompt/reply 见 `dx11_work/03_impl/agx_review/`。

## 7. git 提交
- 分支：`feat/dx11-gs-backend`；基线 77da90e。
- 提交哈希：本提交 amend 后重算，以 `git log --oneline -1` 的 HEAD 为准（final = 12ea637）；33 files changed, 4446 insertions(+), 19 deletions(-)。
- `git diff --stat 77da90e..HEAD`（全量，含前一 checkpoint 7fb26d9 纳入的 01_experience/02_agx 文档）：88 files changed, 14524 insertions(+), 968 deletions(-)。
- 本棒源码口径（`git diff --stat 77da90e..HEAD -- ps2xRuntime`）：23 files changed, 3761 insertions(+), 19 deletions(-)。
- 未提交：`dx11_work/baseline_build/`（gitignore 排除）、任何 .exe/.pdb/.obj/.dll/.lib；自检二进制未入库。

## 8. 已知缺口 / 风险 / 建议下一步（标注验证状态）
### 已验证
- ON/OFF 双配置 Release 编译通过、0 编译警告；本机 DX11 设备 FL11.1 可用、HLSL 可编译；runner 不挂游戏可正常启动退出不崩。
- 默认 env 未设走 CPU，行为与基线一致。

### 未验证（需真机/真实 ELF 运行时验证）
- 开启 `PS2X_GS_BACKEND=dx11` 后的帧间同步开销、异步队列排干行为、GPU 绘制路径正确性（UAV 写 VRAM、混合/深度/纹理/CLUT）。
- `SnapshotVram` 直调快照前 `pending_` 未排空的盲区（const 方法受限，二期处理）。
- 纹理缓存 t0/t1、线性地址占位 `AddrLinearBytes`、CLUT 纹理上传、HW-RT、合批/ring 复用等二期主攻项。
- 非 WIN32 平台仅经配置层排除，未做跨平台编译验证。
- `ps2_runtime.cpp:2479` 异步覆盖路径仍直接 `new GSCpuBackend()`，未走工厂；一期该路径保持 CPU，是否需接 DX11 后端待二期评估。
- 建议下一步：真机挂 ELF 对比 CPU/DX11 出帧；补纹理缓存与 CLUT 上传；再议独立交换链 Present。

## 9. 覆盖数字附注
- 经验覆盖：md 665/665；extract（r15_md_extract）20/20；未读 0；分片 45/45。

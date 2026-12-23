# Q2：glhw 正确性 / 性能逐项（七小问）

现状源码（逐字贴入，供对照与补丁落点）：

<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h>>>

## 背景口径
- PS2 XYOFFSET 为 12.4 定点（整数位域 >>4 = 像素）；PS2 画布坐标基准 2048。
- 目标硬件 HD4400 仅 GL 4.3；GLSL 430 能力（imageStore / buffer_storage 持久映射）为未验证路径，默认 OFF。
- 现仓库 glhw 准入只放行单一 TRIANGLE 3 顶点；strip/fan/sprite 目前保序回退 CPU（state.cpp 注释明确展开未真机验证）。
- 上一轮已裁决：深度门在反深度归一化完成前禁放 GEQUAL(2)/GREATER(3)；ZMSK 极性以仓库 eval 为准。

## 请逐项给出裁决 + 完整补丁（函数级不省略）

### a) xyoffset 顶点变换层扣减
现状：state.cpp 已算 `ofxPx = ofx >> 4 / ofyPx = ofy >> 4`、bbox 在扣减后坐标系计算、键里存 `xyOffX/xyOffY`；但 `FlushPendingLocked()` 填 uniform 时写死 `u.xyOffsetX = 0.0f; u.xyOffsetY = 0.0f`，VS 里 `pxPos = a_pos.xy - u_xyOffset`。
请给：
1. uniform 填值的完整修正（从键取 ofx/ofy，12.4 定点→浮点像素；半像素取整口径说明；与 CPU 后端 `DrawTriangle` 同一口径对照）；
2. 视口/RT 换算：RT 宽高 = fbw*64，而 PS2 坐标基准 2048；VS 用 `u_rtSize` 做 NDC 归一化是否正确？xyoffset 扣减应在 NDC 换算之前还是之后？scissor 坐标（PS2 闭区间）在扣减后坐标系如何裁剪才不漏画/不多画？
3. 若 ofx/ofy 为负或超出 RT 边界，给出保守回退 CPU 的判定条件。

### b) strip / fan / SPRITE 展开为三角形的落点
现状准入只放 TRIANGLE。请设计：
1. 三类图元展开为 LIST 三角形的顶点序（TRIANGLESTRIP / TRIANGLEFAN / SPRITE 各自规则）、退化三角形处理、 provoking vertex 颜色/Z/UV 取哪一点；
2. 在 glhw 中的具体落点（state.cpp 展开函数 / 队列 / DrawArrays 顶点数），给出可编译的完整补丁；
3. 未真机验证前的保守策略：保留旧路径开关（env/config 字段 + 默认行为），哪些状态仍强制回退 CPU。

### c) GLSL 330 vs 430 能力分级探测与选择
现状：`usesGlsl430_` 决定 `#version 430 core` / `#version 330 core`；ImageStore 路径仅 430 + imageLoadStore 且显式请求 Image43 时编译；持久映射需 GL_ARB_buffer_storage。
请给：
1. 启动期探测流程：GL 版本字符串、`glGetString(GL_EXTENSIONS)`（兼容/核心profile 差异）、`glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS)` 等必需项；探测失败/缺失时逐级降级到哪一档；
2. 选择表：330（FBO33 + PBO 读回）/ 430-FBO / 430-ImageStore 各自可用特性与不可用回退；
3. 补丁：探测函数、配置字段（默认值）、着色器编译分支完整代码；禁止在 HD4400 上假设 430 能力。

### d) FBO 深度附件与 host Z 同步时机
现状：`BindRenderTargetForDraw(rt, zbufPtr)` 绑定深度附件；`AttachDepthForZbp`；CPU 回退写 host VRAM Z。请明确：
1. 深度附件何时创建/复用/回收；RT 与 Z 缓冲按什么键配对；zbp/zpsm 变化时如何处理旧槽；
2. GPU 深度写入后，host Z 何时需要同步（哪些读回路径必须先拉回深度）；`enableDepthTest=false` 时深度附件是否仍绑定、`glDepthMask` 口径；
3. 完整补丁（含状态开关默认值）；现状已正确的部分明确标注。

### e) PBO + Fence 双缓冲异步收割（只限显示路径，回放比对模式关闭）
现状：`presentPbos_[2]` 双槽、`SubmitAsyncPresentReadback` / `TryHarvestPresentReadback`、`pboNonBlocking` 开关；staging PBO 用于按页拉回。请给实现要点与补丁：
1. 双槽轮换、FenceSync 等待口径（非阻塞先查 `GL_SYNC_STATUS_SIGNALED`，首帧/未就绪阻塞等待的条件）；
2. 哪些路径允许异步（仅 Present 显示矩形），哪些必须同步收割（Sync / ReadVram / SnapshotVram / 回放比对模式）；
3. 回放比对模式（host 逐像素对照）下如何强制关闭 PBO 异步、走同步 staging；
4. 异常/设备丢失时的回退顺序。

### f) 纹理镜像增量脏页拷贝（避免每批整块 4MiB CopyResource）
现状：Direct/Palette 纹理条目有 `coveredPages`、`uploadedEpoch`；`PushHostDirtyPagesToTbo` 推脏页。请给：
1. 脏页簿记：host 写纹理 → 标脏页的时机；纹理 epoch 与 RT 写 epoch 冲突判定（render-to-texture 写后读）；
2. 增量上传：只上传脏页覆盖区域（对应 TBO/纹理子区域），避免整块 4MiB；页步长/块偏移与 GSMem swizzle 对齐；
3. 失效与回收：CLUT 变更、TEXFLUSH、RT 复用为纹理时的镜像刷新口径；
4. 完整补丁（接口/字段/上传函数），标注默认开关。

### g) GL 上下文线程安全：独立隐藏窗口 HGLRC + 互斥 / 固定线程
现状：`GSGlDevice` 有 `ownerThreadId_`、`GSGlScopedMakeCurrent` RAII；后端 `mtx_` recursive_mutex。请评估并给补丁：
1. 当前线程模型是否足够：后端可被哪些线程调用；`MakeCurrent/ReleaseCurrent` 与锁的顺序；跨线程持有 HGLRC 的风险；
2. 固定线程方案（上下文绑定在专属工作线程，外部线程经队列提交）与互斥方案（外部线程持锁临时 MakeCurrent）的取舍；在 HD4400/raylib 前端下推荐哪一种；
3. 最小硬化补丁：线程归属检查、锁序约定、上下文丢失后的粘性回退；开关默认值。

## 输出约束
- 每个小问先给一句话裁决（现状已正确 / 需修正 / 待真机验证），再给补丁；
- 补丁文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；
- 不得引入游戏特化；所有新路径保留 CPU 回退与 env kill-switch。

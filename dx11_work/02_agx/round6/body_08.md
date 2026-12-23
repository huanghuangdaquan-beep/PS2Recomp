# Q8（R6-D10）glhw 五段补丁：FBO 深度/host Z、纹理增量上传、非阻塞 PBO、隐藏 HGLRC+互斥、GPU ABE

## 背景与现状（HEAD 工作树，源码原文贴入，逐字为准）

- 配置现状（`gs_gl_config.cpp:122-125`）：`enablePboReadback` 默认 true；`pboNonBlocking=0`；`enablePersistentRing=0`；`enableDepthTest=0`；未见增量纹理上传、隐藏上下文复用、GPU ABE 混合的独立配置项。
- 已有底座：
  - `gs_gl_device.cpp:226-233` RAII 上下文绑定守卫（`GSGlScopedMakeCurrent`）；`:430-460` `MakeCurrentInternal`；`:505` offscreen hidden window 兜底；`:574` dummyRc；`:722-744` offscreen WGL Core context；`:854/858` `glFramebufferTexture2D`/`glFenceSync` 函数指针。
  - `gs_gl_hw_backend.cpp:1092` 双 PBO + `GL_SYNC_FENCE` 异步读回显示矩形；`gs_gl_vram.h:22` FboBlit 枚举。
- 上游 GL 能力分级：4.6→4.3 逐级尝试，GLSL 430，拿不到硬件渲染器降级软件光栅兜底；目标机 HD4400（GL 4.3，驱动 20.19.15.4531）。
- round5 Q5 五段裁决（参考回执 `reply_05.md`）：
  - a) FBO 深度附件与 host Z：深度脏页与颜色页集分开追踪；槽复用/换帧前把 Z 回读 host；深度测试/附件在状态切换、回读、Present、设备丢失路径按序解绑；未完成整数 Z 归一化/反深度前，GEQUAL/GREATER/NEVER 维持拒绝。
  - b) 纹理增量上传：脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效；页集来源/清位不破坏现有非索引镜像路径。
  - c) 非阻塞 PBO 双槽流水：`glFenceSync` + `GetSynciv` 非阻塞探测；首帧/槽未就绪回退 CPU 不读空；阻塞与回放比对路径强制同步（`glWaitSync`）；fence 清理/设备丢失粘性；`pboNonBlocking` 口径。
  - d) 隐藏窗口 HGLRC + 互斥：保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；上下文属性与 device 初始化对齐。
  - e) ABE 走 GPU：现状已部分支持（5 种组合映射 + tcc=0 顶点 Alpha / tcc=1 纹理 Alpha + `0x80==1.0`）；3 处缺陷：`fix>0x80` 静默截断（须 Unsupported 回退）、单源混合污染 FBO Alpha（可选双源 `o_blendAlpha` 根治）、可精确硬件化组合覆盖不足；完整 `(A,B,C,D)→GL eq/src/dst` 支持表与回退表（C=1 Ad、fix>0x80、双倍项、PABE/FBA 回退）。

## 要回答的问题（五段逐段独立：开关默认 0、最小验收用例、回退判据；先结论后完整代码）

### 段 a) FBO 深度附件 / host Z 跟踪
- 按 ZBP 建深度纹理；ATE/ZTEST 走真实深度；深度脏页与颜色页集分开追踪；槽复用/换帧前 Z 回读 host；状态切换/回读/Present/设备丢失路径的附件解绑顺序。
- 维持拒绝口径：整数 Z 归一化/反深度未完成前，GEQUAL/GREATER/NEVER 不解锁；列出当前仍回退 CPU 的深度组合。
- 开关 `PS2X_GL_FBO_DEPTH` 默认 0。

### 段 b) 纹理增量上传
- 脏页/脏块 `glBufferSubData`/`glTexSubImage2D` 脏行带；首帧全量；R2T 屏障与 TextureFlush epoch 失效；页集来源/清位不破坏现有非索引镜像路径。
- 开关 `PS2X_GL_TEX_INCREMENTAL` 默认 0。

### 段 c) 非阻塞 PBO 双槽流水
- `glFenceSync` + `GetSynciv` 非阻塞探测；首帧/槽未就绪回退 CPU 不读空；阻塞与回放比对路径强制 `glWaitSync`；fence 清理/设备丢失粘性；与现有 `enablePboReadback`/`pboNonBlocking` 的关系。
- 开关 `PS2X_GL_PBO_NONBLOCKING` 默认 0（沿用既有 `pboNonBlocking`）。

### 段 d) 隐藏窗口 HGLRC + 互斥
- 复用离屏上下文，绑定/释放加锁，替代每帧 MakeCurrent 抖动；保存/恢复 prev HDC/HGLRC、跨线程检测、MakeCurrent 失败粘性降级、DC/RC 释放去重；上下文属性与 device 初始化对齐。
- EE/GS/Vif1Worker 多线程下绑定守卫与锁顺序，避免持锁 join 死锁（R2-46）。
- 开关 `PS2X_GL_HIDDEN_RC` 默认 0。

### 段 e) GPU ABE 混合
- 完整 `(A,B,C,D)→GL blend equation/src/dst` 支持表；可映射子集清单；必须回退 CPU 的组合（C=1 Ad、fix>0x80、双倍项、PABE/FBA）；`fix>0x80` 不再静默截断，走 Unsupported 回退；单源混合污染 FBO Alpha 的处理（可选双源 `o_blendAlpha`，注明 GL 4.3/HD4400 双源可用性）。
- 开关 `PS2X_GL_GPU_ABE` 默认 0。

### 公共要求
- 每段给：最小验收用例（GL 4.6/4.3 两级驱动观察点）、回退判据、风险（驱动差异、深度/混合映射错致色偏或遮挡错误、上下文线程归属）。
- config 增补字段定义、env 名、默认值、读取落点（`gs_gl_config.h`/`gs_gl_config.cpp`）；所有新段默认关，旧路径零改动。
- 顺序建议：哪段风险最低应先做；五段之间依赖关系。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`glsl`）；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 禁止游戏名/特定 VRAM 地址/特定图元序列特化；保留能力探测与 CPU/旧路径回退。

## 现状源码与参考回执 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_config.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:dx11_work/02_agx/round5/live/reply_05.md>>>

# Q5【glhw 五项：深度同步 / 纹理增量 / 非阻塞 PBO / 隐藏窗口上下文 / ABE 走 GPU】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块；后端接口 16 虚方法见 common）

- glhw 路径：WGL / GL 3.3–4.3，HD4400（GL 4.30，驱动 20.19.15.4531）；FBO + 双 PBO 回读；准入拒绝口径见 `gs_gl_state.cpp` / `gs_gl_hw_backend.cpp`。
- 既有开关（`gs_gl_config.h`）：`enablePboReadback`、`pboNonBlocking`、`enablePersistentRing`、`enableDepthTest`、`enableDiagnostics`、`forceGlsl330` 等；`PS2X_GL_FORCE_GLSL330` kill-switch 已接。
- 前序 round4 抽取（未合入，仅供对照）：`r4code/.../glhw/gs_gl_vram.{h,cpp}`、`gs_gl_hw_backend.cpp`、`gs_gl_state.cpp`、`gs_gl_device.cpp`、`gs_gl_shaders.cpp`、`gs_gl_config.h`。

## 请按 a–e 分别给裁决要点 + 落到当前文件的函数级补丁

### a) FBO 深度附件与 host Z 同步
- 深度脏页追踪：哪些提交图元写 Z（zmask=1 且放行），Z 脏页集口径与颜色页集分开；
- 槽复用前回写：FBO 深度附件被复用/换帧前，把 Z 内容回读到 host VRAM（对齐现有 PBO/ReadPixels 回读路径）；
- `glDisable(GL_DEPTH_TEST)` 解绑时刻：状态切换、回读、Present、设备丢失路径下深度测试/深度附件的绑定与解绑顺序；
- 未完成项（整数 Z 归一化、反深度）前维持现有保守口径，GEQUAL/GREATER/NEVER 不放行。

### b) 纹理增量上传
- 只传脏页/脏块：`glBufferSubData`（buffer 镜像）/ `glTexSubImage2D`（纹理）按脏行带上传；首次全量；
- R2T 屏障（FBO 写 → 纹理采样的依赖顺序）、TextureFlush epoch 失效口径；
- 页集来源（hostNewer/GPU 写）与清位规则，不破坏现有非索引纹理镜像路径。

### c) 非阻塞 PBO 收割路径真正启用
- 双槽流水：`glFenceSync`/`GetSynciv` 非阻塞探测（`GL_SYNC_STATUS`），不黑屏的验收条件（首帧/槽未就绪回退 CPU，不读空 PBO）；
- 阻塞路径与回放比对路径必须强制同步（`glWaitSync` 或阻塞 Map）；
- 槽位翻转、fence 清理、设备丢失粘性；现有 `pboNonBlocking` 开关口径。

### d) 独立隐藏窗口 HGLRC + 互斥
- 与 raylib 主线程上下文共存：保存/恢复 prev HDC/HGLRC，跨线程检测（`wglGetCurrentContext`），MakeCurrent 失败粘性降级；
- 长期泄漏防护（DC/RC 释放、重复创建去重）；上下文属性（GL 3.3 core / 4.3 降级）与现有 device 初始化对齐。

### e) ABE / 透明图元走 GPU
- 先回答：现有 glhw shader 是否已支持 ABE（混合等式/src/dst factor/纹理 alpha/固定 alpha）？给支持组合映射表：PS2 alpha (a,b,c,d) → GL blendEquation / blendFunc(srcRGB,dstRGB,srcAlpha,dstAlpha)；纹理 alpha（tcc/TEX A）vs 顶点固定 alpha 路径；
- 不支持组合的判定表（回退 CPU），不要一刀切过滤透明混合；
- 逐像素自检用例（纯色叠加、纹理 alpha、alpha=0/255 边界）。

## 交付格式

- 每项：裁决要点 → 完整函数级补丁（标注落点文件:函数；不省略 include/常量/注释；新 env 开关给默认值与回退口径）→ 验证方式 → 未验证风险。
- 通用红线：通用无游戏特化；新行为默认不改现有保守路径；保留 kill-switch 与 CPU 回退；位口径以仓库源码为准。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/glhw/gs_gl_device.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp>>>
<<<FILE:r4code/ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp>>>

# 本轮交付：GL VRAM 承载、纹理采样与写回路径（文件级完整代码）

承接设备/上下文能力分级。本轮产出 VRAM 簿记与纹理子系统完整源码（建议 `ps2xRuntime/src/lib/gs/gl/gs_gl_vram.cpp/.h`）。

## 必须覆盖

1. **VRAM 承载选型**：一份 GL buffer/texture（或 `GL_TEXTURE_BUFFER` + `texelFetch`）承载 4MB PS2 VRAM；host 镜像与 GPU 缓冲的脏页/脏行簿记口径（对齐第 E.5：按真实 bbox/页交集求交，不按整行/整帧宽标脏）。
2. **纹理四条路径**（对照 R2-16）：
   - 直接色纹理：key = tbp0/tbw/psm/tw/th/texa；失效时从 VRAM 解码 RGBA8 再 `glTexImage2D`；
   - 调色板纹理：索引存 R8，256×1 RGBA 查表；CLUT 变化不重解码索引纹理（有意设计），但 `texCacheKey` 必须并入 CLUT slot / 失效序号，避免 CLUT 刷新后被错误合批；
   - 渲染目标采样：绑 RT 的 color/depth 纹理，`TextureBarrier` 保证写后再采；
   - 重解释（reinterpret，地址映射 + 位重组）。
3. **写回路径冲突规避**：`ARB_shader_image_load_store`/GL4.2 imageStore 可用则用 `imageStore`；否则走离屏 FBO 光栅化 + blit 回纹理。只读采样与可写不得同时绑同一资源（第 E.4）；写后读必须插屏障/分离副本；跨批次同步点不引入 `glFinish` 阻塞。
4. **CLUT 与 PSM 口径**：支持 CT32/CT24/CT16/CT16S/T8/T4；CLUT 槽管理、CLUT 失效序号；t0/t1 采样绑定方式。
5. **深度缓冲按 ZBP 拥有**：一个 RenderTarget 对每个 ZBP 一份深度纹理；切已知 ZBP 只重新 `FramebufferTexture2D`，新 ZBP 才分配；超四份复用计数（对照 R2-17）。
6. **读回边界**：需要主机读回的点（ReadVram / SnapshotVram / Present 前）插 GPU fence，做 RT→staging→host resolve；禁止只靠 host 侧脏页集推断 RT 脏页。
7. 未验证路径在注释与「未验证 / 风险」标注；诊断 env 默认关。

## 约束复述

- C++20；不引入 glad/GLEW；不发明纯虚接口；新后端默认 OFF；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件以 `=== FILE: <相对路径> ===` 开头；不确定项单列「未验证 / 风险」，不编造实测结果。

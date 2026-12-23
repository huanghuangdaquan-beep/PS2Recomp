# Q2 续问（上段在 a) 补丁中段截断）

上一条回复在 `ApplyBatchTransformAndScissorLocked` 的 `SetViewport` 处截断，代码围栏未闭合。请从截断处继续，不要重复已给内容：

1. 先补完 a) 的函数体（viewport/scissor 半开区间夹紧、xyoffset  uniform 回填、回退条件），并注意：落点文件是 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp`，类名 `GSGlHwBackend`（不是 `gs_gl_backend.cpp` / `GSGlBackend`）；新增配置字段 `xyOffsetTruncateInt` 要写进 `GSGlConfig` 并给 env 名与默认值。
2. 继续完成 b) strip/fan/SPRITE 展开、c) GLSL 330/430 探测选择、d) FBO 深度附件与 host Z 同步、e) PBO+Fence 双缓冲异步收割、f) 纹理镜像增量脏页拷贝、g) GL 上下文线程安全，全部按原 Q2 要求：裁决先行 + 完整函数级补丁 + `=== FILE:` 围栏 + 旧路径开关/CPU 回退。
3. 全部围栏必须闭合，不要中途省略。

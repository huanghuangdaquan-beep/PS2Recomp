# Q6【CPU 三项：脏行跨帧保留 / AVX2 独立编译单元接入 / UploadFrame 残影回归】

## 现状（HEAD=dd71039，源码原文见文末 FILE 块）

### a) 脏行 Present 簿记被 snapshot 重建清空
- `GSCpuBackend::Present`（`gs_cpu_backend.cpp:4261-4305`）：先 `SnapshotVramNow(snapshot)` 或取 `m_capturedVram`；再 `thread_local GSCpuBackend snapshotBackend; snapshotBackend.Initialize(snapshot.data(), size); return snapshotBackend.PresentFromLocalMemory(shown);`。
- 脏行簿记 `m_dirtyPresent`（`GSCpuDirtyPresentCache`，`gs_cpu_dirty_present.h`）挂在**活后端**上；`snapshotBackend.Initialize` 内部 `InvalidateAll()` 会把缓存槽脏行置全帧，跨帧脏行掩码无法在活后端与 Present 之间复用。
- 簿记接线现状：`InitializeNow`（:1864-1905）建缓存、`ConfigureFromEnv`+`InvalidateAll`；`SubmitNow`（:1920-1938）标 y 范围；`WriteVramUnlocked`（:2123-2124）标单像素；`ClearFramebufferNow`（:4136-4137）标 scissor 行；Present 解码路径尚未切行级复用。
- 开关：`PS2X_CPU_DIRTY_PRESENT` 默认 0（`LoadCpuDirtyPresentEnabledFromEnv`）。

### b) AVX2 span 填充未接热路径
- `FillCt32Span32`（`gs_cpu_opt_helpers.h:172-191`）：基线标量 + `PS2X_COMPILED_WITH_AVX2` 编译期 AVX2 分支；探针 `ProbeCpuAvx2Support()`（:60-103）已校验 OSXSAVE+AVX+XCR0(0x6)+CPUID.7 EBX bit5；`LoadCpuOptConfigFromEnvOnce`（:140-153）`PS2X_CPU_AVX2` 默认 0。
- 现状没有独立 `/arch:AVX2` 编译单元；要求函数指针/分派表运行时选择，禁止全局 `-march=native` 或全局 `/arch:AVX2`（基线 x86-64-v2，i3-4170 Haswell 才支持 AVX2）。

### c) UploadFrame 直传残影（`ps2_runtime.cpp`）
- 关键静态：`s_scratch`（:390）、`s_uploadBuffer`（:391）、`s_uploadBufferZeroed`（:538）、`s_lastWidth/s_lastHeight/s_hasUploadedFrame`（:387-389）；直传条件 `directUpload = s_uploadOptimize && !s_scratch.empty() && width==FB_WIDTH && height==FB_HEIGHT && scratch 足够`（:540-542），直传 `UpdateTexture(tex, s_scratch.data())`（:547）；非直传走行拷贝 + 按需清零（:557-585）。
- 待核漏项：宽高切换、帧源（preferredSource/contextFrames）切换、非满帧、scratch 与上传缓冲尺寸不一致、alpha 保留、清零标记在什么条件下应翻回 false。

## 请给的补丁

### a) 脏行簿记跨帧保留
- 接线方案：脏行/脏页簿记放在不随 snapshot 重建的持久状态（活后端成员或独立单例/线程持久对象），`PresentFromLocalMemory` 只读簿记做行级解码，不把簿记清成全帧；snapshotBackend 只做解码/格式转换，不持有权威簿记。
- 给出 `gs_cpu_backend.{h,cpp}` / `gs_cpu_dirty_present.h` 的函数级补丁；保留 `PS2X_CPU_DIRTY_PRESENT=0` 旧全帧解码路径；pixel_match 自检通过后再把默认改 1（说明改默认的前置验证）。
- i3-4170 帧耗时测法：帧解码行数 / 每帧 CPU 后端 Present 耗时采样口径，对照全帧解码基线。

### b) AVX2 接入栅格热路径
- 独立编译单元（如 `gs_cpu_opt_avx2.cpp`）：CMake 对该文件单独 `COMPILE_OPTIONS`（MSVC `/arch:AVX2`，Clang/GCC `-mavx2`），其余文件不加；头文件声明函数指针分派（标量实现留在主编译单元）。
- 分派：运行时 `ProbeCpuAvx2Support()` 命中才挂 AVX2 实现，否则标量；env `PS2X_CPU_AVX2=0` 强制关；给 CMake 片段（含 `PS2X_COMPILED_WITH_AVX2` 宏定义口径）与分派代码。
- 指明 `FillCt32Span32` 被哪个栅格热路径调用、接入点；未验证风险（计数非 8 对齐尾部、非 CT32 span）。

### c) UploadFrame 残影回归用例与漏项
- 列出应测用例：满宽高 → 窄帧、窄帧 → 满宽高、帧源切换（preferredSource/contextFrames 轮换）、非满高、scratch 尺寸不足、alpha 通道；每个用例期望的缓冲/清零行为。
- 指出现有 `s_uploadBufferZeroed`/`s_scratch`/`UpdateTexture` 口径哪里可能漏清零或残留旧帧；给最小修复补丁（若只需调整静态标记/分支条件，给函数级 diff；若需要独立自检，给 smoke harness 设计）。

## 交付格式

- 每项：裁决要点 → 完整函数级补丁（标注文件:函数/行；不省略 include/常量/注释；新 env 默认值与回退）→ 验证方式 → 未验证风险。
- 通用红线：通用无游戏特化；默认不改现有保守路径；不引入全局架构指令集。

## 现状源码 FILE 块

<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/gs/gs_cpu_backend.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h>>>
<<<FILE:ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h>>>
<<<FILE:ps2xRuntime/CMakeLists.txt>>>

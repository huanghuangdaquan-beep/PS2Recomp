# Round11 Q3 · MPEG 零拷贝帧池接主线（最小可落子集）+ 逐像素等价自检

## 目标与硬约束

把 `ps2_mpeg_frame_pool` 真正接入 `Kernel/Stubs/MPEG.cpp` 的取帧/喂帧路径；`PS2X_MPEG_ZERO_COPY=1` 时使用池化帧与可复用 `SwsContext`（或等价的像素转换上下文），默认 `0` 必须保持现有每帧 vector/转换行为。缺 FFmpeg DLL、`avcodec`/`swscale` 不可用、池申请失败、解码异常、帧序/flush/seek/清池等任何异常，都要**精确回退旧路径**，不丢帧、不越界、不改变 pts/dts 与显示顺序。

- 只增量：优先按函数边界给**完整函数替换体**或精确 unified diff（标注当前 HEAD 行号）；新增成员/字段/枚举/开关必须给声明、初始化、重置、env 读取落点。
- 开关名沿用 `PS2X_MPEG_ZERO_COPY`（默认 0）；`PS2X_MPEG_AB_VERIFY`（如已有则沿用，否则给最小新增并默认 0）做 A/B 逐像素对照；缺库自动降级与现有 `ps2_ffmpeg_config` 一致，不改/不删真实 DLL。
- 保留现有 recorder/capture hook、音频轨、FFmpeg 版本探测与离线降级逻辑；本轮不重构音频重采样。
- 禁止游戏名/特定地址/纹理尺寸特化；目标 i3-4170/HD4400/12GB UMA，帧池容量按内存预算保守给定并可 env 调。

## 必须交付

1. **函数级落点清单**：`MpegFfmpegDecoder`（以 HEAD 实际类名/函数为准）中 `feed`、`receiveFrame`/取图、`convertFrame`/sws 转换、`flush`、`seek`/`reset`/`close`、错误与缺库分支分别改哪里；给行号、旧逻辑摘要、新逻辑与回退条件。
2. **最小可编译/可落子集**：若 MPEG.cpp 已 102KB，不要求重发整个文件，可按 `=== FILE: ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp ===` 给**需要替换的完整函数体**（每个函数一个完整代码块，注明替换位置）；新增 include/成员/辅助函数给完整片段。若需要修改 `ps2_mpeg_frame_pool.{h,cpp}`，给完整文件或精确补丁。
3. **帧生命周期**：解码输出帧（AVFrame 引用/拷贝）、RGBA 输出缓冲、池槽 acquire/release、帧序（decode order 与 display order）、CBR/VBR 与跳帧、异常路径释放；说明 `av_frame_unref`/`av_packet_unref` 与自定义 free 回调的配对。
4. **sws 复用**：按输入宽高/像素格式/输出格式缓存 `SwsContext`，格式变化时重建并释放旧上下文；线程安全（若 decode 与消费跨线程）沿用现有锁，不新增无界队列。
5. **逐像素等价自检**：给可编译 smoke/单元测试或离线脚本设计（可落 `tests/` 或 `smoke/`），至少覆盖：
   - 固定 YUV 帧的 RGBA 期望（含 YUV→RGB 系数/范围、stride/对齐、alpha）；
   - 池循环复用多帧后无串帧、无越界、无帧序颠倒；
   - flush/seek/reset 后池状态干净；
   - 注入分配失败/`sws_getContext` 失败/缺库时回退旧路径且输出与 A/B 一致；
   - `PS2X_MPEG_ZERO_COPY=0` 与 `=1` 的逐字节/逐像素统计（最大差、差像素数、首差位置），容差只允许转换算法本身的量化差并明确阈值；默认 0 必须零行为变化。
6. 编译命令、运行命令、预期日志字段（池命中/未命中/回退原因/释放数）、未做真机/真实视频时的待验证项。

## 前情：round10 已产出但尚未确认合入的 MPEG 补丁（请复核 HEAD 后去重/修正，不要重复覆盖）

round10 `code_q2/patches/q_01..q_05` 是按当时 MPEG.cpp 截断续写的函数体；若与当前 HEAD 行号/签名不一致，以当前嵌入源码为准并给可应用的精确补丁。round10 还落地了 `ps2_ffmpeg_config` 权威版（见下）。

## 子代理1 审计补充（最新，范围收敛）

- **`SwsContext` 已在 HEAD 缓存复用**；剩余每帧热点主要是 RGBA 输出缓冲分配/拷贝（以及必要的格式转换）。本轮最小子集优先做：**池化 `AVFrame`/输出帧槽 + 在实际消费点（取画/写回）转换**，不要把重点放在重复创建 sws。
- **round10 q02–q05 的 sink 重构不能直接套用**：当时按旧 MPEG 结构写的 feed/sink 拆分与当前 HEAD 行号、函数边界和类成员可能不一致；必须以当前嵌入的 102KB MPEG.cpp 为准，只给可应用的函数替换块。
- 帧池满、`av_frame_alloc/get_buffer` 失败、`sws_scale` 失败、消费端异常/提前退出、flush/seek/reset 等路径必须释放槽并回退旧的每帧 vector 路径；逐像素 A/B 与帧序/stride 测试作为合入门槛。
- **RAW8 暂不算通**：`sceMpegGetPictureRAW8` 在 HEAD 仍为 TODO/未支持；不要为 RAW8 编造成功路径或把它纳入本轮“已验证”范围，最多保留明确的未实现拒绝/回退与测试标记。

## 嵌入源码

<<<FILE:ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_mpeg_frame_pool.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_mpeg_frame_pool.cpp>>>
<<<FILE:ps2xRuntime/include/runtime/ps2_ffmpeg_config.h>>>
<<<FILE:ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_01_补丁代码_函数级完整替换片段.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_02_续_MPEG_cpp_零拷贝池最小子集_接截断点_MpegFfmpegD.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_03_续_MPEG_cpp_零拷贝池最小子集_接截断点_MpegFfmpegD.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_04_续_MPEG_cpp_零拷贝池最小子集_接截断点_MpegFfmpegD.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_05_续_MPEG_cpp_零拷贝池最小子集_接截断点_MpegFfmpegD.cpp>>>
<<<FILE:dx11_work/02_agx/round10/code_q2/patches/q_11_1_编译与离线自检命令_Windows_PowerShell.txt>>>

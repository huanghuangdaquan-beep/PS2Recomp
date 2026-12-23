# 续问（round10 Q2，承接上一条截断回复）

上一条回复在 ① MPEG.cpp 零拷贝池补丁的代码块内被截断（最后可见：`PS2_IF_AGRESSIVE_LOGS({ std::cerr << "[MPEG:feed] inSize=" << size << " parsed=" << totalParsed << "`）。请**从该截断点继续**，不要重述已给的落点/配置口径。

请补齐并给完整可编译代码（完整函数体/完整文件，围栏成对闭合；不省略 include/成员；新路径默认 0，env 名+字段+默认值+读取落点齐全；保留旧路径/手写混音回退）：

1. **续完 ① MPEG.cpp 零拷贝池最小子集**：从截断的 feed 函数继续；帧获取/回收/帧序（解码序 vs 显示序）/清池/异常路径；申请失败或池不可用回退旧路径（每帧 rgba vector resize）；`PS2X_MPEG_ZERO_COPY` 默认 0；帧池容量与内存上限（12GB UMA）。补齐 MPEG.cpp 其余函数级补丁与必要的池接入文件（`ps2_mpeg_frame_pool` 头/实现如需调整给完整片段）。

2. **② 音频混音/输出点挂 swresample 完整补丁**：挂接点 `ps2_audio_stream.cpp` Spu2AudioOutput::submit / `onAudioPcmS16` 现有混音与输出点（完整函数体）；源/目标采样率、声道布局、样本格式（S16/FLT）、frame 计数与缓冲；重采样前/后混音顺序；`PS2X_AUDIO_SWR_RESAMPLE` 默认 0；AB 对照 `PS2X_AUDIO_SWR_AB_VERIFY`（默认 0）对 swresample 与手写路径输出做样本级/容差对照并记录偏差，超阈值回退手写；同率同声道直通 no-op 口径。

3. **③ 缺 DLL 实机降级验证（不改/不删真实 DLL）**：env 隔离指向空目录（`PS2X_FFMPEG_DIR`、`PS2X_FFMPEG_DISABLE`、PATH 隔离）；给 `ps2_ffmpeg_config` 改造补丁（探针路径解析、强制缺失判定、开关自动关闭与日志口径）；预期：任一库缺失时 ipuFfmpegDecode/audioSwrResample/recordEnabled/mpegZeroCopy 对应开关自动关闭、recordThreads 钳 2、截图 PNG/BMP 魔数自检、回退 CPU/无 FFmpeg 路径；离线自检在空目录隔离下的复现步骤与断言；说明 `CopyFfmpegDlls.cmake` 与权威版变量名不兼容的最小处置（不破坏 HEAD POST_BUILD 拷贝）。

4. **④ capture/recorder 现状复核**：三后端 capture hook 与 recorder submit 时机、截图参数是否需要补；需要则给最小补丁（submit 帧边界、pts/帧序、截图尺寸/格式），不需要则说明现有口径为何足够。

5. 自检断言、编译/运行命令、预期开关状态与日志字段；未达标标待真机复测，不臆造 PASS。

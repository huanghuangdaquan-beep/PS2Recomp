# round11 回执汇总（子代理2）

工作目录：`C:\Users\nb\Desktop\ps2recomp\dx11_work\02_agx\round11\`。Q1–Q5 与追加 Q6/Q7 均取得 **Neon High** 权威回执并完成抽取；未改 `_common.md`、round10 及以前文件和源码树。

## 1. 回执与抽取

| 题号 | 权威回执 | convId / 最终 requestId | 模型/闭合/字节 | `code_qN` 代码文件 |
|---|---|---|---|---:|
| Q1 B1_B2+B3 | `live/reply_01.md` | `c_dd664be1c6ec905d` / `r_071c05285b1666c4` | Neon High；closed=True；31173B | 12 |
| Q2 B6+B5_B8 | `live/reply_02_02r.md`（首轮 `reply_02.md` 截断，8643B） | `c_0fcb0fb906383387` / `r_13716eb404682db1` | Neon High；closed=True；40536B | 16 |
| Q3 MPEG 零拷贝 | `live/reply_03.md` | `c_793d6d39e1bf1503` / `r_d6c6e41ba74e83f5` | Neon High；closed=True；111855B | 11 |
| Q4 feedback 尖峰 | `live/reply_04.md` | `c_d845ccd7665838e0` / `r_5983184318592e1f` | Neon High；closed=True；53707B | 14 |
| Q5 CT16/CT16S | `live/reply_05_05r.md`（首轮 `reply_05.md` 截断，21581B） | `c_b43862adff959330` / `r_080b11f197a37340` | Neon High；closed=True；15429B | 8 |
| Q6 GL 残留 | `live/reply_06.md` | `c_e93184931a82d90b` / `r_752b0d503f117d11` | Neon High；closed=True；28050B | 17 个代码片段（另存原始回执与 manifest） |
| Q7 MPEG 最小补丁 | `live/reply_07.md` | `c_fc0875a08c22621a` / `r_23357c21b832bfa8` | Neon High；closed=True；55946B | 41 个代码文件：39 个锚点补丁、独立测试、编译脚本（另存原始回执/manifest/抽取说明） |

- 计数不含 `manifest_extract.txt`；抽取器为 `_extract_round11.ps1`，数组参数用点-source `@('...')`。
- Q1 首次投递因上级消息到达被中断（无 conv/闭合），补入审计点后整题重发；失败与 TLS 探针见 `agx_retry_log.md`。
- 所有最终回执均人工核对「实际响应模型: Neon High」；无 Helium 降级抽取。

## 2. 每题一句话裁决

1. **Q1**：B3 的 `0x802828FF` 不是通道错位，R/A 已正确，差异来自颜色/混合/格式转换与 host 覆盖时序；B1_B2 还需同时修纹理/CLUT 失效、非零 FBP/UV 页地址与 GL Present alpha 归一化（CPU `gs_cpu_backend.cpp:4669-4673` 强制 255，GL PBO 直读缺少等价处理）。
2. **Q2**：B6 `98304` 主要是 Path C 新建/扩容 RT 未初始化或高度/alpha 输出契约不一致，应先只读查找并在不安全扩容时回退 CPU；B5/B8 双源能力已确认（`0x88FC=1`），重点改为 PS2 负差整数舍入、Alpha 保留和定点/CPU 兜底，断言不放宽。
3. **Q3**：`SwsContext` 已缓存，剩余热点是每帧 RGBA 分配/拷贝；最小子集改为池化帧槽+消费点转换，默认 `PS2X_MPEG_ZERO_COPY=0` 不建池、保留旧路径，满槽/转换/异常/seek/flush 回退并做逐像素与帧序等价；RAW8 仍受 `sceMpegGetPictureRAW8` TODO 限制，不宣称打通。
4. **Q4**：21.6ms 缺乏算法复杂度证据，更像 OS 调度/线程抢占或外层计时混入 GPU/等待；代码另有缓存未 reserve、4096 槽 O(N) LRU、跨线程堆锁等 20–150µs 级抖动。建议分段 QPC+线程 CPU 时间+绑核/关 worker 隔离复测，并给增量优化与测试。
5. **Q5**：默认关时 DX11 走 linear、CPU 走 GSMem swizzle 且 eval 缺少 C16 拒收门，是最可能的“未实现布局被当作渲染错误”；复用既有 `enableSwizzleC16`/`PS2X_DX11_SWIZZLE_C16`（默认 false）补齐 CT16/CT16S 拒收原因、统计与 CPU 回退，不默认开 C16、不改阈值。
6. **Q6**：B5_B8 的关键已证实错误是 `kGlOneMinusSrc1Alpha` 被写成 `0x88FA`（`ONE_MINUS_SRC1_COLOR`）且双源 active/FS 失败降级未贯通；B1_B2 还要补自检 `dispfb1`、CLUT GSMem swizzle 与写前源纹理/CLUT 冲刷；B3 主要是内部重心插值截断/舍入差异（边缘 coverage 仍需 dump 分类）；B6 的 1830 像素几何上对应奇片 provoking vertex，应优先在 CPU 参考后端核实，不能盲改 GL。
7. **Q7**：复核当前 HEAD 后发现池化已接入（`MPEG.cpp:208/249/258/497/2518` 等），因此未再给整段 decoder 重写，改为六个收口点：无 FFmpeg 桩缺失、`pushDecodedFrame` 后读 `repeat_pict` 已被 move 清零、feed 失败未清理已入池帧、消费异常漏 `popFront` 与每帧 RGBA 分配、池满背压仍按 8 帧放行、池边界校验和 `PS2X_MPEG_AB_VERIFY/PERF_LOG` 未消费；附离线/真机双层 A/B 测试。RAW8 仍保持 TODO 排除。

## 3. 给子代理3 的落地顺序

1. Q1+Q2 同属 GL Present/RT/alpha/混合修复，建议合并为一组按函数边界应用，先跑 `gl_b1_b8_selfcheck` 与现有 11 项回归；真机结果未出前保留默认关/CPU 回退。
2. Q5 是独立的默认关 CPU 回退+拒绝原因补丁，风险低，可与 GL 修复并行合入；不要把“回退计数正确”误报为 GPU CT16 已支持。
3. Q3 MPEG 池化需严格按当前 HEAD 行号重放，round10 `q02–q05` 的 sink 重构仅作参考；先合帧池/消费点与 A/B 测试，RAW8 明确排除。
4. Q4 先落地无行为变化的埋点/隔离测试与小的 reserve/批处理优化；21.6ms 根因在真机/ETW 或线程时间证据出来前不做激进重写。
5. 编译命令、环境变量矩阵和待真机项分别见各 `code_qN/patches` 末尾 txt；本轮未在本地编译/运行，不能宣称 PASS。
6. round11b Q6 应按“B5_B8 枚举/双源状态 → B1_B2 自检请求与 CLUT/写序 → B3 舍入分类 dump → B6 CPU 奇片顶点”的顺序小步合入；B6 在 CPU 后端证据未闭合前不要改 GL 几何。Q7 必须基于当前已接入的池化代码做锚点补丁，先修编译阻断、`repeat_pict` 时序、feed 失败清理和消费异常队列错位，再跑离线测试与 FFmpeg 集成测试。

## 4. 未完成/限制

- 无整题失败；Q2/Q5 经历一次截断续问，Q1 经历一次中断重发。
- 未改动任何源码、round10 及以前目录、`_common.md`；新增内容仅在 `round11/`（含参考片段 `ref_cpu_present_alpha_4640_4700.txt`）。
- round11b 未编译、未运行补丁或测试；Q6 的 B3/B6 剩余边界分类和 Q7 的 FFmpeg 真机集成结果仍需本机验证。Q7 测试/编译脚本因回执缺少代码围栏，由抽取说明按原文行范围恢复，未改写测试断言。

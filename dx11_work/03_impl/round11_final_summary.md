# round11 总汇总（子代理1 审计 → 子代理2 agx Q1–Q7 → 子代理3 三轮落地实测）

工作区：`C:\Users\nb\Desktop\ps2recomp`（feat/dx11-gs-backend @ `0681ef2`，round6–11 改动未提交、新开关默认 0）。未 commit/clean/删任何文件/日志/产物；备份目录：`backup_round11_q1q2\`、`backup_round11_q5\`、`backup_round11b_mpeg\`、`backup_round11c_q6\`、`backup_round11c_mpeg\`。agx 回执：`02_agx\round11\live\reply_0{1..7}*.md` + `code_q1..q7\`，摘要 `round11_summary.md`。

## 1) OpenGL 剩余 4 组 FAIL —— 部分清零：B5_B8/B7/B4 已 PASS；B1_B2/B3/B6 仍残差（未改断言）

已落地（Q1/Q2/Q6 回执）：
- `PS2X_GL_PRESENT_KEEP_ALPHA`（默认 0）：GL 路径 C（PBO 直读）按 GL 紧行步长做 alpha=255 归一化，对齐 CPU `normalizePresentationAlpha`。
- `kGlOneMinusSrc1Alpha` 误写 `0x88FA` → `0x88FB`；`EvaluateGlBatch` 增 `dualSourceActive`，真实双源 Program 链接失败时降级单源；双源 FS 先量化 alpha 到 8-bit 再按 `aByte/128` 求因子；未纹理化且顶点 alpha>0x80 的批次保留 CPU 回退（PS2 因子可 >1，GL 会饱和）。
- CLUT 解码改走 `GSMem::ReadCT32/ReadCT16/ReadCT16S`（CSM1 T8/T4、CSM2 坐标）；`WriteVram` 对挂起批次纹理页/CLUT 页/单像素页做交集冲刷 + `vramWriteEpoch_` 失效。
- 自检 `MakePresentReq` 补 `dispfb1`；`PS2X_GL_DUMP_DIFF=1` 仅分类打印，不改 PASS 条件。

实测 `gl_b1_b8_selfcheck`：

| 用例 | round10c | round11c 默认 | `DUAL=1` | `KEEP_ALPHA=1` 对照 |
|---|---:|---:|---:|---:|
| B1_B2 | 65536 | **8528**（首差 (64,0) CPU 33,22,11 vs GL 0,0,0；readvram E04020 vs 112233） | 8528 | 65536（旧 alpha 复现） |
| B3 | 65536 | **82**（全部 1-LSB，首差 (151,141) FE vs FF） | 82 | 65536 |
| B6 | 98304 | **1830**（edge 1770 / other 60，首差 (79,20) 红绿互换） | 1830 | 98304 |
| B5_B8 | 2500 fallback=1 | **diff=0 PASS**，fallback=1（`FIX=0xC0>128` 源 alpha 超 1 系数保护） | **diff=0 PASS**，fallback=1 | 0 / fallback=1 |
| B7 / B4 | PASS | PASS | PASS | — |

未闭环根因：B1 = CPU `WriteVram/ReadVram` 缓存与纹理上传 epoch 一致性；B3 = CPU 定点截断 vs GPU 舍入归属未定；B6 = CPU TRISTRIP 奇片 provoking vertex（回执建议不盲改 GL）；B5 的 fallback=1 为合法超范围 alpha 保护，不按“DUAL=1 必须为 0”改计数。回归：gl_hw/gl2/gl3/cpu_present/gs_compare 全 PASS（`round11c_reg_*`）。

## 2) FFmpeg MPEG 零拷贝池接主线 —— 已落地
- `Kernel/Stubs/MPEG.cpp`：入池/消费点 sws_scale 转换/满槽与格式回退/flush-reset 接入；`receiveFrames` 在 `av_frame_move_ref` 前捕获 `repeat_pict`；feed 失败按 FIFO 物化池帧；尺寸/分配异常弹出池槽；`mpegDemuxBackpressured` 感知 `isZeroCopyPoolFull()`；池在关或无 DLL 时不预分配；`pushDecodedFrame/convertFrontToRgba32/popFront` 边界校验。
- 开关：`PS2X_MPEG_ZERO_COPY` 默认 0（关=现状），新增 `PS2X_MPEG_AB_VERIFY`（默认 0）、`PS2X_MPEG_POOL_CAPACITY`（默认 4，[2,8]）；RAW8 仍 `TODO_NAMED`。
- 自检：`round11b/11c_mpeg_zero_copy_selfcheck` **EXIT=0 ALL PASS**：322×242 `diffPixels=0 maxDiff=0`；24 帧穿 4 槽 `pushed=16 popped=16 missFull=8 swsRebuilds=4`；reset=3；故障/缺库降级 PASS。Q7 独立测试 Layer1 离线 **PASS**；Layer2 FFmpeg 层停在其自身 `0xCC` 尾列断言（EXIT 0xC0000409，未改其断言；生产零初始化路径 diff=0）。
- 编译：runtime 31.4s / 13.1s，自检 8.1s / 4.8s，0 error。

## 3) 反馈引擎 max 尖峰 —— 分段观测落地，归因为抢占/等待，暂不默认开
- 36000 帧默认：avg=4.02µs、p95=4.50µs、max=2174.10µs；**tick min/med/p95/p99/max = 1.50/2.40/4.40/43.00/2173.70µs**；**commit p99=0.20µs / max=125.70µs**；进程 CPU 总 156ms；worker idle 0.00%；convergence=300、cache=49152B、switches/rollbacks=0；hash `0x57A7EF4DEBB5E105` 双跑一致。
- 绑核（`PS2X_ISOLATE_AFFINITY=1`，默认 0）：tick med=1.80、p99=42.70、**max=13747.40µs**、CPU 125ms → 绑核不消除长尾，排除跨核迁移；commit 非来源；墙钟与 CPU 严重不成比例 → 判为 OS 抢占/DPC/同物理核占用抖动，非 O(N) 扫描（次级 reserve/O(N) LRU 属 20–150µs 量级，未改）。
- 结论：**`PS2X_FEEDBACK_*`/`PS2X_RECOMP_FAST_DISPATCH` 维持默认 0**。验收口径建议：真机/ETW 或逐线程 CPU 时间 + 重复次数，以 p99 而非单次 max 作为主指标。

## 4) CT16/CT16S 默认关残留 DIFF —— 已清零
- 新增 `GSDx11RejectReason::UnsupportedC16Layout`（追加末尾）+ `enableSwizzleC16`（`PS2X_DX11_SWIZZLE_C16`，别名 `PS2X_GS_SWIZZLE_C16`，默认 0），`hwEvaluate` 在默认关时拒绝 CT16/CT16S 走既有 CPU 精确 GSMem swizzle；`rejectCounts_` 复用。
- 严格默认环境：**G_Solid_CT16 diff=0/65536 `c16Fallback=1` PASS**（原 1154 消除）、**H_Solid_CT16S diff=0 `c16Fallback=1` PASS**（原 1198 消除）；C/D/E/F/I 保持 PASS；开 `EDGE_COVERAGE+TEX_MIRROR_LAYOUT` 后 A、B 也 PASS（EXIT=0）。C16=1 的 GPU 原生路径未在 HD4400 上验证，不得报为已支持。

## 可默认开的开关建议
- **可开**：无新开关建议改为默认 1；`PS2X_DX11_SWIZZLE_C16` 保持默认 0（默认关经 C16 拒收门已精确 PASS，是“关即正确”口径）。
- **保持默认 0**：`PS2X_FEEDBACK_*`/`PS2X_RECOMP_FAST_DISPATCH`（max 长尾未闭合）、`PS2X_GL_DUAL_SRC_BLEND`（B5 diff=0 但 fallback=1 保护未撤）、`PS2X_GL_PRESENT_KEEP_ALPHA`（仅诊断）、`PS2X_MPEG_ZERO_COPY`（自检 PASS 但缺真机码流端到端）、`PS2X_VU1_NATIVE`/`PS2X_DX11_PRESENT_HELPER`（回归绿但缺真机验证）。

## 回归（最终）
vu_headless 默认/Native1 均 128 PASS（hash `0x68be8e93b860bb2b`）、ee_table PASS、feedback 4 链 PASS、gl_hw/gl2/gl3、cpu_present pixel_match PASS（3.252ms/帧）、gs_compare PASS、dx11_compare 默认 G/H PASS（A/B 为既有 opt-in）。编译：GL runtime 10.55s / 10.80s、MPEG runtime 13.14s、各 smoke 4.8–15.6s，均 0 error。

## 日志
`dx11_work\03_impl\round11_impl_report.md`（§11.1–§11.10）、`round11*_selfcheck_*.txt`、`round11*_build_*.log`、`round11c_*`；审计 `01_experience\round11_{optimization_directions,agx_questions,coverage_check}.md`。
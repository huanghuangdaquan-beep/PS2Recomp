# 取码阶段 · 批次 1 续：补完 regs.h + pages.h + perf_ladder.h

上一轮 `gs_dx11_config.h` / `.cpp` 已完整；`gs_dx11_regs.h` 在 `DecodeAlphaReg` 签名处中断，`pages.h`、`perf_ladder.h` 未产出。请从断点继续，交付以下 3 个文件的**完整源码**，代码块标注落点路径。

## 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h`（补完）

已在上一轮给出的结构体（不要改动字段名）：`GSDecodedTestReg`、`GSDecodedAlphaReg`、`GSDecodedClampReg`、`GSDecodedTex1Reg`；`DecodeTestReg` 已完整。请补完：

- `DecodeAlphaReg(uint64_t alpha) noexcept`：`A=alpha&3`、`B=(alpha>>2)&3`、`C=(alpha>>4)&3`、`D=(alpha>>6)&3`、`FIX=(alpha>>32)&0xFF`。
- `DecodeClampReg(uint64_t clamp) noexcept`：wms/wmt/minu/maxu/minv/maxv 按上一轮结构体位域。
- `DecodeTex1Reg(uint64_t tex1) noexcept`：lcm bit0、mxl bits2-4、mmag bit5、mmin bits6-8、mtba bit9、l bits19-20、k bits32-43（signed 12-bit，按符号位扩展）。
- 辅助解码器：`DecodeFbaReg`（bit0）、`DecodeDtheReg`（bit0）、`DecodeColclampReg`（bit0）、`DecodeScanmskReg`（bits0-1），返回 `bool` 或小结构体。
- 全部 `constexpr` 纯函数；显式 `#include <cstdint>`；不引入 D3D 头。

## 2. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h`（新文件）

`GSDx11PageSet`：4 MiB VRAM 的 8 KB 页粒度位图（512 页 = `uint64_t[8]`）。方法：
- `set(page)` / `clear(page)` / `test(page) const` / `setAll()` / `clearAll()`；
- `orWith(const GSDx11PageSet&)`（并集写回）/ `unionWith(other) const`（返回新集）/ `intersects(other) const` / `isEmpty() const` / `count() const`；
- `static constexpr uint32_t pageOfOffset(uint32_t offset)`；
- `pagesForRect(uint32_t baseByte, uint32_t sizeBytes)`：按字节区间计算闭集页号，越界钳制到 `[0,511]`；sizeBytes==0 返回空集；
- 内部按 512 bit 手写位运算，不依赖 `std::bitset`；显式标准库头。

## 3. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h`（新文件）

header-only `GSDx11PerfLadder`：
- 档位表 `{0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f}`；构造时传入目标 fps（默认 60）。
- `void Update(float fps, uint64_t nowMs)`：降档 `<target−2`、升档 `>target+1`、3 帧死区；降档冷却 2s、升档冷却 6s；稳定 3 秒锁 10 秒；NaN/负值/0 fps 防护（非法输入保持当前档并 `invalidInputs++`）。
- `float CurrentScale() const`；`bool ChangedThisUpdate() const`；`void FormatLog(char *out, size_t cap) const` 输出 `old -> new (fps ...)`；`uint32_t invalidInputs() const`。
- 无 D3D 依赖；不做 RT/depth 热重建（后端职责）。

## 硬性约束

- 完整代码，不要省略号/伪代码；每个文件自包含可编译；缺的标准库头显式包含。
- 与前几轮设计命名一致；设计缺口处注释标 `【实现待定】`，不臆造 API。
- 若本轮仍截断，结尾标注「未完成文件: <路径>」，下一轮我 `-r` 续问补齐。

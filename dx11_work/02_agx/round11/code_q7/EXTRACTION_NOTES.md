# round11b 抽取说明

- Q6：`patches/q_01..q_17` 为回复中的内联代码块；`reply_06_neon_high.md` 是原始 Neon High 回执。
- Q7：`patches/q_01..q_27` 为 `MPEG.cpp` 的锚点/函数补丁，`q_28..q_39` 为 `ps2_mpeg_frame_pool.cpp` 补丁。
- Q7 原始回复没有给 `test_mpeg_zero_copy_ab.cpp` 和 `compile_mpeg_zero_copy_ab.bat` 套代码围栏，抽取器只把末尾 PowerShell 命令误当成 bat；已按 `=== FILE ===` 与 `=== END FILE ===` 的行范围人工恢复：
  - `dx11_work/03_impl/smoke/test_mpeg_zero_copy_ab.cpp`（24164B）
  - `dx11_work/03_impl/smoke/compile_mpeg_zero_copy_ab.bat`（1543B）
- `reply_07_neon_high.md` 保留完整原始回执；本目录所有补丁均未在本机编译或运行。

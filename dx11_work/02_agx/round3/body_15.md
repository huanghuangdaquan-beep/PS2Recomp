# 本轮交付：DX11 修复 #5 —— GPU 命中率放行策略 + 统计计数暴露（accepted/fallback/reject）

对照当前 `gs_dx11_backend.cpp`、`gs_dx11_eval.cpp`、`gs_dx11_backend.h`，给出可落地补丁。

## 现状（逐字引用，作为修改基线）

- `Submit` 已有粗计数：未就绪/丢失 `++fallbackCount_`；拒绝路径 `++fallbackCount_` 并按理由 `++rejectCounts_[rIdx]`；放行 `++acceptedCount_`（backend.cpp 206/221/223/240）。
- 拒绝理由枚举名见 `eval.cpp` `kReasonNames`（OK/DEVICE_UNREADY/PRIM_TYPE/SCISSOR_INVALID/FB_PSM/FBMSK_NONZERO/SCANMSK_ACTIVE/Z_PSM/Z_WRITE_OR_TEST/DATE/ATE/AFAIL_NOT_KEEP/PABE/FBA/FGE/DTHE/COLCLAMP_MASK/AA1/ABE_UNSUPPORTED/TEX_PSM/TEX_CFG_BAD/TEX_HW_OWNED_OVERLAP/TEX_BATCH_OVERLAP/DEGENERATE_OR_CULLED/CAPABILITY_MISSING/MIXED_STATE/BBOX_OVERLAP/TEXTURE_ENABLED）。
- 现状问题：真实游戏绝大多数图元实际由 GSCpuBackend 绘制；漏斗把 ABE、DATE、PABE、FBA、纹理、只读深度等大量拒到 CPU/UAV。

## 修复要求

1. **放行策略**：结合第 11/12/13 轮补丁，给出哪些状态组合可进硬件路径、哪些必须保序回退的清单；未证明安全的状态一律回退，不靠禁回退强行提覆盖率（第 E.13）；覆盖率口径沿用 99.98% / 97.98%，各边际百分比禁止相乘当联合覆盖（R2-80）。
2. **计数容器补全**：`acceptedCount_` / `fallbackCount_` / `rejectCounts_`（按理由枚举）的声明、累加、复位；区分"设备未就绪回退"与"状态不支持回退"；批次数/合并图元数/溢出次数/回退批次数一并纳入。
3. **暴露方式**：给 debug panel 或 env 日志输出口径；诊断开关默认关，关闭时热路径只留 bool 读 + 预测分支，不得常驻字符串扫描（第 E.10）；开关名建议 `PS2X_DX11_DEBUG_STATS`，输出前缀与字段写清。
4. **统计与正确性隔离**：计数不得改变绘制/回退决策；探针互斥判定不得混入独立事件环开关（R2-41）。
5. 给头文件声明与 .cpp 累加/输出代码；不能落地的展示面标「待实测 / 未验证」。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。

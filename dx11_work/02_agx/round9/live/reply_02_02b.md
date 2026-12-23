生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 检查你的 Q2b 细节以修正遗漏内容
模型输出:
### 总结裁决

对照嵌入的 HEAD 源码（`ps2_vu1_detail.h`、`ps2_vu1_upper.cpp`、`ps2_vu1_lower.cpp`、`ps2_vu1_core.cpp`、`ps2_vu1_safety_guards.h`），**HEAD 中的 VU1 精确解释器实现无缺陷**，F1–F9 的异常现象由以下两类根因共同造成：

1. **链接库过期（首要，直接解释 F1 / F4 / F6）**：`compile_vu_headless.bat` 链接的 `dx11_work\baseline_build\ps2xRuntime\Release\ps2_runtime.lib` 与当前 HEAD `ps2_vu1_*.cpp` 不同步。在嵌入的 HEAD 源码下，V12 必然输出 `vf3=(2,2,9,9)`、V03 必然输出 `clip!=0`、V08 必然输出非零 `vf2/vf3`；实测出现 `vf3=(0,0,2,2)`（`dest=0xC` 写到了 Z/W 而未写 X/Y，即旧版 `dest` 位序反转）、`clip=0` 与 `vf2/vf3=0`，说明 `.lib` 仍停留在旧提交。
2. **夹具 `LowerSpecial` 漏置 `| 0x3Cu` 与缺少 E-bit 停机（直接解释 F5 / F7 / F8，及 F2 / F3 / F9 偏差）**：`decodeLowerUsage` / `execLower` 要求 `direct = lower & 0x3Fu >= 0x3Cu` 才进入 `funct2` 分派；原 `LowerSpecial` 漏了 `0x3Cu`，导致 `MFIR`、`ERSQRT/ERCPR/EEXP`、`XGKICK` 全在第 0 周期被判 `reserved` 退出。

---

### 逐条裁决（F1–F9）

#### F1 · V12 `dest` 掩码未写 lane 被覆盖（首要，2 FAIL）
- **结论**：**非 HEAD 实现错，也非 `dest=0xC` 编码错；是 `ps2_runtime.lib` 过期（旧库 dest 位序反转），叠加夹具缺 E-bit 停机。**
- **ISA 正确口径**：PS2 VU1 `dest`（bits 24:21）为 MSB-first：`X=0x8 (bit3)`、`Y=0x4 (bit2)`、`Z=0x2 (bit1)`、`W=0x1 (bit0)`。`dest=0xC
WebChannel 会话已建立并关闭 (SID=YO90oU...ZmTQ)
执行阶段: ROUTED -> STREAMING -> RESUMABLE
实际响应模型: Neon High
会话坐标: conversationId=c_e36330c8b6350a51 requestId=r_ca4c3c9e7e6832d9 responseId=rc_c3d328007538fdf0
生成遥测: 出 528 tok · 解码 8.5 t/s (峰值 35) · 端到端 1.6 t/s · 首字 270.7s · 总 333.1s

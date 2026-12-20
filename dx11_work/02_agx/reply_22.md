生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补充自适应梯子定义及代码规范与构建配置
[Agent 状态] 补写自适应梯子常量定义及规范
[思考] 整理你的最终细节
模型输出:
接续上一轮 G 节中断处，补完 **G、H、I**。

---

### G. 自适应分辨率梯子（续完）

- **核对结论**：**需补丁注释与常量集中声明**；`PS2X_GS_DX11_PERF_LADDER=0` 默认关，不实现自动调度。

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h（顶部集中配置注释与常量）
// 自适应分辨率梯子口径并列声明：
//   - 口径 A（当前状态机实现）：6 档，按目标 FPS 绝对偏移降/升档，2s/6s 冷却，稳 3s 锁 10s
//   - 口径 B（上游补篇记录）：13 档，按目标占比 <92% / >97% 降/升档，15s 锁定期防抖动
// 【重要】两份口径并列，落地前以本机实测为准，不预设 auto 可用；一期 PERF_LADDER=0 默认关闭。
namespace gs_dx11_ladder_profiles
{
// 口径 A（本地 6 档）
inline constexpr std::array<float, 6> kProfileAScales = {0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f};
inline constexpr float kProfileADownDeltaFps = 2.0f;   // fps < target - 2
inline constexpr float kProfileAUpDeltaFps   = 1.0f;   // fps > target + 1
inline constexpr uint32_t kProfileADownCooldownSec = 2u;
inline constexpr uint32_t kProfileAUpCooldownSec   = 6u;
inline constexpr uint32_t kProfileAStableWindowSec = 3u;
inline constexpr uint32_t kProfileALockSec         = 10u;

// 口径 B（上游 13 档，仅留档对照【实现待定】）
inline constexpr std::array<float, 13> kProfileBScales = {
    0.35f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.00f, 1.15f, 1.30f, 1.50f, 
WebChannel 会话已建立并关闭 (SID=HR6uyv...19Yg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_058963b625fe5c5c responseId=rc_cac18aea48df3dcf
生成遥测: 出 466 tok · 解码 138.2 t/s (峰值 153) · 端到端 12.2 t/s · 首字 12.7s · 总 38.2s

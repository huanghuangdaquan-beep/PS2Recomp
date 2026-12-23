# agx 取码会话记录（第 3 棒：round3）

- 项目：`C:\Users\nb\Desktop\ps2recomp`（分支 feat/dx11-gs-backend，HEAD=ad1f68c；raylib 5.5 前端）
- 工具：`C:\Users\nb\.local\bin\agx.cmd`（内部 python 调 `C:\Users\nb\Desktop\agx\bin\agx`）
- 调用模板（主控核实过的唯一可靠方式，禁止 http 模式）：
  `agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -`
  续问同一会话加 `-r <conversationId>`；长中文提示词写 UTF-8 无 BOM `prompt_NN.md`，经 `cmd /c "... < prompt_NN.md > reply_NN.md 2> reply_NN.err"` 重定向传入。
- 回执核对：生效配置行须含 `模型=4 Neon (pro)` 且正文回执须含 `实际响应模型: Neon / 4 Neon`；出现 Hydrogen / Flash-Lite 即丢弃重问。
- 截断规则：代码块未闭合/明显中断 → `-r <conversationId>` 续问“从 XX 处继续，完整输出剩余代码”；多段 reply 原样保留（reply_NN.md / reply_NN_part2.md）；manifest 标注【完整】/【截断/仅片段】。
- 故障：curl (35) schannel SSL/TLS 握手失败 → 等待 10s 重试，最多 3 次。
- 落盘：`round3\code\` 按相对仓库路径还原；`round3\02_agx_round3_summary.md` 给主控看。

## 轮次记录

### 轮 01（2026-12-21 16:2x–16:5x，Asia/Shanghai）— 上游 1060 阻断，未取到任何 Neon 正文

- 命令模板：`agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -`（stdin 重定向自 `prompt_01.md`）。
- 会话坐标：conversationId=（空） / requestId=（空） / responseId=（空）；`generate` mutation 直接返回 `phase=FAILED, code=1060, message="Precondition check failed."`。
- 模型核对：生效配置行只显示 `模型=Neon (pro) [e6fa609c3fa255c0]`（无"4"前缀）；正文回执**未出现**"实际响应模型: Neon / 4 Neon"；不满足验收核对条件，本次结果判失败、丢弃，未据此产出任何代码。
- 截断判定：无代码块；无生成遥测；raw 模式确认服务端在订阅首帧即回 FAILED（非客户端截断、非超时、非 curl 35）。
- 已逐项排除/重试（均仍 1060）：
  1. `agx sync` 与 `agx login --cdp` 重新拉取页面配置/XSRF/模型列表；
  2. 通道 webchannel ↔ http；模型 neon(Pro) ↔ helium(Fast)；feature remy ↔ chat；effort max ↔ low；
  3. 本地代理 65532(nano) ↔ 7897(Clash Verge)；
  4. 续问上一会话 `c_3f8e1cee3bcf9228`；显式 `--mode-id e6fa609c3fa255c0`；
  5. 最小提示词 `hi`/`只回复两个字：正常`，排除提示词长度/内容触发。
- 诊断结论：握手（页面配置、模型列表）成功，但 `generate` 执行被上游以 1060 前置条件拒绝；属账号/区域/entitlement 或服务端灰度门禁，本地 cookie/通道/代理侧未发现可绕过点。**未满足"全部为 4 Neon"验收前提，本轮 P0/P1/P2 代码均未生成。**
- 落盘：`prompt_01.md`（= `_common.md` + `body_01.md`）、`reply_01.md`（271B 错误回执）、`reply_01.err`（0B）留存为阻断证据；其余轮次 body 已写好待上游恢复后按 `_agx_run.ps1 -N <NN>` 顺序执行。

（后续轮次恢复后逐轮追加：时间 / 命令 / conversationId / requestId / responseId / 模型核对 / 是否截断 / 要点 / 产物）

### 收尾复核（2026-12-21 16:5x）

- 再次以最小提示词 `hi` + webchannel/neon/low/raw 复核：`generate` 仍 `phase=FAILED, code=1060, Precondition check failed.`，conversationId/requestId/responseId 仍为空。
- 核对结论：上游阻断未解除；本轮未产生任何可计入 4 Neon 验收的正文。`ps2xRuntime/` 源码未改、未 git commit、未做 clean/reset；`dx11_work/02_agx/` 既有 prompt_01..30 / reply_01..30 / code / code_v2 / conversation.md / 02_agx_summary.md 均原样保留。

### 退避重试窗口（2026-12-21 18:07–18:27）— 20/20 仍 1060，窗口用尽

- 执行脚本：`_agx_retry.ps1 -MaxAttempts 20`；奇数尝试新会话，偶数尝试续问 `c_3f8e1cee3bcf9228`；每次间隔 30–60s 随机退避；最小提示词 `probe.txt`（"收到请回复两个字：正常。"）探测上游是否恢复，成功后再按 `_agx_run.ps1 -N <NN>` 进入 20 轮取码。
- 完整逐条记录（时间/命令/完整回执/坐标/模型核对/判定）：`agx_retry_log.md`（20 条 + 结束结论）；回执原文在 `retry/probe_01.md … probe_20.md`。
- 结果：20 次尝试全部 `phase=FAILED, code=1060, message="Precondition check failed."`；conversationId/requestId/responseId 均为空；生效配置行 `模型=Neon (pro) [e6fa609c3fa255c0]`，正文无"实际响应模型: Neon"，无遥测，未命中 Hydrogen/Flash-Lite 降级。
- 通道/代理/会话形态覆盖：webchannel；代理 127.0.0.1:65532；新会话 ↔ 续问旧会话交替；effort max；feature remy。日志 stderr 诊断：http_status=200，bl=boq_gemini-web-uiserver_20261218.13_p0，mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY，retried=1。
- 结论：**窗口用尽仍 1060**。本地未发现可绕过点；未取得任何可计入 4 Neon 验收的正文，P0-1/P0-2/P1/P2 代码与设计结论均未生成。`code/` 目录本轮无源码落盘；既有 `prompt_01.md`/`reply_01.md`/`conversation.md`/`manifest.md`/既有 `02_agx` 产物均未删除、未覆盖。
- 未做的事：未改 `ps2xRuntime/` 源码、未 git commit、未碰 `dx11_work/03_impl/`、未删 CMakeCache/_deps/构建产物。
- 待人工恢复：`agx login --cdp-login` 用可见专用浏览器完成一次 Google 登录续期；上游门禁解除后，按 `body_01.md … body_20.md` 顺序逐轮取码，新轮次 prompt/reply 用新文件名（`prompt_02.md`… 或 `retry/` 子目录，写前 Test-Path）。

### 退避重试窗口2（2026-12-21 18:30–18:40）— 10/10 仍 1060，窗口2 用尽

- 执行脚本：`_agx_retry2.ps1 -MaxAttempts 10`；奇数新会话，偶数续问 `c_3f8e1cee3bcf9228`；间隔 45–60s；最小提示词探测。
- 状态预检（只读，未改配置/未动 cookie）：`agx status` Cookie 17 键、核心登录=完整、WebChannel 签名可用、已登录；`agx account list`/`accounts` 单账号 default [Pro] 就绪（来源 cdp），无第 2 账号；`agx models` Neon pro [e6fa609c3fa255c0 | MODE_CATEGORY_PRO]、Helium fast、Auto flash-lite 均列出。账号/登录态正常，1060 为上游前置条件门禁，非 cookie 过期。
- 逐条记录：`agx_retry_log_3.md`（10 条 + 结束结论）；回执原文 `retry2/probe_01.md … probe_10.md`（含 `.err`）。
- 结果：10 次全部 `phase=FAILED, code=1060, Precondition check failed.`；conversationId/requestId/responseId 均空；正文无"实际响应模型: Neon"、无遥测；未命中 Hydrogen/Flash-Lite 降级。
- 结论：**窗口2 仍 1060**。未进入 round5 Neon 审查，未按 body_01..20 取码；`code/` 仍无源码落盘；既有文件未删除/未覆盖。

# agx 退避重试日志 · 窗口2（round3）

- 启动时间: 2026-12-21 18:30:20
- 模板: agx.cmd chat -m neon -e max --mode webchannel --feature-mode remy --output-format text --color never --timeout 1500 --markdown raw -
- 规则: 奇数尝试新会话，偶数尝试续问 $ResumeId；间隔 45-60s；出现 Hydrogen/Flash-Lite 判失败；1060 判上游阻断。
- 状态预检（只读，未改配置/未动 cookie）:
  - gx status: Cookie 17 键 | 核心登录=完整 | WebChannel签名=可用 | 登录状态=已登录 | 账号 email=huangh....com authuser=0 | 模型=Neon (pro) | 最近会话 c_3f8e1cee3bcf9228。
  - gx account list / gx accounts: 单账号默认模式；default [Pro] 就绪，来源=cdp；模型(3): Auto/Helium/Neon；无第 2 账号。
  - gx models: Neon pro [e6fa609c3fa255c0 | MODE_CATEGORY_PRO] 可用；Helium fast；Auto flash-lite。
- 不删除/不改写既有文件；本日志为新文件。
## 尝试 1 (2026-12-21 18:30:20) — 新会话
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-" < probe.txt
- 回执文件: retry2/probe_01.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=mFpgyF...0JCQ) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:27:23 f_sid=41644743 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 49s 后进行下一次尝试

## 尝试 2 (2026-12-21 18:31:21) — 续问 c_3f8e1cee3bcf9228
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-r" "c_3f8e1cee3bcf9228" "-" < probe.txt
- 回执文件: retry2/probe_02.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=YkEuxP...pKXA) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:31:29 f_sid=12641988 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 54s 后进行下一次尝试

## 尝试 3 (2026-12-21 18:32:30) — 新会话
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-" < probe.txt
- 回执文件: retry2/probe_03.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=qt0HbP..._nNA) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:31:29 f_sid=12641988 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 48s 后进行下一次尝试

## 尝试 4 (2026-12-21 18:33:29) — 续问 c_3f8e1cee3bcf9228
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-r" "c_3f8e1cee3bcf9228" "-" < probe.txt
- 回执文件: retry2/probe_04.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=Xh-SdR...K6EQ) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:33:37 f_sid=-3487985 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 55s 后进行下一次尝试

## 尝试 5 (2026-12-21 18:34:39) — 新会话
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-" < probe.txt
- 回执文件: retry2/probe_05.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=RtS_7m...8YEQ) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:33:37 f_sid=-3487985 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 50s 后进行下一次尝试

## 尝试 6 (2026-12-21 18:35:39) — 续问 c_3f8e1cee3bcf9228
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-r" "c_3f8e1cee3bcf9228" "-" < probe.txt
- 回执文件: retry2/probe_06.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=Yvc_oa...fjww) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:35:47 f_sid=-3832471 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 53s 后进行下一次尝试

## 尝试 7 (2026-12-21 18:36:51) — 新会话
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-" < probe.txt
- 回执文件: retry2/probe_07.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=WBMXDc...-N9g) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:35:47 f_sid=-3832471 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 53s 后进行下一次尝试

## 尝试 8 (2026-12-21 18:37:54) — 续问 c_3f8e1cee3bcf9228
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-r" "c_3f8e1cee3bcf9228" "-" < probe.txt
- 回执文件: retry2/probe_08.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=az0P2Z...Upiw) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:38:19 f_sid=30391660 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 49s 后进行下一次尝试

## 尝试 9 (2026-12-21 18:39:12) — 新会话
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-" < probe.txt
- 回执文件: retry2/probe_09.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=QgoaPb...WjOg) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:38:19 f_sid=71904064 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

- 退避: 等待 46s 后进行下一次尝试

## 尝试 10 (2026-12-21 18:40:06) — 续问 c_3f8e1cee3bcf9228
- 命令: $ "C:\Users\nb\.local\bin\agx.cmd" "chat" "-m" "neon" "-e" "max" "--mode" "webchannel" "--feature-mode" "remy" "--output-format" "text" "--color" "never" "--timeout" "1500" "--markdown" "raw" "-r" "c_3f8e1cee3bcf9228" "-" < probe.txt
- 回执文件: retry2/probe_10.md
- 回执摘录: 生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY | [提示] 上游返回 1060 瞬态拒绝，正在刷新 XSRF 并重试一次... | WebChannel 会话已建立并关闭 (SID=dlQno3...jn5w) | 执行阶段: FAILED | 服务端错误: |   - code=1060 message=Precondition check failed.（提示：上游前置条件瞬时拒绝（1060），可稍后重试一次；对话过程中请勿更换出口代理/网络） |
- stderr: [1060-diag] channel=webchannel http_status=200 bl=boq_gemini-web-uiserver_20261218.13_p0 mode/thinking/feature=MODE_CATEGORY_PRO/THINKING_LEVEL_EXTENDED/FEATURE_MODE_REMY proxy=127.0.0.1:65532 state_mtime=2026-12-21 18:40:15 f_sid=-8690588 retried=1
- 坐标: conversationId=(空) requestId=(空) responseId=(空)
- 模型核对: 配置Neon=True 正文Neon=False 降级模型=False; 遥测=False 代码块闭合=True 截断=True 字节=305
- 判定: **失败: 上游 1060 Precondition check failed**

## 结束: 2026-12-21 18:40:23
- 结论: 窗口2 用尽（10 次）仍 1060 / 未取得 Neon 回执。

# 续问（round10 Q4，承接上一条截断回复）

上一条回复在 `=== FILE: ps2xRuntime/tests/gl_b1_b8_selfcheck.cpp ===` 代码块内被截断（最后可见：`gl.Write` 处，CLUT 改写段中途）。请**从该截断点继续**，不要重述已给诊断结论与已写的夹具头部，不要重开已完成的分析表。

请补齐并给完整可编译代码（围栏成对闭合；完整函数体/完整文件，不省略 include 与成员）：

1. 续完 `gl_b1_b8_selfcheck.cpp`：从截断的 CLUT 改写段继续，补全 B1_B2/B3/B6/B5_B8/B7/B4 全部用例与 `RunGSGlSelfCheckB1ToB8()`；按你上一条结论补 `TextureFlush()`、Present 前 `Flush()`、`colclamp` 设置、ReadVram 前同步；断言口径沿用你上一条列出的严格判据（不降容差）。
2. 后端局部补丁（逐条 B1/B2/B3/B6/B7，完整函数体）：
   - Present 帧尺寸/显示矩形解析对齐（`ResolvePresentationRect`/`MakePresentReq` dispfb1 口径），Path A/B/C 收割帧宽高与 CPU 侧一致；
   - B3 `COLCLAMP=0` 255 不折叠（WRAP 语义 `val & 0xFF`）；
   - B7 跨源 PBO：弃槽后按请求 fbp 重新提交再收割、Path B 清理在途 PBO fence（`DiscardPendingPresentReadbacks` 可见化/调用点）、非阻塞模式首帧/跨源落空处理；`sourceFbp` 溯源与选槽修正。
3. 双源混合 HD4400 判定：`PS2X_GL_DUAL_SRC_BLEND=1` 下 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)` 探针、`GL_ARB_blend_func_extended` 同名/着色器输入约束；不支持或编译失败回退 CPU 的判定与断言；说明 B5_B8 残余 2500（50×50）UNORM8 ±1 LSB 偏差在双源开关下可否消除，不能则保留 CPU 回退保守口径。
4. 逐项默认开条件判定：哪些修复后可默认开、哪些仍必须默认 0；开关 env/字段/默认值/读取落点齐全；保留 CPU 回退。
5. 自检断言、编译/运行命令与预期数字（未达标标待真机复测，不臆造 PASS）。

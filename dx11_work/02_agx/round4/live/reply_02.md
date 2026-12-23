生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 落实 GL 硬件渲染后端的功能补丁与状态管理
[Agent 状态] 修正 xyoffset 顶点变换逻辑
[Agent 状态] 实现基础图元展开与降级逻辑
[Agent 状态] 完善 GLSL 能力探测与回退
[Agent 状态] 配置深度附件管理与同步机制
[Agent 状态] 优化 PBO 双缓冲异步读回
[Agent 状态] 实现纹理页增量上传与同步
[Agent 状态] 硬化 GL 上下文线程访问安全
[思考] 编写中文架构修补方案
模型输出:
### a) `xyoffset` 顶点变换层扣减

**裁决：需修正。** `state.cpp` 已在 bbox 计算阶段扣减 `xyoffset` 并写入 `GSGlBatchKey`，但 `FlushPendingLocked()` 填 uniform 时写死了 `u.xyOffsetX = 0.0f; u.xyOffsetY = 0.0f`，且 `state.cpp` 用 `>> 4` 截断了 12.4 定点小数位。

#### 关键口径说明
1. **12.4 定点→浮点像素与半像素口径**：PS2 `XYOFFSET` 的 `OFX/OFY` 为无符号 12.4 定点（`0..65535`，对应 `0.0..4095.9375` 像素）。顶点 `a_pos.xy` 为未扣减的画布像素坐标，扣减应为 `a_pos.xy - static_cast<float>(ofx) * (1.0f / 16.0f)`（若当前仓库 `GSCpuBackend::DrawTriangle` 明确采用整型截断 `ofx >> 4`，则通过共享辅助函数 `DecodeGsXyOffsetPx()` 统一开关，默认按精确 12.4 除 16，并保留 `PS2X_GL_XYOFFSET_TRUNC=1` 对齐整型截断）。因 FBO 不翻转 Y，GL 像素 `(i, j)` 的采样中心在 `(i + 0.5, j + 0.5)`，与 PS2 顶左像素覆盖规则 `[i, i+1)` 一致，无需额外加减 `0.5`。
2. **视口 / RT 换算与裁剪顺序**：
   - `u_rtSize` 用实际 RT 宽高（`rt.width = fbw * 64`，`rt.height = rt.height`）做 NDC 归一化**完全正确**，不需要用 2048。PS2 的 2048 仅是惯用的画布原点偏移（通常设 `OFX = (2048 - W/2) << 4`），使无符号 `XYZ2` 扣减后落入 `[0, W) x [0, H)`。
   - `xyoffset` 扣减**必须在 NDC 换算之前**（像素空间完成：`pxPos = a_pos.xy - u_xyOffset`，再 `ndcXY = (pxPos / safeRt) * 2.0 - 1.0`）。
   - PS2 `SCISSOR` 为闭区间 `[x0, x1] x [y0, y1]`（已在扣减后坐标系）。送入 `glScissor(x, y, w, h)` 时必须按半开区间 `[x0, x1 + 1) x [y0, y1 + 1)` 与 `[0, rt.width) x [0, rt.height)` 求交，确保既不漏画最右/最底像素，也不越界。
3. **保守回退 CPU 条件**：`ofx > 0xFFFFu || ofy > 0xFFFFu`（超出 12.4 有效位宽）、`scissor.x1 < scissor.x0 || scissor.y1 < scissor.y0`、或任一顶点扣减 `xyoffset` 后超出 PS2 4096 坐标安全范围（`|px| > 4096.0f`，防止环绕语义差异），直接回退 CPU。

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp ===
```cpp
// 落点：ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp 匿名 namespace 内（新增辅助函数）
namespace
{
// 统一 12.4 定点 XYOFFSET 转像素口径，避免 bbox 与 VS uniform 不一致
inline float DecodeGsXyOffsetPx(uint32_t raw12_4, bool truncateToInt) noexcept
{
    if (truncateToInt)
    {
        // 与采用 (ofx >> 4) 整像素截断的 CPU 路径对齐
        return static_cast<float>(raw12_4 >> 4u);
    }
    // 标准 PS2 12.4 定点精确换算（保留 1/16 亚像素精度）
    return static_cast<float>(raw12_4) * (1.0f / 16.0f);
}

// 计算 PS2 闭区间 SCISSOR 在 FBO 不翻转 Y 坐标系下的 glScissor 矩形
inline bool ComputeClampedGlScissor(uint32_t scX0,
                                    uint32_t scY0,
                                    uint32_t scX1Inclusive,
                                    uint32_t scY1Inclusive,
                                    uint32_t rtWidth,
                                    uint32_t rtHeight,
                                    GSGlInt &outX,
                                    GSGlInt &outY,
                                    GSGlSizei &outW,
                                    GSGlSizei &outH) noexcept
{
    if (scX1Inclusive < scX0 || scY1Inclusive < scY0 || rtWidth == 0u || rtHeight == 0u)
    {
        return false;
    }
    const uint32_t x0 = std::min(scX0, rtWidth);
    const uint32_t y0 = std::min(scY0, rtHeight);
    // PS2 SCISSOR 右下角为闭区间，转 GL 半开区间需 +1 并夹紧到 RT 尺寸
    const uint32_t x1 = std::min(scX1Inclusive + 1u, rtWidth);
    const uint32_t y1 = std::min(scY1Inclusive + 1u, rtHeight);
    if (x1 <= x0 || y1 <= y0)
    {
        return false;
    }
    outX = static_cast<GSGlInt>(x0);
    outY = static_cast<GSGlInt>(y0);
    outW = static_cast<GSGlSizei>(x1 - x0);
    outH = static_cast<GSGlSizei>(y1 - y0);
    return true;
}
} // namespace
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_backend.cpp ===
```cpp
// 落点：GSGlBackend::FlushPendingLocked() 中填充 GSGlBatchUniformParams 与设置 Scissor 处（替换写死的 0.0f）
void GSGlBackend::ApplyBatchTransformAndScissorLocked(const GSGlBatchKey &key,
                                                      const GSGlRenderTarget &rt,
                                                      GSGlBatchUniformParams &outUniforms,
                                                      bool &outScissorEmpty) noexcept
{
    const GSGlProcs &gl = device_.Procs();

    // 1) 从批次键恢复 12.4 定点 xyoffset，与 EvaluateGlBatch 保持同一换算口径
    const float ofxPx = config_.xyOffsetTruncateInt
                            ? static_cast<float>(key.xyOffX >> 4u)
                            : (static_cast<float>(key.xyOffX) * (1.0f / 16.0f));
    const float ofyPx = config_.xyOffsetTruncateInt
                            ? static_cast<float>(key.xyOffY >> 4u)
                            : (static_cast<float>(key.xyOffY) * (1.0f / 16.0f));

    outUniforms.rtWidth = static_cast<float>(std::max<uint32_t>(1u, rt.width));
    outUniforms.rtHeight = static_cast<float>(std::max<uint32_t>(1u, rt.height));
    outUniforms.xyOffsetX = ofxPx;
    outUniforms.xyOffsetY = ofyPx;

    // 2) 视口覆盖整个 RT（不翻转 Y，行 0 即 PS2 顶行）
    stateTracker_.SetViewport(gl, 0, 0, static_
WebChannel 会话已建立并关闭 (SID=hPzL0-...7sAw)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_381e115ad69f1ca0 requestId=r_60608f5af613de98 responseId=rc_78a3096b96ba4a0b
生成遥测: 出 1.5K tok · 解码 18.3 t/s (峰值 47) · 端到端 6.9 t/s · 首字 92.4s · 总 217.1s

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
// 落点 3：ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp（需按 HEAD 局部适配）
// 位置 A：FlushPendingLocked() 内 GSGlScopedMakeCurrent guard(*ctx_); 绑定成功后，执行任何绘制状态设置前：
if (ctx_->Caps().adoptedExistingContext)
{
    // 复用外部上下文（如 raylib）时，外部随时会改写 Program/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定
    stateTracker_.InvalidateAll();
    shaders_->InvalidateUniformCache();
    vram_->UnbindTextureAndImageSlots();
}

// 位置 B：FlushPendingLocked() 离开作用域前（guard 析构前），若为 adopted 外部上下文则归零绑定防反污染：
if (ctx_->Caps().adoptedExistingContext)
{
    const GSGlProcs &gl = ctx_->Procs();
    vram_->UnbindTextureAndImageSlots();
    gl.BindFramebuffer(gs_gl_const::kFramebuffer, 0u);
    gl.BindVertexArray(0u);
    gl.BindBuffer(gs_gl_const::kArrayBuffer, 0u);
    gl.UseProgram(0u);
    stateTracker_.InvalidateAll();
}
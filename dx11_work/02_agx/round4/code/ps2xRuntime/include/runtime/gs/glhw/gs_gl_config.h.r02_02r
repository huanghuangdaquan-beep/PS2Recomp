// 落点：ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h 在 GSGlConfig 末尾追加新增开关（均保持保守默认）
    // a) xyoffset 整像素截断开关（PS2X_GL_XYOFFSET_TRUNC=0|1），默认 false（精确 12.4 除 16）
    bool xyOffsetTruncateInt = false;

    // b) [待实测 / 默认 OFF] 允许 TRIANGLESTRIP / TRIANGLEFAN / SPRITE 展开为三角形
    //    env: PS2X_GL_ENABLE_EXPANDED_PRIMS=0|1
    bool enableExpandedPrims = false;

    // c) 强制走 GLSL 330 core 基线（PS2X_GL_FORCE_GLSL330=0|1），默认 false
    bool forceGlsl330 = false;

    // e) 回放逐像素比对模式（PS2X_GL_REPLAY_COMPARE=0|1），默认 false；开启时强制关闭 PBO 异步
    bool replayCompareMode = false;

    // f) 纹理脏页行带增量上传（PS2X_GL_INCREMENTAL_TEX_UPLOAD=0|1），默认 true；置 0 退回整张重传
    bool enableIncrementalTexUpload = true;

    // g) 允许持 mtx_ 下跨线程临时绑定独立隐藏窗口 HGLRC（PS2X_GL_ALLOW_CROSS_THREAD=0|1），默认 true
    bool allowCrossThreadContext = true;
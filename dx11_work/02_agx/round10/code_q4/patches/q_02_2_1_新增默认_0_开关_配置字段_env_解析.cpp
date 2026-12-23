// === PATCH: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h (struct GSGlConfig 内插入) ===
    // [默认 OFF] env: PS2X_GL_PBO_CROSS_SOURCE_SYNC=1
    // pboNonBlocking=true 且发生跨源 FBP 切换时，是否对新源首帧强制阻塞收割本帧 PBO；
    // 默认 0 走保守回退：跨源切帧先拉回显示区脏页再由 CPU 产出并回填权威 sourceFbp，零错帧零漏绘。
    bool pboCrossSourceBlockingHarvest = false;
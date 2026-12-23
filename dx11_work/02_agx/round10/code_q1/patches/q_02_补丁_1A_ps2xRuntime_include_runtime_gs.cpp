// 插入位置：gs_dx11_backend.h，mutable bool gpuWroteSinceSync_ = false; 之后
    // Q5-①：标记自上次 ResolveDirtySlotsToHostVram 后是否有 DSV 槽被绑定写入（避免无 DSV 写时无效遍历）
    mutable bool depthDsvDirty_ = false;
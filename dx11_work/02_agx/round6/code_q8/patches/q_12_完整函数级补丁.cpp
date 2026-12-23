// gs_gl_device.cpp LoadGlProcs 中 glDeleteSync 之后追加：
    requiredOk &= AssignProc(*this, "glGetSynciv", procs_.GetSynciv);
    AssignProc(*this, "glWaitSync", procs_.WaitSync);
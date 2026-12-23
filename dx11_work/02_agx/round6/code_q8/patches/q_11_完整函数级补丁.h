// gs_gl_device.h gs_gl_const 内追加：
inline constexpr GSGlEnum kSyncStatus = 0x9114u;
inline constexpr GSGlEnum kUnsignaled = 0x9118u;
inline constexpr GSGlEnum kSignaled = 0x9119u;
inline constexpr GSGlUint64 kTimeoutIgnored = 0xFFFFFFFFFFFFFFFFull;

// gs_gl_device.h struct GSGlProcs 内 DeleteSync 之后追加：
    void(GS_GL_APIENTRY *GetSynciv)(GSGlSync sync, GSGlEnum pname, GSGlSizei bufSize,
                                    GSGlSizei *length, GSGlInt *values) = nullptr;
    void(GS_GL_APIENTRY *WaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
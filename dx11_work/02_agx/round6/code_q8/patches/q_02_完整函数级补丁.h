void SetDepthState(const GSGlProcs &gl, bool enableTest, GSGlEnum depthFunc, bool writeMask) noexcept;
    void SetDepthDisabled(const GSGlProcs &gl) noexcept;

private:
    bool depthValid_ = false;
    bool depthTestEnabled_ = false;
    GSGlEnum depthFunc_ = 0x0207u; // GL_ALWAYS
    bool depthWriteMask_ = false;
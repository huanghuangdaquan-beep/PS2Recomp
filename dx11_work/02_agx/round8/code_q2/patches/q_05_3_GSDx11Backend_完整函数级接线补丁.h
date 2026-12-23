// 文件顶部前置声明区追加：
class GSDx11NonIndexedTex;
class GSDx11DepthTarget;

// class GSDx11Backend private: 追加：
    ID3D11ShaderResourceView *ResolveNonIndexedTexSrvLocked(const GSPrimitiveBatch &batch,
                                                            bool &outUsedDecodedSlot) noexcept;
    void FlushDepthTargetToHostLocked() noexcept;

    std::unique_ptr<GSDx11NonIndexedTex> nonIdxTex_;
    std::unique_ptr<GSDx11DepthTarget> depthTarget_;
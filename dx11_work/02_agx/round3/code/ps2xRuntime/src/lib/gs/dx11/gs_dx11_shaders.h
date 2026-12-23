// === 增量补丁：在 GSDx11Shaders 中新增双源混合能力探测、Blend/Depth 状态对象缓存与参数级去重 ===
// 需包含：#include "gs_dx11_blend_depth.h" 与 <vector>

public:
    bool InitializeBlendAndDepthStates(ID3D11Device *device) noexcept;
    void ShutdownBlendAndDepthStates() noexcept;

    bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }

    ID3D11BlendState *GetOrCreateBlendState(ID3D11Device *device,
                                            const ps2x::gs::dx11::GSDx11BlendStateKey &key) noexcept;
    ID3D11DepthStencilState *GetOrCreateDepthState(ID3D11Device *device,
                                                   const ps2x::gs::dx11::GSDx11DepthStateKey &key) noexcept;

    // 参数级去重绑定（E.8）：仅在目标状态指针与 blendFactor 完全一致时跳过 OMSet*。
    bool BindBlendAndDepthState(ID3D11Device *device,
                                ID3D11DeviceContext *ctx,
                                const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
                                const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept;

    // 必须在 UnbindAllPipelineResources / 跨路径切换时调用，防止残留缓存状态跳过绑定。
    void InvalidateBoundBlendDepthCache() noexcept;

private:
    struct BlendCacheEntry
    {
        ps2x::gs::dx11::GSDx11BlendStateKey key{};
        Microsoft::WRL::ComPtr<ID3D11BlendState> state;
    };

    struct DepthCacheEntry
    {
        ps2x::gs::dx11::GSDx11DepthStateKey key{};
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
    };

    bool supportsDualSourceBlend_ = false;
    std::vector<BlendCacheEntry> blendStateCache_;
    std::vector<DepthCacheEntry> depthStateCache_;

    ID3D11BlendState *boundBlendState_ = nullptr;
    float boundBlendFactor_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ID3D11DepthStencilState *boundDepthState_ = nullptr;
    bool boundOmStatesValid_ = false;
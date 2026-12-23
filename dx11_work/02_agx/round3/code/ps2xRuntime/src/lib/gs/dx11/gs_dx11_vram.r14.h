// === 增量补丁：在 GSDx11Vram 中新增按页拉回与 Present 显示矩形读回入口 ===
// 需包含：#include "gs_dx11_present.h"
// 并在成员中持有：ps2x::gs::dx11::GSDx11PresentReadback presentReadback_;

public:
    bool PullGpuDisplayRect(ID3D11Device *device,
                            ID3D11DeviceContext *ctx,
                            uint8_t *hostVram,
                            uint32_t hostVramSize,
                            const ps2x::gs::dx11::GSDx11PageMask &displayPages,
                            bool asyncHarvest) noexcept;

    bool PullGpuSelectedPages(ID3D11Device *device,
                              ID3D11DeviceContext *ctx,
                              uint8_t *hostVram,
                              uint32_t hostVramSize,
                              const ps2x::gs::dx11::GSDx11PageMask &requestedPages) noexcept;

    bool PullGpuFull4MiB(ID3D11Device *device,
                         ID3D11DeviceContext *ctx,
                         uint8_t *hostVram,
                         uint32_t hostVramSize) noexcept;
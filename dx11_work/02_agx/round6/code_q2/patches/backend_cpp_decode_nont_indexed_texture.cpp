#include "runtime/gs/ps2_gs_memory.h"

#include <cstdint>
#include <vector>

// R6-D2：经 GSMem 逐像素解 swizzle 生成行优先 RGBA8（R8G8B8A8_UNORM），
// 与 CPU Oracle（GSMem::ReadTexture）共享同一套页/块/列查找表，HLSL 不重复维护寻址。
void DecodeNonIndexedTextureToRgba8(const uint8_t *hostVram,
                                    const GSTex0Reg &tex0,
                                    uint32_t texW,
                                    uint32_t texH,
                                    std::vector<uint32_t> &outRgba8)
{
    outRgba8.resize(static_cast<size_t>(texW) * static_cast<size_t>(texH));
    // tex0.tbp0 为 256B 块号，tex0.tbw 为 64px 页宽单位
    const uint32_t bp = tex0.tbp0;
    const uint32_t bw = (tex0.tbw != 0u) ? tex0.tbw : 1u;
    const uint8_t psm = static_cast<uint8_t>(tex0.psm & 0x3Fu);

    for (uint32_t y = 0u; y < texH; ++y)
    {
        uint32_t *dstRow = outRgba8.data() + static_cast<size_t>(y) * texW;
        for (uint32_t x = 0u; x < texW; ++x)
        {
            uint32_t packed = 0u;
            switch (psm)
            {
            case GS_PSM_CT32:
                // 小端内存序为 R,G,B,A，直接匹配 DXGI_FORMAT_R8G8B8A8_UNORM
                packed = GSMem::ReadCT32(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
                break;
            case GS_PSM_CT24:
                // 高 8 位 alpha 由 PS 按当前 TEXA(ta0/aem) 实时展开
                packed = GSMem::ReadCT24(const_cast<uint8_t *>(hostVram), bp, bw, x, y) & 0x00FFFFFFu;
                break;
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint32_t raw16 = (psm == GS_PSM_CT16)
                                           ? GSMem::ReadCT16(const_cast<uint8_t *>(hostVram), bp, bw, x, y)
                                           : GSMem::ReadCT16S(const_cast<uint8_t *>(hostVram), bp, bw, x, y);
                const uint32_t r = (raw16 & 0x1Fu) << 3u;
                const uint32_t g = ((raw16 >> 5u) & 0x1Fu) << 3u;
                const uint32_t b = ((raw16 >> 10u) & 0x1Fu) << 3u;
                // bit15 展开为 0xFF/0x00，交由 PS 按 >=0x80 实时套用 ta1/ta0/aem
                const uint32_t a = ((raw16 >> 15u) & 1u) != 0u ? 0xFFu : 0x00u;
                packed = r | (g << 8u) | (b << 16u) | (a << 24u);
                break;
            }
            default:
                packed = 0u;
                break;
            }
            dstRow[x] = packed;
        }
    }
}

// 上传到 D3D11 R8G8B8A8_UNORM SRV 纹理的左上角 [0..texW, 0..texH] 子矩形（复用大槽位亦不缩放错位）
void UploadDecodedNonIndexedTexture(ID3D11DeviceContext *ctx,
                                    ID3D11Texture2D *texSrvTex,
                                    const std::vector<uint32_t> &rgba8,
                                    uint32_t texW,
                                    uint32_t texH)
{
    D3D11_BOX dstBox{};
    dstBox.left = 0u;
    dstBox.top = 0u;
    dstBox.front = 0u;
    dstBox.right = texW;
    dstBox.bottom = texH;
    dstBox.back = 1u;
    ctx->UpdateSubresource(texSrvTex, 0u, &dstBox, rgba8.data(), texW * 4u, 0u);
}
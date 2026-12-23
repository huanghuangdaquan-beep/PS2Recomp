#include "runtime/gs/ps2_gs_memory.h"

#include <cstring>

uint32_t GSDx11Vram::ComputePixelOffset(uint32_t psm,
                                        uint32_t baseBlocks,
                                        uint32_t bw64,
                                        uint32_t x,
                                        uint32_t y) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            // 与 HLSL AddrC32Swizzle / AddrC16Swizzle / AddrC16SSwizzle / AddrZ32Swizzle 逐位一致
            return fn(baseBlocks, bw64, x, y);
        }
    }

    // 开关关闭时保持现状线性占位口径，旧行为零改动
    const uint32_t bpp = (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
                          maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
                             ? 2u
                             : 4u;
    const uint32_t stride = (bw64 != 0u ? bw64 : 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return 0u;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        uint16_t val16 = 0u;
        std::memcpy(&val16, hostVram_ + (offset & (vramSize_ - 2u)), sizeof(val16));
        return static_cast<uint32_t>(val16);
    }
    uint32_t val32 = 0u;
    std::memcpy(&val32, hostVram_ + (offset & (vramSize_ - 4u)), sizeof(val32));
    return (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24) ? (val32 & 0x00FFFFFFu) : val32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        const uint16_t val16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + (offset & (vramSize_ - 2u)), &val16, sizeof(val16));
        return;
    }
    const uint32_t aligned = offset & (vramSize_ - 4u);
    if (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24)
    {
        uint32_t oldVal = 0u;
        std::memcpy(&oldVal, hostVram_ + aligned, sizeof(oldVal));
        const uint32_t merged = (oldVal & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + aligned, &merged, sizeof(merged));
        return;
    }
    std::memcpy(hostVram_ + aligned, &value, sizeof(value));
}
static constexpr uint32_t kGsPrivOffsetSmode2 = 0x20u; // 正确偏移：SMODE2 在 0x20，0x40 为 SYNCH1
static constexpr uint32_t kGsPrivOffsetSynch1 = 0x40u;

struct GsSmode2Fields
{
    bool interlace = false; // bit 0 (INT): 0=逐行, 1=隔行
    bool frameMode = false; // bit 1 (FFMD): INT=1 时 0=FIELD(半高场), 1=FRAME(全帧)
    uint8_t dpms = 0u;      // bits 3:2 (DPMS/DPMODE): 0=ON,1=Stand-by,2=Suspend,3=OFF
};

inline GsSmode2Fields DecodeGsSmode2(uint64_t smode2Raw) noexcept
{
    return {(smode2Raw & 0x1ull) != 0ull,
            (smode2Raw & 0x2ull) != 0ull,
            static_cast<uint8_t>((smode2Raw >> 2u) & 0x3ull)};
}
// 落点替换：原 `privBase + 0x40` 改为 `privBase + kGsPrivOffsetSmode2` 后调用 DecodeGsSmode2。
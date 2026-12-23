struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
        uint64_t lastTexFlushEpoch = 0u;
    };

    void DecodeDirectBandToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t y0,
                                 uint32_t bandH,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedBandToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t y0,
                                uint32_t bandH,
                                std::vector<uint8_t> &outIndices) const;
    void CollectDirtyRowBands(uint32_t baseBlocks,
                              uint32_t bwUnits,
                              uint8_t psm,
                              uint32_t width,
                              uint32_t height,
                              uint64_t sinceEpoch,
                              std::vector<std::pair<uint32_t, uint32_t>> &outBands) const;

    bool enableIncrementalTexUpload_ = false;
    std::array<uint64_t, kGsTotalPages> pageWriteEpoch_{};
    uint64_t texFlushEpoch_ = 1u;
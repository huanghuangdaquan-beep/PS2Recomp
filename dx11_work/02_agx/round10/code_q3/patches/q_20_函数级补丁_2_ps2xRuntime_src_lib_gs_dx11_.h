ps2x::gs::dx11::GSDx11PresentHelper presentHelper_{};
    uint64_t vramWriteEpoch_ = 0ull; // VRAM/帧缓冲写入代数，驱动 D9 复用判定
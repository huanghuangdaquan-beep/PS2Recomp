// 仅 PS2X_MPEG_ZERO_COPY=1 在消费点复用，默认关闭时保持空向量零分配。
            std::vector<uint8_t> zeroCopyRgbaScratch;
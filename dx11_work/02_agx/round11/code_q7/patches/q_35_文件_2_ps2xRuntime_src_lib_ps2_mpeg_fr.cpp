const auto srcFmt = static_cast<AVPixelFormat>(f->format);
        // 与 MPEG 旧 convertFrame 的 SWS_BILINEAR 保持一致，保证逐像素 A/B。
        const int swsFlags = SWS_BILINEAR;
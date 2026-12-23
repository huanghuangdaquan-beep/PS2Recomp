if (const char *raw = std::getenv("PS2X_DX11_PRESENT_HELPER"); raw != nullptr)
    {
        cfg.usePresentHelper = (std::strcmp(raw, "1") == 0 ||
                                std::strcmp(raw, "true") == 0 ||
                                std::strcmp(raw, "TRUE") == 0 ||
                                std::strcmp(raw, "on") == 0);
    }
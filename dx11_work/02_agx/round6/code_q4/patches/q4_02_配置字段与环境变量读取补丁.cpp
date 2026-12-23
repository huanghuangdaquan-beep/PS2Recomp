    // R6-D5：默认 0（false），关闭时保持每次 flush 整块 CopyResource(texBuf_, gpuBuf_) 零改动
    cfg.incrementalTextureMirror = ReadEnvBool("PS2X_DX11_INCREMENTAL_MIRROR", false);
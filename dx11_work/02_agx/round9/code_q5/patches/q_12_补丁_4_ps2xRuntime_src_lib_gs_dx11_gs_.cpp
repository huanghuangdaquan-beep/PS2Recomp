batchColorPages_.orWith(estimateColorPages(box));
    // Q5-②：enableZ32Depth 开启时，zmask==false（允许写深度）才真正写 Z 页，必须标脏 batchZPages_；
    // 默认关时保留既有分支。
    if (config_.enableZ32Depth ? !batch.state.context.zbuf.zmask : batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
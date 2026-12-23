GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                                 const GSGlConfig &config,
                                 uint8_t activeClutSlot,
                                 uint64_t clutEpoch,
                                 uint64_t texCacheEpoch,
                                 bool dualSourceActive = false) noexcept;
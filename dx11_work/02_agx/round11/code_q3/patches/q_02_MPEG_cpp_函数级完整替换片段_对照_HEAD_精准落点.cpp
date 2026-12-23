// ============================================================================
// [补丁块 3/5] 替换 HEAD L436–L463（MpegPlaybackState）
// ============================================================================
        struct MpegPlaybackState
        {
            uint32_t picturesServed = 0u;
            uint32_t width = 320u;
            uint32_t height = 240u;
            uint32_t decodeMode = 0u;
            uint32_t imageBufferAddr = 0u;
            bool sawInput = false;
            bool sawSequenceEnd = false;
            bool streamEnded = false;
            bool decoderFailed = false;
            uint64_t cdStreamGeneration = 0u;
            bool waitingForVideoSequenceHeader = true;
            std::vector<uint8_t> videoSequenceSyncBuffer;
            std::vector<uint8_t> pssBuffer;
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::deque<MpegFrameOrderEntry> frameOrder;
            // unique_ptr 包装不可移动的帧池：保持 MpegPlaybackState 可移动，且默认关闭时零预分配
            std::unique_ptr<ps2x::MpegZeroCopyPipeline> zeroCopyPool;
            std::vector<uint8_t> rgbaScratch;
            std::vector<uint8_t> abRefScratch;
            MpegPerfCounters perf;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
            bool hasFrameRateExtension = false;
            std::vector<uint8_t> videoTimingScanBuffer;
            uint64_t pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            uint64_t nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
            uint64_t presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
            int64_t firstPresentedPts90k = -1;
            uint64_t ptsPresentationBaseTickQ32 = 0u;

            ps2x::MpegZeroCopyPipeline *ensureZeroCopyPool()
            {
                if (!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy)
                {
                    return nullptr;
                }
                if (!zeroCopyPool)
                {
                    zeroCopyPool = std::make_unique<ps2x::MpegZeroCopyPipeline>();
                }
                return zeroCopyPool.get();
            }

            MpegDecodeSink makeSink()
            {
                return MpegDecodeSink{&decodedFrames, &frameOrder, ensureZeroCopyPool(), &perf};
            }

            size_t queuedPictureCount() const noexcept
            {
                return frameOrder.size();
            }

            bool hasQueuedPictures() const noexcept
            {
                return !frameOrder.empty();
            }

            void clearDecodedQueues()
            {
                if (zeroCopyPool)
                {
                    zeroCopyPool->resetQueue();
                }
                decodedFrames.clear();
                frameOrder.clear();
            }
        };
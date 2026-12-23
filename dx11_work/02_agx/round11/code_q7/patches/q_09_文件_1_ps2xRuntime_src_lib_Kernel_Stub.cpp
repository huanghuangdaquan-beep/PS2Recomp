std::vector<uint8_t> m_abVerifyScratch;
            bool m_initialized = false;
            bool m_drained = false;
        };
#else
        // TODO
        class MpegFfmpegDecoder
        {
        public:
            bool feed(const uint8_t *, size_t, std::deque<MpegDecodedFrame> &, int64_t = -1, int64_t = -1)
            {
                static bool s_warnedNoFfmpeg = false;
                if (!s_warnedNoFfmpeg)
                {
                    std::cerr << "[MPEG] runtime built without FFmpeg; MPEG video decode is disabled." << std::endl;
                    s_warnedNoFfmpeg = true;
                }
                return false;
            }

            bool flush(std::deque<MpegDecodedFrame> &)
            {
                return true;
            }

            void reset() {}

            bool isZeroCopyPoolFull() const noexcept { return false; }

            bool materializeZeroCopyFrame(MpegDecodedFrame &frame, std::vector<uint8_t> * = nullptr)
            {
                frame.fromZeroCopyPool = false;
                return false;
            }

            void materializePendingZeroCopyFrames(std::deque<MpegDecodedFrame> &) {}

            void logPerfSummary(const char *) const {}
        };
#endif
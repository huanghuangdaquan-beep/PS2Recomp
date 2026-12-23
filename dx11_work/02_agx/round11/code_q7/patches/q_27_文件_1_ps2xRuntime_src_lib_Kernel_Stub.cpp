if (usedZeroCopyScratch)
            {
                std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
                // 使用 find 防止并发 sceMpegDelete 后重新插入僵尸项。
                if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
                    it != g_mpeg_stub_state.playbackByMpeg.end())
                {
                    if (it->second.zeroCopyRgbaScratch.capacity() < frame.rgba.capacity())
                    {
                        std::swap(it->second.zeroCopyRgbaScratch, frame.rgba);
                    }
                }
            }
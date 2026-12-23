if (g_mpeg_stub_state.currentCdStreamEofSeen)
            {
                return false;
            }
            // PS2X_MPEG_ZERO_COPY=0 时 isZeroCopyPoolFull() 恒为 false，与原 8 帧上限完全等价；
            // =1 时池满即背压，避免稳态帧溢出到旧 convertFrame 路径产生每帧堆分配。
            const bool poolFull = playback.decoder && playback.decoder->isZeroCopyPoolFull();
            return poolFull || playback.decodedFrames.size() >= kMaxDecodedPicturesAhead;
        }
if (m_impl->videoCodecCtx != nullptr)
        {
            avcodec_send_frame(m_impl->videoCodecCtx, nullptr);
            drainVideoPackets();
        }
        if (m_impl->fmtCtx != nullptr)
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            if (m_impl->audioCodecCtx != nullptr && m_impl->audioStream != nullptr && m_impl->audioPkt != nullptr)
            {
                if (avcodec_send_frame(m_impl->audioCodecCtx, nullptr) >= 0)
                {
                    while (avcodec_receive_packet(m_impl->audioCodecCtx, m_impl->audioPkt) == 0)
                    {
                        av_packet_rescale_ts(m_impl->audioPkt, m_impl->audioCodecCtx->time_base, m_impl->audioStream->time_base);
                        m_impl->audioPkt->stream_index = m_impl->audioStream->index;
                        av_interleaved_write_frame(m_impl->fmtCtx, m_impl->audioPkt);
                        av_packet_unref(m_impl->audioPkt);
                        m_encodedAudioFrames.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
            av_write_trailer(m_impl->fmtCtx);
        }
#endif
    }

    void Ps2Recorder::stop()
    {
        if (!m_running.exchange(false, std::memory_order_acq_rel))
            return;
        m_stopRequested.store(true, std::memory_order_release);
        m_queueCv.notify_all();
        if (m_worker.joinable())
            m_worker.join();
#if PS2X_HAS_FFMPEG
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            m_impl->cleanup();
        }
#endif
    }
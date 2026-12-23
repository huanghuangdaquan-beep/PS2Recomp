Slot &slot = m_ring[m_head];
#if PS2X_HAS_FFMPEG
        if (slot.frame != nullptr)
            av_frame_unref(slot.frame);
#endif
        slot.pts = 0;
        slot.dts = 0;
        slot.occupied = false;
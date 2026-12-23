if (frame.fromZeroCopyPool)
                {
                    if (playback.decoder)
                    {
                        playback.decoder->materializeZeroCopyFrame(frame, &playback.zeroCopyRgbaScratch);
                        usedZeroCopyScratch = true;
                    }
                    else if (frame.width > 0 && frame.height > 0)
                    {
                        frame.fromZeroCopyPool = false;
                        frame.rgba.assign(
                            static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height) * 4u,
                            0x80u);
                    }
                }
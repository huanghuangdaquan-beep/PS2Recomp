if (!playback.decoder->feed(data, size, playback.decodedFrames, pts90k, dts90k))
            {
                // 销毁 decoder 前先物化队列中残留的零拷贝帧，防止池被销毁后后续取帧变灰屏。
                playback.decoder->materializePendingZeroCopyFrames(playback.decodedFrames);
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }
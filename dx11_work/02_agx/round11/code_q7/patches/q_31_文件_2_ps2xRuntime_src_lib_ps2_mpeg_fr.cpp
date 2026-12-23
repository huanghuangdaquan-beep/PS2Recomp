#else
        if (!enabled() || decodedFrame == nullptr)
            return false;
        if (isFull())
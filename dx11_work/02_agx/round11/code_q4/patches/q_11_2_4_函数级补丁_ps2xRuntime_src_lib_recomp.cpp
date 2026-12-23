// LoadPgoProfileAndSeed() 内：紧接 e->state = HotBlockState::Candidate; 之后追加
        if (cfg_.enableIncrementalTick)
        {
            const size_t slotIdx = static_cast<size_t>(e - hotTable_.data());
            markDirtyCandidate(slotIdx, *e);
        }
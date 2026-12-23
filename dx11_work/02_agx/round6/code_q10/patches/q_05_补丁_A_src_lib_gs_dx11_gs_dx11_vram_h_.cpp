void GSDx11Vram::DiscardInFlightPages(const GSDx11PageSet &pages) const noexcept
{
    if (pages.isEmpty()) return;
    for (uint32_t i = 0u; i < kStagingSlotCount; ++i)
    {
        if (slots_[i].inFlight)
        {
            slots_[i].pages.clearBits(pages);
        }
    }
}
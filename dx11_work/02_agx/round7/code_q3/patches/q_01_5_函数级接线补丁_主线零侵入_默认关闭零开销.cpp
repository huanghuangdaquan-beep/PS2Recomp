// 插入位置：EE 块分派函数进入慢路径/查表之前
if (feedbackEngine_.IsEnabled())
{
    if (const auto *art = feedbackEngine_.LookupPromoted(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64))
    {
        // 直接走主线程安全点已提交的特化快路径；守卫拒绝时记回退并落回基线
        using FastFn = bool (*)(PS2Runtime *, uint32_t);
        if (reinterpret_cast<FastFn>(art->fastEntryPtr)(this, pc))
        {
            feedbackEngine_.RecordBlockHit(
                ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, blockCycles);
            return;
        }
        feedbackEngine_.RecordBlockFallback(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc,
            ps2x::feedback::FallbackReason::GuardReject);
    }
}
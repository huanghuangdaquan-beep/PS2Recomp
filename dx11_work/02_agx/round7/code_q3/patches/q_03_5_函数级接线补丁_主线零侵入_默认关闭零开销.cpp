// 插入位置：VU1 微程序块执行完成与守卫/UndoLog 回退分支
if (feedbackEngine_.IsEnabled())
{
    if (guardRejectedOrFallback)
    {
        feedbackEngine_.RecordBlockFallback(
            ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey,
            ps2x::feedback::FallbackReason::GuardReject);
    }
    else
    {
        feedbackEngine_.RecordBlockHit(
            ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
    }
}